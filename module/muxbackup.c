#include "muxshare.h"
#include <common/ui/notify.h>
#include <common/ui/list_frame.h>
#include <common/ui/orientation.h>
#include "ui/ui_muxbackup.h"
#include <common/ui/task_progress.h>
#include <common/config/capability.h>

#define BACKUP(NAME, UDATA) 1,
enum { ui_count_dynamic = E_SIZE(BACKUP_ELEMENTS), storage_count = ui_count_dynamic - E_SIZE(BACKUP_ACTION_ELEMENTS) };

enum {
    backup_off_play = 0,
    backup_len_play = E_SIZE(BACKUP_PLAY_ELEMENTS),
    backup_off_content = backup_off_play + backup_len_play,
    backup_len_content = E_SIZE(BACKUP_CONTENT_ELEMENTS),
    backup_off_system = backup_off_content + backup_len_content,
    backup_len_system = E_SIZE(BACKUP_SYSTEM_ELEMENTS),
    backup_off_custom = backup_off_system + backup_len_system,
    backup_len_custom = E_SIZE(BACKUP_CUSTOM_ELEMENTS),
    backup_off_action = backup_off_custom + backup_len_custom,
    backup_len_action = E_SIZE(BACKUP_ACTION_ELEMENTS),
};
#undef BACKUP

#define BACKUP(NAME, UDATA) static int NAME##_original;
BACKUP_ELEMENTS
#undef BACKUP

static void show_help(void) {
    if (list_frame_focused()) {
        list_frame_help();

        return;
    }

    const struct help_msg help_messages[] = {
#define BACKUP(NAME, UDATA) {UDATA, lang.muxbackup.help.NAME},
        BACKUP_ELEMENTS
#undef BACKUP
    };

    gen_help(current_item_index, help_messages, A_SIZE(help_messages), ui_group, items);
}

static void init_dropdown_settings(void) {
#define BACKUP(NAME, UDATA) NAME##_original = lv_dropdown_get_selected(ui_dro_##NAME##_backup);
    BACKUP_ELEMENTS
#undef BACKUP
}

static int is_toggle_option(const lv_obj_t *option) {
    return option != ui_dro_target_backup && option != ui_dro_merge_backup && option != ui_dro_start_backup;
}

