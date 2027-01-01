#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif

#include "portable.h"

#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <time.h>
#include <unistd.h>

#include "../device_rumble.h"
#include "../../common/calibration.h"
#include "../../common/uinput.h"
#include "../../drivers/adc/stick_adc.h"
#include "../../drivers/evdev/evdev.h"
#include "../../drivers/rumble/evdev/rumble_evdev.h"
#include "../../drivers/rumble/sysfs/rumble_sysfs.h"
#include "../../drivers/serial/stick_serial.h"

#define PRIVATE_DEVICE_DIR  "/dev/muinput"
#define PIXEL_SWAP_PATH     "/run/muinput/input_dpad_to_joystick"
#define KEYMAP_PATH         "/opt/muos/device/config/board/keymap"
#define STICK_ADC_PATH      "/opt/muos/device/config/board/stick_adc"
#define STICK_MUX_PATH      "/opt/muos/device/config/board/stick_mux"
#define STICK_SERIAL_PATH   "/opt/muos/device/config/board/stick_serial"
#define STICK_ADC_HALF_SPAN (STICK_ADC_MAX * 0.45)
#define STICK_ADC_DEADZONE  (STICK_ADC_MAX * 0.025)
#define STICK_SERIAL_SPREAD (STICK_SERIAL_MAX * 0.05)
#define STICK_SERIAL_OFFSET (STICK_SERIAL_MAX * 0.37)
#define RUMBLE_PATH_PATH    "/opt/muos/device/config/board/rumble"
#define RUMBLE_VALUES_PATH  "/opt/muos/device/config/board/rumble_values"
#define KEYMAP_MAX          32
#define SOURCE_WAIT_TRIES   150
#define SOURCE_WAIT_US      100000
#define SELECT_MENU_HOLD_MS 600
#define SELECT_TAP_MS       50

enum portable_layout_id {
    layout_standard,
    layout_h36s,
    layout_g350,
    layout_pixel2,
    layout_zero28,
    layout_vita,
    layout_bubble,
    layout_xu_mini_m,
    layout_l35,
    layout_no_axes,
};

enum select_menu_state {
    select_idle,
    select_pending,
    select_held,
    select_tapped,
    select_as_menu,
};

enum portable_rumble_id {
    rumble_axp,
    rumble_rk_pwm,
    rumble_vita_pwm,
    rumble_board,
    rumble_source,
};

struct portable_profile {
    const char *id;
    const char *source_name;
    const char *auxiliary_name;
    const struct gamepad_desc *gamepad;
    enum portable_layout_id layout;
    enum portable_rumble_id rumble;
    int has_sticks;
    int calibrate_sticks;
    int dpad_switch;
    int select_menu;
};

struct keymap_entry {
    unsigned short from;
    unsigned short to;
};

static struct keymap_entry keymap[KEYMAP_MAX];
static size_t keymap_count;

struct portable_state {
    struct gamepad *gamepad;
    const struct portable_profile *profile;
    struct evdev_source source;
    struct evdev_source auxiliary;
    unsigned int auxiliary_retry;
    struct device_rumble_state rumble;
    struct axis_state *axes[4];
    struct stick_adc sticks;
    struct stick_serial serial;
    int axis_values[4];
    int hat_x;
    int hat_y;
    int dpad_left;
    int dpad_right;
    int dpad_up;
    int dpad_down;
    int dpad_to_stick;
    enum select_menu_state select_menu;
    uint64_t select_since_ms;
};

static const unsigned short portable_keys[] = {
    KEY_VOLUMEDOWN, KEY_VOLUMEUP, BTN_SOUTH,  BTN_EAST,  BTN_NORTH, BTN_WEST,   BTN_TL,     BTN_TR,
    BTN_TL2,        BTN_TR2,      BTN_SELECT, BTN_START, BTN_MODE,  BTN_THUMBL, BTN_THUMBR,
};

static const unsigned short keyboard_keys[] = {
    KEY_VOLUMEDOWN, KEY_VOLUMEUP, BTN_SOUTH,  BTN_EAST,  BTN_NORTH, BTN_WEST,   BTN_TL,     BTN_TR,
    BTN_TL2,        BTN_TR2,      BTN_SELECT, BTN_START, BTN_MODE,  BTN_THUMBL, BTN_THUMBR, KEY_POWER,
};

static const unsigned short vita_keys[] = {
    BTN_SOUTH,
    BTN_EAST,
    BTN_NORTH,
    BTN_WEST,
    BTN_TL,
    BTN_TR,
    BTN_TL2,
    BTN_TR2,
    BTN_SELECT,
    BTN_START,
    BTN_MODE,
    BTN_THUMBL,
    BTN_THUMBR,
    BTN_TRIGGER_HAPPY3,
    BTN_TRIGGER_HAPPY4,
    BTN_TRIGGER_HAPPY5,
};

static const struct gamepad_abs_desc portable_axes_stickless[] = {
    {.code = ABS_X, .min = -32768, .max = 32767},
    {.code = ABS_Y, .min = -32768, .max = 32767},
    {.code = ABS_HAT0X, .min = -1, .max = 1},
    {.code = ABS_HAT0Y, .min = -1, .max = 1},
};

static const struct gamepad_abs_desc portable_axes_sticks[] = {
    {.code = ABS_X, .min = -32768, .max = 32767},  {.code = ABS_Y, .min = -32768, .max = 32767},
    {.code = ABS_RX, .min = -32768, .max = 32767}, {.code = ABS_RY, .min = -32768, .max = 32767},
    {.code = ABS_HAT0X, .min = -1, .max = 1},      {.code = ABS_HAT0Y, .min = -1, .max = 1},
};

#define PORTABLE_DESC(_product, _axes, _keys)                                                                          \
    {                                                                                                                  \
        .name = MUOS_GAMEPAD_NAME,                                                                                     \
        .id = {BUS_VIRTUAL, muos_input_vendor, (_product), muos_input_version},                                        \
        .keys = (_keys),                                                                                               \
        .key_count = sizeof(_keys) / sizeof((_keys)[0]),                                                               \
        .axes = (_axes),                                                                                               \
        .axis_count = sizeof(_axes) / sizeof((_axes)[0]),                                                              \
        .ff_effects_max = device_rumble_effect_slots,                                                                  \
        .enable_ff_rumble = 1,                                                                                         \
    }

