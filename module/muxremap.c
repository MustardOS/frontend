#include "muxshare.h"
#include <common/ui/list_frame.h>
#include <common/ui/orientation.h>
#include <common/compat/sdl.h>

#define EMPTY_SLOT "---"

#define REMAP_SLOT_COUNT 23
#define PHYS_LABEL_SIZE  64

#define REMAP_DEVICE_MAX (1 + MUX_INPUT_MAX_EXTRA_PLAYERS)

enum { row_layout, row_slots, row_count = row_slots + REMAP_SLOT_COUNT };

typedef struct {
    const char *gc_key;
    const char *label;
    int is_axis;
} remap_slot_def;

static const remap_slot_def slot_defs[REMAP_SLOT_COUNT] = {
    {"a", "A", 0},
    {"b", "B", 0},
    {"c", "C", 0},
    {"x", "X", 0},
    {"y", "Y", 0},
    {"z", "Z", 0},
    {"leftshoulder", "L1", 0},
    {"rightshoulder", "R1", 0},
    {"lefttrigger", "L2", 0},
    {"righttrigger", "R2", 0},
    {"leftstick", "L3", 0},
    {"rightstick", "R3", 0},
    {"start", "Start", 0},
    {"back", "Select", 0},
    {"guide", "Menu", 0},
    {"dpup", "D-pad Up", 0},
    {"dpdown", "D-pad Down", 0},
    {"dpleft", "D-pad Left", 0},
    {"dpright", "D-pad Right", 0},
    {"leftx", "Left X", 1},
    {"lefty", "Left Y", 1},
    {"rightx", "Right X", 1},
    {"righty", "Right Y", 1},
};

static char phys[REMAP_SLOT_COUNT][32];

static mux_item_t *row_panels[row_count];
static mux_item_t *row_labels[row_count];
static mux_item_t *row_values[row_count];
static mux_item_t *row_glyphs[row_count];

static SDL_JoystickID device_ids[REMAP_DEVICE_MAX];
static char device_names[REMAP_DEVICE_MAX][128];
static list_frame device_frames[REMAP_DEVICE_MAX];
static int device_total = 0;
static int device_step = 0;

static int ctrl_is_board = 0;

static char ctrl_guid[64] = "";
static char ctrl_name[128] = "";

static volatile int capture_active = 0;
static int capture_target = -1;
static int capture_pending_clear = 0;
static mux_timer_t *capture_timeout_timer = NULL;
static int capture_timeout_seconds = 0;

#define AXIS_CAPTURE_THRESHOLD  16384
#define CAPTURE_TIMEOUT_TICK_MS 1000
#define CAPTURE_TIMEOUT_SECONDS 3

static int remap_layout = 0; // 0 = Retro, 1 = Modern

static int entry_layout = 0;

static int mapping_modified = 0;

static void scan_devices(void) {
    int num = 0;
    SDL_JoystickID *ids = SDL_GetJoysticks(&num);

    device_total = ids ? num : 0;
    if (device_total > REMAP_DEVICE_MAX) device_total = REMAP_DEVICE_MAX;
    snprintf(device_names[0], sizeof(device_names[0]), "%s", lang.generic.unknown);

    for (int i = 0; i < device_total; i++) {
        const char *name = SDL_GetJoystickNameForID(ids[i]);

        device_ids[i] = ids[i];
        snprintf(device_names[i], sizeof(device_names[i]), "%s", name ? name : lang.generic.unknown);
    }

    for (int i = 0; i < REMAP_DEVICE_MAX; i++)
        device_frames[i] = (list_frame) {device_names[i], 0, row_count};

    SDL_free(ids);
}

static int find_board_index(void) {
    for (int i = 0; i < device_total; i++)
        if (mux_input_is_board_guid(SDL_GetJoystickGUIDForID(device_ids[i]))) return i;

    return 0;
}

