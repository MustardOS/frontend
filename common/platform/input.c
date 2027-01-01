#include <stdint.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include <linux/input.h>
#include <common/compat/sdl.h>
#include <common/runtime/init.h>
#include <common/runtime/perf.h>
#include <common/ui/common.h>
#include <common/config/config.h>
#include <common/platform/device.h>
#include <common/platform/board.h>
#include <common/platform/input.h>
#include <common/platform/video.h>
#include <common/ui/osk.h>
#include <common/runtime/log.h>
#include <common/platform/display.h>
#include <common/display/anim.h>
#include <common/display/language.h>

#define INPUT_COOLDOWN 256

#define SWITCH_SEEN_MAX 32
#define SWITCH_HOLD_MAX 16

// muinput opens the kernel controller, relocates its node under /dev/muinput and republishes a
// normalised BUS_VIRTUAL "muOS-Keys" device, so ideally this name never reaches SDL. It does when
// we get in before muinput has isolated it, and its button zero and one are then the face buttons
// where the board mapping puts volume, which is how A and B end up changing the volume.
#define MUOS_INPUT_SOURCE_NAME "muOS-Input-Source"

#define AXIS_THRESHOLD    ((int16_t) ((float) AXIS_MAX * AXIS_THRESHOLD_FRACTION))
#define TRIGGER_THRESHOLD ((int16_t) ((float) AXIS_MAX * AXIS_THRESHOLD_FRACTION))

#define AXIS_MAX 32767

#define AXIS_THRESHOLD_FRACTION 0.80f

#define CONTENT_AXIS_THRESHOLD_FRACTION 0.50f
#define CONTENT_AXIS_THRESHOLD          ((int16_t) ((float) AXIS_MAX * CONTENT_AXIS_THRESHOLD_FRACTION))

int swap_axis = 0;
int input_init_done = 0;

static int menu_short_pressed = 0;
static int menu_short_consumed = 0;
static uint64_t swallowed_keys = 0;

// Cross-thread quit flag (set during shutdown)
static volatile sig_atomic_t stop_flag = 0;

typedef struct {
    uint32_t id[SWITCH_SEEN_MAX];
    uint8_t down[SWITCH_SEEN_MAX];
    int count;
} switch_pass;

static switch_pass poll_pass;
static SDL_Event kept_event;
static int kept_waiting = 0;
static int kept_streak = 0;

// System clock tick at the start of this iteration of the event loop.
static uint32_t tick = 0;

// Bitmask of input mux_types that are currently active.
static volatile uint64_t pressed = 0;

// Bitmask of input mux_types that were active during the previous iteration of the event loop.
static volatile uint64_t held = 0;

// Set while the alt ("hold") modifier is held.
int hold_call = 0;

// Whether the alt modifier was active at the start of the current poll cycle.
static int hold_active = 0;

// Bitmask of inputs whose press was dispatched through the alt layer, so their hold and
// release are routed through the same layer regardless of the modifier's current state.
static uint64_t alt_keys = 0;

// Suppress any input during screensaver runs
static volatile uint32_t suppress_until_tick = 0;
static uint32_t input_repeat_deadline = 0;
static uint32_t combo_repeat_deadline = 0;

const char *mux_input_label(const mux_input_type mux_type) {
    switch (mux_type) {
        case mux_input_a:
            return lang.muxretro.settings_screen.target_a;
        case mux_input_b:
            return lang.muxretro.settings_screen.target_b;
        case mux_input_c:
            return lang.muxretro.settings_screen.target_c;
        case mux_input_x:
            return lang.muxretro.settings_screen.target_x;
        case mux_input_y:
            return lang.muxretro.settings_screen.target_y;
        case mux_input_z:
            return lang.muxretro.settings_screen.target_z;
        case mux_input_l1:
            return lang.muxretro.settings_screen.target_l1;
        case mux_input_l2:
            return lang.muxretro.settings_screen.target_l2;
        case mux_input_l3:
            return lang.muxretro.settings_screen.target_l3;
        case mux_input_r1:
            return lang.muxretro.settings_screen.target_r1;
        case mux_input_r2:
            return lang.muxretro.settings_screen.target_r2;
        case mux_input_r3:
            return lang.muxretro.settings_screen.target_r3;
        case mux_input_select:
            return lang.muxretro.settings_screen.target_select;
        case mux_input_start:
            return lang.muxretro.settings_screen.target_start;
        case mux_input_dpad_up:
            return lang.muxretro.settings_screen.target_dpad_up;
        case mux_input_dpad_down:
            return lang.muxretro.settings_screen.target_dpad_down;
        case mux_input_dpad_left:
            return lang.muxretro.settings_screen.target_dpad_left;
        case mux_input_dpad_right:
            return lang.muxretro.settings_screen.target_dpad_right;
        case mux_input_ls_up:
            return lang.muxretro.settings_screen.stick_ls_up;
        case mux_input_ls_down:
            return lang.muxretro.settings_screen.stick_ls_down;
        case mux_input_ls_left:
            return lang.muxretro.settings_screen.stick_ls_left;
        case mux_input_ls_right:
            return lang.muxretro.settings_screen.stick_ls_right;
        case mux_input_rs_up:
            return lang.muxretro.settings_screen.stick_rs_up;
        case mux_input_rs_down:
            return lang.muxretro.settings_screen.stick_rs_down;
        case mux_input_rs_left:
            return lang.muxretro.settings_screen.stick_rs_left;
        case mux_input_rs_right:
            return lang.muxretro.settings_screen.stick_rs_right;
        default:
            return lang.muxretro.settings_screen.unbound;
    }
}

// Latest raw stick positions, cached from SDL_EVENT_GAMEPAD_AXIS_MOTION events.
// Range matches AXIS_MAX (int16_t [-32768, 32767])
static int16_t raw_ls_x = 0;
static int16_t raw_ls_y = 0;
static int16_t raw_rs_x = 0;
static int16_t raw_rs_y = 0;

static uint32_t controller_axis_log_mask = 0;
static uint32_t raw_axis_log_mask = 0;

// Sized to fit the actual device plus every extra player slot simultaneously open
#define MAX_INPUT_DEVICES (1 + MUX_INPUT_MAX_EXTRA_PLAYERS)

typedef struct {
    SDL_Gamepad *controller;
    SDL_Joystick *joystick;
    SDL_JoystickID instance;
    SDL_GUID guid;
} tracked_device;

static tracked_device devices[MAX_INPUT_DEVICES];
static int device_count = 0;
static mux_nav_type external_nav = NAV_NONE;

#define INPUT_WATCH_EXTRA_MAX 4
#define KEYBOARD_WATCH_MAX    4
#define KEYBOARD_EVENT_MAX    64

#define WATCH_MAX      (MAX_INPUT_DEVICES + KEYBOARD_WATCH_MAX)
#define WATCH_PATH_MAX 32

typedef struct {
    int fd;
    char path[WATCH_PATH_MAX];
} watch_entry;

static watch_entry watched[WATCH_MAX];
static int watch_count = 0;
static int watch_dirty = 1;
static int watch_extra[INPUT_WATCH_EXTRA_MAX];
static int watch_extra_count = 0;
static int wake_fd = -1;

static void input_wake(void) {
    if (wake_fd < 0) return;
    const uint64_t one = 1;
    const ssize_t written = write(wake_fd, &one, sizeof(one));
    (void) written;
}

void mux_input_watch_fd(const int fd) {
    if (fd >= 0 && watch_extra_count < INPUT_WATCH_EXTRA_MAX) watch_extra[watch_extra_count++] = fd;
}

static SDL_JoystickID primary_instance = MU_JOYSTICK_NONE;
static int mappings_loaded = 0;

// Per-device state for every connected controller OTHER than the handheld one,
// see assign_extra_player_slot() for the ordering rules
typedef struct {
    SDL_JoystickID instance;
    SDL_GUID guid;
    int guid_valid;
    volatile uint64_t pressed;
    int16_t stick_x[2];
    int16_t stick_y[2];
} extra_player_t;

static extra_player_t extra_players[MUX_INPUT_MAX_EXTRA_PLAYERS];
static int extra_players_init_done = 0;

static void init_extra_players(void) {
    for (int i = 0; i < MUX_INPUT_MAX_EXTRA_PLAYERS; i++) {
        extra_players[i].instance = MU_JOYSTICK_NONE;
        extra_players[i].guid_valid = 0;
        extra_players[i].pressed = 0;
        extra_players[i].stick_x[0] = extra_players[i].stick_x[1] = 0;
        extra_players[i].stick_y[0] = extra_players[i].stick_y[1] = 0;
    }
    extra_players_init_done = 1;
}

static int find_extra_player_by_instance(const SDL_JoystickID id) {
    for (int i = 0; i < MUX_INPUT_MAX_EXTRA_PLAYERS; i++)
        if (extra_players[i].instance == id) return i;
    return -1;
}

static int guid_equal(const SDL_GUID a, const SDL_GUID b) {
    return memcmp(&a, &b, sizeof(SDL_GUID)) == 0;
}

static void clear_guid_crc(SDL_GUID *guid) {
    guid->data[2] = 0;
    guid->data[3] = 0;
}

static uint32_t source_generation = 0;

static void bump_source_generation(void) {
    source_generation++;
}

static void assign_extra_player_slot(const SDL_JoystickID id, const SDL_GUID guid) {
    if (!extra_players_init_done) init_extra_players();
    if (find_extra_player_by_instance(id) >= 0) return;

    for (int i = 0; i < MUX_INPUT_MAX_EXTRA_PLAYERS; i++) {
        if (extra_players[i].instance == MU_JOYSTICK_NONE && extra_players[i].guid_valid
            && guid_equal(extra_players[i].guid, guid)) {
            extra_players[i].instance = id;
            LOG_INFO("input", "Extra player %d reconnected (instance %d)", i + 1, id);
            bump_source_generation();
            return;
        }
    }

    for (int i = 0; i < MUX_INPUT_MAX_EXTRA_PLAYERS; i++) {
        if (extra_players[i].instance == MU_JOYSTICK_NONE) {
            extra_players[i].instance = id;
            extra_players[i].guid = guid;
            extra_players[i].guid_valid = 1;
            LOG_INFO("input", "Extra player %d assigned (instance %d)", i + 1, id);
            bump_source_generation();
            return;
        }
    }

    LOG_WARN("input", "No free extra player slot for instance %d", id);
}

static void release_extra_player_slot(const SDL_JoystickID id) {
    const int idx = find_extra_player_by_instance(id);
    if (idx < 0) return;

    bump_source_generation();

    extra_players[idx].instance = MU_JOYSTICK_NONE;
    extra_players[idx].pressed = 0;
    extra_players[idx].stick_x[0] = extra_players[idx].stick_x[1] = 0;
    extra_players[idx].stick_y[0] = extra_players[idx].stick_y[1] = 0;
}

static void update_extra_player_button(const SDL_JoystickID id, const mux_input_type t, const int down) {
    if (t == mux_input_count) return;
    const int idx = find_extra_player_by_instance(id);
    if (idx < 0) return;
    extra_players[idx].pressed = down ? extra_players[idx].pressed | BIT(t) : extra_players[idx].pressed & ~BIT(t);
}

static void update_extra_player_axis(const SDL_JoystickID id, const int stick, const int is_y, const int16_t value) {
    const int idx = find_extra_player_by_instance(id);
    if (idx < 0) return;
    if (is_y)
        extra_players[idx].stick_y[stick] = value;
    else
        extra_players[idx].stick_x[stick] = value;
}

int mux_input_extra_player_connected(const int index) {
    if (index < 0 || index >= MUX_INPUT_MAX_EXTRA_PLAYERS) return 0;
    if (!extra_players_init_done) init_extra_players();
    return extra_players[index].instance != MU_JOYSTICK_NONE;
}

