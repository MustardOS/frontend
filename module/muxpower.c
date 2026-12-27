#include "muxshare.h"
#include <common/platform/cpu_profile.h>
#include <common/ui/orientation.h>
#include <common/saver/type.h>
#include "ui/ui_muxpower.h"

static mux_dialogue wr_dlg;

static mux_dialogue sleep_dlg;

static mux_dialogue sleep_mode_dlg;

static int options_pending;

static int sleep_mode_warn_pending;

#define SLEEP_MODE_USERSPACE 1

#define POWER(NAME, UDATA) 1,
enum { ui_count_dynamic = E_SIZE(POWER_ELEMENTS) };
#undef POWER

#define POWER(NAME, UDATA) static int NAME##_original;
POWER_ELEMENTS
#undef POWER

static int any_power_modified(void) {
#define POWER(NAME, UDATA)                                                                                             \
    if (mux_option_get(ui_dro_##NAME##_power) != NAME##_original) return 1;
    POWER_ELEMENTS
#undef POWER
    return 0;
}

#define SHUTDOWN_COUNT 11
static const int shutdown_values[] = {-2, -1, 2, 10, 30, 60, 120, 300, 600, 900, 1800};

#define IDLE_COUNT 9
static const int idle_values[] = {0, 10, 30, 60, 120, 300, 600, 900, 1800};

#define SAVER_SPEED_COUNT 4
enum saver_speed {
    saver_speed_crawl = 30,
    saver_speed_cruise = 90,
    saver_speed_fast = 150,
    saver_speed_turbo = 300,
    saver_speed_ludicrous = 600
};

static const int saver_speed_values[SAVER_SPEED_COUNT] = {
    saver_speed_crawl, saver_speed_cruise, saver_speed_fast, saver_speed_turbo
};

static const int saver_type_values[saver_type_count] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20,
};

static char *gov_values[cpu_profile_count] = {
    "automatic", "powersave", "efficient", "balanced", "responsive", "turbo", "extreme",
};

static void show_help(void) {
    const struct help_msg help_messages[] = {
#define POWER(NAME, UDATA) {UDATA, lang.muxpower.help.NAME},
        POWER_ELEMENTS
#undef POWER
    };

    gen_help(current_item_index, help_messages, A_SIZE(help_messages), ui_group, items);
}

static void init_dropdown_settings(void) {
#define POWER(NAME, UDATA) NAME##_original = mux_option_get(ui_dro_##NAME##_power);
    POWER_ELEMENTS
#undef POWER

    battery_original = pct_to_int(mux_option_get(ui_dro_battery_power), 0, 100);
}

static void set_saver(void) {
    const uint16_t cnt = mux_option_get_count(ui_dro_saver_speed_power);
    if (cnt <= SAVER_SPEED_COUNT) mux_option_add(ui_dro_saver_speed_power, lang.generic.ludicrous);

    mux_option_set(ui_dro_saver_speed_power, SAVER_SPEED_COUNT);
    play_sound(snd_muos);

    toast_message("\x54\x68\x65\x79\x27\x76\x65\x20\x67\x6F\x6E\x65\x20\x70\x6C\x61\x69\x64\x2E\x2E\x2E", tst_wait_s);

    refresh_screen(ui_screen, 1);
}

static int get_selected_saver_type(void) {
    return map_drop_down_to_value(
        mux_option_get(ui_dro_saver_type_power), saver_type_values, saver_type_count, saver_type_dvd
    );
}

static int get_selected_saver_speed(void) {
    const uint16_t selected = mux_option_get(ui_dro_saver_speed_power);

    if (selected == SAVER_SPEED_COUNT) return saver_speed_ludicrous;
    return map_drop_down_to_value(selected, saver_speed_values, SAVER_SPEED_COUNT, saver_speed_crawl);
}

static int is_saver_preview_item(const mux_item_t *e_focused) {
    return e_focused == ui_dro_saver_type_power || e_focused == ui_dro_saver_speed_power;
}

static int saver_type_enabled(void) {
    return get_selected_saver_type() != saver_type_disabled;
}

static int saver_speed_enabled(void) {
    const int type = get_selected_saver_type();
    return type != saver_type_disabled && type != saver_type_blank;
}

static int saver_preview_focus_active(void) {
    const mux_item_t *focused = mux_get_focused(ui_group);

    return saver_type_enabled() && (focused == ui_lbl_saver_type_power || focused == ui_lbl_saver_speed_power);
}

static int saver_options_focus(void) {
    return saver_speed_enabled() && mux_get_focused(ui_group) == ui_lbl_saver_type_power;
}

static void open_saver_options(void) {
    write_text_to_file(SAVER_OPTIONS_TYPE, "w", INT, get_selected_saver_type());
    load_mux("saver");
    mux_input_stop();
}

static void check_focus(void) {
    if (saver_speed_enabled()) {
        SHOW_OPTION_ITEM(power, saver_speed);
    } else {
        HIDE_OPTION_ITEM(power, saver_speed);
    }

    nav_show(nav_btn_x, saver_preview_focus_active());

    nav_show(nav_btn_y, saver_options_focus());
}

static void restore_power_options(void) {
    mux_item_t *ui_dro_idle[2] = {ui_dro_idle_display_power, ui_dro_idle_sleep_power};
    int16_t *config_values[2] = {&config.settings.power.idle.display, &config.settings.power.idle.sleep};

    map_drop_down_to_index(ui_dro_shutdown_power, config.settings.power.shutdown, shutdown_values, SHUTDOWN_COUNT, 0);
    mux_option_set(ui_dro_sleep_mode_power, config.settings.power.sleep_mode);

    mux_option_set(ui_dro_battery_power, int_to_pct(config.settings.power.low_battery, 0, 100));
    mux_option_set(ui_dro_idle_mute_power, config.settings.power.idle.mute);
    mux_option_set(ui_dro_gov_idle_power, cpu_profile_from_name(config.settings.power.gov.idle));
    mux_option_set(ui_dro_gov_default_power, cpu_profile_from_name(config.settings.power.gov.dflt));

    if (config.settings.power.saver_speed == saver_speed_ludicrous) {
        const uint16_t cnt = mux_option_get_count(ui_dro_saver_speed_power); // heh...
        if (cnt <= SAVER_SPEED_COUNT) mux_option_add(ui_dro_saver_speed_power, lang.generic.ludicrous);
        mux_option_set(ui_dro_saver_speed_power, SAVER_SPEED_COUNT);
    } else {
        map_drop_down_to_index(
            ui_dro_saver_speed_power, config.settings.power.saver_speed, saver_speed_values, SAVER_SPEED_COUNT, 0
        );
    }

    map_drop_down_to_index(
        ui_dro_saver_type_power, config.settings.power.saver_type, saver_type_values, saver_type_count, saver_type_dvd
    );

    for (int i = 0; i < 2; i++) {
        int is_custom = 1;
        for (size_t j = 0; j < A_SIZE(idle_values); j++) {
            if (*config_values[i] == idle_values[j]) {
                is_custom = 0;
                break;
            }
        }

        if (is_custom) {
            mux_option_clear(ui_dro_idle[i]);
            mux_option_insert(ui_dro_idle[i], lang.generic.user_defined, 0);
        } else {
            map_drop_down_to_index(ui_dro_idle[i], *config_values[i], idle_values, IDLE_COUNT + 1, 0);
        }
    }

    check_focus();
}

static void open_sleep_mode_warning(void) {
    dialogue_init_accept(
        &sleep_mode_dlg, &theme, ui_screen, lang.muxpower.sleep.warn_title, lang.muxpower.sleep_mode.warn_desc,
        lang.generic.confirm
    );
    dialogue_open(&sleep_mode_dlg, &theme);
    msgbox_active = 1;
}

static int save_power_options(void) {
    const int idx_idle_display =
        map_drop_down_to_value(mux_option_get(ui_dro_idle_display_power), idle_values, IDLE_COUNT, 0);
    const int idx_idle_sleep =
        map_drop_down_to_value(mux_option_get(ui_dro_idle_sleep_power), idle_values, IDLE_COUNT, 0);

    if (idx_idle_display && idx_idle_sleep && idx_idle_display >= idx_idle_sleep) {
        play_sound(snd_error);

        toast_message(lang.muxpower.idle.error, tst_wait_l);
        refresh_screen(ui_screen, 1);

        return 0;
    }

    int is_modified = 0;
    int save_failed = 0;

    const int idx_shutdown =
        map_drop_down_to_value(mux_option_get(ui_dro_shutdown_power), shutdown_values, SHUTDOWN_COUNT, -2);

    if (mux_option_get(ui_dro_shutdown_power) != shutdown_original) {
        is_modified++;
        if (!write_text_to_file_atomic(CONF_CONFIG_PATH "settings/power/shutdown", INT, idx_shutdown)) save_failed++;
    }

    const int sleep_mode_changed = mux_option_get(ui_dro_sleep_mode_power) != sleep_mode_original;
    CHECK_AND_SAVE_STD(power, sleep_mode, "settings/power/sleep_mode", INT, 0);
    const int sleep_mode_warn = sleep_mode_changed && mux_option_get(ui_dro_sleep_mode_power) == SLEEP_MODE_USERSPACE;

    const int idx_battery = pct_to_int(mux_option_get(ui_dro_battery_power), 0, 100);
    if (mux_option_get(ui_dro_battery_power) != battery_original) {
        is_modified++;
        if (!write_text_to_file_atomic(CONF_CONFIG_PATH "settings/power/low_battery", INT, idx_battery)) save_failed++;
    }

    if (mux_option_get_count(ui_dro_idle_display_power) > 1
        && mux_option_get(ui_dro_idle_display_power) != idle_display_original) {
        is_modified++;
        if (!write_text_to_file_atomic(CONF_CONFIG_PATH "settings/power/idle_display", INT, idx_idle_display))
            save_failed++;
    }

    if (mux_option_get_count(ui_dro_idle_sleep_power) > 1
        && mux_option_get(ui_dro_idle_sleep_power) != idle_sleep_original) {
        is_modified++;
        if (!write_text_to_file_atomic(CONF_CONFIG_PATH "settings/power/idle_sleep", INT, idx_idle_sleep))
            save_failed++;
    }

    if (mux_option_get_count(ui_dro_idle_mute_power) > 1
        && mux_option_get(ui_dro_idle_mute_power) != idle_mute_original) {
        is_modified++;
        CHECK_AND_SAVE_STD(power, idle_mute, "settings/power/idle_mute", INT, 0);
    }

    if (mux_option_get_count(ui_dro_gov_idle_power) > 1 && mux_option_get(ui_dro_gov_idle_power) != gov_idle_original) {
        is_modified++;
        CHECK_AND_SAVE_VAL(power, gov_idle, "settings/power/gov_idle", CHAR, gov_values);
    }

    if (mux_option_get_count(ui_dro_gov_default_power) > 1
        && mux_option_get(ui_dro_gov_default_power) != gov_default_original) {
        is_modified++;
        CHECK_AND_SAVE_VAL(power, gov_default, "settings/power/gov_default", CHAR, gov_values);
    }

    if (mux_option_get_count(ui_dro_saver_speed_power) > 1
        && mux_option_get(ui_dro_saver_speed_power) != saver_speed_original) {
        int ss_value;
        if (mux_option_get(ui_dro_saver_speed_power) == SAVER_SPEED_COUNT) {
            ss_value = saver_speed_ludicrous;
        } else {
            ss_value = map_drop_down_to_value(
                mux_option_get(ui_dro_saver_speed_power), saver_speed_values, SAVER_SPEED_COUNT, saver_speed_crawl
            );
        }

        is_modified++;
        if (!write_text_to_file_atomic(CONF_CONFIG_PATH "settings/power/saver_speed", INT, ss_value)) save_failed++;
    }

    if (mux_option_get_count(ui_dro_saver_type_power) > 1
        && mux_option_get(ui_dro_saver_type_power) != saver_type_original) {
        const int idx_type = map_drop_down_to_value(
            mux_option_get(ui_dro_saver_type_power), saver_type_values, saver_type_count, saver_type_dvd
        );
        is_modified++;
        if (!write_text_to_file_atomic(CONF_CONFIG_PATH "settings/power/saver_type", INT, idx_type)) save_failed++;
    }

    if (is_modified > 0) run_tweak_script(lang.generic.saving);

    REPORT_SAVE_FAILURE();

    if (idx_shutdown == -1 && mux_option_get(ui_dro_shutdown_power) != shutdown_original && !save_failed) {
        sleep_mode_warn_pending = sleep_mode_warn;
        dialogue_init_accept(
            &sleep_dlg, &theme, ui_screen, lang.muxpower.sleep.warn_title, lang.muxpower.sleep.warn_desc,
            lang.generic.confirm
        );
        dialogue_open(&sleep_dlg, &theme);
        msgbox_active = 1;

        return 0;
    }

    if (sleep_mode_warn && !save_failed) {
        open_sleep_mode_warning();
        return 0;
    }

    if (get_selected_saver_type() == saver_type_disabled && idx_idle_display == 300 && idx_idle_sleep == 0
        && !file_exist(WR_PATH)) {
        write_text_to_file(
            WR_PATH, "w", CHAR, MUX_LOG_TAG_HDR FIO_REC_HDR_FMT SND_CHUNK_HDR OVR_PACK_FMT DT_ZONE_FMT CLR_MAP_HDR
        );
        dialogue_init_accept(
            &wr_dlg, &theme, ui_screen, "\x4b\x6e\x6f\x63\x6b\x2c\x20\x6b\x6e\x6f\x63\x6b\x2c\x20\x4e\x65\x6f\x2e",
            "\x44\x6f\x20\x79\x6f\x75\x20\x61\x63\x63\x65\x70\x74\x20\x74\x68\x65\x20\x63\x61\x6c\x6c\x3f",
            lang.generic.confirm
        );
        dialogue_open(&wr_dlg, &theme);
        msgbox_active = 1;

        return 0;
    }

    return 1;
}

static void init_navigation_group(void) {
    static mux_item_t *ui_objects[ui_count_dynamic];
    static mux_item_t *ui_objects_value[ui_count_dynamic];
    static mux_item_t *ui_objects_glyph[ui_count_dynamic];
    static mux_item_t *ui_objects_panel[ui_count_dynamic];

    char *sleep_timer[] = {lang.generic.disabled,     lang.muxpower.sleep.suspend, lang.muxpower.sleep.instant,
                           lang.muxpower.sleep.t10_s, lang.muxpower.sleep.t30_s,   lang.muxpower.sleep.t60_s,
                           lang.muxpower.sleep.t2_m,  lang.muxpower.sleep.t5_m,    lang.muxpower.sleep.t10_m,
                           lang.muxpower.sleep.t15_m, lang.muxpower.sleep.t30_m};

    char *sleep_mode[] = {lang.muxpower.sleep_mode.kernel, lang.muxpower.sleep_mode.userspace};

    char *idle_timer[] = {lang.generic.disabled,    lang.muxpower.idle.t10_s, lang.muxpower.idle.t30_s,
                          lang.muxpower.idle.t60_s, lang.muxpower.idle.t2_m,  lang.muxpower.idle.t5_m,
                          lang.muxpower.idle.t10_m, lang.muxpower.idle.t15_m, lang.muxpower.idle.t30_m};

    static const char *saver_speed[SAVER_SPEED_COUNT] = {
        lang.muxpower.saver.speed.crawl, lang.muxpower.saver.speed.cruise, lang.muxpower.saver.speed.fast,
        lang.muxpower.saver.speed.turbo
    };

    static const char *saver_type[saver_type_count] = {
        lang.generic.disabled,
        lang.muxpower.saver.type.dvd,
        lang.muxpower.saver.type.star,
        lang.muxpower.saver.type.matrix,
        lang.muxpower.saver.type.firefly,
        lang.muxpower.saver.type.pulse,
        lang.muxpower.saver.type.trace,
        lang.muxpower.saver.type.constellation,
        lang.muxpower.saver.type.mystify,
        lang.muxpower.saver.type.maze,
        lang.muxpower.saver.type.blockfall,
        lang.muxpower.saver.type.datetime,
        lang.muxpower.saver.type.video,
        lang.muxpower.saver.type.slideshow,
        lang.muxpower.saver.type.boxart,
        lang.muxpower.saver.type.bsod,
        lang.muxpower.saver.type.lavalamp,
        lang.muxpower.saver.type.glitch,
        lang.muxpower.saver.type.hallway,
        lang.muxpower.saver.type.moss,
        lang.muxpower.saver.type.blank,
    };

    char *gov_labels[cpu_profile_count];
    for (int i = 0; i < cpu_profile_count; i++)
        gov_labels[i] = (char *) cpu_profile_label(i);

    INIT_OPTION_ITEM(-1, power, shutdown, lang.muxpower.sleep.title, "shutdown", sleep_timer, SHUTDOWN_COUNT);
    INIT_OPTION_ITEM(-1, power, sleep_mode, lang.muxpower.sleep_mode.title, "sleep_mode", sleep_mode, 2);
    INIT_OPTION_ITEM(-1, power, battery, lang.muxpower.low_battery, "battery", NULL, 0);
    INIT_OPTION_ITEM(-1, power, idle_sleep, lang.muxpower.idle.sleep, "idle_sleep", idle_timer, IDLE_COUNT);
    INIT_OPTION_ITEM(-1, power, idle_display, lang.muxpower.idle.display, "idle_display", idle_timer, IDLE_COUNT);
    INIT_OPTION_ITEM(-1, power, idle_mute, lang.muxpower.idle.mute, "idle_mute", disabled_enabled, 2);
    INIT_OPTION_ITEM(-1, power, gov_idle, lang.muxpower.gov.idle, "gov_idle", gov_labels, cpu_profile_count);
    INIT_OPTION_ITEM(-1, power, gov_default, lang.muxpower.gov.dflt, "gov_default", gov_labels, cpu_profile_count);
    INIT_OPTION_ITEM(
        -1, power, saver_type, lang.muxpower.saver.type.title, "saver_type", (char **) saver_type, saver_type_count
    );
    INIT_OPTION_ITEM(
        -1, power, saver_speed, lang.muxpower.saver.speed.title, "saver_speed", (char **) saver_speed, SAVER_SPEED_COUNT
    );

    char *battery_pct = generate_number_string(0, 100, 1, NULL, "%", NULL, 1);
    apply_theme_list_drop_down(&theme, ui_lbl_battery_power, ui_dro_battery_power, battery_pct);
    free(battery_pct);

    if (!cpu_profile_selectable()) {
        HIDE_OPTION_ITEM(power, gov_idle);
        HIDE_OPTION_ITEM(power, gov_default);
    }

    keep_shown_rows(ui_objects, ui_objects_value, ui_objects_glyph, ui_objects_panel, ui_count_dynamic);
    reset_ui_groups();
    add_ui_groups(ui_objects, ui_objects_value, ui_objects_glyph, ui_objects_panel, 0);
}

static void list_nav_move(const int steps, const int direction) {
    gen_step_movement(steps, direction, 2, 0, 1);
    check_focus();
}

static void list_nav_prev(const int steps) {
    list_nav_move(steps, -1);
}

static void list_nav_next(const int steps) {
    list_nav_move(steps, +1);
}

static void handle_option_prev(void) {
    if (msgbox_active) return;
    mux_item_t *e_focused = mux_get_focused(ui_group_value);
    move_option(e_focused, -1);

    if (e_focused == ui_dro_saver_type_power) check_focus();
}

static void handle_option_next(void) {
    if (msgbox_active) return;
    mux_item_t *e_focused = mux_get_focused(ui_group_value);
    move_option(e_focused, +1);

    if (e_focused == ui_dro_saver_type_power) check_focus();
}

static void handle_a(void) {
    if (dialogue_active(&sleep_dlg) || dialogue_active(&sleep_mode_dlg)) {
        mux_dialogue *dialogue = dialogue_active(&sleep_dlg) ? &sleep_dlg : &sleep_mode_dlg;
        dialogue_mark_silent(dialogue);
        dialogue_dismiss(dialogue);
        play_sound(snd_back);
        msgbox_active = 0;

        if (sleep_mode_warn_pending) {
            sleep_mode_warn_pending = 0;
            open_sleep_mode_warning();
            return;
        }

        if (options_pending) {
            options_pending = 0;
            open_saver_options();
            return;
        }

        write_text_to_file(MUOS_PDI_LOAD, "w", CHAR, "power");
        mux_input_stop();
        return;
    }

    if (dialogue_active(&wr_dlg)) {
        dialogue_dismiss(&wr_dlg);
        write_text_to_file(MUOS_PDI_LOAD, "w", CHAR, "power");
        mux_input_stop();
        return;
    }

    if (msgbox_active || hold_call) return;

    handle_option_next();
}

static void leave(const int save) {
    if (save && !save_power_options()) {
        if (!dialogue_active(&sleep_dlg) && !dialogue_active(&sleep_mode_dlg)) options_pending = 0;
        return;
    }

    if (options_pending) {
        options_pending = 0;
        open_saver_options();
        return;
    }

    write_text_to_file(MUOS_PDI_LOAD, "w", CHAR, "power");
    mux_input_stop();
}

static void handle_b(void) {
    if (hold_call) return;

    if (dialogue_active(&wr_dlg) || dialogue_active(&sleep_dlg) || dialogue_active(&sleep_mode_dlg)) return;

    if (msgbox_active) {
        handle_msgbox_dismiss();
        return;
    }

    options_pending = 0;
    leave_settings(any_power_modified(), leave);
}

static void handle_x(void) {
    if (msgbox_active || hold_call) return;

    const mux_item_t *e_focused = mux_get_focused(ui_group_value);
    if (!is_saver_preview_item(e_focused)) return;

    const int type = get_selected_saver_type();
    if (type == saver_type_disabled) return;

    play_sound(snd_confirm);
    preview_saver(type, get_selected_saver_speed());

    refresh_screen(ui_screen, 1);
}

static void handle_y(void) {
    if (msgbox_active || hold_call) return;

    if (mux_get_focused(ui_group_value) == ui_dro_saver_speed_power) {
        set_saver();
        return;
    }

    if (!saver_options_focus()) return;

    play_sound(snd_confirm);
    if (any_power_modified()) {
        options_pending = 1;
        ask_unsaved(1, NULL, leave);
        return;
    }

    open_saver_options();
}

static void handle_help(void) {
    if (msgbox_active || progress_onscreen != -1 || !ui_count_static || hold_call) return;

    play_sound(snd_info_open);
    show_help();
}

static void init_elements(void) {
    header_and_footer_setup();

    setup_nav((struct nav_bar[]) {{nav_btn_lr, lang.generic.change},
                                  {nav_btn_b, lang.generic.back},
                                  {nav_btn_x, lang.generic.preview},
                                  {nav_btn_y, lang.generic.option},
                                  {0}});

#define POWER(NAME, UDATA) mux_set_data(ui_lbl_##NAME##_power, UDATA);
    POWER_ELEMENTS
#undef POWER

    overlay_display();
}

int muxpower_main(void) {
    init_module(__func__);
    init_theme(1, 0);

    init_ui_common_screen(&theme, &device, &lang, lang.muxconfig.power);
    init_muxpower(ui_pnl_content);
    init_elements();

    mux_set_data(ui_screen, mux_module);
    mux_text_set(ui_lbl_datetime, get_datetime());

    load_wallpaper(ui_screen, NULL, ui_img_wall, wall_general);

    init_fonts();
    init_navigation_group();

    restore_power_options();
    init_dropdown_settings();

    init_timer(ui_gen_refresh_task, NULL);
    list_nav_next(0);

    char *returning = file_exist(MUOS_PDI_LOAD) ? read_line_char_from(MUOS_PDI_LOAD, 1) : NULL;
    if (returning && strcmp(returning, "saver") == 0) {
        remove(MUOS_PDI_LOAD);
        for (int i = 0; i < ui_count_static && mux_get_focused(ui_group) != ui_lbl_saver_type_power; i++)
            gen_step_movement(1, +1, 2, 0, 0);
        check_focus();
    }
    free(returning);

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
            [mux_input_dpad_up] = handle_list_nav_up_hold,
            [mux_input_dpad_down] = handle_list_nav_down_hold,
            [mux_input_l1] = handle_list_nav_page_up,
            [mux_input_r1] = handle_list_nav_page_down,
        }
    };

    list_nav_set_callbacks(list_nav_prev, list_nav_next);
    init_input(&input_opts, 1);
    orientation_introduce(mux_module, lang.muxconfig.power, lang.muxpower.overview);

    mux_input_task(&input_opts);

    return 0;
}
