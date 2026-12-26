#include "muxshare.h"
#include <common/ui/rich_text.h>
#include <common/ui/orientation.h>

static void cancel_scan(void);

static time_t scan_start = 0;
static mux_timer_t *scan_poll_timer = NULL;
static int connect_pending = 0;

static void show_help(void) {
    show_info_box(lang.muxbtcon.title, lang.muxbtcon.help, 0);
}

static void populate_bt_scan_items(void) {
    reset_ui_groups();

    const char *scan_file = CONF_CONFIG_PATH "bluetooth/scan";
    FILE *file = fopen(scan_file, "r");
    if (!file) return;

    char line[96];
    while (fgets(line, sizeof(line), file)) {
        str_remchar(line, '\n');
        if (strlen(line) == 0) continue;

        char mac[18] = {0};
        char name[64] = {0};
        if (sscanf(line, "%17s %63[^\n]", mac, name) < 2) continue;

        ui_count_static++;

        mux_item_t *ui_pnl_bt_scan = mux_box_new(ui_pnl_content);
        apply_theme_list_panel(ui_pnl_bt_scan);
        set_owned_user_data(ui_pnl_bt_scan, strdup(mac));

        mux_item_t *ui_lbl_bt_scan_item = mux_text_new(ui_pnl_bt_scan);
        apply_theme_list_item(&theme, ui_lbl_bt_scan_item, name);

        mux_item_t *ui_lbl_bt_scan_glyph = mux_image_new(ui_pnl_bt_scan);
        apply_theme_list_glyph(&theme, ui_lbl_bt_scan_glyph, mux_module, "bluetooth");

        mux_focus_list_add(ui_group, ui_lbl_bt_scan_item);
        mux_focus_list_add(ui_group_glyph, ui_lbl_bt_scan_glyph);
        mux_focus_list_add(ui_group_panel, ui_pnl_bt_scan);

        apply_size_to_content(&theme, ui_pnl_content, ui_lbl_bt_scan_item, ui_lbl_bt_scan_glyph, name);
        apply_text_long_dot(&theme, ui_lbl_bt_scan_item);
    }

    fclose(file);

    if (ui_count_static > 0) mux_layout_now(ui_pnl_content);
}

static void refresh_scan_list(void) {
    mux_remove_children(ui_pnl_content);

    if (ui_group) mux_focus_list_free(ui_group);
    if (ui_group_glyph) mux_focus_list_free(ui_group_glyph);
    if (ui_group_panel) mux_focus_list_free(ui_group_panel);
    ui_group = ui_group_glyph = ui_group_panel = NULL;
    ui_count_static = current_item_index = 0;

    reset_ui_groups();
    list_nav_set_callbacks(list_nav_cb_prev, list_nav_cb_next);

    populate_bt_scan_items();

    mux_text_set(ui_lbl_screen_message, !ui_count_static ? lang.muxbtcon.none : "");

    if (ui_count_static > 0) {
        nav_silent = 1;
        gen_step_movement(0, +1, 1, 0, 1);
        nav_silent = 0;
    }
}

static void bt_scan_poll_task(mux_timer_t *timer) {
    const int scan_timeout =
        config.settings.advanced.bt_scan_timeout > 0 ? config.settings.advanced.bt_scan_timeout : 10;
    const int elapsed = (int) (time(NULL) - scan_start);

    if (elapsed < scan_timeout) {
        progress_bar_value = clamp_range(elapsed * 100 / scan_timeout, 0, 100);
        return;
    }

    struct stat st;
    const int file_ready = stat(CONF_CONFIG_PATH "bluetooth/scan", &st) == 0 && st.st_mtime >= scan_start;
    if (!file_ready && elapsed < scan_timeout + 10) return;

    mux_timer_stop(timer);
    scan_poll_timer = NULL;
    hide_progress_bar();
    refresh_scan_list();
}

static void create_bt_scan_items(void) {
    scan_start = time(NULL);

    show_progress_bar(lang.muxbtcon.scan);

    const char *args[] = {OPT_PATH "script/mux/bt_scan.sh", "list", NULL};
    run_exec(args, A_SIZE(args), 1, 0, NULL, NULL);
}

static void cancel_scan(void) {
    if (scan_poll_timer) {
        mux_timer_stop(scan_poll_timer);
        scan_poll_timer = NULL;
    }

    const char *args[] = {OPT_PATH "script/mux/bt_scan.sh", "stop", NULL};
    run_exec(args, A_SIZE(args), 0, 1, NULL, NULL);

    hide_progress_bar();
}

static void connect_complete(const int exit_code) {
    connect_pending = 0;
    if (exit_code != 0) {
        toast_message(lang.muxbtdev.connect_failed, tst_wait_l);
        return;
    }

    refresh_config = 1;
    load_mux("btall");
    mux_input_stop();
}

static void bt_exec_poll_task(mux_timer_t *timer __attribute__((unused))) {
    if (connect_pending) exec_watch_task();
}