static void read_board_guid(void) {
    if (device.board.sdl_map[0] != '\0') {
        const char *c1 = strchr(device.board.sdl_map, ',');
        if (c1) {
            const size_t gl = (size_t) (c1 - device.board.sdl_map);
            if (gl > 0 && gl < sizeof(ctrl_guid)) {
                memcpy(ctrl_guid, device.board.sdl_map, gl);
                ctrl_guid[gl] = '\0';
            }
        }
    }
}

static void select_device(const int idx) {
    ctrl_guid[0] = '\0';
    ctrl_name[0] = '\0';

    if (idx >= device_total) {
        ctrl_is_board = 1;
        read_board_guid();
        return;
    }

    const SDL_GUID guid = SDL_GetJoystickGUIDForID(device_ids[idx]);
    ctrl_is_board = mux_input_is_board_guid(guid);
    if (ctrl_is_board) read_board_guid();
    if (ctrl_guid[0] == '\0') SDL_GUIDToString(guid, ctrl_guid, sizeof(ctrl_guid));

    // Use the actual SDL input name (e.g. "muOS-Keys"), not the board internal name...
    const char *name = SDL_GetJoystickNameForID(device_ids[idx]);
    if (name) snprintf(ctrl_name, sizeof(ctrl_name), "%s", name);
}

static void parse_gcdb_value(const char *line, const char *gc_key, char *out) {
    const size_t out_size = 32;

    char search[48];
    snprintf(search, sizeof(search), ",%s:", gc_key);

    const char *p = strstr(line, search);
    if (!p) {
        snprintf(out, out_size, EMPTY_SLOT);
        return;
    }
    p += strlen(search);

    const char *end = strchr(p, ',');
    size_t len = end ? (size_t) (end - p) : strlen(p);
    if (len >= out_size) len = out_size - 1;

    memcpy(out, p, len);
    out[len] = '\0';

    if (out[0] == '\0') snprintf(out, out_size, EMPTY_SLOT);
}

static const char *slot_key(const int idx) {
    static const struct {
        const char *gc_key;
        const char *click;
        mux_input_type click_type;
        mux_input_type type;
    } pairs[] = {
        {"c", "leftstick", mux_input_l3, mux_input_c},
        {"c", "rightstick", mux_input_r3, mux_input_c},
        {"z", "leftstick", mux_input_l3, mux_input_z},
        {"z", "rightstick", mux_input_r3, mux_input_z},
    };

    const char *gc_key = slot_defs[idx].gc_key;
    if (!ctrl_is_board) return gc_key;

    for (size_t i = 0; i < A_SIZE(pairs); i++) {
        if (mux_input_board_type(pairs[i].click_type) != pairs[i].type) continue;
        if (strcmp(gc_key, pairs[i].gc_key) == 0) return pairs[i].click;
        if (strcmp(gc_key, pairs[i].click) == 0) return pairs[i].gc_key;
    }

    return gc_key;
}

static void parse_gcdb_slot(const char *line, const int idx) {
    parse_gcdb_value(line, slot_key(idx), phys[idx]);
}

static int slot_index_for_key(const char *gc_key) {
    for (int i = 0; i < REMAP_SLOT_COUNT; i++) {
        if (strcmp(slot_defs[i].gc_key, gc_key) == 0) return i;
    }
    return -1;
}

// The boards own built-in controls are the only source
// of a sane fallback physical input we can trust for a cleared critical slot, very important!
static int get_board_default_phys(const int idx, char *out) {
    if (!ctrl_is_board || !device.board.sdl_map[0]) return 0;

    parse_gcdb_value(device.board.sdl_map, slot_key(idx), out);
    return strcmp(out, EMPTY_SLOT) != 0;
}