uint64_t mux_input_extra_player_pressed_mask(const int index) {
    if (index < 0 || index >= MUX_INPUT_MAX_EXTRA_PLAYERS) return 0;
    return extra_players[index].pressed;
}

void mux_input_extra_player_stick(const int index, const int stick, int16_t *x, int16_t *y) {
    if (index < 0 || index >= MUX_INPUT_MAX_EXTRA_PLAYERS || stick < 0 || stick > 1) {
        if (x) *x = 0;
        if (y) *y = 0;
        return;
    }

    if (x) *x = extra_players[index].stick_x[stick];
    if (y) *y = extra_players[index].stick_y[stick];
}

static struct {
    volatile uint64_t pressed;
    int16_t stick_x[2];
    int16_t stick_y[2];
} primary_source;

static void update_primary_pressed(const SDL_JoystickID id, const mux_input_type t, const int down) {
    if (t == mux_input_count || id != primary_instance) return;
    primary_source.pressed = down ? primary_source.pressed | BIT(t) : primary_source.pressed & ~BIT(t);
}

static void update_primary_axis(const SDL_JoystickID id, const int stick, const int is_y, const int16_t value) {
    if (id != primary_instance) return;
    if (is_y)
        primary_source.stick_y[stick] = value;
    else
        primary_source.stick_x[stick] = value;
}

static int compute_axis_direction(const int16_t value, mux_input_type *neg, mux_input_type *pos) {
    if (swap_axis && !key_show) {
        if (*neg == mux_input_ls_up) {
            *neg = mux_input_ls_left;
            *pos = mux_input_ls_right;
        } else if (*neg == mux_input_ls_left) {
            *neg = mux_input_ls_up;
            *pos = mux_input_ls_down;
        } else if (*neg == mux_input_rs_up) {
            *neg = mux_input_rs_left;
            *pos = mux_input_rs_right;
        } else if (*neg == mux_input_rs_left) {
            *neg = mux_input_rs_up;
            *pos = mux_input_rs_down;
        }
    }

    if (value <= -CONTENT_AXIS_THRESHOLD) return -1;
    if (value >= CONTENT_AXIS_THRESHOLD) return 1;
    return 0;
}

static void
apply_source_dir(volatile uint64_t *bits, const mux_input_type neg, const mux_input_type pos, const int direction) {
    const uint64_t clear_mask = BIT(neg) | BIT(pos);
    *bits &= ~clear_mask;
    if (direction < 0)
        *bits |= BIT(neg);
    else if (direction > 0)
        *bits |= BIT(pos);
}

static uint64_t reconciled_source_mask(
    uint64_t bits, const int16_t left_x, const int16_t left_y, const int16_t right_x, const int16_t right_y
) {
    mux_input_type negative = mux_input_ls_left;
    mux_input_type positive = mux_input_ls_right;
    apply_source_dir(&bits, negative, positive, compute_axis_direction(left_x, &negative, &positive));

    negative = mux_input_ls_up;
    positive = mux_input_ls_down;
    apply_source_dir(&bits, negative, positive, compute_axis_direction(left_y, &negative, &positive));

    negative = mux_input_rs_left;
    positive = mux_input_rs_right;
    apply_source_dir(&bits, negative, positive, compute_axis_direction(right_x, &negative, &positive));

    negative = mux_input_rs_up;
    positive = mux_input_rs_down;
    apply_source_dir(&bits, negative, positive, compute_axis_direction(right_y, &negative, &positive));

    return bits;
}

static void update_primary_dir(const SDL_JoystickID id, mux_input_type neg, mux_input_type pos, const int16_t value) {
    if (id != primary_instance) return;
    const int direction = compute_axis_direction(value, &neg, &pos);
    apply_source_dir(&primary_source.pressed, neg, pos, direction);
}

static void
update_extra_player_dir(const SDL_JoystickID id, mux_input_type neg, mux_input_type pos, const int16_t value) {
    const int idx = find_extra_player_by_instance(id);
    if (idx < 0) return;
    const int direction = compute_axis_direction(value, &neg, &pos);
    apply_source_dir(&extra_players[idx].pressed, neg, pos, direction);
}

static void update_primary_trigger(const SDL_JoystickID id, const mux_input_type type, const int16_t value) {
    if (id != primary_instance) return;
    const uint64_t bit = BIT(type);
    primary_source.pressed = value >= TRIGGER_THRESHOLD ? primary_source.pressed | bit : primary_source.pressed & ~bit;
}

static void update_extra_player_trigger(const SDL_JoystickID id, const mux_input_type type, const int16_t value) {
    const int idx = find_extra_player_by_instance(id);
    if (idx < 0) return;
    const uint64_t bit = BIT(type);
    extra_players[idx].pressed =
        value >= TRIGGER_THRESHOLD ? extra_players[idx].pressed | bit : extra_players[idx].pressed & ~bit;
}

static int find_device_by_instance(const SDL_JoystickID id) {
    for (int i = 0; i < device_count; i++) {
        if (devices[i].instance == id) return i;
    }

    return -1;
}

static int is_tracked_instance(const SDL_JoystickID id) {
    return find_device_by_instance(id) >= 0;
}

static int is_tracked_as_controller(const SDL_JoystickID id) {
    const int idx = find_device_by_instance(id);
    return idx >= 0 && devices[idx].controller != NULL;
}

static int is_muinput_source(const char *name) {
    if (!name) return 0;
    if (strcmp(name, MUOS_INPUT_SOURCE_NAME) == 0) return 1;
    return device.board.input_source_alt[0] && strcmp(name, device.board.input_source_alt) == 0;
}

// The board sdl_map describes the device muinput publishes, so the GUID it opens with identifies
// the handheld controls. joy_button_map only carries board-specific keys, which belong to no other
// device, and firing them from a stray joystick can trigger unrelated system actions.
int mux_input_is_board_guid(SDL_GUID guid) {
    static SDL_GUID board_guid;
    static int board_guid_state = 0;

    if (board_guid_state == 0) {
        const char *comma = strchr(device.board.sdl_map, ',');
        const size_t len = comma ? (size_t) (comma - device.board.sdl_map) : 0;
        char guid_str[64];

        if (len > 0 && len < sizeof(guid_str)) {
            memcpy(guid_str, device.board.sdl_map, len);
            guid_str[len] = '\0';
            board_guid = SDL_StringToGUID(guid_str);
            clear_guid_crc(&board_guid);
            board_guid_state = 1;
        } else {
            // No board mapping to compare against, so every device keeps the old behaviour
            board_guid_state = -1;
        }
    }

    if (board_guid_state < 0) return 1;

    clear_guid_crc(&guid);
    return guid_equal(board_guid, guid);
}

static int is_board_device(const SDL_JoystickID id) {
    const int idx = find_device_by_instance(id);
    return idx >= 0 && mux_input_is_board_guid(devices[idx].guid);
}

static int input_is_suppressed(void) {
    return mux_clock() < suppress_until_tick;
}

// This looks unused but it isn't... not sure how or why?
static key_event_callback event_handler = NULL;

static mux_input_type controller_button_map[SDL_GAMEPAD_BUTTON_COUNT];

static mux_input_type joy_button_map[32];

typedef struct {
    mux_input_type neg;
    mux_input_type pos;
} axis_map_entry;

static axis_map_entry axis_map[SDL_GAMEPAD_AXIS_COUNT];
static mux_input_type input_map[SDL_SCANCODE_COUNT];

static void map_vol_buttons(mux_input_type *map, const int down_idx, const int up_idx) {
    map[down_idx] = mux_input_vol_down;
    map[up_idx] = mux_input_vol_up;
}

static int sdl_map_button(const char *name) {
    char field[48];
    snprintf(field, sizeof(field), ",%s:b", name);

    const char *value = strstr(device.board.sdl_map, field);
    int index = -1;
    if (!value || sscanf(value + strlen(field), "%d", &index) != 1 || index < 0 || index >= 32) return -1;

    return index;
}

static int map_sdl_button(const char *name, const mux_input_type type) {
    const int index = sdl_map_button(name);
    if (index < 0) return 0;

    joy_button_map[index] = type;
    return 1;
}

static mux_input_type board_click_type(const char *click, const mux_input_type type) {
    const int index = sdl_map_button(click);
    if (index < 0) return type;
    if (index == sdl_map_button("c")) return mux_input_c;
    if (index == sdl_map_button("z")) return mux_input_z;
    return type;
}

mux_input_type mux_input_board_type(const mux_input_type type) {
    static int ready = 0;
    static mux_input_type left = mux_input_l3;
    static mux_input_type right = mux_input_r3;

    if (!ready) {
        left = board_click_type("leftstick", mux_input_l3);
        right = board_click_type("rightstick", mux_input_r3);
        ready = 1;
    }

    if (type == mux_input_l3) return left;
    if (type == mux_input_r3) return right;
    return type;
}

int mux_input_board_has(const mux_input_type type) {
    return mux_input_board_type(mux_input_l3) == type || mux_input_board_type(mux_input_r3) == type;
}

static mux_input_type gamepad_button_type(const SDL_JoystickID which, const uint8_t button) {
    if (button >= SDL_GAMEPAD_BUTTON_COUNT) return mux_input_count;

    const mux_input_type type = controller_button_map[button];
    return is_board_device(which) ? mux_input_board_type(type) : type;
}

static int map_sdl_volume_buttons(void) {
    return map_sdl_button("volumedown", mux_input_vol_down) && map_sdl_button("volumeup", mux_input_vol_up);
}

static void apply_face_button_layout(void) {
    // Some weirdo devices have SDL gamecontrollerdb updates that don't reliably affect
    // their actual runtime GUID, so fall back to swapping the logical button map directly
    if (board_layout_map_swap() && config.settings.remap.layout == 1) {
        controller_button_map[SDL_GAMEPAD_BUTTON_SOUTH] = mux_input_b;
        controller_button_map[SDL_GAMEPAD_BUTTON_EAST] = mux_input_a;
        controller_button_map[SDL_GAMEPAD_BUTTON_WEST] = mux_input_y;
        controller_button_map[SDL_GAMEPAD_BUTTON_NORTH] = mux_input_x;
        return;
    }

    controller_button_map[SDL_GAMEPAD_BUTTON_SOUTH] = mux_input_a;
    controller_button_map[SDL_GAMEPAD_BUTTON_EAST] = mux_input_b;
    controller_button_map[SDL_GAMEPAD_BUTTON_WEST] = mux_input_x;
    controller_button_map[SDL_GAMEPAD_BUTTON_NORTH] = mux_input_y;
}

static mux_input_type apply_direction_axis_swap(mux_input_type type) {
    if (!swap_axis || key_show) return type;

    switch (type) {
        case mux_input_dpad_up:
            return mux_input_dpad_left;
        case mux_input_dpad_down:
            return mux_input_dpad_right;
        case mux_input_dpad_left:
            return mux_input_dpad_up;
        case mux_input_dpad_right:
            return mux_input_dpad_down;
        default:
            return type;
    }
}

