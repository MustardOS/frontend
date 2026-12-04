#include "muxshare.h"
#include <common/ui/orientation.h>
#include <common/ui/empty_state.h>
#include <common/storage/fileio.h>

static int wired_network(void) {
    return strcasecmp(device.network.type, "ethernet") == 0;
}

static void show_help(void) {
    show_info_box(lang.muxconnect.network, wired_network() ? lang.muxnetwork.wired_help : lang.muxnetwork.help, 0);
}

// Some of the older network scripts are going to cause issues, so we'll
// check for both the 'ssid' and the 'priority' lines and move them into
// the migration directory so people do not lose their network data!
static void migrate_incompatible_profiles(void) {
    const char *dirs[] = {STORAGE_NETWORK};
    const char *exts[] = {".ini"};

    char **files = NULL;
    size_t file_count = 0;

    if (scan_directory_list(dirs, exts, &files, A_SIZE(dirs), A_SIZE(exts), &file_count) < 0) return;

    for (size_t i = 0; i < file_count; ++i) {
        const char *profile_file = files[i];

        mini_t *net = mini_try_load(profile_file);

        const char *ssid = mini_get_string(net, "network", "ssid", "");
        const int no_ssid = !ssid || !*ssid;

        int priority_err = MINI_OK;
        mini_get_int_ex(net, "network", "priority", 5, &priority_err);
        const int no_priority = priority_err == MINI_VALUE_NOT_FOUND || priority_err == MINI_GROUP_NOT_FOUND;

        mini_free(net);

        if (!no_ssid && !no_priority) continue;

        mkdir(STORAGE_NETWORK "/migrate", 0755);

        const char *base_name = strrchr(profile_file, '/');
        base_name = base_name ? base_name + 1 : profile_file;

        char dest_file[MAX_BUFFER_SIZE];
        snprintf(dest_file, sizeof(dest_file), STORAGE_NETWORK "/migrate/%s", base_name);

        if (file_rename(profile_file, dest_file) == 0) {
            LOG_WARN(mux_module, "Migrated incompatible network profile '%s'", base_name);
        }
    }

    free_array(files, file_count);
}

static int find_connected_profile(char *buf) {
    buf[0] = '\0';

    char ssid[MAX_BUFFER_SIZE];
    if (!read_connected_ssid(ssid)) return 0;

    const char *dirs[] = {STORAGE_NETWORK};
    const char *exts[] = {".ini"};

    char **files = NULL;
    size_t file_count = 0;

    if (scan_directory_list(dirs, exts, &files, A_SIZE(dirs), A_SIZE(exts), &file_count) < 0) return 0;

    int found = 0;

    for (size_t i = 0; i < file_count; ++i) {
        const char *base_filename = files[i];

        char *base_dir = strip_dir(base_filename);
        char *stripped_name = str_replace(base_filename, base_dir, "");
        free(base_dir);

        char profile_name[MAX_BUFFER_SIZE];
        snprintf(profile_name, sizeof(profile_name), "%s", stripped_name ? str_remchar(stripped_name, '/') : "");
        free(stripped_name);

        char *profile_no_ext = strip_ext(profile_name);
        char profile_store[MAX_BUFFER_SIZE];
        snprintf(profile_store, sizeof(profile_store), "%s", profile_no_ext);
        free(profile_no_ext);

        if (profile_matches_connected_ssid(profile_store, ssid)) {
            snprintf(buf, MAX_BUFFER_SIZE, "%s", profile_store);
            found = 1;
            break;
        }
    }

    free_array(files, file_count);
    return found;
}

// Formats the profile status line...
//   Auto, connected     -> "Connected - Auto (3)"
//   Auto, not connected -> "Auto (3)"
//   Manual, connected   -> "Connected - Manual"
//   Manual              -> "Manual"
static void format_profile_status(char *buf, const int autoconnect, const int priority, const int connected) {
    char base[MAX_BUFFER_SIZE];

    if (autoconnect) {
        snprintf(base, sizeof(base), "%s (%d)", lang.muxnetwork.autom, priority);
    } else {
        snprintf(base, sizeof(base), "%s", lang.muxnetwork.manual);
    }

    if (connected) {
        snprintf(buf, MAX_BUFFER_SIZE, "%s - %s", lang.muxnetwork.connected, base);
    } else {
        snprintf(buf, MAX_BUFFER_SIZE, "%s", base);
    }
}