static void phys_to_label(const char *p, char out[PHYS_LABEL_SIZE]) {
    if (!p || p[0] == '\0' || strcmp(p, EMPTY_SLOT) == 0) {
        snprintf(out, PHYS_LABEL_SIZE, EMPTY_SLOT);
        return;
    }

    char *ep;
    long n;

    if ((p[0] == '+' || p[0] == '-') && p[1] == 'a') {
        n = strtol(p + 2, &ep, 10);
        if (ep != p + 2) {
            snprintf(out, PHYS_LABEL_SIZE, "Axis %ld %c", n, p[0]);
            return;
        }
    }

    if (p[0] == 'a') {
        n = strtol(p + 1, &ep, 10);
        if (ep != p + 1) {
            snprintf(out, PHYS_LABEL_SIZE, "Axis %ld", n);
            return;
        }
    }

    if (p[0] == 'b') {
        n = strtol(p + 1, &ep, 10);
        if (ep != p + 1) {
            snprintf(out, PHYS_LABEL_SIZE, "Button %ld", n);
            return;
        }
    }

    if (p[0] == 'h') {
        const long hat = strtol(p + 1, &ep, 10);
        if (ep != p + 1 && *ep == '.') {
            char *ep2;
            const long val = strtol(ep + 1, &ep2, 10);
            if (ep2 != ep + 1) {
                const char *dir;
                switch (val) {
                    case 1:
                        dir = "Up";
                        break;
                    case 2:
                        dir = "Right";
                        break;
                    case 3:
                        dir = "Up+Right";
                        break;
                    case 4:
                        dir = "Down";
                        break;
                    case 6:
                        dir = "Down+Right";
                        break;
                    case 8:
                        dir = "Left";
                        break;
                    case 9:
                        dir = "Up+Left";
                        break;
                    case 12:
                        dir = "Down+Left";
                        break;
                    default:
                        dir = "?";
                        break;
                }
                snprintf(out, PHYS_LABEL_SIZE, "Hat %ld %s", hat, dir);
                return;
            }
        }
    }

    snprintf(out, PHYS_LABEL_SIZE, "%s", p);
}

static int load_from_file(const char *path, const char *guid) {
    FILE *f = fopen(path, "r");
    if (!f) return 0;

    char line[2048];
    int found = 0;
    while (fgets(line, sizeof(line), f)) {
        str_remchar(line, '\n');
        if (strncmp(line, guid, 32) == 0) {
            for (int i = 0; i < REMAP_SLOT_COUNT; i++)
                parse_gcdb_slot(line, i);
            found = 1;
            break;
        }
    }

    fclose(f);
    return found;
}

// Load from the active layout file (retro.txt or modern.txt), fall back to board SDL_MAP.
static void load_current_mapping(void) {
    for (int i = 0; i < REMAP_SLOT_COUNT; i++) {
        snprintf(phys[i], sizeof(phys[0]), EMPTY_SLOT);
    }

    const char *layout_file = remap_layout == 1 ? OPT_PATH "share/info/gamecontrollerdb/modern.txt"
                                                : OPT_PATH "share/info/gamecontrollerdb/retro.txt";
    if (ctrl_guid[0] && load_from_file(layout_file, ctrl_guid)) return;

    char *active = ctrl_is_board ? NULL : SDL_GetGamepadMappingForGUID(SDL_StringToGUID(ctrl_guid));
    const char *line = ctrl_is_board ? device.board.sdl_map : active;

    for (int i = 0; line && line[0] && i < REMAP_SLOT_COUNT; i++)
        parse_gcdb_slot(line, i);

    SDL_free(active);
}

static void build_mapping_line(char *buf) {
    char tmp[4096];
    int n = snprintf(
        tmp, sizeof(tmp), "%s,%s", ctrl_guid[0] ? ctrl_guid : "00000000000000000000000000000000",
        ctrl_name[0] ? ctrl_name : "muOS-Keys"
    );

    for (int i = 0; i < REMAP_SLOT_COUNT; i++) {
        if (phys[i][0] && strcmp(phys[i], EMPTY_SLOT) != 0)
            n += snprintf(tmp + n, sizeof(tmp) - (size_t) n, ",%s:%s", slot_key(i), phys[i]);
    }

    snprintf(tmp + n, sizeof(tmp) - (size_t) n, ",platform:Linux,");
    snprintf(buf, 4096, "%s", tmp);
}