static void init_input_maps(void) {
    if (input_init_done) return;

    for (int i = 0; i < SDL_GAMEPAD_BUTTON_COUNT; i++)
        controller_button_map[i] = mux_input_count;

    for (int i = 0; i < 32; i++)
        joy_button_map[i] = mux_input_count;

    for (int i = 0; i < SDL_SCANCODE_COUNT; i++)
        input_map[i] = mux_input_count;

    for (int i = 0; i < SDL_GAMEPAD_AXIS_COUNT; i++) {
        axis_map[i].neg = mux_input_count;
        axis_map[i].pos = mux_input_count;
    }

    apply_face_button_layout();

    // TODO: Work out what the TrimUI Switch fella would eventually map to!
    controller_button_map[SDL_GAMEPAD_BUTTON_LEFT_SHOULDER] = mux_input_l1;
    controller_button_map[SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER] = mux_input_r1;
    controller_button_map[SDL_GAMEPAD_BUTTON_LEFT_STICK] = mux_input_l3;
    controller_button_map[SDL_GAMEPAD_BUTTON_RIGHT_STICK] = mux_input_r3;
    controller_button_map[SDL_GAMEPAD_BUTTON_BACK] = mux_input_select;
    controller_button_map[SDL_GAMEPAD_BUTTON_START] = mux_input_start;
    controller_button_map[SDL_GAMEPAD_BUTTON_GUIDE] = mux_input_menu;
    controller_button_map[SDL_GAMEPAD_BUTTON_DPAD_UP] = mux_input_dpad_up;
    controller_button_map[SDL_GAMEPAD_BUTTON_DPAD_DOWN] = mux_input_dpad_down;
    controller_button_map[SDL_GAMEPAD_BUTTON_DPAD_LEFT] = mux_input_dpad_left;
    controller_button_map[SDL_GAMEPAD_BUTTON_DPAD_RIGHT] = mux_input_dpad_right;

    axis_map[SDL_GAMEPAD_AXIS_LEFTX].neg = mux_input_ls_left;
    axis_map[SDL_GAMEPAD_AXIS_LEFTX].pos = mux_input_ls_right;
    axis_map[SDL_GAMEPAD_AXIS_LEFTY].neg = mux_input_ls_up;
    axis_map[SDL_GAMEPAD_AXIS_LEFTY].pos = mux_input_ls_down;
    axis_map[SDL_GAMEPAD_AXIS_RIGHTX].neg = mux_input_rs_left;
    axis_map[SDL_GAMEPAD_AXIS_RIGHTX].pos = mux_input_rs_right;
    axis_map[SDL_GAMEPAD_AXIS_RIGHTY].neg = mux_input_rs_up;
    axis_map[SDL_GAMEPAD_AXIS_RIGHTY].pos = mux_input_rs_down;
    axis_map[SDL_GAMEPAD_AXIS_LEFT_TRIGGER].neg = mux_input_count;
    axis_map[SDL_GAMEPAD_AXIS_LEFT_TRIGGER].pos = mux_input_l2;
    axis_map[SDL_GAMEPAD_AXIS_RIGHT_TRIGGER].neg = mux_input_count;
    axis_map[SDL_GAMEPAD_AXIS_RIGHT_TRIGGER].pos = mux_input_r2;

    input_map[SDL_SCANCODE_UP] = mux_input_dpad_up;
    input_map[SDL_SCANCODE_DOWN] = mux_input_dpad_down;
    input_map[SDL_SCANCODE_LEFT] = mux_input_dpad_left;
    input_map[SDL_SCANCODE_RIGHT] = mux_input_dpad_right;

    input_map[SDL_SCANCODE_W] = mux_input_dpad_up;
    input_map[SDL_SCANCODE_S] = mux_input_dpad_down;
    input_map[SDL_SCANCODE_A] = mux_input_dpad_left;
    input_map[SDL_SCANCODE_D] = mux_input_dpad_right;

#if defined(__x86_64__)
    {
        // Match the Web Dashboard Remote View keyboard layout on x86 hosts.
        input_map[SDL_SCANCODE_I] = mux_input_x;
        input_map[SDL_SCANCODE_J] = mux_input_y;
        input_map[SDL_SCANCODE_K] = mux_input_b;
        input_map[SDL_SCANCODE_L] = mux_input_a;

        input_map[SDL_SCANCODE_G] = mux_input_menu;
        input_map[SDL_SCANCODE_F] = mux_input_select;
        input_map[SDL_SCANCODE_H] = mux_input_start;

        input_map[SDL_SCANCODE_Q] = mux_input_l1;
        input_map[SDL_SCANCODE_E] = mux_input_l2;
        input_map[SDL_SCANCODE_R] = mux_input_l3;
        input_map[SDL_SCANCODE_O] = mux_input_r1;
        input_map[SDL_SCANCODE_U] = mux_input_r2;
        input_map[SDL_SCANCODE_Y] = mux_input_r3;

        input_map[SDL_SCANCODE_V] = mux_input_vol_down;
        input_map[SDL_SCANCODE_N] = mux_input_vol_up;
    }
#else
    {
        input_map[SDL_SCANCODE_SPACE] = mux_input_a;
        input_map[SDL_SCANCODE_BACKSPACE] = mux_input_b;
        input_map[SDL_SCANCODE_R] = mux_input_x;
        input_map[SDL_SCANCODE_F] = mux_input_y;

        input_map[SDL_SCANCODE_Q] = mux_input_l1;
        input_map[SDL_SCANCODE_E] = mux_input_r1;
        input_map[SDL_SCANCODE_Z] = mux_input_l2;
        input_map[SDL_SCANCODE_C] = mux_input_r2;

        input_map[SDL_SCANCODE_LCTRL] = mux_input_select;
        input_map[SDL_SCANCODE_LSHIFT] = mux_input_start;

        input_map[SDL_SCANCODE_F1] = mux_input_menu;
    }
#endif

    if (!map_sdl_volume_buttons()) {
        switch (board_special()) {
            case board_special_h700:
                map_vol_buttons(joy_button_map, 0, 1);
                break;
            case board_special_tui_spoon:
                map_vol_buttons(joy_button_map, 11, 12);
                break;
            case board_special_tui_brick:
                map_vol_buttons(joy_button_map, 0, 1);
                break;
            case board_special_tui_brick_pro:
                map_vol_buttons(joy_button_map, 2, 3);
                break;
            case board_special_vita_pro:
                map_vol_buttons(joy_button_map, 13, 14);
                break;
            case board_special_g350:
            case board_special_tui_smpro_s:
                break;
            default:
                map_vol_buttons(joy_button_map, 1, 2);
                break;
        }
    }
    map_sdl_button("special", mux_input_switch);

    input_map[SDL_SCANCODE_PAGEUP] = mux_input_vol_up;
    input_map[SDL_SCANCODE_VOLUMEUP] = mux_input_vol_up;

    input_map[SDL_SCANCODE_PAGEDOWN] = mux_input_vol_down;
    input_map[SDL_SCANCODE_VOLUMEDOWN] = mux_input_vol_down;

    // input_map[SDL_SCANCODE_AC_BACK] = ??????????

    input_init_done = 1;
}

static void apply_dir_pair(const mux_input_type neg, const mux_input_type pos, const int direction) {
    const uint64_t clear_mask = BIT(neg) | BIT(pos);
    pressed &= ~clear_mask;

    if (direction < 0) {
        pressed |= BIT(neg);
    } else if (direction > 0) {
        pressed |= BIT(pos);
    }
}

static void process_sdl_button(const SDL_JoystickID which, const uint8_t btn, const int down) {
    if (input_is_suppressed() || btn >= SDL_GAMEPAD_BUTTON_COUNT) return;

    mux_input_type t = gamepad_button_type(which, btn);

    if (t == mux_input_count) {
        LOG_DEBUG("input", "Unmapped controller button %d", btn);
        return;
    }

    // Grid layouts may store their items across the opposite axis.
    t = apply_direction_axis_swap(t);

    if (t == mux_input_menu) {
        if (down) {
            menu_short_pressed = 1;
            menu_short_consumed = 0;
        } else {
            menu_short_pressed = 0;
            if (menu_short_consumed) return;
        }
    }

    if (menu_short_pressed && (t == mux_input_vol_up || t == mux_input_vol_down) && down) menu_short_consumed = 1;

    pressed = down ? pressed | BIT(t) : pressed & ~BIT(t);
}

static void process_sdl_joy_button(const SDL_JoystickID which, const uint8_t button, const int down) {
    if (button >= 32) return;

    const mux_input_type t = joy_button_map[button];
    if (t == mux_input_count) {
        if (!is_tracked_as_controller(which)) LOG_DEBUG("input", "Unmapped joystick button %d", button);
        return;
    }

    pressed = down ? pressed | BIT(t) : pressed & ~BIT(t);
}

static int axis_magnitude(const int16_t value) {
    return value < 0 ? -(int) value : (int) value;
}

static void log_axis_once(const char *source, const uint8_t axis, const int16_t value, uint32_t *mask) {
    if (axis >= 32) return;
    if (*mask & UINT32_C(1) << axis) return;
    if (axis_magnitude(value) < 4096) return;

    *mask |= UINT32_C(1) << axis;

    LOG_INFO("input", "%s axis %u active: %d", source, axis, value);
}

static void reset_raw_analogue(void) {
    raw_ls_x = 0;
    raw_ls_y = 0;
    raw_rs_x = 0;
    raw_rs_y = 0;

    controller_axis_log_mask = 0;
    raw_axis_log_mask = 0;
}

static void cache_controller_axis(const SDL_GamepadAxis axis, const int16_t value) {
    switch (axis) {
        case SDL_GAMEPAD_AXIS_LEFTX:
            raw_ls_x = value;
            break;
        case SDL_GAMEPAD_AXIS_LEFTY:
            raw_ls_y = value;
            break;
        case SDL_GAMEPAD_AXIS_RIGHTX:
            raw_rs_x = value;
            break;
        case SDL_GAMEPAD_AXIS_RIGHTY:
            raw_rs_y = value;
            break;
        default:
            break;
    }
}

static axis_map_entry raw_joystick_axis_map(const uint8_t axis) {
    axis_map_entry m = {
        .neg = mux_input_count,
        .pos = mux_input_count,
    };

    switch (axis) {
        case 0:
            m.neg = mux_input_ls_left;
            m.pos = mux_input_ls_right;
            break;
        case 1:
            m.neg = mux_input_ls_up;
            m.pos = mux_input_ls_down;
            break;
        case 2:
            m.neg = mux_input_rs_left;
            m.pos = mux_input_rs_right;
            break;
        case 3:
            m.neg = mux_input_rs_up;
            m.pos = mux_input_rs_down;
            break;
        default:
            break;
    }

    return m;
}

static void cache_raw_joystick_axis(const uint8_t axis, const int16_t value) {
    switch (axis) {
        case 0:
            raw_ls_x = value;
            break;
        case 1:
            raw_ls_y = value;
            break;
        case 2:
            raw_rs_x = value;
            break;
        case 3:
            raw_rs_y = value;
            break;
        default:
            break;
    }
}

static void apply_axis_motion(const axis_map_entry m, const int16_t value) {
    if (m.pos == mux_input_count && m.neg == mux_input_count) return;

    if (m.neg == mux_input_count) {
        if (value >= TRIGGER_THRESHOLD) {
            pressed |= BIT(m.pos);
        } else {
            pressed &= ~BIT(m.pos);
        }

        return;
    }

    mux_input_type neg = m.neg;
    mux_input_type pos = m.pos;

    if (swap_axis && !key_show) {
        if (neg == mux_input_dpad_up) {
            neg = mux_input_dpad_left;
            pos = mux_input_dpad_right;
        } else if (neg == mux_input_dpad_left) {
            neg = mux_input_dpad_up;
            pos = mux_input_dpad_down;
        } else if (neg == mux_input_ls_up) {
            neg = mux_input_ls_left;
            pos = mux_input_ls_right;
        } else if (neg == mux_input_ls_left) {
            neg = mux_input_ls_up;
            pos = mux_input_ls_down;
        } else if (neg == mux_input_rs_up) {
            neg = mux_input_rs_left;
            pos = mux_input_rs_right;
        } else if (neg == mux_input_rs_left) {
            neg = mux_input_rs_up;
            pos = mux_input_rs_down;
        }
    }

    int direction = 0;

    if (value <= -AXIS_THRESHOLD) {
        direction = -1;
    } else if (value >= AXIS_THRESHOLD) {
        direction = 1;
    }

    apply_dir_pair(neg, pos, direction);
}