static const struct gamepad_desc gcs_h36s_gamepad =
    PORTABLE_DESC(muos_product_gcs_h36s, portable_axes_sticks, portable_keys);
static const struct gamepad_desc mgx_zero28_gamepad =
    PORTABLE_DESC(muos_product_mgx_zero28, portable_axes_sticks, portable_keys);
static const struct gamepad_desc pwk_v20_gamepad =
    PORTABLE_DESC(muos_product_pwk_v20, portable_axes_sticks, portable_keys);
static const struct gamepad_desc pwk_v90s_gamepad =
    PORTABLE_DESC(muos_product_pwk_v90s, portable_axes_stickless, portable_keys);
static const struct gamepad_desc rk_g350_v_gamepad =
    PORTABLE_DESC(muos_product_rk_g350_v, portable_axes_sticks, portable_keys);
static const struct gamepad_desc rk_pixel_2_gamepad =
    PORTABLE_DESC(muos_product_rk_pixel_2, portable_axes_stickless, portable_keys);
static const struct gamepad_desc rk_bubble_gamepad =
    PORTABLE_DESC(muos_product_rk_bubble, portable_axes_sticks, portable_keys);
static const struct gamepad_desc rk_xu_mini_m_gamepad =
    PORTABLE_DESC(muos_product_rk_xu_mini_m, portable_axes_sticks, portable_keys);
static const struct gamepad_desc rk_l35_gamepad =
    PORTABLE_DESC(muos_product_rk_l35, portable_axes_sticks, portable_keys);
static const struct gamepad_desc rg_vita_pro_gamepad =
    PORTABLE_DESC(muos_product_rg_vita_pro, portable_axes_sticks, vita_keys);
static const struct gamepad_desc rg300x_gamepad =
    PORTABLE_DESC(muos_product_rg300x, portable_axes_stickless, keyboard_keys);
static const struct gamepad_desc rg35xx_og_gamepad =
    PORTABLE_DESC(muos_product_rg35xx_og, portable_axes_stickless, portable_keys);
static const struct gamepad_desc pwk_v10_gamepad =
    PORTABLE_DESC(muos_product_pwk_v10, portable_axes_stickless, portable_keys);
static const struct gamepad_desc pwk_rgb30_gamepad =
    PORTABLE_DESC(muos_product_pwk_rgb30, portable_axes_sticks, portable_keys);
static const struct gamepad_desc pwk_rgb20pro_gamepad =
    PORTABLE_DESC(muos_product_pwk_rgb20pro, portable_axes_sticks, portable_keys);
static const struct gamepad_desc pwk_x55_gamepad =
    PORTABLE_DESC(muos_product_pwk_x55, portable_axes_sticks, portable_keys);
static const struct gamepad_desc rg_arc_d_gamepad =
    PORTABLE_DESC(muos_product_rg_arc_d, portable_axes_stickless, portable_keys);

static const struct gamepad_desc miyoo_a30_gamepad =
    PORTABLE_DESC(muos_product_miyoo_a30, portable_axes_stickless, portable_keys);
static const struct gamepad_desc miyoo_flip_gamepad =
    PORTABLE_DESC(muos_product_miyoo_flip, portable_axes_sticks, portable_keys);
static const struct gamepad_desc miyoo_mini_flip_gamepad =
    PORTABLE_DESC(muos_product_miyoo_mini_flip, portable_axes_stickless, keyboard_keys);
static const struct gamepad_desc miyoo_mini_gamepad =
    PORTABLE_DESC(muos_product_miyoo_mini, portable_axes_stickless, keyboard_keys);
static const struct gamepad_desc miyoo_mini_v4_gamepad =
    PORTABLE_DESC(muos_product_miyoo_mini_v4, portable_axes_stickless, keyboard_keys);
static const struct gamepad_desc miyoo_mini_plus_gamepad =
    PORTABLE_DESC(muos_product_miyoo_mini_plus, portable_axes_stickless, keyboard_keys);

#undef PORTABLE_DESC

static const struct portable_profile portable_profiles[] = {
    {"gcs-h36s", "adc_gamepad", "sunxi-keyboard", &gcs_h36s_gamepad, layout_h36s, rumble_axp, 1, 1, 0},
    {"mgx-zero28", "magicx-input", NULL, &mgx_zero28_gamepad, layout_zero28, rumble_axp, 1, 1, 0},
    {"pwk-v20", "adc_gamepad", "sunxi-keyboard", &pwk_v20_gamepad, layout_standard, rumble_board, 1, 1, 0, 1},
    {"pwk-v90s", "adc_gamepad", "sunxi-keyboard", &pwk_v90s_gamepad, layout_no_axes, rumble_source, 0, 0, 0, 0},
    {"rk-g350-v", "g350_joypad", NULL, &rk_g350_v_gamepad, layout_g350, rumble_rk_pwm, 1, 1, 0},
    {"rk-pixel-2", "pixel2_joypad", NULL, &rk_pixel_2_gamepad, layout_pixel2, rumble_rk_pwm, 0, 0, 1},
    {"rk-bubble", "retrogame_joypad", NULL, &rk_bubble_gamepad, layout_bubble, rumble_rk_pwm, 1, 1, 0},
    {"rk-xu-mini-m", "GO-Super Gamepad", NULL, &rk_xu_mini_m_gamepad, layout_xu_mini_m, rumble_rk_pwm, 1, 0, 0},
    {"rk-l35", "play_joystick", NULL, &rk_l35_gamepad, layout_l35, rumble_board, 1, 1, 0},
    {"rg-vita-pro", "retrogame_joypad", "adc-keys", &rg_vita_pro_gamepad, layout_vita, rumble_vita_pwm, 1, 0, 0},
    {"rg300x", "gpio-keys", NULL, &rg300x_gamepad, layout_standard, rumble_axp, 0, 0, 0, 1},
    {"rg35xx-og", "RG35XX Gamepad", NULL, &rg35xx_og_gamepad, layout_standard, rumble_board, 0, 0, 0, 0},
    {"pwk-v10", "GO-Advance Gamepad (rev 1.1)", NULL, &pwk_v10_gamepad, layout_no_axes, rumble_board, 0, 0, 0, 1},
    {"pwk-rgb30", "retrogame_joypad", "gpio-keys", &pwk_rgb30_gamepad, layout_bubble, rumble_board, 1, 0, 0, 1},
    {"pwk-rgb20pro", "retrogame_joypad", NULL, &pwk_rgb20pro_gamepad, layout_bubble, rumble_board, 1, 0, 0, 1},
    {"pwk-x55", "zed_joystick", "zed_keyboard", &pwk_x55_gamepad, layout_standard, rumble_board, 1, 1, 0,
     1}, // he ain't dead
    {"rg-arc-d", "retrogame_joypad", "gpio-keys", &rg_arc_d_gamepad, layout_bubble, rumble_board, 0, 0, 0, 0},
    {"miyoo-a30", "gpio-keys-polled", NULL, &miyoo_a30_gamepad, layout_standard, rumble_board, 0, 0, 0, 0},
    {"miyoo-flip", "gpio-keys-polled", NULL, &miyoo_flip_gamepad, layout_standard, rumble_board, 1, 1, 0, 0},
    {"miyoo-mini", "gpio-keys-polled", NULL, &miyoo_mini_gamepad, layout_standard, rumble_board, 0, 0, 0, 0},
    {"miyoo-mini-v4", "gpio-keys-polled", NULL, &miyoo_mini_v4_gamepad, layout_standard, rumble_board, 0, 0, 0, 0},
    {"miyoo-mini-plus", "gpio-keys-polled", NULL, &miyoo_mini_plus_gamepad, layout_standard, rumble_board, 0, 0, 0, 0},
    {"miyoo-mini-flip", "gpio-keys-polled", NULL, &miyoo_mini_flip_gamepad, layout_standard, rumble_board, 0, 0, 0, 0},
};