static int focused_slot(void) {
    const int row = list_frame_current_row();
    return row < row_slots ? -1 : row - row_slots;
}

static void refresh_slot_labels(void) {
    char label[PHYS_LABEL_SIZE];
    for (int i = 0; i < REMAP_SLOT_COUNT; i++) {
        phys_to_label(phys[i], label);
        mux_text_set(row_values[row_slots + i], label);
    }
}

static void check_focus(void) {
    const int is_button = focused_slot() >= 0;
    const int is_layout = list_frame_current_row() == row_layout;

    nav_show(nav_btn_lr, is_layout || (list_frame_focused() && device_total > 1));
    nav_show(nav_btn_a, is_button);
    nav_show(nav_btn_x, is_button);
    nav_show(nav_btn_y, is_button);
}

static void apply_layout(const int layout) {
    remap_layout = layout;
    config.settings.remap.layout = (int16_t) layout;
    create_directories(CONF_CONFIG_PATH "settings/remap/layout", 1);
    write_text_to_file_atomic(CONF_CONFIG_PATH "settings/remap/layout", INT, layout);
    mux_input_reload_mappings();

    load_current_mapping();
    refresh_slot_labels();
    mapping_modified = 0;
    check_focus();

    if (row_values[row_layout])
        mux_text_set(
            row_values[row_layout], remap_layout == 1 ? lang.muxremap.layout_modern : lang.muxremap.layout_retro
        );

    footer_reload_glyphs();
}

static void open_device(void) {
    select_device(list_frame_current());

    load_current_mapping();
    refresh_slot_labels();

    mapping_modified = 0;
    check_focus();
}

static void close_remap_module(void) {
    write_text_to_file(MUOS_PDI_LOAD, "w", CHAR, "inputremap");
    mux_input_stop();
}

static void clear_capture_state(void) {
    capture_active = 0;
    capture_target = -1;
    capture_pending_clear = 0;
    SAFE_DELETE(capture_timeout_timer, mux_timer_stop);
}

static void set_capture_countdown_label(void) {
    if (capture_target < 0 || capture_target >= REMAP_SLOT_COUNT) return;

    char label[PHYS_LABEL_SIZE];
    snprintf(label, sizeof(label), "%s (%d)", lang.muxremap.waiting, capture_timeout_seconds);
    mux_text_set(row_values[row_slots + capture_target], label);
}

static void capture_timeout_cb(mux_timer_t *t) {
    capture_timeout_seconds--;

    if (capture_timeout_seconds > 0) {
        set_capture_countdown_label();
        return;
    }

    mux_timer_stop(t);
    capture_timeout_timer = NULL;

    if (capture_target >= 0 && capture_target < REMAP_SLOT_COUNT) {
        char label[PHYS_LABEL_SIZE];
        phys_to_label(phys[capture_target], label);
        mux_text_set(row_values[row_slots + capture_target], label);
    }

    clear_capture_state();
    check_focus();
    play_sound(snd_back);
}

static int find_slot_using_phys(const char *phys_str, const int exclude_slot) {
    for (int i = 0; i < REMAP_SLOT_COUNT; i++) {
        if (i == exclude_slot) continue;
        if (phys[i][0] && strcmp(phys[i], EMPTY_SLOT) != 0 && strcmp(phys[i], phys_str) == 0) return i;
    }
    return -1;
}

static void update_devices(void) {
    if (!list_frame_active()) return;

    const int row = list_frame_current_row();
    const SDL_JoystickID selected = device_total > 0 ? device_ids[list_frame_current()] : MU_JOYSTICK_NONE;

    scan_devices();

    int idx = 0;
    while (idx < device_total && device_ids[idx] != selected)
        idx++;

    const int lost = idx >= device_total;
    if (lost) idx = find_board_index();

    list_frame_replace(device_frames, device_total > 0 ? device_total : 1, idx);

    const int steps = list_frame_steps_to_row(row);
    if (steps > 0) gen_step_movement(steps, +1, 2, 0, 0);

    if (lost) {
        clear_capture_state();
        open_device();
    }

    check_focus();
}