static const char *get_profile_status(const char *profile_name, const char *active_profile) {
    static char profile_file[MAX_BUFFER_SIZE];
    static char status_buf[MAX_BUFFER_SIZE];

    snprintf(profile_file, sizeof(profile_file), STORAGE_NETWORK "/%s.ini", profile_name);

    mini_t *net = mini_try_load(profile_file);

    const int autoconnect = (int) mini_get_int(net, "network", "autoconnect", 1);
    int priority = (int) mini_get_int(net, "network", "priority", 5);

    mini_free(net);

    if (priority < 1) priority = 1;
    if (priority > 9) priority = 9;

    const int connected = *active_profile && strcmp(profile_name, active_profile) == 0;
    format_profile_status(status_buf, autoconnect, priority, connected);

    return status_buf;
}

static void read_active_profile(char *buf) {
    buf[0] = '\0';

    char state[MAX_BUFFER_SIZE];
    if (read_wpa_status_value("wpa_state", state)) {
        if (strcmp(state, "COMPLETED") == 0) {
            if (find_connected_profile(buf)) write_text_to_file_atomic(CONF_CONFIG_PATH "network/active", CHAR, buf);
            return;
        }

        // Only a settled disconnect clears the active profile
        if (strcmp(state, "DISCONNECTED") == 0 || strcmp(state, "INACTIVE") == 0
            || strcmp(state, "INTERFACE_DISABLED") == 0) {
            write_text_to_file_atomic(CONF_CONFIG_PATH "network/active", CHAR, "");
            return;
        }
    }

    char *active = read_line_char_from(CONF_CONFIG_PATH "network/active", 1);
    if (active && *active) {
        snprintf(buf, MAX_BUFFER_SIZE, "%s", active);
        net_trim(buf);
    }
    free(active);
}

typedef struct {
    char name[MAX_BUFFER_SIZE];
    int priority;
    int autoconnect;
} profile_entry;

static int profile_entry_compare(const void *a, const void *b) {
    const profile_entry *pa = a;
    const profile_entry *pb = b;

    // Manual profiles always sort below Auto ones (autoconnect 1 before 0)
    if (pa->autoconnect != pb->autoconnect) return pb->autoconnect - pa->autoconnect;

    // Auto: by priority then name. Manual: priority is meaningless, so by name only.
    if (pa->autoconnect && pa->priority != pb->priority) return pa->priority - pb->priority;

    return strcasecmp(pa->name, pb->name);
}

static void populate_wired_connection(void) {
    char value[MAX_BUFFER_SIZE];
    if (!get_network_ipv4_address(value, sizeof(value)) || !*value) {
        snprintf(value, sizeof(value), "%s", lang.generic.not_connected);
    }

    ui_count_static++;

    lv_obj_t *panel = lv_obj_create(ui_pnl_content);
    apply_theme_list_panel(panel);
    set_owned_user_data(panel, strdup("__wired__"));

    lv_obj_t *label = lv_label_create(panel);
    apply_theme_option_item_label(&theme, label, lang.muxnetwork.wired, 1);

    lv_obj_t *status = lv_label_create(panel);
    apply_theme_list_value(&theme, status, value);

    lv_obj_t *glyph = lv_img_create(panel);
    apply_theme_list_glyph(&theme, glyph, mux_module, "ethernet");

    lv_group_add_obj(ui_group, label);
    lv_group_add_obj(ui_group_value, status);
    lv_group_add_obj(ui_group_glyph, glyph);
    lv_group_add_obj(ui_group_panel, panel);

    lv_obj_update_layout(ui_pnl_content);
}