static void set_all_options(const int value) {
#define BACKUP(NAME, UDATA)                                                                                            \
    if (is_toggle_option(ui_dro_##NAME##_backup)) lv_dropdown_set_selected(ui_dro_##NAME##_backup, value);
    BACKUP_ELEMENTS
#undef BACKUP
}

static void restore_backup_options(void) {
#define BACKUP(NAME, UDATA) lv_dropdown_set_selected(ui_dro_##NAME##_backup, config.backup.NAME);
    BACKUP_ELEMENTS
#undef BACKUP

    lv_dropdown_set_selected(ui_dro_target_backup, lv_dropdown_get_option_cnt(ui_dro_target_backup) - 1);
}

static void save_backup_options(void) {
    int is_modified = 0;
    int save_failed = 0;

#define BACKUP(NAME, UDATA) CHECK_AND_SAVE_STD(backup, NAME, "backup/" UDATA, INT, 0);
    BACKUP_ELEMENTS
#undef BACKUP

    if (is_modified > 0) {
        toast_message(lang.generic.saving, tst_wait_f);
        refresh_config = 1;
    }

    REPORT_SAVE_FAILURE();
}

static lv_obj_t *ui_objects[ui_count_dynamic];
static lv_obj_t *ui_objects_value[ui_count_dynamic];
static lv_obj_t *ui_objects_glyph[ui_count_dynamic];
static lv_obj_t *ui_objects_panel[ui_count_dynamic];

#define BACKUP_ACTION_SECTION 4

static const char *target_token[3];
static int target_count = 0;

static void init_navigation_group(void) {
    INIT_OPTION_ITEM(-1, backup, save, lang.muxbackup.save, "save", excluded_included, 2);
    INIT_OPTION_ITEM(-1, backup, pickles, lang.muxbackup.pickles, "pickles", excluded_included, 2);
    INIT_OPTION_ITEM(-1, backup, wasabi, lang.muxbackup.wasabi, "wasabi", excluded_included, 2);
    INIT_OPTION_ITEM(-1, backup, chutney, lang.muxbackup.chutney, "chutney", excluded_included, 2);
    INIT_OPTION_ITEM(-1, backup, screenshot, lang.muxbackup.screenshot, "screenshot", excluded_included, 2);
    INIT_OPTION_ITEM(-1, backup, track, lang.muxbackup.track, "track", excluded_included, 2);
    INIT_OPTION_ITEM(-1, backup, history, lang.muxbackup.history, "history", excluded_included, 2);
    INIT_OPTION_ITEM(-1, backup, collection, lang.muxbackup.collection, "collection", excluded_included, 2);
    INIT_OPTION_ITEM(-1, backup, content, lang.muxbackup.content, "content", excluded_included, 2);
    INIT_OPTION_ITEM(-1, backup, override, lang.muxbackup.override, "override", excluded_included, 2);
    INIT_OPTION_ITEM(-1, backup, launch, lang.muxbackup.launch, "launch", excluded_included, 2);
    INIT_OPTION_ITEM(-1, backup, layout, lang.muxbackup.layout, "layout", excluded_included, 2);
    INIT_OPTION_ITEM(-1, backup, name, lang.muxbackup.name, "name", excluded_included, 2);
    INIT_OPTION_ITEM(-1, backup, catalogue, lang.muxbackup.catalogue, "catalogue", excluded_included, 2);
    INIT_OPTION_ITEM(-1, backup, bios, lang.muxbackup.bios, "bios", excluded_included, 2);
    INIT_OPTION_ITEM(-1, backup, settings, lang.muxbackup.settings, "settings", excluded_included, 2);
    INIT_OPTION_ITEM(-1, backup, profile, lang.muxbackup.profile, "profile", excluded_included, 2);
    INIT_OPTION_ITEM(-1, backup, network, lang.muxbackup.network, "network", excluded_included, 2);
    INIT_OPTION_ITEM(-1, backup, hook, lang.muxbackup.hook, "init", excluded_included, 2);
    INIT_OPTION_ITEM(-1, backup, manifest, lang.muxbackup.manifest, "manifest", excluded_included, 2);
    INIT_OPTION_ITEM(-1, backup, apps, lang.muxbackup.apps, "application", excluded_included, 2);
    INIT_OPTION_ITEM(-1, backup, package, lang.muxbackup.package, "package", excluded_included, 2);
    INIT_OPTION_ITEM(-1, backup, theme, lang.muxbackup.theme, "theme", excluded_included, 2);
    INIT_OPTION_ITEM(-1, backup, colour, lang.muxbackup.colour, "colour", excluded_included, 2);
    INIT_OPTION_ITEM(-1, backup, lab, lang.muxbackup.lab, "lab", excluded_included, 2);
    INIT_OPTION_ITEM(-1, backup, music, lang.muxbackup.music, "music", excluded_included, 2);
    INIT_OPTION_ITEM(-1, backup, retroarch, lang.muxbackup.retroarch, "retroarch", excluded_included, 2);
    INIT_OPTION_ITEM(-1, backup, target, lang.muxbackup.target, "target", NULL, 0);
    INIT_OPTION_ITEM(-1, backup, merge, lang.muxbackup.merge, "merge", no_yes, 2);
    INIT_OPTION_ITEM(-1, backup, start, lang.muxbackup.start, "start", NULL, 0);

    if (!capable(cap_network)) HIDE_OPTION_ITEM(backup, network);
    if (!capable(cap_application)) HIDE_OPTION_ITEM(backup, apps);
    if (!capable(cap_theme)) HIDE_OPTION_ITEM(backup, theme);
    if (!capable(cap_retroarch)) HIDE_OPTION_ITEM(backup, retroarch);

    lv_dropdown_clear_options(ui_dro_target_backup);
    target_count = 0;

    lv_dropdown_add_option(ui_dro_target_backup, lang.generic.primary, LV_DROPDOWN_POS_LAST);
    target_token[target_count++] = "SD1";

    if (is_partition_mounted(device.storage.sdcard.mount)) {
        lv_dropdown_add_option(ui_dro_target_backup, lang.generic.secondary, LV_DROPDOWN_POS_LAST);
        target_token[target_count++] = "SD2";
    }

    if (is_partition_mounted(device.storage.usb.mount)) {
        lv_dropdown_add_option(ui_dro_target_backup, "USB", LV_DROPDOWN_POS_LAST);
        target_token[target_count++] = "USB";
    }

    reset_ui_groups();
    static const list_frame frames[] = {
        {lang.muxbackup.section.play, backup_off_play, backup_len_play},
        {lang.muxbackup.section.content, backup_off_content, backup_len_content},
        {lang.muxbackup.section.system, backup_off_system, backup_len_system},
        {lang.muxbackup.section.custom, backup_off_custom, backup_len_custom},
        {lang.muxbackup.section.action, backup_off_action, backup_len_action},
    };

    list_frame_init(
        &theme, ui_pnl_content, frames, A_SIZE(frames), ui_objects_panel, ui_objects, ui_objects_glyph,
        ui_objects_value, ui_count_dynamic
    );

    int dbi_index = -1;
    if (file_exist(MUOS_DBI_LOAD)) {
        dbi_index = read_line_int_from(MUOS_DBI_LOAD, 1);
        remove(MUOS_DBI_LOAD);
    }

    if (dbi_index < 0) {
        gen_step_movement(list_frame_restore(), +1, 2, 0, 1);
    } else {
        list_frame_apply();
        if (ui_count_static > 0 && dbi_index < ui_count_static && current_item_index < ui_count_static)
            gen_step_movement(dbi_index, 1, 2, 0, 1);
    }
}

static int everything_included(void) {
    for (int i = 0; i < storage_count; i++)
        if (lv_dropdown_get_selected(ui_objects_value[i]) == 0) return 0;

    return 1;
}

static mux_dialogue bulk_dlg;

static void start_backup(lv_obj_t *e_focused);

static void handle_frame_prev(void) {
    if (msgbox_active) return;

    if (list_frame_move(-1)) {
        play_sound(snd_option);
    }
}

static void handle_frame_next(void) {
    if (msgbox_active) return;

    if (list_frame_move(+1)) {
        play_sound(snd_option);
    }
}

static void handle_option_prev(void) {
    if (msgbox_active) return;

    if (list_frame_focused()) {
        if (list_frame_move(-1)) {
            play_sound(snd_option);
        }

        return;
    }

    move_option(lv_group_get_focused(ui_group_value), -1);
}

static void handle_option_next(void) {
    if (msgbox_active) return;

    if (list_frame_focused()) {
        if (list_frame_move(+1)) {
            play_sound(snd_option);
        }

        return;
    }

    move_option(lv_group_get_focused(ui_group_value), +1);
}

static int task_pending = 0;

static void finish_task(void) {
    task_pending = 0;

    load_mux("backup");
    mux_input_stop();
}

static void handle_b(void) {

    if (dialogue_active(&bulk_dlg)) {
        dialogue_mark_cancelled(&bulk_dlg);
        dialogue_dismiss(&bulk_dlg);

        return;
    }
    if (task_progress_handle_b()) {
        if (task_pending && !task_progress_active()) finish_task();
        return;
    }

    if (hold_call) return;

    if (msgbox_active) {
        handle_msgbox_dismiss();
        return;
    }

    play_sound(snd_back);

    save_backup_options();

    list_frame_remember_section();
    write_text_to_file(MUOS_PDI_LOAD, "w", CHAR, "backup");

    mux_input_stop();
}

static void handle_dpad_up(void) {
    if (dialogue_active(&bulk_dlg)) {
        if (!swap_axis) {
            dialogue_navigate(&bulk_dlg, &theme, -1);
            play_sound(snd_navigate);
        }

        return;
    }

    handle_list_nav_up();
}

static void handle_dpad_down(void) {
    if (dialogue_active(&bulk_dlg)) {
        if (!swap_axis) {
            dialogue_navigate(&bulk_dlg, &theme, +1);
            play_sound(snd_navigate);
        }

        return;
    }

    handle_list_nav_down();
}

static void handle_dpad_up_hold(void) {
    if (dialogue_active(&bulk_dlg)) {
        dialogue_handle_dpad_hold(&bulk_dlg, &theme, -1, !swap_axis);
        return;
    }

    handle_list_nav_up_hold();
}

static void handle_dpad_down_hold(void) {
    if (dialogue_active(&bulk_dlg)) {
        dialogue_handle_dpad_hold(&bulk_dlg, &theme, +1, !swap_axis);
        return;
    }

    handle_list_nav_down_hold();
}

static void handle_a(void) {
    if (task_progress_handle_a()) {
        if (task_pending && !task_progress_active()) finish_task();
        return;
    }

    if (msgbox_active || hold_call) return;

    if (dialogue_active(&bulk_dlg)) {
        const int confirmed = bulk_dlg.selected == 0;
        dialogue_dismiss(&bulk_dlg);

        if (confirmed) start_backup(ui_lbl_start_backup);

        return;
    }

    lv_obj_t *e_focused = lv_group_get_focused(ui_group);

    if (list_frame_focused() || e_focused == ui_lbl_merge_backup || e_focused == ui_lbl_target_backup
        || (e_focused != ui_lbl_start_backup && lv_dropdown_get_selected(lv_group_get_focused(ui_group_value)) == 0))
        return;

    // Everything at once can be quite huge, which is worth saying before it starts!
    if (e_focused == ui_lbl_start_backup && everything_included()) {
        play_sound(snd_confirm);
        dialogue_open(&bulk_dlg, &theme);

        return;
    }

    play_sound(snd_confirm);
    start_backup(e_focused);
}

static void start_backup(lv_obj_t *e_focused) {

    save_backup_options();

    const uint16_t target_index = lv_dropdown_get_selected(ui_dro_target_backup);
    const char *target_value = target_index < target_count ? target_token[target_index] : "SD1";

    char datetime[64];
    snprintf(datetime, sizeof(datetime), "%s", get_datetime());

    char *manifest_file = "/tmp/muxbackup_manifest.txt";

    FILE *fp = fopen(manifest_file, "w");
    if (!fp) {
        LOG_ERROR(mux_module, "Failed to open '%s' for writing", manifest_file);
        return;
    }

    // Write for batch backup
    char do_merge[4];
    if (e_focused == ui_lbl_start_backup) {
        snprintf(do_merge, sizeof(do_merge), "%d", lv_dropdown_get_selected(ui_dro_merge_backup));

        fprintf(fp, "%s %s\n", "BATCH", target_value);

        for (int i = 0; i < storage_count; i++) {
            // Skip if set to NONE
            if (lv_dropdown_get_selected(ui_objects_value[i]) == 0) continue;

            char *runner = lv_obj_get_user_data(ui_objects[i]);
            fprintf(fp, "%s %s\n", target_value, runner);
        }
    } else { // For other backup paths, write the focused label and its path suffix
        snprintf(do_merge, sizeof(do_merge), "%d", 0);
        fprintf(fp, "%s %s\n", "INDIVIDUAL", target_value);

        char *runner = lv_obj_get_user_data(e_focused);
        fprintf(fp, "%s %s\n", target_value, runner);
    }
    fclose(fp);

    char backup_script_path[FILENAME_MAX];
    snprintf(backup_script_path, sizeof(backup_script_path), OPT_PATH "script/mux/backup.sh");

    write_text_to_file(MUOS_DBI_LOAD, "w", INT, current_item_index);

    const char *argv[] = {backup_script_path, do_merge, NULL};

    // A half written archive is worse than none! So this one runs to the end.
    const task_exec_spec spec = {
        .argv = argv,
        .argc = 2,
        .mode = task_mode_progress,
        .can_cancel = 0,
        .turbo = 1,
        .title = lang.muxconfig.backup,
    };

    if (task_exec_start(&spec) == 0) {
        task_pending = 1;
        task_progress_show();
    } else {
        notify_send(notify_warning, lang.generic.failed);
    }
}

static void handle_x(void) {
    if (orientation_handle_skip()) return;
    if (msgbox_active || hold_call) return;

    if (list_frame_current() == BACKUP_ACTION_SECTION) return;

    play_sound(snd_confirm);

    const int value = lv_dropdown_get_selected(ui_dro_apps_backup);
    set_all_options(value == 0 ? 1 : 0);

    nav_moved = 1;
}

static void handle_help(void) {
    if (msgbox_active || hold_call) return;

    if (progress_onscreen == -1) {
        play_sound(snd_confirm);
        show_help();
    }
}

static void init_elements(void) {
    header_and_footer_setup();

    setup_nav((struct nav_bar[]) {{ui_lbl_nav_lr_glyph, "", 0},
                                  {ui_lbl_nav_lr, lang.generic.change, 0},
                                  {ui_lbl_nav_a_glyph, "", 0},
                                  {ui_lbl_nav_a, lang.generic.launch, 0},
                                  {ui_lbl_nav_b_glyph, "", 0},
                                  {ui_lbl_nav_b, lang.generic.back, 0},
                                  {ui_lbl_nav_x_glyph, "", 0},
                                  {ui_lbl_nav_x, lang.generic.toggle_all, 0},
                                  {NULL, NULL, 0}});

#define BACKUP(NAME, UDATA) lv_obj_set_user_data(ui_lbl_##NAME##_backup, UDATA);
    BACKUP_ELEMENTS
#undef BACKUP

    overlay_display();
}

static void nav_refresh(void) {
    const struct _lv_obj_t *e_focused = lv_group_get_focused(ui_group);

    if (list_frame_focused() || e_focused == ui_lbl_merge_backup || e_focused == ui_lbl_target_backup) {
        lv_obj_add_flag(ui_lbl_nav_a, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(ui_lbl_nav_a_glyph, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_clear_flag(ui_lbl_nav_a, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(ui_lbl_nav_a_glyph, LV_OBJ_FLAG_HIDDEN);
    }

    if (list_frame_current() == BACKUP_ACTION_SECTION) {
        lv_obj_add_flag(ui_lbl_nav_x, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(ui_lbl_nav_x_glyph, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_clear_flag(ui_lbl_nav_x, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(ui_lbl_nav_x_glyph, LV_OBJ_FLAG_HIDDEN);
    }

    if (e_focused == ui_lbl_start_backup) {
        lv_obj_add_flag(ui_lbl_nav_lr, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(ui_lbl_nav_lr_glyph, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_clear_flag(ui_lbl_nav_lr, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(ui_lbl_nav_lr_glyph, LV_OBJ_FLAG_HIDDEN);
    }

    footer_nav_check_scroll();
}

static void ui_refresh_task(lv_timer_t *timer __attribute__((unused))) {
    task_progress_tick();

    if (nav_moved) {
        if (lv_group_get_obj_count(ui_group) > 0) adjust_wallpaper_element(ui_group, 0, wall_general);
        adjust_gen_panel();

        nav_refresh();

        lv_obj_invalidate(ui_pnl_content);
        nav_moved = 0;
    }
}

int muxbackup_main(void) {
    init_module(__func__);
    init_theme(1, 0);

    init_ui_common_screen(&theme, &device, &lang, lang.muxconfig.backup);
    init_muxbackup(ui_pnl_content);
    init_elements();

    lv_obj_set_user_data(ui_screen, mux_module);
    lv_label_set_text(ui_lbl_datetime, get_datetime());

    load_wallpaper(ui_screen, NULL, ui_img_wall, wall_general);

    init_fonts();
    init_navigation_group();
    restore_backup_options();
    init_dropdown_settings();

    dialogue_init(
        &bulk_dlg, &theme, ui_screen, lang.muxbackup.bulk.title, lang.muxbackup.bulk.message,
        (const char *[]) {lang.generic.yes, lang.generic.no}, 2, lang.generic.select, NULL
    );

    task_progress_init(&theme, ui_screen);
    nav_refresh();

    init_timer(ui_refresh_task, NULL);

    mux_input_options input_opts = {
        .swap_axis = theme.misc.navigation_type == 1,
        .press_handler =
            {
                [mux_input_b] = handle_b,
                [mux_input_x] = handle_x,
                [mux_input_a] = handle_a,
                [mux_input_dpad_left] = handle_option_prev,
                [mux_input_dpad_right] = handle_option_next,
                [mux_input_dpad_up] = handle_dpad_up,
                [mux_input_dpad_down] = handle_dpad_down,
                [mux_input_l1] = handle_frame_prev,
                [mux_input_r1] = handle_frame_next,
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
            [mux_input_l1] = handle_frame_prev,
            [mux_input_r1] = handle_frame_next,
        }
    };

    list_nav_set_callbacks(list_nav_cb_prev_nowrap, list_nav_cb_next_nowrap);
    init_input(&input_opts, 1);
    orientation_introduce(mux_module, lang.muxconfig.backup, lang.muxbackup.overview);

    mux_input_task(&input_opts);

    return 0;
}