static int from_selected_device(const SDL_JoystickID id) {
    return device_total == 0 || id == device_ids[list_frame_current()];
}

static void raw_event_capture(const SDL_Event *ev) {
    if (ev->type == SDL_EVENT_JOYSTICK_ADDED || ev->type == SDL_EVENT_JOYSTICK_REMOVED) {
        update_devices();
        return;
    }

    if (capture_pending_clear) {
        clear_capture_state();
        return;
    }

    if (!capture_active || capture_target < 0) return;

    char phys_str[32] = "";

    switch (ev->type) {
        case SDL_EVENT_JOYSTICK_BUTTON_DOWN:
            if (!from_selected_device(ev->jbutton.which)) return;
            snprintf(phys_str, sizeof(phys_str), "b%d", ev->jbutton.button);
            break;
        case SDL_EVENT_JOYSTICK_HAT_MOTION:
            if (ev->jhat.value == SDL_HAT_CENTERED || !from_selected_device(ev->jhat.which)) return;
            snprintf(phys_str, sizeof(phys_str), "h%d.%d", ev->jhat.hat, ev->jhat.value);
            break;
        case SDL_EVENT_JOYSTICK_AXIS_MOTION: {
            if (!from_selected_device(ev->jaxis.which)) return;
            const int16_t val = ev->jaxis.value;
            if (val < -AXIS_CAPTURE_THRESHOLD || val > AXIS_CAPTURE_THRESHOLD) {
                const int axis = ev->jaxis.axis;
                if (slot_defs[capture_target].is_axis) {
                    snprintf(phys_str, sizeof(phys_str), "a%d", axis);
                } else {
                    snprintf(phys_str, sizeof(phys_str), "%sa%d", val > 0 ? "+" : "-", axis);
                }
            }
            break;
        }
        default:
            return;
    }

    if (phys_str[0] == '\0') return;

    if (find_slot_using_phys(phys_str, capture_target) >= 0) {
        play_sound(snd_error);
        toast_message(lang.muxremap.already_used, tst_wait_m);

        capture_timeout_seconds = CAPTURE_TIMEOUT_SECONDS;
        set_capture_countdown_label();
        return;
    }

    snprintf(phys[capture_target], sizeof(phys[0]), "%s", phys_str);
    char label[PHYS_LABEL_SIZE];
    phys_to_label(phys[capture_target], label);
    mux_text_set(row_values[row_slots + capture_target], label);

    mapping_modified = 1;
    capture_pending_clear = 1;
    SAFE_DELETE(capture_timeout_timer, mux_timer_stop);

    check_focus();
}

// This is a fallback catch... So DPAD and A+B must never all be capable of ending up unmapped,
// or the whole frontend becomes unusable with no way back into the remapper to fix it. If one of
// these was cleared, first try to fail safe back to the boards own default physical input for it,
// but only if that physical control has not been intentionally reassigned to something else.
// Anything that still can't be resolved blocks it entirely upon save and quit...
static int validate_and_backfill_mapping(void) {
    static const char *const critical_keys[] = {"dpup", "dpdown", "dpleft", "dpright", "a", "b"};

    int recovered = 0;
    int missing = 0;

    for (size_t k = 0; k < A_SIZE(critical_keys); k++) {
        const int idx = slot_index_for_key(critical_keys[k]);
        if (idx < 0 || (phys[idx][0] && strcmp(phys[idx], EMPTY_SLOT) != 0)) continue;

        char fallback[32];
        if (get_board_default_phys(idx, fallback) && find_slot_using_phys(fallback, idx) < 0) {
            snprintf(phys[idx], sizeof(phys[0]), "%s", fallback);
            recovered = 1;
        } else {
            missing = 1;
        }
    }

    if (recovered) refresh_slot_labels();

    return !missing;
}