static void populate_profile_list(void) {
    if (wired_network()) {
        populate_wired_connection();
        return;
    }

    const char *dirs[] = {STORAGE_NETWORK};
    const char *exts[] = {".ini"};

    char **files = NULL;
    size_t file_count = 0;

    if (scan_directory_list(dirs, exts, &files, A_SIZE(dirs), A_SIZE(exts), &file_count) < 0) {
        LOG_ERROR(mux_module, "%s", lang.system.fail_allocate_mem);
        return;
    }

    if (file_count == 0) {
        free_array(files, file_count);
        return;
    }

    profile_entry *entries = malloc(file_count * sizeof(profile_entry));
    if (!entries) {
        LOG_ERROR(mux_module, "%s", lang.system.fail_allocate_mem);
        free_array(files, file_count);
        return;
    }

    for (size_t i = 0; i < file_count; ++i) {
        const char *base_filename = files[i];

        char *base_dir = strip_dir(base_filename);
        char *stripped_name = str_replace(base_filename, base_dir, "");
        free(base_dir);

        char profile_name[MAX_BUFFER_SIZE];
        snprintf(profile_name, sizeof(profile_name), "%s", stripped_name ? str_remchar(stripped_name, '/') : "");
        free(stripped_name);

        char *profile_no_ext = strip_ext(profile_name);
        snprintf(entries[i].name, sizeof(entries[i].name), "%s", profile_no_ext);
        free(profile_no_ext);

        char profile_file[MAX_BUFFER_SIZE];
        snprintf(profile_file, sizeof(profile_file), STORAGE_NETWORK "/%s.ini", entries[i].name);

        mini_t *net = mini_try_load(profile_file);
        int pri = (int) mini_get_int(net, "network", "priority", 5);
        entries[i].autoconnect = (int) mini_get_int(net, "network", "autoconnect", 1);
        mini_free(net);

        if (pri < 0) pri = 0;
        if (pri > 9) pri = 9;
        entries[i].priority = pri;
    }

    free_array(files, file_count);

    qsort(entries, file_count, sizeof(profile_entry), profile_entry_compare);

    char active_profile[MAX_BUFFER_SIZE];
    read_active_profile(active_profile);

    for (size_t i = 0; i < file_count; ++i) {
        const char *profile_store = entries[i].name;
        const char *status = get_profile_status(profile_store, active_profile);

        ui_count_static++;

        lv_obj_t *ui_pnl_profile = lv_obj_create(ui_pnl_content);
        apply_theme_list_panel(ui_pnl_profile);
        set_owned_user_data(ui_pnl_profile, strdup(profile_store));

        lv_obj_t *ui_lbl_profile = lv_label_create(ui_pnl_profile);
        apply_theme_option_item_label(&theme, ui_lbl_profile, profile_store, 1);

        lv_obj_t *ui_lbl_profile_status = lv_label_create(ui_pnl_profile);
        apply_theme_list_value(&theme, ui_lbl_profile_status, status);

        lv_obj_t *ui_ico_profile = lv_img_create(ui_pnl_profile);
        apply_theme_list_glyph(&theme, ui_ico_profile, mux_module, "profile");

        lv_group_add_obj(ui_group, ui_lbl_profile);
        lv_group_add_obj(ui_group_value, ui_lbl_profile_status);
        lv_group_add_obj(ui_group_glyph, ui_ico_profile);
        lv_group_add_obj(ui_group_panel, ui_pnl_profile);
    }

    if (ui_count_static > 0) lv_obj_update_layout(ui_pnl_content);
    free(entries);
}

static void handle_a(void) {
    if (hold_call) return;

    if (msgbox_active || !ui_count_static) return;

    lv_obj_t *panel = lv_group_get_focused(ui_group_panel);
    if (!panel) return;

    const char *profile_name = lv_obj_get_user_data(panel);
    if (!profile_name) return;

    play_sound(snd_confirm);
    write_text_to_file_atomic(CONF_CONFIG_PATH "network/profile_name", CHAR, profile_name);

    load_mux("network");
    mux_input_stop();
}

static void handle_b(void) {
    if (hold_call) return;

    if (msgbox_active) {
        handle_msgbox_dismiss();
        return;
    }

    play_sound(snd_back);
    mux_input_stop();
}