static void process_sdl_axis(const SDL_GamepadAxis axis, const int16_t value) {
    if (axis >= SDL_GAMEPAD_AXIS_COUNT || input_is_suppressed()) return;

    log_axis_once("Controller", (uint8_t) axis, value, &controller_axis_log_mask);

    cache_controller_axis(axis, value);
    apply_axis_motion(axis_map[axis], value);
}

static void process_sdl_joy_axis(const SDL_JoystickID which, const uint8_t axis, const int16_t value) {
    if (input_is_suppressed() || is_tracked_as_controller(which)) return;

    log_axis_once("Raw joystick", axis, value, &raw_axis_log_mask);

    cache_raw_joystick_axis(axis, value);
    apply_axis_motion(raw_joystick_axis_map(axis), value);
}

static int key_mapping_enabled = 1;
static mux_raw_event_handler poll_hook = NULL;

void mux_input_set_key_mapping(const int enabled) {
    key_mapping_enabled = enabled;
}

void mux_input_set_poll_hook(const mux_raw_event_handler hook) {
    poll_hook = hook;
}

static void process_sdl_key(const SDL_KeyboardEvent *key, const int down) {
    if (input_is_suppressed()) return;
    if (down && !key_mapping_enabled) return;

    const SDL_Scancode sc = MU_KEY_SCANCODE(key);
    if (sc >= SDL_SCANCODE_COUNT) return;

    mux_input_type t = input_map[sc];
    if (t == mux_input_count) {
        LOG_DEBUG("input", "Unmapped key %s (%d)", SDL_GetScancodeName(sc), sc);
        return;
    }

    if (key->repeat) return;

    t = apply_direction_axis_swap(t);

    pressed = down ? pressed | BIT(t) : pressed & ~BIT(t);
}

static void close_device_by_instance(const SDL_JoystickID id) {
    const int idx = find_device_by_instance(id);
    if (idx < 0) return;

    if (devices[idx].controller) {
        SDL_CloseGamepad(devices[idx].controller);
    } else if (devices[idx].joystick) {
        SDL_CloseJoystick(devices[idx].joystick);
    }

    release_extra_player_slot(id);
    bump_source_generation();

    devices[idx] = devices[device_count - 1];
    device_count--;
    watch_dirty = 1;
}

static void close_all_devices(void) {
    for (int i = 0; i < device_count; i++) {
        if (devices[i].controller) {
            SDL_CloseGamepad(devices[i].controller);
        } else if (devices[i].joystick) {
            SDL_CloseJoystick(devices[i].joystick);
        }
    }

    device_count = 0;
    watch_dirty = 1;
}

static void clear_input_state(void) {
    pressed = 0;
    held = 0;
    hold_active = 0;
    hold_call = 0;
    alt_keys = 0;

    menu_short_pressed = 0;
    menu_short_consumed = 0;
    swallowed_keys = 0;

    primary_source.pressed = 0;
    primary_source.stick_x[0] = primary_source.stick_x[1] = 0;
    primary_source.stick_y[0] = primary_source.stick_y[1] = 0;

    reset_raw_analogue();
}

static void select_primary_input_device(void) {
    int selected = -1;

    for (int i = 0; i < device_count; i++) {
        if (is_board_device(devices[i].instance)) {
            selected = i;
            break;
        }
    }

    if (selected < 0 && primary_instance != MU_JOYSTICK_NONE && is_tracked_instance(primary_instance)) return;
    if (selected < 0 && device_count > 0) selected = 0;
    if (selected < 0 || devices[selected].instance == primary_instance) return;

    const SDL_JoystickID previous = primary_instance;
    release_extra_player_slot(devices[selected].instance);
    primary_instance = devices[selected].instance;
    clear_input_state();

    if (previous != MU_JOYSTICK_NONE) {
        const int previous_index = find_device_by_instance(previous);
        if (previous_index >= 0)
            assign_extra_player_slot(devices[previous_index].instance, devices[previous_index].guid);
    }

    LOG_INFO("input", "Primary input device set (instance %d)", (int) primary_instance);
    bump_source_generation();
}

static void flush_input_events(void) {
    kept_waiting = 0;
    kept_streak = 0;
    SDL_FlushEvents(SDL_EVENT_JOYSTICK_AXIS_MOTION, SDL_EVENT_JOYSTICK_REMOVED);
    SDL_FlushEvents(SDL_EVENT_GAMEPAD_AXIS_MOTION, SDL_EVENT_GAMEPAD_REMAPPED);
}

static void load_active_controller_mappings(void) {
    const int modern_layout = config.settings.remap.layout == 1;
    const int use_modern_sdl = modern_layout && !board_layout_map_swap();

    const char *layout_name = use_modern_sdl ? "modern" : "retro";
    const char *info_map = use_modern_sdl ? CONTROL_MODERN : CONTROL_RETRO;

    if (device.board.sdl_map[0] != '\0') {
        const int board_result = SDL_AddGamepadMapping(device.board.sdl_map);
        if (board_result < 0) {
            LOG_WARN("input", "Failed to add board SDL_MAP: %s", SDL_GetError());
        } else {
            LOG_DEBUG("input", "Loaded board SDL_MAP");
        }
    }

    const int mappings = SDL_AddGamepadMappingsFromFile(info_map);
    if (mappings < 0) {
        LOG_WARN("input", "Failed to load %s gamecontrollerdb from %s: %s", layout_name, info_map, SDL_GetError());
    } else {
        LOG_INFO("input", "Loaded %d new %s controller mapping(s) from %s", mappings, layout_name, info_map);
    }
}

static void map_unknown_controller(const SDL_JoystickID id) {
    static const char *const button_keys[] = {
        "x",    "a",     "b",         "y",          "leftshoulder", "rightshoulder", "lefttrigger", "righttrigger",
        "back", "start", "leftstick", "rightstick", "guide"
    };

    if (SDL_IsGamepad(id) || is_muinput_source(SDL_GetJoystickNameForID(id))) return;
    if (mux_input_is_board_guid(SDL_GetJoystickGUIDForID(id))) return;

    SDL_Joystick *joy = SDL_OpenJoystick(id);
    if (!joy) return;

    const int buttons = SDL_GetNumJoystickButtons(joy);
    const int axes = SDL_GetNumJoystickAxes(joy);
    const int hats = SDL_GetNumJoystickHats(joy);
    char guid[64];
    SDL_GUIDToString(SDL_GetJoystickGUID(joy), guid, sizeof(guid));
    SDL_CloseJoystick(joy);

    if (buttons < 2 || (hats < 1 && axes < 2)) return;

    char mapping[512];
    size_t used = (size_t) snprintf(mapping, sizeof(mapping), "%s,*,platform:Linux,", guid);

    for (int i = 0; i < buttons && i < (int) A_SIZE(button_keys); i++)
        used += (size_t) snprintf(mapping + used, sizeof(mapping) - used, "%s:b%d,", button_keys[i], i);

    if (hats > 0) {
        used += (size_t) snprintf(
            mapping + used, sizeof(mapping) - used, "dpup:h0.1,dpright:h0.2,dpdown:h0.4,dpleft:h0.8,%s",
            axes >= 2 ? "leftx:a0,lefty:a1," : ""
        );
    } else {
        used +=
            (size_t) snprintf(mapping + used, sizeof(mapping) - used, "dpup:-a1,dpright:+a0,dpdown:+a1,dpleft:-a0,");
    }

    if (axes >= 4) snprintf(mapping + used, sizeof(mapping) - used, "rightx:a2,righty:a%d,", axes >= 6 ? 5 : 3);

    LOG_INFO("input", "No mapping for this controller, using the common layout: %s", mapping);
    if (SDL_AddGamepadMapping(mapping) < 0) LOG_WARN("input", "Failed to add the common layout: %s", SDL_GetError());
}

static void open_all_input_devices(void) {
    static uint32_t last_no_device_log = UINT32_MAX;

    watch_dirty = 1;

    if (!mappings_loaded) {
        load_active_controller_mappings();
        mappings_loaded = 1;
    }

    SDL_SetGamepadEventsEnabled(true);
    SDL_SetJoystickEventsEnabled(true);
    SDL_PumpEvents();
    SDL_UpdateJoysticks();

    const char *video_driver = SDL_GetCurrentVideoDriver();
    int num_joy = 0;
    SDL_JoystickID *joy_ids = SDL_GetJoysticks(&num_joy);

    if (!joy_ids || num_joy <= 0) {
        SDL_free(joy_ids);

        const uint32_t j_now = mux_clock();

        // Avoid log spam during retry loops...
        if (last_no_device_log == UINT32_MAX || j_now - last_no_device_log >= 2000U) {
            LOG_INFO("input", "SDL video driver: %s", video_driver ? video_driver : "unknown");
            LOG_INFO("input", "Detected %d joystick(s)", num_joy);
            LOG_WARN("input", "No controllers detected");
            last_no_device_log = j_now;
        }

        return;
    }

    last_no_device_log = UINT32_MAX;

    LOG_INFO("input", "SDL video driver: %s", video_driver ? video_driver : "unknown");
    LOG_INFO("input", "Detected %d joystick(s)", num_joy);

    for (int i = 0; i < num_joy; i++)
        map_unknown_controller(joy_ids[i]);

    for (int i = 0; i < num_joy && device_count < MAX_INPUT_DEVICES; i++) {
        if (!SDL_IsGamepad(joy_ids[i])) continue;
        if (is_muinput_source(SDL_GetJoystickNameForID(joy_ids[i]))) continue;

        SDL_Gamepad *gc = SDL_OpenGamepad(joy_ids[i]);
        if (!gc) {
            LOG_WARN("input", "Failed to open controller %d: %s", i, SDL_GetError());
            continue;
        }

        SDL_Joystick *joy = SDL_GetGamepadJoystick(gc);
        const SDL_JoystickID inst = SDL_GetJoystickID(joy);

        if (is_tracked_instance(inst)) {
            SDL_CloseGamepad(gc);
            continue;
        }

        const SDL_GUID guid = SDL_GetJoystickGUID(joy);
        char guid_str[64];
        SDL_GUIDToString(guid, guid_str, sizeof(guid_str));

        const char *name = SDL_GetGamepadName(gc);
        LOG_INFO("input", "Controller opened: %s", name ? name : "unknown");
        LOG_INFO("input", "Controller GUID: %s", guid_str);
        LOG_INFO("input", "Controller raw axes: %d", SDL_GetNumJoystickAxes(joy));
        LOG_INFO("input", "Controller raw buttons: %d", SDL_GetNumJoystickButtons(joy));

        char *mapping = SDL_GetGamepadMapping(gc);
        if (mapping) {
            LOG_DEBUG("input", "Active mapping: %s", mapping);
            SDL_free(mapping);
        }

        devices[device_count++] = (tracked_device) {.controller = gc, .joystick = joy, .instance = inst, .guid = guid};
    }

    // Two passes, so the muinput transport is only ever opened when nothing else turned up and the
    // alternative is a device with no controls at all
    for (int pass = 0; pass < 2; pass++) {
        if (pass == 1 && device_count > 0) break;

        for (int i = 0; i < num_joy && device_count < MAX_INPUT_DEVICES; i++) {
            if (SDL_IsGamepad(joy_ids[i])) continue;

            const char *probe = SDL_GetJoystickNameForID(joy_ids[i]);
            if (pass == 0 && is_muinput_source(probe)) {
                LOG_INFO("input", "Ignoring muinput transport device: %s", probe);
                continue;
            }

            SDL_Joystick *joy = SDL_OpenJoystick(joy_ids[i]);
            if (!joy) {
                LOG_WARN("input", "Failed to open joystick %d: %s", i, SDL_GetError());
                continue;
            }

            const SDL_JoystickID inst = SDL_GetJoystickID(joy);

            if (is_tracked_instance(inst)) {
                SDL_CloseJoystick(joy);
                continue;
            }

            const SDL_GUID guid = SDL_GetJoystickGUID(joy);
            char guid_str[64];
            SDL_GUIDToString(guid, guid_str, sizeof(guid_str));

            const char *name = SDL_GetJoystickName(joy);
            LOG_WARN("input", "Using raw joystick fallback: %s", name ? name : "unknown");
            LOG_DEBUG("input", "Raw joystick GUID: %s", guid_str);
            LOG_INFO("input", "Raw joystick axes: %d", SDL_GetNumJoystickAxes(joy));
            LOG_INFO("input", "Raw joystick buttons: %d", SDL_GetNumJoystickButtons(joy));

            if (SDL_GetNumJoystickAxes(joy) < 2) LOG_WARN("input", "Raw joystick fallback has no usable stick axes");

            devices[device_count++] =
                (tracked_device) {.controller = NULL, .joystick = joy, .instance = inst, .guid = guid};
        }
    }

    SDL_free(joy_ids);

    if (device_count == 0) LOG_WARN("input", "No usable input device found");

    select_primary_input_device();

    if (primary_instance != MU_JOYSTICK_NONE && is_tracked_as_controller(primary_instance)) {
        for (int i = device_count - 1; i >= 0; i--) {
            if (devices[i].controller) continue;
            const char *name = SDL_GetJoystickName(devices[i].joystick);
            if (is_muinput_source(name)) close_device_by_instance(devices[i].instance);
        }
    }

    external_nav = NAV_NONE;
    for (int i = 0; i < device_count; i++) {
        if (devices[i].instance != primary_instance) assign_extra_player_slot(devices[i].instance, devices[i].guid);
        if (!mux_input_is_board_guid(devices[i].guid)) external_nav = NAV_LEFT_STICK;
    }
}