static int do_save(void) {
    if (!validate_and_backfill_mapping()) {
        play_sound(snd_error);
        toast_message(lang.muxremap.core_missing, tst_wait_l);
        return 0;
    }

    char mapping[4096];
    build_mapping_line(mapping);

    const char *target = remap_layout == 1 ? "modern" : "retro";
    const char *args[] = {OPT_PATH "script/mux/sdl_remap.sh", target, mapping, NULL};
    run_exec(args, A_SIZE(args), 0, 1, NULL, NULL);

    mux_input_reload_mappings();
    return 1;
}

static void leave(const int save) {
    if (save && mapping_modified && !do_save()) return;
    if (!save) apply_layout(entry_layout);

    close_remap_module();
}

static void switch_layout(const int save) {
    if (save && mapping_modified) {
        if (!do_save()) return;
        entry_layout = remap_layout;
    }

    apply_layout(1 - remap_layout);
}

static void cycle_layout(void) {
    if (ask_unsaved(mapping_modified, NULL, switch_layout)) return;

    play_sound(snd_navigate);
    switch_layout(1);
}

static void switch_device(const int save) {
    if (save && mapping_modified && !do_save()) return;
    if (list_frame_move(device_step)) open_device();
}

static void cycle_device(const int step) {
    if (msgbox_active || capture_active || device_total < 2) return;

    device_step = step;
    if (ask_unsaved(mapping_modified, NULL, switch_device)) return;

    play_sound(snd_option);
    switch_device(1);
}

static void handle_a(void) {
    if (hold_call) return;

    if (capture_active) return;

    if (list_frame_focused()) {
        cycle_device(+1);
        return;
    }

    if (list_frame_current_row() == row_layout) {
        cycle_layout();
        return;
    }

    const int slot = focused_slot();
    if (slot < 0) return;

    capture_target = slot;
    capture_active = 1;
    capture_timeout_seconds = CAPTURE_TIMEOUT_SECONDS;
    capture_timeout_timer = mux_timer_new(CAPTURE_TIMEOUT_TICK_MS, capture_timeout_cb, NULL);

    set_capture_countdown_label();
    play_sound(snd_confirm);
}

static void handle_b(void) {
    if (hold_call || capture_active) return;

    if (msgbox_active) {
        handle_msgbox_dismiss();
        return;
    }

    leave_settings(mapping_modified, leave);
}

static void handle_x(void) {
    if (hold_call || capture_active) return;

    const int slot = focused_slot();
    if (slot < 0) return;

    play_sound(snd_info_close);

    snprintf(phys[slot], sizeof(phys[0]), EMPTY_SLOT);
    mux_text_set(row_values[row_slots + slot], phys[slot]);
    mapping_modified = 1;

    check_focus();
}

static void handle_y(void) {
    if (hold_call || capture_active) return;

    play_sound(snd_info_close);

    load_current_mapping();
    refresh_slot_labels();
    mapping_modified = 0;

    check_focus();
}

static void change_value(const int step) {
    if (capture_active) return;

    if (list_frame_focused()) {
        cycle_device(step);
    } else if (list_frame_current_row() == row_layout) {
        cycle_layout();
    }
}

static void handle_dpad_left(void) {
    change_value(-1);
}

static void handle_dpad_right(void) {
    change_value(+1);
}

static void handle_dpad_up(void) {
    if (capture_active) return;

    handle_list_nav_up();
    check_focus();
}

static void handle_dpad_down(void) {
    if (capture_active) return;

    handle_list_nav_down();
    check_focus();
}

static void handle_dpad_up_hold(void) {
    handle_list_nav_up_hold();
    check_focus();
}

static void handle_dpad_down_hold(void) {
    handle_list_nav_down_hold();
    check_focus();
}

static void handle_frame_prev(void) {
    cycle_device(-1);
}

static void handle_frame_next(void) {
    cycle_device(+1);
}