static void load_keymap(void) {
    keymap_count = 0;
    FILE *file = fopen(KEYMAP_PATH, "r");
    if (!file) return;
    unsigned int from;
    unsigned int to;
    while (keymap_count < KEYMAP_MAX && fscanf(file, " %u:%u", &from, &to) == 2) {
        if (from >= KEY_CNT || to >= KEY_CNT) continue;
        keymap[keymap_count].from = (unsigned short) from;
        keymap[keymap_count].to = (unsigned short) to;
        keymap_count++;
    }
    fclose(file);
}

static int grabs_auxiliary(const struct portable_profile *profile) {
    return profile->auxiliary_name && profile->layout != layout_vita;
}

static const struct portable_profile *find_profile(const char *id) {
    for (size_t i = 0; i < sizeof(portable_profiles) / sizeof(portable_profiles[0]); ++i) {
        if (id && strcmp(id, portable_profiles[i].id) == 0) return &portable_profiles[i];
    }
    return NULL;
}

static int input_class_name(int fd, const char *prefix, char *name, size_t name_size) {
    struct stat info;
    if (fstat(fd, &info) < 0) return -1;
    DIR *directory = opendir("/sys/class/input");
    if (!directory) return -1;
    int found = -1;
    struct dirent *entry;
    while ((entry = readdir(directory)) != NULL) {
        if (strncmp(entry->d_name, prefix, strlen(prefix)) != 0) continue;
        char path[PATH_MAX];
        int length = snprintf(path, sizeof(path), "/sys/class/input/%s/dev", entry->d_name);
        if (length <= 0 || (size_t) length >= sizeof(path)) continue;
        FILE *device = fopen(path, "r");
        if (!device) continue;
        unsigned int device_major = 0;
        unsigned int device_minor = 0;
        int parsed = fscanf(device, "%u:%u", &device_major, &device_minor);
        fclose(device);
        if (parsed == 2 && device_major == major(info.st_rdev) && device_minor == minor(info.st_rdev)) {
            if (snprintf(name, name_size, "%s", entry->d_name) < (int) name_size) found = 0;
            break;
        }
    }
    closedir(directory);
    return found;
}

static int joystick_class_name(const char *event_name, char *name, size_t name_size) {
    char event_path[PATH_MAX];
    char event_real[PATH_MAX];
    int length = snprintf(event_path, sizeof(event_path), "/sys/class/input/%s/device", event_name);
    if (length <= 0 || (size_t) length >= sizeof(event_path) || !realpath(event_path, event_real)) return -1;
    DIR *directory = opendir("/sys/class/input");
    if (!directory) return -1;
    int found = -1;
    struct dirent *entry;
    while ((entry = readdir(directory)) != NULL) {
        if (strncmp(entry->d_name, "js", 2) != 0) continue;
        char joystick_path[PATH_MAX];
        char joystick_real[PATH_MAX];
        length = snprintf(joystick_path, sizeof(joystick_path), "/sys/class/input/%s/device", entry->d_name);
        if (length <= 0 || (size_t) length >= sizeof(joystick_path) || !realpath(joystick_path, joystick_real))
            continue;
        if (strcmp(event_real, joystick_real) == 0) {
            if (snprintf(name, name_size, "%s", entry->d_name) < (int) name_size) found = 0;
            break;
        }
    }
    closedir(directory);
    return found;
}

static void remove_public_links(const char *event_name, const char *joystick_name) {
    DIR *directory = opendir("/dev/input/by-path");
    if (!directory) return;
    struct dirent *entry;
    while ((entry = readdir(directory)) != NULL) {
        if (entry->d_name[0] == '.') continue;
        char path[PATH_MAX];
        char target[PATH_MAX];
        int length = snprintf(path, sizeof(path), "/dev/input/by-path/%s", entry->d_name);
        if (length <= 0 || (size_t) length >= sizeof(path)) continue;
        ssize_t target_length = readlink(path, target, sizeof(target) - 1);
        if (target_length < 0) continue;
        target[target_length] = '\0';
        const char *target_name = strrchr(target, '/');
        target_name = target_name ? target_name + 1 : target;
        if (strcmp(target_name, event_name) == 0 || (joystick_name && strcmp(target_name, joystick_name) == 0))
            unlink(path);
    }
    closedir(directory);
}