static uint64_t input_resume_generation(void) {
    FILE *file = fopen(INPUT_RESUME, "r");
    if (!file) return 0;

    unsigned long long generation = 0;
    const int parsed = fscanf(file, "%llu", &generation);
    fclose(file);
    return parsed == 1 ? (uint64_t) generation : 0;
}

static int reinitialise_input_after_resume(void) {
    for (int i = 0; i < device_count; i++)
        release_extra_player_slot(devices[i].instance);

    close_all_devices();
    primary_instance = MU_JOYSTICK_NONE;
    mappings_loaded = 0;
    clear_input_state();
    flush_input_events();

    SDL_SetGamepadEventsEnabled(false);
    SDL_SetJoystickEventsEnabled(false);
    SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    SDL_QuitSubSystem(SDL_INIT_JOYSTICK);

    if (!SDL_InitSubSystem(SDL_INIT_JOYSTICK | SDL_INIT_GAMEPAD)) {
        LOG_ERROR("input", "Failed to reinitialise SDL input after resume: %s", SDL_GetError());
        return -1;
    }

    open_all_input_devices();
    apply_face_button_layout();
    suppress_until_tick = (uint32_t) (mux_clock() + INPUT_COOLDOWN);
    return 0;
}

void mux_input_scan_devices(void) {
    open_all_input_devices();
}

void mux_input_reload_mappings(void) {
    close_all_devices();

    primary_instance = MU_JOYSTICK_NONE;
    mappings_loaded = 0;
    bump_source_generation();

    clear_input_state();
    flush_input_events();

    open_all_input_devices();
    apply_face_button_layout();

    suppress_until_tick = (uint32_t) (mux_clock() + INPUT_COOLDOWN);

    SDL_Event ev = {0};
    ev.type = SDL_EVENT_USER;
    SDL_PushEvent(&ev);
    input_wake();
}

static mux_input_type remap_stick_to_dpad(const mux_nav_type nav, const mux_input_type mux_type) {
    if (nav & NAV_LEFT_STICK) {
        switch (mux_type) {
            case mux_input_ls_up:
                return mux_input_dpad_up;
            case mux_input_ls_down:
                return mux_input_dpad_down;
            case mux_input_ls_left:
                return mux_input_dpad_left;
            case mux_input_ls_right:
                return mux_input_dpad_right;
            case mux_input_l3:
                return mux_input_a;
            default:
                break;
        }
    }

    if (nav & NAV_RIGHT_STICK) {
        switch (mux_type) {
            case mux_input_rs_up:
                return mux_input_dpad_up;
            case mux_input_rs_down:
                return mux_input_dpad_down;
            case mux_input_rs_left:
                return mux_input_dpad_left;
            case mux_input_rs_right:
                return mux_input_dpad_right;
            case mux_input_r3:
                return mux_input_a;
            default:
                break;
        }
    }

    return mux_type;
}

static void (*msgbox_dismiss_cb)(void) = NULL;

void mux_input_set_msgbox_dismiss(void (*cb)(void)) {
    msgbox_dismiss_cb = cb;
}

static uint32_t hold_repeat_delay(const uint64_t horizontal, const uint32_t held) {
    const uint32_t base = config.settings.advanced.accelerate >= 16 ? config.settings.advanced.accelerate : 96;
    if (!horizontal) return base;

    uint32_t delay = base;
    if (held >= 1200)
        delay = base / 3;
    else if (held >= 500)
        delay = base * 2 / 3;

    return delay < 16 ? 16 : delay;
}

static int has_alt_layer(const mux_input_options *opts) {
    for (int i = 0; i < mux_input_count; i++) {
        if (opts->alt_press_handler[i] || opts->alt_hold_handler[i] || opts->alt_release_handler[i]) return 1;
    }

    return 0;
}

// Invokes the relevant handler(s) for a particular input mux_type and action.
// The alt ("hold") modifier input for this screen, or mux_input_cOUNT when disabled.
static mux_input_type hold_modifier(const mux_input_options *opts) {
    if (opts->hold_disabled || !has_alt_layer(opts)) return mux_input_count;
    return opts->hold_input ? opts->hold_input : mux_input_l2;
}

// Sample the modifier's raw pressed state at the start of the poll cycle, before any other
// input is dispatched, so a button pressed in the same instant as the modifier is reliably
// treated as held. Updates hold_call on the edge.
static void update_hold_modifier(const mux_input_options *opts) {
    const mux_input_type mod = hold_modifier(opts);
    if (mod >= mux_input_count) {
        hold_active = 0;
        return;
    }

    hold_active = mux_input_pressed(mod) ? 1 : 0;
    hold_call = hold_active;
}

static mux_input_gate input_gate = NULL;

void mux_input_swallow(const mux_input_type mux_type) {
    if (mux_type < mux_input_count) swallowed_keys |= BIT(mux_type);
}

void mux_input_set_gate(const mux_input_gate gate) {
    input_gate = gate;
}

static void dispatch_input(const mux_input_options *opts, mux_input_type mux_type, const mux_input_action action) {
    // Remap input mux_types when using left stick as D-pad. (We still track pressed and held status for
    // the stick and D-pad inputs separately to avoid unintuitive hold behavior.)
    if (opts->remap_to_dpad) mux_type = remap_stick_to_dpad(opts->nav | external_nav, mux_type);

    if (swallowed_keys & BIT(mux_type)) {
        if (action == mux_input_release) swallowed_keys &= ~BIT(mux_type);
        if (action != mux_input_press) return;
        swallowed_keys &= ~BIT(mux_type);
    }

    // Whatever MENU opened, MENU closes again! This sits ahead of the gate because a
    // message box never lets MENU through, so it would otherwise never be seen here
    if (mux_type == mux_input_menu && action == mux_input_release && msgbox_active && msgbox_dismiss_cb) {
        msgbox_dismiss_cb();
        return;
    }

    // A dialogue that owns the screen decides what reaches the module underneath.
    // We typically want to gate straight to the dialogue box instead of anything else.
    if (input_gate && !input_gate(mux_type, action)) return;

    // Any press dismisses a playing preview before the module handles it
    if (action == mux_input_press && video_preview_active()) {
        video_preview_cancel();
    }

    // Route through the alt layer for inputs whose press happened while the modifier was held,
    // so press/hold/release stay on the same layer even if the modifier is released mid-gesture.
    const uint64_t bit = BIT(mux_type);
    int use_alt;
    if (action == mux_input_press) {
        use_alt = hold_active;
        if (use_alt)
            alt_keys |= bit;
        else
            alt_keys &= ~bit;
    } else {
        use_alt = (alt_keys & bit) != 0;
        if (action == mux_input_release) alt_keys &= ~bit;
    }

    const mux_input_handler *press = use_alt ? opts->alt_press_handler : opts->press_handler;
    const mux_input_handler *hold = use_alt ? opts->alt_hold_handler : opts->hold_handler;
    const mux_input_handler *release = use_alt ? opts->alt_release_handler : opts->release_handler;

    mux_input_handler handler = NULL;
    switch (action) {
        case mux_input_press:
            handler = press[mux_type];
            break;
        case mux_input_hold:
            handler = hold[mux_type];
            break;
        case mux_input_release:
            handler = release[mux_type];
            break;
    }

    // First invoke specific handler (if one was registered for this input mux_type and action).
    if (handler) handler();

    // Then invoke generic handler (if a catchall handler was registered).
    if (opts->input_handler) opts->input_handler(mux_type, action);
}

// Invokes the relevant handler(s) for a particular input combo number and action.
static void dispatch_combo(const mux_input_options *opts, const int num, const mux_input_action action) {
    mux_input_handler handler = NULL;
    switch (action) {
        case mux_input_press:
            handler = opts->combo[num].press_handler;
            break;
        case mux_input_hold:
            handler = opts->combo[num].hold_handler;
            break;
        case mux_input_release:
            handler = opts->combo[num].release_handler;
            break;
    }

    // First invoke specific handler (if one was registered for this combo number and action).
    if (handler) handler();

    // Then invoke generic handler (if a catchall handler was registered).
    if (opts->combo_handler) opts->combo_handler(num, action);
}

static void handle_inputs(const mux_input_options *opts) {
    if (input_is_suppressed()) {
        input_repeat_deadline = 0;
        return;
    }

    static uint32_t hold_delay[mux_input_count] = {0};
    static uint32_t hold_tick[mux_input_count] = {0};
    static uint32_t hold_start[mux_input_count] = {0};
    static uint64_t suppressed_horizontal = 0;

    uint64_t blocked = 0;

    for (int i = 0; i < opts->combo_count; i++) {
        const uint64_t mask = opts->combo[i].type_mask;

        if (!mask) continue;

        // Ignore single key combos
        if (__builtin_popcountll(mask) <= 1) continue;

        if ((pressed & mask) == mask) {
            blocked |= mask;
        }
    }

    const mux_input_type mod = hold_modifier(opts);
    if (mod < mux_input_count) blocked |= BIT(mod);

    uint64_t vertical = BIT(mux_input_dpad_up) | BIT(mux_input_dpad_down);
    uint64_t horizontal = BIT(mux_input_dpad_left) | BIT(mux_input_dpad_right);

    const mux_nav_type nav = opts->nav | external_nav;

    if (opts->remap_to_dpad && nav & NAV_LEFT_STICK) {
        vertical |= BIT(mux_input_ls_up) | BIT(mux_input_ls_down);
        horizontal |= BIT(mux_input_ls_left) | BIT(mux_input_ls_right);
    }

    if (opts->remap_to_dpad && nav & NAV_RIGHT_STICK) {
        vertical |= BIT(mux_input_rs_up) | BIT(mux_input_rs_down);
        horizontal |= BIT(mux_input_rs_left) | BIT(mux_input_rs_right);
    }

    const uint64_t suppressed_releases = suppressed_horizontal & held & ~pressed;
    suppressed_horizontal &= pressed;
    if (pressed & vertical) suppressed_horizontal |= pressed & ~held & horizontal;
    blocked |= suppressed_horizontal | suppressed_releases;

    const uint64_t pressed_filtered = pressed & ~blocked;
    const uint64_t held_filtered = held & ~blocked;

    const uint64_t changed = pressed_filtered ^ held_filtered;
    uint64_t active = pressed_filtered | held_filtered;
    uint32_t earliest = 0;

    while (active) {
        const int i = __builtin_ctzll(active);
        active &= active - 1;

        const uint64_t bit = BIT(i);

        if (pressed_filtered & bit) {
            if (changed & bit) {
                dispatch_input(opts, i, mux_input_press);

                hold_delay[i] = config.settings.advanced.repeat_delay > 0 ? config.settings.advanced.repeat_delay : 208;
                hold_tick[i] = tick;
                hold_start[i] = tick;
            } else if (tick - hold_tick[i] >= hold_delay[i]) {
                dispatch_input(opts, i, mux_input_hold);

                if (!hold_start[i]) hold_start[i] = tick;
                hold_delay[i] = hold_repeat_delay(horizontal & bit, tick - hold_start[i]);
                hold_tick[i] = tick;
            }

            const uint32_t deadline = hold_tick[i] + hold_delay[i];
            if (!earliest || (int32_t) (deadline - tick) < (int32_t) (earliest - tick)) earliest = deadline;
        } else {
            dispatch_input(opts, i, mux_input_release);
            hold_start[i] = 0;
        }
    }

    input_repeat_deadline = earliest;
}