static void handle_x(void) {
    if (orientation_handle_skip()) return;

    if (wired_network() || msgbox_active || hold_call) return;

    play_sound(snd_confirm);
    load_mux("net_scan");
    mux_input_stop();
}

static void handle_y(void) {
    if (wired_network() || msgbox_active || hold_call) return;

    play_sound(snd_confirm);

    write_text_to_file_atomic(CONF_CONFIG_PATH "network/ssid", CHAR, "");
    write_text_to_file_atomic(CONF_CONFIG_PATH "network/ssid_wpa", CHAR, "");
    write_text_to_file_atomic(CONF_CONFIG_PATH "network/pass", CHAR, "");
    write_text_to_file_atomic(CONF_CONFIG_PATH "network/type", INT, 0);
    write_text_to_file_atomic(CONF_CONFIG_PATH "network/address", CHAR, "");
    write_text_to_file_atomic(CONF_CONFIG_PATH "network/subnet", CHAR, "");
    write_text_to_file_atomic(CONF_CONFIG_PATH "network/gateway", CHAR, "");
    write_text_to_file_atomic(CONF_CONFIG_PATH "network/dns", CHAR, "");
    write_text_to_file_atomic(CONF_CONFIG_PATH "network/profile_name", CHAR, "");

    load_mux("network");
    mux_input_stop();
}

static void toggle_focused_autoconnect(void) {
    if (wired_network() || msgbox_active || !ui_count_static || hold_call) return;

    lv_obj_t *panel = lv_group_get_focused(ui_group_panel);
    if (!panel) return;

    const char *profile_name = lv_obj_get_user_data(panel);
    if (!profile_name) return;

    char profile_file[MAX_BUFFER_SIZE];
    snprintf(profile_file, sizeof(profile_file), STORAGE_NETWORK "/%s.ini", profile_name);

    mini_t *net = mini_try_load(profile_file);

    const int autoconnect = !(int) mini_get_int(net, "network", "autoconnect", 1);
    int priority = (int) mini_get_int(net, "network", "priority", 5);

    mini_set_int(net, "network", "autoconnect", autoconnect);
    const int save_result = mini_save(net, MINI_FLAGS_SKIP_EMPTY_GROUPS);
    mini_free(net);

    if (save_result != MINI_OK) {
        LOG_ERROR(
            mux_module, "Failed to change automatic connection for profile '%s' (mini error %d)", profile_name,
            save_result
        );
        play_sound(snd_error);
        toast_message(lang.generic.save_fail, tst_wait_m);
        return;
    }

    play_sound(snd_option);

    lv_obj_t *val = lv_group_get_focused(ui_group_value);
    if (!val) return;

    if (priority < 1) priority = 1;
    if (priority > 9) priority = 9;

    char active_profile[MAX_BUFFER_SIZE];
    read_active_profile(active_profile);

    char status[MAX_BUFFER_SIZE];
    const int connected = *active_profile && strcmp(profile_name, active_profile) == 0;
    format_profile_status(status, autoconnect, priority, connected);

    lv_label_set_text(val, status);
}

static void handle_option_prev(void) {
    toggle_focused_autoconnect();
}

static void handle_option_next(void) {
    toggle_focused_autoconnect();
}

static void handle_dpad_up_hold(void) {
    handle_list_nav_up_hold();
}

static void handle_dpad_down_hold(void) {
    handle_list_nav_down_hold();
}

static void handle_help(void) {
    if (msgbox_active || progress_onscreen != -1 || !ui_count_static || hold_call) return;

    play_sound(snd_info_open);
    show_help();
}

static void init_navigation_group(void) {
    reset_ui_groups();

    migrate_incompatible_profiles();
    populate_profile_list();

    if (ui_count_static > 0) {
        int target = 0;
        char *saved_name = read_line_char_from(CONF_CONFIG_PATH "network/profile_name", 1);
        if (saved_name && *saved_name) {
            net_trim(saved_name);

            const uint32_t count = lv_obj_get_child_cnt(ui_pnl_content);
            for (uint32_t i = 0; i < count; i++) {
                lv_obj_t *child = lv_obj_get_child(ui_pnl_content, (int32_t) i);
                const char *data = lv_obj_get_user_data(child);
                if (data && strcmp(data, saved_name) == 0) {
                    target = (int) i;
                    break;
                }
            }
        }
        free(saved_name);

        gen_step_movement(target, +1, 2, 0, 1);
    }
}