static int isolate_source(struct portable_state *state, int verbose) {
    char event_name[32];
    if (input_class_name(state->source.fd, "event", event_name, sizeof(event_name)) < 0) return -1;
    char joystick_name[32];
    int has_joystick = joystick_class_name(event_name, joystick_name, sizeof(joystick_name)) == 0;
    if (mkdir(PRIVATE_DEVICE_DIR, 0755) < 0 && errno != EEXIST) return -1;
    char private_event[128];
    char private_joystick[128];
    if (snprintf(private_event, sizeof(private_event), PRIVATE_DEVICE_DIR "/%s-source", state->profile->id)
            >= (int) sizeof(private_event)
        || snprintf(private_joystick, sizeof(private_joystick), PRIVATE_DEVICE_DIR "/%s-joystick", state->profile->id)
               >= (int) sizeof(private_joystick)) {
        return -1;
    }
    if (strcmp(state->source.path, private_event) != 0 && rename(state->source.path, private_event) < 0) return -1;
    snprintf(state->source.path, sizeof(state->source.path), "%s", private_event);
    if (has_joystick) {
        char source_joystick[PATH_MAX];
        int length = snprintf(source_joystick, sizeof(source_joystick), "/dev/input/%s", joystick_name);
        if (length <= 0 || (size_t) length >= sizeof(source_joystick)
            || (access(source_joystick, F_OK) == 0 && rename(source_joystick, private_joystick) < 0)) {
            return -1;
        }
    }
    remove_public_links(event_name, has_joystick ? joystick_name : NULL);
    if (verbose) fprintf(stderr, "Isolated %s source under %s\n", state->profile->id, PRIVATE_DEVICE_DIR);
    return 0;
}

static int open_source(struct portable_state *state, int verbose) {
    const char *configured_path = getenv("MUOS_INPUT_SOURCE");
    const char *configured_name = getenv("MUOS_INPUT_SOURCE_NAME");
    char private_path[128];
    int length = snprintf(private_path, sizeof(private_path), PRIVATE_DEVICE_DIR "/%s-source", state->profile->id);
    if (length <= 0 || (size_t) length >= sizeof(private_path)) return -1;
    if (configured_path && *configured_path) {
        return evdev_source_open(
            &state->source, configured_path, configured_name && *configured_name ? configured_name : NULL, 1, verbose
        );
    }
    if (access(private_path, F_OK) == 0) {
        return evdev_source_open(&state->source, private_path, NULL, 1, verbose);
    }
    return evdev_source_open(
        &state->source, NULL, configured_name && *configured_name ? configured_name : state->profile->source_name, 1,
        verbose
    );
}

static int open_source_waiting(struct portable_state *state, int verbose) {
    for (int attempt = 0; attempt < SOURCE_WAIT_TRIES; ++attempt) {
        if (open_source(state, verbose) == 0) {
            if (attempt > 0) fprintf(stderr, "Found %s source after %d ms\n", state->profile->id, attempt * 100);
            return 0;
        }
        if (attempt == 0) fprintf(stderr, "Waiting for %s source\n", state->profile->id);
        usleep(SOURCE_WAIT_US);
    }
    fprintf(stderr, "No %s source after %d seconds\n", state->profile->id, SOURCE_WAIT_TRIES / 10);
    return -1;
}

static int portable_probe(void) {
    for (size_t i = 0; i < sizeof(portable_profiles) / sizeof(portable_profiles[0]); ++i) {
        if (evdev_source_probe(NULL, portable_profiles[i].source_name)) return 1;
    }
    return 0;
}

static unsigned short map_dpad_key(unsigned short code) {
    switch (code) {
        case BTN_DPAD_LEFT:
        case KEY_LEFT:
            return ABS_HAT0X;
        case BTN_DPAD_RIGHT:
        case KEY_RIGHT:
            return ABS_HAT0X;
        case BTN_DPAD_UP:
        case KEY_UP:
            return ABS_HAT0Y;
        case BTN_DPAD_DOWN:
        case KEY_DOWN:
            return ABS_HAT0Y;
        default:
            return ABS_CNT;
    }
}

static unsigned short map_key(const struct portable_profile *profile, unsigned short code) {
    for (size_t i = 0; i < keymap_count; ++i) {
        if (keymap[i].from == code) {
            code = keymap[i].to;
            break;
        }
    }
    if (profile->layout == layout_vita) {
        if (code == KEY_F10) return BTN_MODE;
        if (code == KEY_VOLUMEDOWN || code == BTN_TRIGGER_HAPPY1) return BTN_TRIGGER_HAPPY4;
        if (code == KEY_VOLUMEUP || code == BTN_TRIGGER_HAPPY2) return BTN_TRIGGER_HAPPY5;
    }
    if (profile->layout == layout_g350) {
        switch (code) {
            case BTN_SOUTH:
                return BTN_EAST;
            case BTN_EAST:
                return BTN_SOUTH;
            case BTN_TRIGGER_HAPPY1:
                return BTN_SELECT;
            case BTN_TRIGGER_HAPPY2:
                return BTN_START;
            case BTN_TRIGGER_HAPPY3:
                return BTN_THUMBL;
            case BTN_TRIGGER_HAPPY4:
                return BTN_THUMBR;
            case BTN_TRIGGER_HAPPY5:
                return BTN_MODE;
        }
    }
    if (profile->layout == layout_zero28 && code == KEY_BACK) return BTN_MODE;
    if (profile->layout == layout_h36s) {
        if (code == KEY_VOLUMEDOWN) return KEY_VOLUMEUP;
        if (code == KEY_VOLUMEUP) return KEY_VOLUMEDOWN;
    }
    if (profile->layout == layout_xu_mini_m) {
        switch (code) {
            case BTN_WEST:
                return BTN_SOUTH;
            case BTN_SOUTH:
                return BTN_WEST;
            case BTN_TL2:
                return BTN_TR2;
            case BTN_TR2:
                return BTN_TL2;
            case BTN_TRIGGER_HAPPY1:
                return BTN_MODE;
        }
    }
    if (profile->layout == layout_pixel2) {
        if (code == BTN_SOUTH) return BTN_EAST;
        if (code == BTN_EAST) return BTN_SOUTH;
        if (code == BTN_TRIGGER_HAPPY1) return BTN_MODE;
    }
    if (profile->layout == layout_bubble) {
        if (code == BTN_SOUTH) return BTN_EAST;
        if (code == BTN_EAST) return BTN_SOUTH;
    }
    switch (code) {
        case KEY_VOLUMEDOWN:
        case KEY_VOLUMEUP:
        case BTN_SOUTH:
        case BTN_EAST:
        case BTN_NORTH:
        case BTN_WEST:
        case BTN_TL:
        case BTN_TR:
        case BTN_TL2:
        case BTN_TR2:
        case BTN_SELECT:
        case BTN_START:
        case BTN_MODE:
        case BTN_THUMBL:
        case BTN_THUMBR:
        case KEY_POWER:
            return code;
        default:
            return KEY_RESERVED;
    }
}