static void handle_combos(const mux_input_options *opts) {
    if (input_is_suppressed()) {
        combo_repeat_deadline = 0;
        return;
    }
    // Delay (millis) before invoking hold handler again.
    static uint32_t hold_delay = 0;
    // Tick (millis) of last press or hold.
    static uint32_t hold_tick = 0;

    // Combo number that was active during the previous iteration of the event loop, or
    // mux_input_combo_count when no combo is held.
    static int active_combo = MUX_INPUT_COMBO_COUNT;

    const uint64_t active_pressed = pressed;
    const uint64_t active_held = held;

    if (!active_pressed) {
        active_combo = MUX_INPUT_COMBO_COUNT;
        combo_repeat_deadline = 0;
        return;
    }

    if (active_combo != MUX_INPUT_COMBO_COUNT) {
        // Active combo; check if it's still held or was released.
        const uint64_t mask = opts->combo[active_combo].type_mask;

        if ((active_pressed & mask) == mask) {
            if (tick - hold_tick >= hold_delay) {
                // Single hold
                dispatch_combo(opts, active_combo, mux_input_hold);

                // Single delay for each subsequent repeat.
                hold_delay = config.settings.advanced.accelerate >= 16 ? config.settings.advanced.accelerate : 96;
                hold_tick = tick;
            }
            combo_repeat_deadline = hold_tick + hold_delay;
            return;
        }

        // Held & not pressed: Invoke release handler.
        dispatch_combo(opts, active_combo, mux_input_release);
        active_combo = MUX_INPUT_COMBO_COUNT;
        combo_repeat_deadline = 0;
    }

    int best_combo = MUX_INPUT_COMBO_COUNT;
    int best_bits = -1;

    // Sometimes, a single evdev event can result in us registering both a release and a press
    // (e.g., when transitioning from POWER_SHORT to POWER_LONG), so we have to check this even
    // if a combo was previously active at the start of the function.
    for (int i = 0; i < opts->combo_count; i++) {
        const uint64_t mask = opts->combo[i].type_mask;
        if (!mask) continue;
        if ((active_pressed & mask) != mask) continue;

        const int bits = __builtin_popcountll(mask);
        if (bits > best_bits) {
            best_bits = bits;
            best_combo = i;
        }
    }

    if (best_combo != MUX_INPUT_COMBO_COUNT) {
        if (active_pressed & ~active_held) {
            // Pressed & not held: Invoke "press" handler.
            dispatch_combo(opts, best_combo, mux_input_press);

            // Initial repeat delay
            hold_delay = config.settings.advanced.repeat_delay > 0 ? config.settings.advanced.repeat_delay : 208;
            hold_tick = tick;
            active_combo = best_combo;
            combo_repeat_deadline = hold_tick + hold_delay;
        }
    }
}

static int timeout_to_deadline(const uint32_t now, const uint32_t deadline, const int limit) {
    if (!deadline) return limit;
    const int32_t remaining = (int32_t) (deadline - now);
    if (remaining <= 0) return 0;
    return remaining < limit ? remaining : limit;
}

static const mux_nav_type nav_map[] = {
    NAV_DPAD,
    NAV_LEFT_STICK,
    NAV_RIGHT_STICK,
    NAV_DPAD | NAV_LEFT_STICK,
    NAV_DPAD | NAV_RIGHT_STICK,
    NAV_DPAD | NAV_LEFT_STICK | NAV_RIGHT_STICK,
    NAV_LEFT_STICK | NAV_RIGHT_STICK,
};

mux_nav_type get_sticknav_mask(const int sticknav_setting) {
    if (sticknav_setting < 0 || sticknav_setting >= (int) (sizeof nav_map / sizeof nav_map[0])) {
        return NAV_NONE;
    }

    return nav_map[sticknav_setting];
}

void ep_wait_wake(void) {
    SDL_Event ev = {0};
    ev.type = SDL_EVENT_USER;
    SDL_PushEvent(&ev);
    input_wake();
}

void mux_input_flush_all(void) {
    pressed = 0;
    held = 0;
    suppress_until_tick = UINT32_MAX;
    ep_wait_wake();
}

void mux_input_flush_queue(void) {
    clear_input_state();
    flush_input_events();
}

void mux_input_resume(void) {
    pressed = 0;
    held = 0;
    suppress_until_tick = (uint32_t) (mux_clock() + INPUT_COOLDOWN);
}

uint32_t mux_input_tick(void) {
    return tick;
}

void register_key_event_callback(const key_event_callback cb) {
    event_handler = cb;
}

void append_combo(mux_input_options *opts, const mux_input_combo combo) {
    if (opts->combo_count >= MUX_INPUT_COMBO_COUNT) return;
    opts->combo[opts->combo_count++] = combo;
}

static uint32_t input_activity_tick;
static uint32_t idle_wait_ms;

uint32_t mux_input_quiet_ms(void) {
    return mux_clock() - input_activity_tick;
}

void mux_input_set_wait(const uint32_t ms) {
    idle_wait_ms = ms ? ms : 1;
}

static int press_ignored(const SDL_JoystickID id, const mux_input_type type, const int down) {
    static uint32_t release_tick[MAX_INPUT_DEVICES][mux_input_count];

    const int wait = config.settings.advanced.repeat_ignore;
    const int slot = find_device_by_instance(id);
    if (wait <= 0 || slot < 0 || type >= mux_input_count) return 0;

    const uint32_t now = mux_clock();
    if (!down) {
        release_tick[slot][type] = now ? now : 1;
        return 0;
    }

    return release_tick[slot][type] && now - release_tick[slot][type] < (uint32_t) wait;
}

static void dispatch_input_event(const SDL_Event *ev, uint32_t *next_retry_tick, int *retry_count) {
    static const uint32_t retry_interval_fast_ms = 750U;

    if (ev->type != SDL_EVENT_USER) {
        input_activity_tick = mux_clock();
        mux_refresh_wake();
    }

    switch (ev->type) {
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
            if (is_tracked_as_controller(ev->gbutton.which)) {
                const mux_input_type type = gamepad_button_type(ev->gbutton.which, ev->gbutton.button);
                if (press_ignored(ev->gbutton.which, type, 1)) break;
                process_sdl_button(ev->gbutton.which, ev->gbutton.button, 1);
                update_extra_player_button(ev->gbutton.which, type, 1);
                update_primary_pressed(ev->gbutton.which, type, 1);
            }
            break;
        case SDL_EVENT_GAMEPAD_BUTTON_UP:
            if (is_tracked_as_controller(ev->gbutton.which)) {
                const mux_input_type type = gamepad_button_type(ev->gbutton.which, ev->gbutton.button);
                press_ignored(ev->gbutton.which, type, 0);
                process_sdl_button(ev->gbutton.which, ev->gbutton.button, 0);
                update_extra_player_button(ev->gbutton.which, type, 0);
                update_primary_pressed(ev->gbutton.which, type, 0);
            }
            break;
        case SDL_EVENT_GAMEPAD_AXIS_MOTION:
            if (is_tracked_as_controller(ev->gaxis.which)) {
                process_sdl_axis(ev->gaxis.axis, ev->gaxis.value);

                switch (ev->gaxis.axis) {
                    case SDL_GAMEPAD_AXIS_LEFTX:
                        update_extra_player_axis(ev->gaxis.which, 0, 0, ev->gaxis.value);
                        update_primary_axis(ev->gaxis.which, 0, 0, ev->gaxis.value);
                        update_extra_player_dir(
                            ev->gaxis.which, mux_input_ls_left, mux_input_ls_right, ev->gaxis.value
                        );
                        update_primary_dir(ev->gaxis.which, mux_input_ls_left, mux_input_ls_right, ev->gaxis.value);
                        break;
                    case SDL_GAMEPAD_AXIS_LEFTY:
                        update_extra_player_axis(ev->gaxis.which, 0, 1, ev->gaxis.value);
                        update_primary_axis(ev->gaxis.which, 0, 1, ev->gaxis.value);
                        update_extra_player_dir(ev->gaxis.which, mux_input_ls_up, mux_input_ls_down, ev->gaxis.value);
                        update_primary_dir(ev->gaxis.which, mux_input_ls_up, mux_input_ls_down, ev->gaxis.value);
                        break;
                    case SDL_GAMEPAD_AXIS_RIGHTX:
                        update_extra_player_axis(ev->gaxis.which, 1, 0, ev->gaxis.value);
                        update_primary_axis(ev->gaxis.which, 1, 0, ev->gaxis.value);
                        update_extra_player_dir(
                            ev->gaxis.which, mux_input_rs_left, mux_input_rs_right, ev->gaxis.value
                        );
                        update_primary_dir(ev->gaxis.which, mux_input_rs_left, mux_input_rs_right, ev->gaxis.value);
                        break;
                    case SDL_GAMEPAD_AXIS_RIGHTY:
                        update_extra_player_axis(ev->gaxis.which, 1, 1, ev->gaxis.value);
                        update_primary_axis(ev->gaxis.which, 1, 1, ev->gaxis.value);
                        update_extra_player_dir(ev->gaxis.which, mux_input_rs_up, mux_input_rs_down, ev->gaxis.value);
                        update_primary_dir(ev->gaxis.which, mux_input_rs_up, mux_input_rs_down, ev->gaxis.value);
                        break;
                    case SDL_GAMEPAD_AXIS_LEFT_TRIGGER:
                        update_extra_player_trigger(ev->gaxis.which, mux_input_l2, ev->gaxis.value);
                        update_primary_trigger(ev->gaxis.which, mux_input_l2, ev->gaxis.value);
                        break;
                    case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER:
                        update_extra_player_trigger(ev->gaxis.which, mux_input_r2, ev->gaxis.value);
                        update_primary_trigger(ev->gaxis.which, mux_input_r2, ev->gaxis.value);
                        break;
                    default:
                        break;
                }
            }
            break;
        case SDL_EVENT_JOYSTICK_BUTTON_DOWN:
            if (ev->jbutton.which == primary_instance && is_board_device(ev->jbutton.which)) {
                process_sdl_joy_button(ev->jbutton.which, ev->jbutton.button, 1);
                if (ev->jbutton.button < 32)
                    update_primary_pressed(ev->jbutton.which, joy_button_map[ev->jbutton.button], 1);
            }
            break;
        case SDL_EVENT_JOYSTICK_BUTTON_UP:
            if (ev->jbutton.which == primary_instance && is_board_device(ev->jbutton.which)) {
                process_sdl_joy_button(ev->jbutton.which, ev->jbutton.button, 0);
                if (ev->jbutton.button < 32)
                    update_primary_pressed(ev->jbutton.which, joy_button_map[ev->jbutton.button], 0);
            }
            break;
        case SDL_EVENT_JOYSTICK_AXIS_MOTION:
            if (is_tracked_instance(ev->jaxis.which) && !is_tracked_as_controller(ev->jaxis.which)) {
                process_sdl_joy_axis(ev->jaxis.which, ev->jaxis.axis, ev->jaxis.value);

                if (ev->jaxis.which == primary_instance) {
                    switch (ev->jaxis.axis) {
                        case 0:
                            update_primary_axis(ev->jaxis.which, 0, 0, ev->jaxis.value);
                            update_primary_dir(ev->jaxis.which, mux_input_ls_left, mux_input_ls_right, ev->jaxis.value);
                            break;
                        case 1:
                            update_primary_axis(ev->jaxis.which, 0, 1, ev->jaxis.value);
                            update_primary_dir(ev->jaxis.which, mux_input_ls_up, mux_input_ls_down, ev->jaxis.value);
                            break;
                        case 2:
                            update_primary_axis(ev->jaxis.which, 1, 0, ev->jaxis.value);
                            update_primary_dir(ev->jaxis.which, mux_input_rs_left, mux_input_rs_right, ev->jaxis.value);
                            break;
                        case 3:
                            update_primary_axis(ev->jaxis.which, 1, 1, ev->jaxis.value);
                            update_primary_dir(ev->jaxis.which, mux_input_rs_up, mux_input_rs_down, ev->jaxis.value);
                            break;
                        default:
                            break;
                    }
                }
            }
            break;
        case SDL_EVENT_GAMEPAD_ADDED:
        case SDL_EVENT_JOYSTICK_ADDED:
            if (device_count < MAX_INPUT_DEVICES) {
                LOG_INFO("input", "Input device connected");
                open_all_input_devices();
                if (retry_count) *retry_count = 0;
                if (next_retry_tick) *next_retry_tick = tick + retry_interval_fast_ms;
            }
            break;
        case SDL_EVENT_GAMEPAD_REMOVED:
            if (is_tracked_as_controller(ev->gdevice.which)) {
                LOG_INFO("input", "Controller removed");
                close_device_by_instance(ev->gdevice.which);
                if (device_count == 0) {
                    pressed = 0;
                    held = 0;
                    reset_raw_analogue();
                    if (next_retry_tick) *next_retry_tick = 0;
                }
                open_all_input_devices();
            }
            break;
        case SDL_EVENT_JOYSTICK_REMOVED:
            if (is_tracked_instance(ev->jdevice.which) && !is_tracked_as_controller(ev->jdevice.which)) {
                LOG_INFO("input", "Joystick removed");
                close_device_by_instance(ev->jdevice.which);
                if (device_count == 0) {
                    pressed = 0;
                    held = 0;
                    reset_raw_analogue();
                    if (next_retry_tick) *next_retry_tick = 0;
                }
                open_all_input_devices();
            }
            break;
#if MU_SDL_MAJOR == 3
        case SDL_EVENT_KEYBOARD_ADDED:
        case SDL_EVENT_KEYBOARD_REMOVED:
            watch_dirty = 1;
            break;
#endif
        case SDL_EVENT_KEY_DOWN:
            process_sdl_key(&ev->key, 1);
            break;
        case SDL_EVENT_KEY_UP:
            process_sdl_key(&ev->key, 0);
            break;
        default:
            break;
    }
}