static void add_row(const int row, const char *label, const char *value, const char *glyph) {
    row_panels[row] = mux_box_new(ui_pnl_content);
    apply_theme_list_panel(row_panels[row]);

    row_labels[row] = mux_text_new(row_panels[row]);
    apply_theme_option_item_label(&theme, row_labels[row], label, 1);

    row_values[row] = mux_text_new(row_panels[row]);
    apply_theme_list_value(&theme, row_values[row], value);

    row_glyphs[row] = mux_image_new(row_panels[row]);
    apply_theme_list_glyph(&theme, row_glyphs[row], mux_module, glyph);
}

static void init_navigation_group(void) {
    reset_ui_groups();

    add_row(
        row_layout, lang.muxremap.layout_label,
        remap_layout == 1 ? lang.muxremap.layout_modern : lang.muxremap.layout_retro, "layout"
    );

    for (int i = 0; i < REMAP_SLOT_COUNT; i++) {
        char value[PHYS_LABEL_SIZE];
        phys_to_label(phys[i], value);
        add_row(row_slots + i, slot_defs[i].label, value, "input");
    }

    list_frame_init(
        &theme, ui_pnl_content, device_frames, device_total > 0 ? device_total : 1, row_panels, row_labels, row_glyphs,
        row_values, row_count
    );
    list_frame_replace(device_frames, device_total > 0 ? device_total : 1, find_board_index());

    gen_step_movement(0, +1, 2, 0, 1);
    check_focus();
}

static void init_elements(void) {
    header_and_footer_setup();

    setup_nav((struct nav_bar[]) {{nav_btn_a, lang.generic.select},
                                  {nav_btn_b, lang.generic.back},
                                  {nav_btn_x, lang.generic.clear},
                                  {nav_btn_y, lang.generic.reset},
                                  {nav_btn_lr, lang.generic.change},
                                  {0}});

    mux_text_set(ui_lbl_screen_message, "");

    overlay_display();
}

int muxremap_main(void) {
    init_module(__func__);
    init_theme(1, 1);

    remap_layout = config.settings.remap.layout == 1 ? 1 : 0;
    entry_layout = remap_layout;
    mapping_modified = 0;
    capture_active = 0;
    capture_target = -1;
    capture_pending_clear = 0;

    init_ui_common_screen(&theme, &device, &lang, lang.muxtweakgen.inputremap);

    SDL_SetGamepadEventsEnabled(true);
    SDL_SetJoystickEventsEnabled(true);
    SDL_PumpEvents();
    SDL_UpdateJoysticks();

    scan_devices();
    select_device(find_board_index());
    load_current_mapping();

    init_elements();

    mux_set_data(ui_screen, mux_module);
    mux_text_set(ui_lbl_datetime, get_datetime());

    load_wallpaper(ui_screen, NULL, ui_img_wall, wall_general);

    init_fonts();
    init_navigation_group();

    init_timer(ui_gen_refresh_task, NULL);

    mux_input_options input_opts = {
        .swap_axis = theme.misc.navigation_type == 1,
        .press_handler =
            {
                [mux_input_a] = handle_a,
                [mux_input_b] = handle_b,
                [mux_input_x] = handle_x,
                [mux_input_y] = handle_y,
                [mux_input_dpad_left] = handle_dpad_left,
                [mux_input_dpad_right] = handle_dpad_right,
                [mux_input_dpad_up] = handle_dpad_up,
                [mux_input_dpad_down] = handle_dpad_down,
                [mux_input_l1] = handle_frame_prev,
                [mux_input_r1] = handle_frame_next,
            },
        .hold_handler =
            {
                [mux_input_dpad_up] = handle_dpad_up_hold,
                [mux_input_dpad_down] = handle_dpad_down_hold,
                [mux_input_l1] = handle_frame_prev,
                [mux_input_r1] = handle_frame_next,
            },
        .raw_event_handler = raw_event_capture,
    };

    list_nav_set_callbacks(list_nav_cb_prev_nowrap, list_nav_cb_next_nowrap);
    init_input(&input_opts, 1);
    orientation_introduce(mux_module, lang.muxtweakgen.inputremap, lang.muxremap.overview);

    mux_input_task(&input_opts);

    return 0;
}