static int source_axis_index(const struct portable_profile *profile, unsigned short code, int *invert) {
    *invert = 0;
    if (profile->layout == layout_no_axes) return -1;
    if (profile->layout == layout_g350) {
        switch (code) {
            case ABS_X:
                *invert = 1;
                return 0;
            case ABS_RX:
                *invert = 1;
                return 1;
            case ABS_RY:
                *invert = 1;
                return 2;
            case ABS_Y:
                return 3;
            default:
                return -1;
        }
    }
    if (profile->layout == layout_xu_mini_m) {
        switch (code) {
            case ABS_X:
                return 0;
            case ABS_Y:
                return 1;
            case ABS_RZ:
                return 2;
            case ABS_Z:
                return 3;
            default:
                return -1;
        }
    }
    if (profile->layout == layout_l35) {
        switch (code) {
            case ABS_X:
                return 0;
            case ABS_RY:
                return 1;
            case ABS_RX:
                return 2;
            case ABS_Y:
                return 3;
            default:
                return -1;
        }
    }
    if (profile->layout == layout_zero28) {
        switch (code) {
            case ABS_X:
                return 0;
            case ABS_Y:
                return 1;
            case ABS_Z:
                return 2;
            case ABS_RZ:
                return 3;
            default:
                return -1;
        }
    }
    switch (code) {
        case ABS_X:
            return 0;
        case ABS_Y:
            return 1;
        case ABS_RX:
            return 2;
        case ABS_RY:
            return 3;
        default:
            return -1;
    }
}

static unsigned short output_axis_code(int index) {
    static const unsigned short codes[] = {ABS_X, ABS_Y, ABS_RX, ABS_RY};
    return index >= 0 && index < 4 ? codes[index] : ABS_CNT;
}

static int scale_axis_raw(const struct evdev_source *source, unsigned short code, int value) {
    if (code >= ABS_CNT || !source->has_abs[code]) return 2048;
    const struct input_absinfo *info = &source->abs_info[code];
    if (info->maximum <= info->minimum) return 2048;
    int64_t position = (int64_t) value - info->minimum;
    int64_t range = (int64_t) info->maximum - info->minimum;
    int64_t scaled = position * 4095 / range;
    if (scaled < 0) return 0;
    if (scaled > 4095) return 4095;
    return (int) scaled;
}

static int normalise_axis(const struct evdev_source *source, unsigned short code, int value) {
    if (code >= ABS_CNT || !source->has_abs[code]) return value < 0 ? -32767 : value > 0 ? 32767 : 0;
    const struct input_absinfo *info = &source->abs_info[code];
    if (info->maximum <= info->minimum) return 0;
    int64_t position = (int64_t) value - info->minimum;
    int64_t range = (int64_t) info->maximum - info->minimum;
    int64_t normalised = position * 65534 / range - 32767;
    if (normalised < -32767) return -32767;
    if (normalised > 32767) return 32767;
    return (int) normalised;
}

static void seed_axis_calibration(struct portable_state *state) {
    if (!state->profile->calibrate_sticks || stick_adc_active(&state->sticks) || stick_serial_active(&state->serial))
        return;
    static const unsigned short codes[] = {ABS_X, ABS_Y, ABS_Z, ABS_RX, ABS_RY, ABS_RZ};
    for (size_t i = 0; i < sizeof(codes) / sizeof(codes[0]); ++i) {
        unsigned short code = codes[i];
        int invert = 0;
        int index = source_axis_index(state->profile, code, &invert);
        (void) invert;
        if (index < 0 || (!state->profile->has_sticks && index > 1) || !state->source.has_abs[code]) continue;

        int raw = scale_axis_raw(&state->source, code, state->source.abs_info[code].value);
        cal_seed(state->axes[index], raw);
    }
}

static int set_axis(struct portable_state *state, int index, int value) {
    if (value == state->axis_values[index]) return 0;
    state->axis_values[index] = value;
    gamepad_emit_abs(state->gamepad, output_axis_code(index), value);
    return 1;
}

static int emit_axis(struct portable_state *state, unsigned short source_code, int raw_value) {
    if (stick_adc_active(&state->sticks) || stick_serial_active(&state->serial)) return 0;
    int invert = 0;
    int index = source_axis_index(state->profile, source_code, &invert);
    if (index < 0 || (!state->profile->has_sticks && index > 1)) return 0;
    int value;
    if (state->profile->calibrate_sticks) {
        int raw = scale_axis_raw(&state->source, source_code, raw_value);
        cal_update(state->axes[index], raw);
        value = cal_apply(state->axes[index], raw);
    } else {
        value = normalise_axis(&state->source, source_code, raw_value);
    }
    return set_axis(state, index, invert ? -value : value);
}

static int source_hat_value(const struct portable_profile *profile, int value) {
    int sign = value < 0 ? -1 : value > 0 ? 1 : 0;
    return profile->layout == layout_xu_mini_m ? -sign : sign;
}

static void emit_dpad(struct portable_state *state, unsigned short code, int pressed) {
    unsigned short hat_code = map_dpad_key(code);
    if (hat_code >= ABS_CNT) return;
    int value = pressed ? 1 : 0;
    if (code == BTN_DPAD_LEFT || code == KEY_LEFT)
        state->dpad_left = value;
    else if (code == BTN_DPAD_RIGHT || code == KEY_RIGHT)
        state->dpad_right = value;
    else if (code == BTN_DPAD_UP || code == KEY_UP)
        state->dpad_up = value;
    else
        state->dpad_down = value;
    state->hat_x = state->dpad_left == state->dpad_right ? 0 : state->dpad_left ? -1 : 1;
    state->hat_y = state->dpad_up == state->dpad_down ? 0 : state->dpad_up ? -1 : 1;
    value = hat_code == ABS_HAT0X ? state->hat_x : state->hat_y;
    if (state->dpad_to_stick) {
        gamepad_emit_abs(state->gamepad, hat_code == ABS_HAT0X ? ABS_X : ABS_Y, value * 32767);
    } else {
        gamepad_emit_abs(state->gamepad, hat_code, value);
    }
}