static uint32_t switch_id(const SDL_Event *ev, int *down) {
    switch (ev->type) {
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        case SDL_EVENT_GAMEPAD_BUTTON_UP:
            *down = ev->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
            return UINT32_C(1) << 28 | ((uint32_t) ev->gbutton.which & 0xFFFFU) << 8 | ev->gbutton.button;
        case SDL_EVENT_JOYSTICK_BUTTON_DOWN:
        case SDL_EVENT_JOYSTICK_BUTTON_UP:
            *down = ev->type == SDL_EVENT_JOYSTICK_BUTTON_DOWN;
            return UINT32_C(2) << 28 | ((uint32_t) ev->jbutton.which & 0xFFFFU) << 8 | ev->jbutton.button;
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP:
            *down = ev->type == SDL_EVENT_KEY_DOWN;
            return UINT32_C(3) << 28 | ((uint32_t) MU_KEY_SCANCODE(&ev->key) & 0xFFFFU);
        case SDL_EVENT_GAMEPAD_AXIS_MOTION:
            if (ev->gaxis.axis != SDL_GAMEPAD_AXIS_LEFT_TRIGGER && ev->gaxis.axis != SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)
                return 0;
            *down = ev->gaxis.value >= TRIGGER_THRESHOLD;
            return UINT32_C(4) << 28 | ((uint32_t) ev->gaxis.which & 0xFFFFU) << 8 | ev->gaxis.axis;
        default:
            return 0;
    }
}

static void begin_pass(switch_pass *pass) {
    pass->count = 0;
    kept_streak = kept_waiting ? kept_streak + 1 : 0;
}

static int next_event(SDL_Event *ev) {
    if (kept_waiting) {
        *ev = kept_event;
        kept_waiting = 0;
        return 1;
    }

    return SDL_PollEvent(ev);
}

static int keep_for_next_pass(switch_pass *pass, const SDL_Event *ev) {
    int down = 0;
    const uint32_t id = switch_id(ev, &down);
    if (!id) return 0;

    for (int i = 0; i < pass->count; i++) {
        if (pass->id[i] != id) continue;
        if (pass->down[i] == down) return 0;

        if (kept_streak >= SWITCH_HOLD_MAX) {
            pass->down[i] = (uint8_t) down;
            return 0;
        }

        kept_event = *ev;
        kept_waiting = 1;
        return 1;
    }

    if (pass->count < SWITCH_SEEN_MAX) {
        pass->id[pass->count] = id;
        pass->down[pass->count++] = (uint8_t) down;
    }

    return 0;
}

static void drain_events(switch_pass *pass, const mux_raw_event_handler raw_handler) {
    SDL_Event ev;
    while (next_event(&ev)) {
        if (keep_for_next_pass(pass, &ev)) return;
        dispatch_input_event(&ev, NULL, NULL);
        if (raw_handler) raw_handler(&ev);
    }
}

void mux_input_open(void) {
    init_input_maps();

    pressed = 0;
    held = 0;
    primary_instance = MU_JOYSTICK_NONE;

    reset_raw_analogue();

    open_all_input_devices();
}

void mux_input_close(void) {
    close_all_devices();
}

void mux_input_poll(void) {
    mux_input_poll_raw(poll_hook);
}

void mux_input_poll_more(void) {
    drain_events(&poll_pass, poll_hook);
}

void mux_input_poll_raw(const mux_raw_event_handler raw_handler) {
    begin_pass(&poll_pass);
    drain_events(&poll_pass, raw_handler);
}

void mux_input_poll_raw_unmapped(const mux_raw_event_handler raw_handler) {
    SDL_Event ev;
    while (next_event(&ev)) {
        if (ev.type != SDL_EVENT_KEY_DOWN && ev.type != SDL_EVENT_KEY_UP && ev.type != SDL_EVENT_TEXT_INPUT)
            dispatch_input_event(&ev, NULL, NULL);
        if (raw_handler) raw_handler(&ev);
    }
}

static int is_keyboard(const int node) {
    static const int wanted[] = {KEY_Q, KEY_A, KEY_Z, KEY_ENTER};
    const int word_bits = (int) sizeof(unsigned long) * 8;

    char path[64];
    snprintf(path, sizeof(path), "/sys/class/input/event%d/device/capabilities/key", node);

    const int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;

    char text[512];
    const ssize_t length = read(fd, text, sizeof(text) - 1);
    close(fd);
    if (length <= 0) return 0;
    text[length] = '\0';

    unsigned long words[KEY_MAX / 32 + 1];
    int count = 0;
    char *rest = NULL;
    for (char *part = strtok_r(text, " \n", &rest); part && count < (int) A_SIZE(words);
         part = strtok_r(NULL, " \n", &rest))
        words[count++] = strtoul(part, NULL, 16);

    for (size_t i = 0; i < A_SIZE(wanted); i++) {
        const int word = count - 1 - wanted[i] / word_bits;
        if (word < 0 || !(words[word] & 1UL << (wanted[i] % word_bits))) return 0;
    }

    return 1;
}

static int find_watch_path(char paths[][WATCH_PATH_MAX], const int count, const char *path) {
    for (int i = 0; i < count; i++)
        if (strcmp(paths[i], path) == 0) return i;
    return -1;
}