static void handle_a(void) {
    if (msgbox_active || hold_call || connect_pending) return;

    mux_item_t *panel = mux_get_focused(ui_group_panel);
    if (!panel) return;

    const char *mac = mux_get_data(panel);
    if (!mac) return;

    play_sound(snd_confirm);
    cancel_scan();

    char mac_copy[18];
    snprintf(mac_copy, sizeof(mac_copy), "%s", mac);

    toast_message(lang.muxbtcon.connect, tst_wait_f);

    const char *args[] = {OPT_PATH "script/mux/bt_scan.sh", "connect", mac_copy, NULL};
    connect_pending = 1;
    run_exec(args, A_SIZE(args), 1, 0, NULL, connect_complete);
}

static void handle_b(void) {
    if (hold_call || connect_pending) return;

    if (msgbox_active) {
        handle_msgbox_dismiss();
        return;
    }

    play_sound(snd_back);
    cancel_scan();

    mux_input_stop();
}

static void handle_x(void) {
    if (msgbox_active || hold_call || connect_pending) return;

    play_sound(snd_confirm);
    cancel_scan();
    load_mux("btcon");

    mux_input_stop();
}

static void handle_y(void) {
    if (msgbox_active || hold_call || connect_pending || !ui_count_static) return;

    mux_item_t *panel = mux_get_focused(ui_group_panel);
    if (!panel) return;

    const char *mac = mux_get_data(panel);
    if (!mac) return;

    char mac_copy[18];
    snprintf(mac_copy, sizeof(mac_copy), "%s", mac);

    const mux_item_t *label = mux_get_focused(ui_group);
    const char *label_text = label && mux_exists(label) ? mux_text_get(label) : mac_copy;
    char name_copy[64];
    snprintf(name_copy, sizeof(name_copy), "%s", label_text);

    toast_message(lang.generic.refresh_run, tst_wait_f);

    const char *args[] = {OPT_PATH "script/mux/bt_scan.sh", "info", mac_copy, name_copy, NULL};
    run_exec(args, A_SIZE(args), 0, 1, NULL, NULL);

    mux_look_alpha(ui_pnl_message, MUX_ALPHA_NONE, MUX_BODY);

    char info_buf[512] = {0};
    FILE *f = fopen("/run/muos/bt_info", "r");
    if (f) {
        __attribute__((unused)) size_t r = fread(info_buf, 1, sizeof(info_buf) - 1, f);
        fclose(f);
    }

    play_sound(snd_info_open);
    if (*info_buf) {
        char markup[1024];
        rich_text_bold_labels(info_buf, markup, sizeof(markup));
        show_info_box(name_copy, markup, 0);
    } else {
        show_info_box(name_copy, mac_copy, 0);
    }
    msgbox_active = 1;
}

static void handle_help(void) {
    if (msgbox_active || progress_onscreen != -1 || !ui_count_static || hold_call || connect_pending) return;

    play_sound(snd_info_open);
    show_help();
}

static void init_elements(void) {
    header_and_footer_setup();

    setup_nav((struct nav_bar[]) {{nav_btn_a, lang.generic.select, 1},
                                  {nav_btn_b, lang.generic.back},
                                  {nav_btn_x, lang.generic.rescan},
                                  {nav_btn_y, lang.muxbtcon.info},
                                  {0}});

    overlay_display();
}

int muxbtcon_main(void) {
    scan_start = 0;
    connect_pending = 0;

    init_module(__func__);
    init_theme(1, 1);

    init_ui_common_screen(&theme, &device, &lang, lang.muxbtcon.title);

    mux_set_data(ui_screen, mux_module);
    mux_text_set(ui_lbl_datetime, get_datetime());

    load_wallpaper(ui_screen, NULL, ui_img_wall, wall_general);

    init_fonts();

    create_bt_scan_items();
    init_elements();

    init_timer(ui_gen_refresh_task, NULL);
    scan_poll_timer = mux_timer_new(300, bt_scan_poll_task, NULL);
    mux_timer_new(100, bt_exec_poll_task, NULL);

    mux_input_options input_opts = {
        .swap_axis = theme.misc.navigation_type == 1,
        .press_handler =
            {
                [mux_input_a] = handle_a,
                [mux_input_b] = handle_b,
                [mux_input_x] = handle_x,
                [mux_input_y] = handle_y,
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
            [mux_input_dpad_up] = handle_list_nav_up_hold,
            [mux_input_dpad_down] = handle_list_nav_down_hold,
            [mux_input_l1] = handle_list_nav_page_up,
            [mux_input_r1] = handle_list_nav_page_down,
        }
    };

    list_nav_set_callbacks(list_nav_cb_prev, list_nav_cb_next);
    init_input(&input_opts, 1);
    orientation_introduce(mux_module, lang.muxbtcon.title, lang.muxbtcon.overview);

    mux_input_task(&input_opts);

    return 0;
}