static void init_elements(void) {
    header_and_footer_setup();

    setup_nav((struct nav_bar[]) {{ui_lbl_nav_lr_glyph, "", 1},
                                  {ui_lbl_nav_lr, lang.generic.change, 1},
                                  {ui_lbl_nav_a_glyph, "", 1},
                                  {ui_lbl_nav_a, lang.generic.select, 1},
                                  {ui_lbl_nav_b_glyph, "", 0},
                                  {ui_lbl_nav_b, lang.generic.back, 0},
                                  {ui_lbl_nav_x_glyph, "", 0},
                                  {ui_lbl_nav_x, lang.generic.scan, 0},
                                  {ui_lbl_nav_y_glyph, "", 0},
                                  {ui_lbl_nav_y, lang.generic.new, 0},
                                  {NULL, NULL, 0}});

    if (wired_network()) {
        lv_obj_add_flag(ui_lbl_nav_lr, MU_OBJ_FLAG_HIDE_FLOAT);
        lv_obj_add_flag(ui_lbl_nav_lr_glyph, MU_OBJ_FLAG_HIDE_FLOAT);
        lv_obj_add_flag(ui_lbl_nav_x, MU_OBJ_FLAG_HIDE_FLOAT);
        lv_obj_add_flag(ui_lbl_nav_x_glyph, MU_OBJ_FLAG_HIDE_FLOAT);
        lv_obj_add_flag(ui_lbl_nav_y, MU_OBJ_FLAG_HIDE_FLOAT);
        lv_obj_add_flag(ui_lbl_nav_y_glyph, MU_OBJ_FLAG_HIDE_FLOAT);
    }

    overlay_display();
}

int muxnetwork_main(void) {
    init_module(__func__);
    init_theme(1, 1);

    init_ui_common_screen(&theme, &device, &lang, lang.muxconnect.network);

    lv_obj_set_user_data(ui_screen, mux_module);
    lv_label_set_text(ui_lbl_datetime, get_datetime());

    load_wallpaper(ui_screen, NULL, ui_img_wall, wall_general);

    init_fonts();
    init_navigation_group();
    init_elements();

    if (!wired_network() && ui_count_static == 0)
        empty_state_show_action(lang.muxnetwork.none, lang.muxnetwork.none_hint, "x", lang.generic.scan);

    init_timer(ui_gen_refresh_task, NULL);

    mux_input_options input_opts = {
        .swap_axis = theme.misc.navigation_type == 1,
        .press_handler =
            {
                [mux_input_a] = handle_a,
                [mux_input_b] = handle_b,
                [mux_input_x] = handle_x,
                [mux_input_y] = handle_y,
                [mux_input_dpad_left] = handle_option_prev,
                [mux_input_dpad_right] = handle_option_next,
                [mux_input_dpad_up] = handle_list_nav_up,
                [mux_input_dpad_down] = handle_list_nav_down,
                [mux_input_l1] = handle_list_nav_page_up,
                [mux_input_r1] = handle_list_nav_page_down,
            },
        .release_handler =
            {
                [mux_input_menu] = handle_help,
            },
        .hold_handler = {
            [mux_input_dpad_left] = handle_option_prev,
            [mux_input_dpad_right] = handle_option_next,
            [mux_input_dpad_up] = handle_dpad_up_hold,
            [mux_input_dpad_down] = handle_dpad_down_hold,
            [mux_input_l1] = handle_list_nav_page_up,
            [mux_input_r1] = handle_list_nav_page_down,
        },
    };

    list_nav_set_callbacks(list_nav_cb_prev, list_nav_cb_next);
    init_input(&input_opts, 1);

    orientation_introduce(
        mux_module, lang.muxconnect.network, wired_network() ? lang.muxnetwork.wired_help : lang.muxnetwork.overview
    );

    mux_input_task(&input_opts);

    return 0;
}