static void rebuild_watch_fds(void) {
    char wanted[WATCH_MAX][WATCH_PATH_MAX];
    int wanted_count = 0;

    for (int i = 0; i < device_count && wanted_count < MAX_INPUT_DEVICES; i++) {
        const char *path = devices[i].joystick ? SDL_GetJoystickPath(devices[i].joystick) : NULL;
        if (path && *path) snprintf(wanted[wanted_count++], WATCH_PATH_MAX, "%s", path);
    }

    int keyboards = 0;
    for (int i = 0; i < KEYBOARD_EVENT_MAX && keyboards < KEYBOARD_WATCH_MAX; i++) {
        if (!is_keyboard(i)) continue;
        snprintf(wanted[wanted_count++], WATCH_PATH_MAX, "/dev/input/event%d", i);
        keyboards++;
    }

    int kept = 0;
    for (int i = 0; i < watch_count; i++) {
        if (watched[i].fd < 0) continue;

        const int slot = find_watch_path(wanted, wanted_count, watched[i].path);
        if (slot < 0) {
            close(watched[i].fd);
            continue;
        }

        wanted[slot][0] = '\0';
        watched[kept++] = watched[i];
    }
    watch_count = kept;

    for (int i = 0; i < wanted_count && watch_count < WATCH_MAX; i++) {
        if (!wanted[i][0]) continue;

        const int fd = open(wanted[i], O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;

        watched[watch_count].fd = fd;
        snprintf(watched[watch_count].path, WATCH_PATH_MAX, "%s", wanted[i]);
        watch_count++;
    }

    watch_dirty = 0;
}

static void drain_fd(const int fd) {
    struct input_event events[16];
    while (read(fd, events, sizeof(events)) > 0) {
    }
}

void mux_input_wait(const int timeout) {
    if (kept_waiting) return;
    if (watch_dirty) rebuild_watch_fds();

    struct pollfd fds[1 + WATCH_MAX + INPUT_WATCH_EXTRA_MAX];
    int count = 0;
    if (wake_fd >= 0) fds[count++] = (struct pollfd) {.fd = wake_fd, .events = POLLIN};
    const int watch_start = count;
    for (int i = 0; i < watch_count; i++) {
        fds[count++] = (struct pollfd) {.fd = watched[i].fd, .events = POLLIN};
    }
    const int extra_start = count;
    for (int i = 0; i < watch_extra_count; i++) {
        fds[count++] = (struct pollfd) {.fd = watch_extra[i], .events = POLLIN};
    }

    if (poll(fds, (nfds_t) count, timeout) > 0) {
        const short gone = POLLERR | POLLHUP | POLLNVAL;
        for (int i = 0; i < count; i++) {
            if (!fds[i].revents) continue;
            if (i >= extra_start) {
                if (fds[i].revents & gone) watch_extra[i - extra_start] = -1;
                continue;
            }
            if (i >= watch_start && (fds[i].revents & gone)) {
                close(watched[i - watch_start].fd);
                watched[i - watch_start].fd = -1;
                watch_dirty = 1;
                continue;
            }
            drain_fd(fds[i].fd);
        }
    }
}

int mux_input_wait_event(SDL_Event *ev, const int timeout) {
    if (next_event(ev)) return 1;
    if (timeout <= 0) return 0;

    mux_input_wait(timeout);
    return next_event(ev);
}

static void carry_held_buttons(void) {
    const uint64_t directions = BIT(mux_input_dpad_up) | BIT(mux_input_dpad_down) | BIT(mux_input_dpad_left)
                                | BIT(mux_input_dpad_right) | BIT(mux_input_ls_up) | BIT(mux_input_ls_down)
                                | BIT(mux_input_ls_left) | BIT(mux_input_ls_right) | BIT(mux_input_rs_up)
                                | BIT(mux_input_rs_down) | BIT(mux_input_rs_left) | BIT(mux_input_rs_right);

    SDL_Event ev;
    while (next_event(&ev))
        dispatch_input_event(&ev, NULL, NULL);
    kept_streak = 0;

    pressed &= ~directions;
    held = pressed;
    swallowed_keys = pressed;
}

void mux_input_task(const mux_input_options *opts) {
    init_input_maps();

    stop_flag = 0;
    hold_active = 0;
    alt_keys = 0;
    suppress_until_tick = 0;
    input_repeat_deadline = 0;
    combo_repeat_deadline = 0;

    swap_axis = opts->swap_axis;
    ((mux_input_options *) opts)->nav = get_sticknav_mask(config.settings.advanced.stick_nav);

    if (wake_fd < 0) wake_fd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);

    open_all_input_devices();
    carry_held_buttons();

    const int timeout_idle = opts->max_idle_ms > 0 ? (int) opts->max_idle_ms : IDLE_MS;

    uint32_t next_retry_tick = 0;
    int retry_count = 0;
    uint64_t resume_generation = input_resume_generation();
    uint32_t resume_check_tick = 0;

    fade_in_screen();

    SDL_Event ev;
    while (!stop_flag) {
        const uint32_t retry_interval_slow_ms = 5000U;
        const int retry_fast_count = 5;
        const uint32_t now = mux_clock();
        int timeout = idle_wait_ms ? (int) idle_wait_ms : timeout_idle;
        if (held) {
            timeout = timeout_to_deadline(now, input_repeat_deadline, timeout);
            timeout = timeout_to_deadline(now, combo_repeat_deadline, timeout);
        }

        if (device_count == 0) {
            const int no_device_wait_ms = 250;
            const int poll_cap = retry_count <= retry_fast_count ? no_device_wait_ms : (int) retry_interval_slow_ms;
            if (timeout > poll_cap) timeout = poll_cap;
        }

        if (anim_is_active() && timeout > IDLE_MS) timeout = IDLE_MS;
        const mux_timer_t *refresh = mux_get_refresh_timer();
        if (refresh && !refresh->held && mux_motion_count()) {
            const uint32_t spent = mux_clock_since(refresh->last_run);
            const int left = spent >= refresh->every ? 0 : (int) (refresh->every - spent);
            if (timeout > left) timeout = left;
        }
        switch_pass pass;
        begin_pass(&pass);
        if (!mux_input_wait_event(&ev, timeout)) ev.type = SDL_EVENT_USER;

        const uint64_t loop_start = fe_perf_begin();
        const uint64_t input_start = fe_perf_begin();

        do {
            if (keep_for_next_pass(&pass, &ev)) break;
            dispatch_input_event(&ev, &next_retry_tick, &retry_count);
            if (opts->raw_event_handler) opts->raw_event_handler(&ev);
        } while (!stop_flag && next_event(&ev));

        fe_perf_end(fe_perf_stage_input, input_start);

        if (anim_is_active()) display_composite_frame();

        if (stop_flag) break;

        tick = mux_clock();

        if ((int32_t) (tick - resume_check_tick) >= 0) {
            const uint64_t generation = input_resume_generation();
            resume_check_tick = tick + 250U;
            if (generation && generation != resume_generation) {
                resume_generation = generation;
                LOG_INFO("input", "System resume detected, reinitialising input devices");
                reinitialise_input_after_resume();
                next_retry_tick = 0;
                retry_count = 0;
            }
        }

        if (device_count == 0 && tick >= next_retry_tick) {
            const uint32_t retry_interval_fast_ms = 750U;
            retry_count++;
            const uint32_t interval = retry_count <= retry_fast_count ? retry_interval_fast_ms : retry_interval_slow_ms;
            LOG_DEBUG("input", "Retrying input device detection...");
            open_all_input_devices();
            next_retry_tick = tick + interval;
            if (device_count > 0) retry_count = 0;
        } else if (device_count > 0 && tick >= next_retry_tick) {
            next_retry_tick = tick + retry_interval_slow_ms;
            if (mu_joystick_count() > device_count) {
                LOG_INFO("input", "New input device detected via poll, rescanning");
                open_all_input_devices();
            }
        }

        if (input_is_suppressed()) {
            pressed = 0;
            held = 0;

            if (opts->idle_handler) {
                const uint64_t idle_start = fe_perf_begin();
                opts->idle_handler();
                fe_perf_end(fe_perf_stage_idle, idle_start);
            }

            fe_perf_end(fe_perf_stage_loop, loop_start);
            fe_perf_loop_complete();
            continue;
        }

        const uint64_t handle_start = fe_perf_begin();
        update_hold_modifier(opts);

        handle_inputs(opts);
        handle_combos(opts);

        if (opts->analogue_handler) opts->analogue_handler(raw_ls_x, raw_ls_y, raw_rs_x, raw_rs_y);
        fe_perf_end(fe_perf_stage_nav, handle_start);

        if (opts->idle_handler) {
            const uint64_t idle_start = fe_perf_begin();
            opts->idle_handler();
            fe_perf_end(fe_perf_stage_idle, idle_start);
        }

        fe_perf_end(fe_perf_stage_loop, loop_start);
        fe_perf_loop_complete();

        // Inputs pressed at the end of one iteration are held at the start of the next.
        held = pressed;
    }

    fe_perf_flush();
}

int mux_input_pressed_any(const uint64_t mask) {
    return (pressed & mask) != 0;
}

int mux_input_pressed(const mux_input_type mux_type) {
    if (pressed & BIT(mux_type)) return 1;
    if (board_is(board_special_g350) && mux_type == mux_input_menu && g350_menu_pressed) return 1;

    return 0;
}

uint64_t mux_input_pressed_mask(void) {
    return pressed;
}

void mux_input_get_raw_sticks(int16_t *ls_x, int16_t *ls_y, int16_t *rs_x, int16_t *rs_y) {
    if (ls_x) *ls_x = raw_ls_x;
    if (ls_y) *ls_y = raw_ls_y;
    if (rs_x) *rs_x = raw_rs_x;
    if (rs_y) *rs_y = raw_rs_y;
}

int mux_input_source_count(void) {
    return 1 + MUX_INPUT_MAX_EXTRA_PLAYERS;
}

int mux_input_source_get(const int index, mux_input_source_info *out) {
    if (!out || index < 0 || index >= mux_input_source_count()) return 0;

    memset(out, 0, sizeof(*out));

    if (index == 0) {
        out->is_builtin = 1;
        snprintf(out->stable_key, sizeof(out->stable_key), "builtin");
        out->connected = primary_instance != MU_JOYSTICK_NONE && is_tracked_instance(primary_instance);

        if (out->connected) {
            const int idx = find_device_by_instance(primary_instance);
            const char *name = devices[idx].controller ? SDL_GetGamepadName(devices[idx].controller)
                                                       : SDL_GetJoystickName(devices[idx].joystick);
            if (name) snprintf(out->name, sizeof(out->name), "%s", name);
        }

        return 1;
    }

    if (!extra_players_init_done) init_extra_players();
    const int slot = index - 1;

    out->is_builtin = 0;
    out->connected = extra_players[slot].instance != MU_JOYSTICK_NONE;

    if (extra_players[slot].guid_valid) {
        char guid_str[64];
        SDL_GUIDToString(extra_players[slot].guid, guid_str, sizeof(guid_str));
        snprintf(out->stable_key, sizeof(out->stable_key), "guid:%s", guid_str);
    }

    if (out->connected) {
        const int idx = find_device_by_instance(extra_players[slot].instance);
        if (idx >= 0) {
            const char *name = devices[idx].controller ? SDL_GetGamepadName(devices[idx].controller)
                                                       : SDL_GetJoystickName(devices[idx].joystick);
            if (name) snprintf(out->name, sizeof(out->name), "%s", name);
        }
    }

    return 1;
}

static uint64_t board_click_mask(const uint64_t mask) {
    static const mux_input_type clicks[] = {mux_input_l3, mux_input_r3};
    uint64_t out = mask;

    for (size_t i = 0; i < A_SIZE(clicks); i++) {
        const mux_input_type type = mux_input_board_type(clicks[i]);
        if (type == clicks[i] || !(mask & BIT(type))) continue;
        out = (out & ~BIT(type)) | BIT(clicks[i]);
    }

    return out;
}

mux_input_type mux_input_source_type(const int index, const mux_input_type type) {
    return index == 0 && is_board_device(primary_instance) ? mux_input_board_type(type) : type;
}

uint64_t mux_input_source_pressed_mask(const int index) {
    if (index == 0)
        return board_click_mask(reconciled_source_mask(
            primary_source.pressed, primary_source.stick_x[0], primary_source.stick_y[0], primary_source.stick_x[1],
            primary_source.stick_y[1]
        ));
    if (index < 1 || index >= mux_input_source_count()) return 0;
    const extra_player_t *source = &extra_players[index - 1];
    return reconciled_source_mask(
        source->pressed, source->stick_x[0], source->stick_y[0], source->stick_x[1], source->stick_y[1]
    );
}

void mux_input_source_stick(const int index, const int stick, int16_t *x, int16_t *y) {
    if (stick < 0 || stick > 1) {
        if (x) *x = 0;
        if (y) *y = 0;
        return;
    }

    if (index == 0) {
        if (x) *x = primary_source.stick_x[stick];
        if (y) *y = primary_source.stick_y[stick];
        return;
    }

    mux_input_extra_player_stick(index - 1, stick, x, y);
}

uint32_t mux_input_source_generation(void) {
    return source_generation;
}

int mux_input_source_stick_count(const int index) {
    SDL_JoystickID instance = MU_JOYSTICK_NONE;

    if (index == 0) {
        instance = primary_instance;
    } else if (index >= 1 && index < mux_input_source_count()) {
        if (!extra_players_init_done) init_extra_players();
        instance = extra_players[index - 1].instance;
    }

    if (instance == MU_JOYSTICK_NONE) return 0;

    const int idx = find_device_by_instance(instance);
    if (idx < 0) return 0;

    if (devices[idx].controller) {
        const int has_left = SDL_GamepadHasAxis(devices[idx].controller, SDL_GAMEPAD_AXIS_LEFTX);
        const int has_right = SDL_GamepadHasAxis(devices[idx].controller, SDL_GAMEPAD_AXIS_RIGHTX);

        return has_right ? 2 : has_left ? 1 : 0;
    }

    const int axes = devices[idx].joystick ? SDL_GetNumJoystickAxes(devices[idx].joystick) : 0;
    return axes >= 4 ? 2 : axes >= 2 ? 1 : 0;
}

int mux_input_source_rumble(const int index, const uint16_t low_frequency, const uint16_t high_frequency) {
    SDL_JoystickID instance = MU_JOYSTICK_NONE;

    if (index == 0) {
        instance = primary_instance;
    } else if (index >= 1 && index < mux_input_source_count()) {
        if (!extra_players_init_done) init_extra_players();
        instance = extra_players[index - 1].instance;
    }

    if (instance == MU_JOYSTICK_NONE) return 0;

    const int idx = find_device_by_instance(instance);
    if (idx < 0 || !devices[idx].joystick) return 0;

    const uint32_t duration = low_frequency || high_frequency ? 1000u : 0u;
    return SDL_RumbleJoystick(devices[idx].joystick, low_frequency, high_frequency, duration);
}

void mux_input_stop(void) {
    stop_flag = 1;
    SDL_Event ev = {0};
    ev.type = SDL_EVENT_QUIT;
    SDL_PushEvent(&ev);
    input_wake();
}