static struct rumble_sysfs_config board_rumble_config(void) {
    static char path[PATH_MAX];
    static char on_value[16];
    static char off_value[16];

    path[0] = '\0';
    snprintf(on_value, sizeof(on_value), "1");
    snprintf(off_value, sizeof(off_value), "0");

    FILE *file = fopen(RUMBLE_PATH_PATH, "r");
    if (file) {
        if (fgets(path, sizeof(path), file)) path[strcspn(path, "\r\n")] = '\0';
        fclose(file);
    }

    file = fopen(RUMBLE_VALUES_PATH, "r");
    if (file) {
        char on[16];
        char off[16];
        if (fscanf(file, "%15s %15s", on, off) == 2) {
            memcpy(on_value, on, sizeof(on));
            memcpy(off_value, off, sizeof(off));
        }
        fclose(file);
    }

    return (struct rumble_sysfs_config) {path, on_value, off_value};
}

static struct rumble_sysfs_config rumble_config(enum portable_rumble_id rumble) {
    switch (rumble) {
        case rumble_rk_pwm:
            return (struct rumble_sysfs_config) {"/sys/class/pwm/pwmchip0/pwm0/duty_cycle", "1", "1000000"};
        case rumble_vita_pwm:
            return (struct rumble_sysfs_config) {"/sys/class/pwm/pwmchip1/pwm0/enable", "0", "1"};
        case rumble_board:
            return board_rumble_config();
        default:
            return (struct rumble_sysfs_config) {"/sys/class/power_supply/axp2202-battery/moto", "1", "0"};
    }
}

static int initialise_rumble(struct portable_state *state, const struct device_options *options) {
    if (state->profile->layout == layout_g350) {
        const struct rumble_sysfs_config config = {"/sys/class/gpio/gpio15/value", "1", "0"};
        return device_rumble_initialise(&state->rumble, rumble_sysfs_driver(), &config, options->rumble_strength);
    }

    if (state->profile->rumble == rumble_source) {
        const struct rumble_evdev_config config = {.source_fd = state->source.fd};
        return device_rumble_initialise(&state->rumble, rumble_evdev_driver(), &config, options->rumble_strength);
    }

    struct rumble_sysfs_config config = rumble_config(state->profile->rumble);
    return device_rumble_initialise(&state->rumble, rumble_sysfs_driver(), &config, options->rumble_strength);
}

static int portable_initialise(
    void **context, struct gamepad *gamepad, struct axis_state *lx, struct axis_state *ly, struct axis_state *rx,
    struct axis_state *ry, const struct device_options *options
) {
    const struct portable_profile *profile = find_profile(options->backend_id);
    if (!profile) return -1;
    struct portable_state *state = calloc(1, sizeof(*state));
    if (!state) return -1;
    state->profile = profile;
    state->gamepad = gamepad;
    load_keymap();
    state->source.fd = -1;
    state->auxiliary.fd = -1;
    stick_adc_initialise(&state->sticks);
    stick_serial_initialise(&state->serial);
    state->axes[0] = lx;
    state->axes[1] = ly;
    state->axes[2] = rx;
    state->axes[3] = ry;
    if (open_source_waiting(state, options->verbose) < 0 || isolate_source(state, options->verbose) < 0) {
        evdev_source_close(&state->source);
        free(state);
        return -1;
    }
    if (profile->auxiliary_name
        && evdev_source_open(
               &state->auxiliary, NULL, profile->auxiliary_name, grabs_auxiliary(profile), options->verbose
           ) < 0
        && options->verbose) {
        fprintf(stderr, "Auxiliary input is unavailable for %s\n", profile->id);
    }
    if (profile->has_sticks) stick_adc_open(&state->sticks, STICK_ADC_PATH, STICK_MUX_PATH);
    stick_serial_open(&state->serial, STICK_SERIAL_PATH);
    seed_axis_calibration(state);
    if (initialise_rumble(state, options) < 0 && options->verbose) {
        fprintf(stderr, "Rumble is unavailable for %s\n", profile->id);
    }
    if (profile->dpad_switch) state->dpad_to_stick = access(PIXEL_SWAP_PATH, F_OK) == 0;
    *context = state;
    return 0;
}

static uint64_t monotonic_ms(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t) now.tv_sec * 1000u + (uint64_t) now.tv_nsec / 1000000u;
}

static int select_menu_key(struct portable_state *state, unsigned short code, int value) {
    if (state->profile->layout != layout_h36s && !state->profile->select_menu) return 0;
    if (code != BTN_SELECT) {
        if (value == 1 && state->select_menu == select_pending) {
            gamepad_emit_key(state->gamepad, BTN_SELECT, 1);
            state->select_menu = select_held;
        }
        return 0;
    }
    if (value == 1) {
        if (state->select_menu == select_tapped) gamepad_emit_key(state->gamepad, BTN_SELECT, 0);
        state->select_menu = select_pending;
        state->select_since_ms = monotonic_ms();
    } else if (value == 0) {
        if (state->select_menu == select_pending) {
            gamepad_emit_key(state->gamepad, BTN_SELECT, 1);
            state->select_menu = select_tapped;
            state->select_since_ms = monotonic_ms();
            return 1;
        } else if (state->select_menu == select_held) {
            gamepad_emit_key(state->gamepad, BTN_SELECT, 0);
        } else if (state->select_menu == select_as_menu) {
            gamepad_emit_key(state->gamepad, BTN_MODE, 0);
        }
        state->select_menu = select_idle;
    }
    return 1;
}

static void select_menu_poll(struct portable_state *state) {
    if (state->select_menu == select_tapped) {
        if (monotonic_ms() - state->select_since_ms < SELECT_TAP_MS) return;
        gamepad_emit_key(state->gamepad, BTN_SELECT, 0);
        gamepad_sync(state->gamepad);
        state->select_menu = select_idle;
        return;
    }
    if (state->select_menu != select_pending) return;
    if (monotonic_ms() - state->select_since_ms < SELECT_MENU_HOLD_MS) return;
    gamepad_emit_key(state->gamepad, BTN_MODE, 1);
    gamepad_sync(state->gamepad);
    state->select_menu = select_as_menu;
}

static int poll_source(struct portable_state *state) {
    struct input_event events[64];
    int dirty = 0;
    unsigned int processed = 0;
    while (processed < 256) {
        size_t capacity = sizeof(events) / sizeof(events[0]);
        if (capacity > 256 - processed) capacity = 256 - processed;
        int result = evdev_source_read(&state->source, events, capacity);
        if (result < 0) return 0;
        if (result == 0) break;
        processed += (unsigned int) result;
        for (int i = 0; i < result; ++i) {
            const struct input_event *event = &events[i];
            if (event->type == EV_KEY) {
                if (map_dpad_key(event->code) < ABS_CNT) {
                    emit_dpad(state, event->code, event->value != 0);
                    dirty = 1;
                } else {
                    unsigned short code = map_key(state->profile, event->code);
                    if (code != KEY_RESERVED) {
                        if (select_menu_key(state, code, event->value)) {
                            dirty = 1;
                            continue;
                        }
                        gamepad_emit_key(state->gamepad, code, event->value);
                        dirty = 1;
                    }
                }
            } else if (event->type == EV_ABS) {
                if (event->code == ABS_HAT0X || event->code == ABS_HAT0Y) {
                    int hat = source_hat_value(state->profile, event->value);
                    if (state->dpad_to_stick)
                        gamepad_emit_abs(state->gamepad, event->code == ABS_HAT0X ? ABS_X : ABS_Y, hat * 32767);
                    else
                        gamepad_emit_abs(state->gamepad, event->code, hat);
                    dirty = 1;
                } else {
                    dirty |= emit_axis(state, event->code, event->value);
                }
            } else if (event->type == EV_SYN && event->code == SYN_REPORT && dirty) {
                gamepad_sync(state->gamepad);
                dirty = 0;
            }
        }
        if ((size_t) result < capacity) break;
    }
    if (dirty) gamepad_sync(state->gamepad);
    return 1;
}

static void poll_auxiliary(struct portable_state *state) {
    if (!state->profile->auxiliary_name) return;
    if (state->auxiliary.fd < 0) {
        if (++state->auxiliary_retry < 1000) return;
        state->auxiliary_retry = 0;
        evdev_source_open(&state->auxiliary, NULL, state->profile->auxiliary_name, grabs_auxiliary(state->profile), 0);
        return;
    }

    struct input_event events[16];
    int dirty = 0;
    int result = evdev_source_read(&state->auxiliary, events, sizeof(events) / sizeof(events[0]));
    if (result < 0) {
        evdev_source_close(&state->auxiliary);
        return;
    }

    for (int i = 0; i < result; ++i) {
        const struct input_event *event = &events[i];
        if (event->type == EV_KEY && event->code == KEY_BACK) {
            gamepad_emit_key(state->gamepad, BTN_TRIGGER_HAPPY3, event->value);
            dirty = 1;
        } else if (event->type == EV_KEY && grabs_auxiliary(state->profile)
                   && (event->code == KEY_VOLUMEDOWN || event->code == KEY_VOLUMEUP)) {
            gamepad_emit_key(state->gamepad, map_key(state->profile, event->code), event->value);
            dirty = 1;
        } else if (event->type == EV_SYN && event->code == SYN_REPORT && dirty) {
            gamepad_sync(state->gamepad);
            dirty = 0;
        }
    }
    if (dirty) gamepad_sync(state->gamepad);
}

static void poll_sticks(struct portable_state *state) {
    if (!stick_adc_due(&state->sticks)) return;

    int dirty = 0;
    int moving = 0;
    for (int i = 0; i < STICK_ADC_AXES; ++i) {
        int raw;
        if (stick_adc_read(&state->sticks, i, &raw) < 0) continue;
        cal_set_start_span(state->axes[i], STICK_ADC_HALF_SPAN);
        cal_set_deadzone_min(state->axes[i], STICK_ADC_DEADZONE);
        cal_update(state->axes[i], raw);
        dirty |= set_axis(state, i, cal_apply(state->axes[i], raw));
        moving |= state->axis_values[i] != 0;
    }
    if (dirty) gamepad_sync(state->gamepad);
    stick_adc_pace(&state->sticks, moving);
}

static void poll_serial(struct portable_state *state) {
    if (stick_serial_fill(&state->serial) <= 0) return;

    int dirty = 0;
    int values[STICK_SERIAL_AXES];
    while (stick_serial_next(&state->serial, values)) {
        for (int i = 0; i < state->serial.axes; ++i) {
            cal_set_start_span(state->axes[i], STICK_ADC_HALF_SPAN);
            cal_set_boot_limits(state->axes[i], STICK_SERIAL_SPREAD, STICK_SERIAL_OFFSET);
            cal_set_deadzone_min(state->axes[i], STICK_ADC_DEADZONE);
            cal_update(state->axes[i], values[i]);
            dirty |= set_axis(state, i, cal_apply(state->axes[i], values[i]));
        }
    }
    if (dirty) gamepad_sync(state->gamepad);
}

static int portable_poll(void *context) {
    struct portable_state *state = context;
    if (!device_rumble_poll(&state->rumble, state->gamepad)) return 0;
    if (!poll_source(state)) return 0;
    poll_sticks(state);
    poll_serial(state);
    select_menu_poll(state);
    poll_auxiliary(state);
    return 1;
}

static void portable_refresh(void *context) {
    struct portable_state *state = context;
    if (!state || !state->profile->dpad_switch) return;
    int enabled = access(PIXEL_SWAP_PATH, F_OK) == 0;
    if (enabled == state->dpad_to_stick) return;
    state->dpad_to_stick = enabled;
    gamepad_emit_abs(state->gamepad, ABS_HAT0X, 0);
    gamepad_emit_abs(state->gamepad, ABS_HAT0Y, 0);
    gamepad_emit_abs(state->gamepad, ABS_X, enabled ? state->hat_x * 32767 : 0);
    gamepad_emit_abs(state->gamepad, ABS_Y, enabled ? state->hat_y * 32767 : 0);
    gamepad_sync(state->gamepad);
}

static void portable_set_rumble_strength(void *context, unsigned int strength_percent) {
    struct portable_state *state = context;
    if (state) device_rumble_set_strength(&state->rumble, strength_percent);
}

static int portable_wait_fds(void *context, int *fds, int max) {
    const struct portable_state *state = context;
    int count = 0;
    if (count < max && state->source.fd >= 0) fds[count++] = state->source.fd;
    if (count < max && state->auxiliary.fd >= 0) fds[count++] = state->auxiliary.fd;
    if (count < max && stick_adc_active(&state->sticks)) fds[count++] = state->sticks.timer_fd;
    if (count < max && stick_serial_active(&state->serial)) fds[count++] = state->serial.fd;
    const int pad = gamepad_get_fd(state->gamepad);
    if (count < max && pad >= 0) fds[count++] = pad;
    return count;
}

static int portable_busy(void *context) {
    const struct portable_state *state = context;
    if (state->select_menu == select_pending || state->select_menu == select_tapped) return 1;
    if (state->profile->auxiliary_name && state->auxiliary.fd < 0) return 1;
    return device_rumble_active(&state->rumble);
}

static void portable_close(void *context) {
    struct portable_state *state = context;
    if (!state) return;
    device_rumble_close(&state->rumble);
    stick_adc_close(&state->sticks);
    stick_serial_close(&state->serial);
    evdev_source_close(&state->auxiliary);
    evdev_source_close(&state->source);
    free(state);
}

#define PORTABLE_BACKEND(_symbol, _id, _name, _gamepad, _calibration)                                                  \
    const struct device_backend _symbol = {                                                                            \
        .id = (_id),                                                                                                   \
        .name = (_name),                                                                                               \
        .probe_priority = 8,                                                                                           \
        .probe = portable_probe,                                                                                       \
        .gamepad = &(_gamepad),                                                                                        \
        .has_analogue_calibration = (_calibration),                                                                    \
        .ops =                                                                                                         \
            {.name = "portable-evdev",                                                                                 \
             .initialise = portable_initialise,                                                                        \
             .poll = portable_poll,                                                                                    \
             .refresh = portable_refresh,                                                                              \
             .set_rumble_strength = portable_set_rumble_strength,                                                      \
             .close = portable_close,                                                                                  \
             .wait_fds = portable_wait_fds,                                                                            \
             .busy = portable_busy},                                                                                   \
        .poll_interval_us = 1000,                                                                                      \
    }

PORTABLE_BACKEND(gcs_h36s_profile, "gcs-h36s", "GCS H36S", gcs_h36s_gamepad, 1);
PORTABLE_BACKEND(mgx_zero28_profile, "mgx-zero28", "MAGICX ZERO 28", mgx_zero28_gamepad, 1);
PORTABLE_BACKEND(pwk_v20_profile, "pwk-v20", "POWKIDDY V20", pwk_v20_gamepad, 1);
PORTABLE_BACKEND(pwk_v90s_profile, "pwk-v90s", "POWKIDDY V90S", pwk_v90s_gamepad, 0);
PORTABLE_BACKEND(rk_g350_v_profile, "rk-g350-v", "G350 V", rk_g350_v_gamepad, 1);
PORTABLE_BACKEND(rk_pixel_2_profile, "rk-pixel-2", "GKD PIXEL 2", rk_pixel_2_gamepad, 0);
PORTABLE_BACKEND(rk_bubble_profile, "rk-bubble", "GKD BUBBLE", rk_bubble_gamepad, 1);
PORTABLE_BACKEND(rk_xu_mini_m_profile, "rk-xu-mini-m", "MAGICX XU MINI M", rk_xu_mini_m_gamepad, 1);
PORTABLE_BACKEND(rk_l35_profile, "rk-l35", "L35", rk_l35_gamepad, 1);
PORTABLE_BACKEND(rg_vita_pro_profile, "rg-vita-pro", "ANBERNIC RG VITA PRO", rg_vita_pro_gamepad, 0);
PORTABLE_BACKEND(rg300x_profile, "rg300x", "ANBERNIC RG300X", rg300x_gamepad, 0);
PORTABLE_BACKEND(rg35xx_og_profile, "rg35xx-og", "ANBERNIC RG35XX OG", rg35xx_og_gamepad, 0);
PORTABLE_BACKEND(pwk_v10_profile, "pwk-v10", "POWKIDDY V10", pwk_v10_gamepad, 0);
PORTABLE_BACKEND(pwk_rgb30_profile, "pwk-rgb30", "POWKIDDY RGB30", pwk_rgb30_gamepad, 1);
PORTABLE_BACKEND(pwk_rgb20pro_profile, "pwk-rgb20pro", "POWKIDDY RGB20 Pro", pwk_rgb20pro_gamepad, 1);
PORTABLE_BACKEND(pwk_x55_profile, "pwk-x55", "POWKIDDY X55", pwk_x55_gamepad, 1);
PORTABLE_BACKEND(rg_arc_d_profile, "rg-arc-d", "ANBERNIC RG ARC-D", rg_arc_d_gamepad, 0);
PORTABLE_BACKEND(miyoo_a30_profile, "miyoo-a30", "MIYOO A30", miyoo_a30_gamepad, 1);
PORTABLE_BACKEND(miyoo_flip_profile, "miyoo-flip", "MIYOO FLIP", miyoo_flip_gamepad, 1);
PORTABLE_BACKEND(miyoo_mini_profile, "miyoo-mini", "MIYOO MINI", miyoo_mini_gamepad, 0);
PORTABLE_BACKEND(miyoo_mini_v4_profile, "miyoo-mini-v4", "MIYOO MINI V4", miyoo_mini_v4_gamepad, 0);
PORTABLE_BACKEND(miyoo_mini_plus_profile, "miyoo-mini-plus", "MIYOO MINI PLUS", miyoo_mini_plus_gamepad, 0);
PORTABLE_BACKEND(miyoo_mini_flip_profile, "miyoo-mini-flip", "MIYOO MINI FLIP", miyoo_mini_flip_gamepad, 0);

#undef PORTABLE_BACKEND
