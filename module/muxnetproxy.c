#include "muxshare.h"
#include <common/ui/orientation.h>
#include "ui/ui_muxnetproxy.h"

#define PROXY(NAME, UDATA) 1,
enum { ui_count_dynamic = E_SIZE(PROXY_ELEMENTS) };
#undef PROXY

static int fields_modified = 0;
static int test_running = 0;

static mux_dialogue reboot_dlg;

static const char *proxy_schemes[] = {"http://", "https://", "socks5://"};

#define PROXY_SCHEME_COUNT 3
#define PROXY_TEST_RESULT  "/run/muos/proxy_test.txt"

static void show_help(void) {
    const struct help_msg help_messages[] = {
#define PROXY(NAME, UDATA) {UDATA, lang.muxnetproxy.help.NAME},
        PROXY_ELEMENTS
#undef PROXY
    };

    gen_help(current_item_index, help_messages, A_SIZE(help_messages), ui_group, items);
}

static int current_type_index(void) {
    const char *label = mux_text_get(ui_val_type_proxy);
    if (!label) return 0;
    if (strcasecmp(label, lang.muxnetproxy.https) == 0) return 1;
    if (strcasecmp(label, lang.muxnetproxy.socks5) == 0) return 2;
    return 0;
}

static const char *type_label_for(const int idx) {
    switch (idx) {
        case 1:
            return lang.muxnetproxy.https;
        case 2:
            return lang.muxnetproxy.socks5;
        default:
            return lang.muxnetproxy.http;
    }
}

static int current_enabled(void) {
    const char *curr = mux_text_get(ui_val_enabled_proxy);
    return curr && strcasecmp(curr, lang.generic.enabled) == 0 ? 1 : 0;
}

static void cycle_enabled(const int dir) {
    const int enabled = (current_enabled() + dir + 2) % 2;
    mux_text_set(ui_val_enabled_proxy, enabled ? lang.generic.enabled : lang.generic.disabled);
    play_sound(snd_option);
    fields_modified = 1;
}

static void cycle_type(const int dir) {
    int idx = current_type_index();
    idx = (idx + dir + PROXY_SCHEME_COUNT) % PROXY_SCHEME_COUNT;
    mux_text_set(ui_val_type_proxy, type_label_for(idx));
    play_sound(snd_option);
    fields_modified = 1;
}

static void write_proxy_vars(FILE *f, const char *proxy_url, const char *noproxy, const int use_export) {
    const char *pfx = use_export ? "export " : "";
    fprintf(f, "%sHTTP_PROXY=%s\n", pfx, proxy_url);
    fprintf(f, "%sHTTPS_PROXY=%s\n", pfx, proxy_url);
    fprintf(f, "%sALL_PROXY=%s\n", pfx, proxy_url);
    fprintf(f, "%shttp_proxy=%s\n", pfx, proxy_url);
    fprintf(f, "%shttps_proxy=%s\n", pfx, proxy_url);
    fprintf(f, "%sall_proxy=%s\n", pfx, proxy_url);
    if (noproxy && *noproxy) {
        fprintf(f, "%sNO_PROXY=%s\n", pfx, noproxy);
        fprintf(f, "%sno_proxy=%s\n", pfx, noproxy);
    }
}

static void write_environment_file(void) {
    const char *server = mux_text_get(ui_val_server_proxy);
    const char *noproxy = mux_text_get(ui_val_no_proxy_proxy);
    const int active = current_enabled() && server && *server;

    char proxy_url[MAX_BUFFER_SIZE];
    if (active) {
        snprintf(proxy_url, sizeof(proxy_url), "%s%s", proxy_schemes[current_type_index()], server);
    }

    FILE *f = fopen("/etc/environment", "w");
    if (f) {
        if (active) write_proxy_vars(f, proxy_url, noproxy, 0);
        fclose(f);
    }

    if (active) {
        mkdir("/etc/profile.d", 0755);
        FILE *pf = fopen("/etc/profile.d/proxy.sh", "w");
        if (pf) {
            write_proxy_vars(pf, proxy_url, noproxy, 1);
            fclose(pf);
        }
    } else {
        remove("/etc/profile.d/proxy.sh");
    }
}

static int save_proxy_options(void) {
    const char *server = mux_text_get(ui_val_server_proxy);
    const char *noproxy = mux_text_get(ui_val_no_proxy_proxy);

    write_text_to_file_atomic(CONF_CONFIG_PATH "settings/network/proxy_enabled", INT, current_enabled());
    write_text_to_file_atomic(CONF_CONFIG_PATH "settings/network/proxy_type", INT, current_type_index());
    write_text_to_file_atomic(CONF_CONFIG_PATH "settings/network/proxy_server", CHAR, server ? server : "");
    write_text_to_file_atomic(CONF_CONFIG_PATH "settings/network/proxy_noproxy", CHAR, noproxy ? noproxy : "");

    write_environment_file();

    refresh_config = 1;
    fields_modified = 0;

    if (current_enabled()) {
        dialogue_init_accept(
            &reboot_dlg, &theme, ui_screen, lang.muxnetproxy.saved, lang.muxnetproxy.reboot, lang.generic.confirm
        );
        dialogue_open(&reboot_dlg, &theme);
        msgbox_active = 1;
        return 0;
    }

    return 1;
}

static void restore_proxy_values(void) {
    mux_text_set(
        ui_val_enabled_proxy, config.settings.network.proxy_enabled ? lang.generic.enabled : lang.generic.disabled
    );
    mux_text_set(ui_val_type_proxy, type_label_for(config.settings.network.proxy_type));
    mux_text_set(ui_val_server_proxy, config.settings.network.proxy_server);

    const char *noproxy = config.settings.network.proxy_noproxy;
    mux_text_set(ui_val_no_proxy_proxy, noproxy && *noproxy ? noproxy : "localhost,127.0.0.1,::1");

    mux_text_set(ui_val_test_proxy, "");
}

static void run_proxy_test(void) {
    const char *server = mux_text_get(ui_val_server_proxy);

    if (!server || !*server) {
        play_sound(snd_error);
        toast_message(lang.muxnetproxy.no_server, tst_wait_s);
        return;
    }

    static char proxy_url[MAX_BUFFER_SIZE];
    snprintf(proxy_url, sizeof(proxy_url), "%s%s", proxy_schemes[current_type_index()], server);

    remove(PROXY_TEST_RESULT);

    test_running = 1;
    mux_text_set(ui_val_test_proxy, lang.muxnetproxy.testing);

    const char *test_args[] = {"curl", "-x",           proxy_url, "-o", "/dev/null",      "-s",
                               "-w",   "%{http_code}", "-m",      "5",  "http://1.1.1.1", NULL};

    run_exec(test_args, A_SIZE(test_args), 1, 0, PROXY_TEST_RESULT, NULL);
}

static void handle_keyboard_ok_press(void) {
    key_show = 0;

    const mux_item_t *e_focused = mux_get_focused(ui_group);

    if (e_focused == ui_lbl_server_proxy) {
        mux_text_set(ui_val_server_proxy, mux_field_get(ui_txt_entry_proxy));
    } else if (e_focused == ui_lbl_no_proxy_proxy) {
        mux_text_set(ui_val_no_proxy_proxy, mux_field_get(ui_txt_entry_proxy));
    }

    reset_osk(key_entry);

    mux_field_set(ui_txt_entry_proxy, "");
    mux_focus_list_watch(ui_group, NULL);

    osk_hide(ui_pnl_entry_proxy);
    fields_modified = 1;
}

static void handle_keyboard_press(void) {
    if (first_open) {
        first_open = 0;
    } else {
        play_sound(snd_keypress);
    }

    mux_item_t *active = mux_is_hidden(key_entry) ? num_entry : key_entry;
    const char *is_key = mux_keys_get_text(active, key_curr);

    if (is_key && strcasecmp(is_key, OSK_DONE) == 0) {
        handle_keyboard_ok_press();
    } else {
        mux_send(active, MUX_ON_PRESS, &key_curr);
    }
}

static void handle_confirm(void) {
    const mux_item_t *e_focused = mux_get_focused(ui_group);

    if (e_focused == ui_lbl_enabled_proxy) {
        cycle_enabled(+1);
        return;
    }

    if (e_focused == ui_lbl_type_proxy) {
        cycle_type(+1);
        return;
    }

    if (e_focused == ui_lbl_test_proxy) {
        if (test_running) return;
        play_sound(snd_confirm);
        run_proxy_test();
        return;
    }

    play_sound(snd_confirm);
    key_curr = 0;
    mux_field_set_secret(ui_txt_entry_proxy, 0);

    mux_show(key_entry);
    mux_clear_state(key_entry, MUX_DISABLED);
    mux_hide(num_entry);
    mux_set_state(num_entry, MUX_DISABLED);

    key_show = 1;
    osk_show(ui_pnl_entry_proxy);
    osk_refresh_labels();

    mux_field_set(ui_txt_entry_proxy, mux_text_get(mux_get_focused(ui_group_value)));
}

static void leave(const int save) {
    if (save && fields_modified && !save_proxy_options()) return;

    write_text_to_file(MUOS_PDI_LOAD, "w", CHAR, "net_proxy");
    mux_input_stop();
}

static void handle_a(void) {
    if (dialogue_active(&reboot_dlg)) {
        dialogue_dismiss(&reboot_dlg);
        write_text_to_file(MUOS_PDI_LOAD, "w", CHAR, "net_proxy");
        mux_input_stop();
        return;
    }

    if (msgbox_active || hold_call) return;

    key_show ? handle_keyboard_press() : handle_confirm();
}

static void handle_b(void) {
    if (hold_call) return;

    if (dialogue_active(&reboot_dlg)) return;

    if (msgbox_active) {
        handle_msgbox_dismiss();
        return;
    }

    if (key_show) {
        key_backspace(ui_txt_entry_proxy);
        return;
    }

    leave_settings(fields_modified, leave);
}

static void handle_b_hold(void) {
    if (dialogue_active(&reboot_dlg)) return;
    if (key_show) key_backspace(ui_txt_entry_proxy);
}

static void handle_select(void) {
    if (dialogue_active(&reboot_dlg) || msgbox_active || hold_call) return;
    if (key_show) key_clear(ui_txt_entry_proxy);
}

static void handle_start(void) {
    if (dialogue_active(&reboot_dlg) || msgbox_active || hold_call) return;
    if (key_show) handle_keyboard_ok_press();
}

static void handle_x(void) {
    if (dialogue_active(&reboot_dlg) || msgbox_active || hold_call) return;

    if (key_show) {
        close_osk(
            mux_has_state(key_entry, MUX_DISABLED) ? num_entry : key_entry, ui_group, ui_txt_entry_proxy,
            ui_pnl_entry_proxy
        );
    }
}

static void handle_y(void) {
    if (msgbox_active || hold_call) return;

    if (key_show == 1) {
        key_space(ui_txt_entry_proxy);
    }
}

static void handle_up(void) {
    if (dialogue_active(&reboot_dlg)) return;

    key_show ? key_up() : handle_list_nav_up();
}

static void handle_up_hold(void) {
    if (dialogue_active(&reboot_dlg)) return;
    key_show ? key_up() : handle_list_nav_up_hold();
}

static void handle_down(void) {
    if (dialogue_active(&reboot_dlg)) return;

    key_show ? key_down() : handle_list_nav_down();
}

static void handle_down_hold(void) {
    if (dialogue_active(&reboot_dlg)) return;
    key_show ? key_down() : handle_list_nav_down_hold();
}

static void handle_left(void) {
    if (dialogue_active(&reboot_dlg)) return;

    if (!key_show) {
        const mux_item_t *focused = mux_get_focused(ui_group);
        if (focused == ui_lbl_enabled_proxy) {
            cycle_enabled(-1);
            return;
        }
        if (focused == ui_lbl_type_proxy) {
            cycle_type(-1);
            return;
        }
    }

    if (key_show) key_left();
}

static void handle_right(void) {
    if (dialogue_active(&reboot_dlg)) return;

    if (!key_show) {
        const mux_item_t *focused = mux_get_focused(ui_group);
        if (focused == ui_lbl_enabled_proxy) {
            cycle_enabled(+1);
            return;
        }
        if (focused == ui_lbl_type_proxy) {
            cycle_type(+1);
            return;
        }
    }

    if (key_show) key_right();
}

static void handle_left_hold(void) {
    if (dialogue_active(&reboot_dlg)) return;

    if (!key_show) {
        const mux_item_t *focused = mux_get_focused(ui_group);
        if (focused == ui_lbl_enabled_proxy) {
            cycle_enabled(-1);
            return;
        }
        if (focused == ui_lbl_type_proxy) {
            cycle_type(-1);
            return;
        }
    }

    if (key_show) key_left();
}

static void handle_right_hold(void) {
    if (dialogue_active(&reboot_dlg)) return;

    if (!key_show) {
        const mux_item_t *focused = mux_get_focused(ui_group);
        if (focused == ui_lbl_enabled_proxy) {
            cycle_enabled(+1);
            return;
        }
        if (focused == ui_lbl_type_proxy) {
            cycle_type(+1);
            return;
        }
    }

    if (key_show) key_right();
}

static void handle_l1(void) {
    if (key_show == 1) {
        key_swap_back();
        return;
    }

    if (!key_show) handle_list_nav_page_up();
}

static void handle_r1(void) {
    if (key_show == 1) {
        key_swap();
        return;
    }

    if (!key_show) handle_list_nav_page_down();
}

static void handle_help(void) {
    if (msgbox_active || progress_onscreen != -1 || !ui_count_static || key_show || hold_call) return;

    play_sound(snd_info_open);
    show_help();
}

static void adjust_panels(void) {
    adjust_panel_priority((mux_item_t *[]) {ui_pnl_footer, ui_pnl_header, ui_pnl_help, ui_pnl_entry_proxy,
                                            ui_pnl_progress_brightness, ui_pnl_progress_volume, ui_pnl_message, NULL});
}

static void init_navigation_group(void) {
    static mux_item_t *ui_objects[ui_count_dynamic];
    static mux_item_t *ui_objects_value[ui_count_dynamic];
    static mux_item_t *ui_objects_glyph[ui_count_dynamic];
    static mux_item_t *ui_objects_panel[ui_count_dynamic];

    INIT_VALUE_ITEM(-1, proxy, enabled, lang.muxnetproxy.enabled, "enabled", "");
    INIT_VALUE_ITEM(-1, proxy, type, lang.muxnetproxy.type, "type", "");
    INIT_VALUE_ITEM(-1, proxy, server, lang.muxnetproxy.server, "server", "");
    INIT_VALUE_ITEM(-1, proxy, no_proxy, lang.muxnetproxy.noproxy, "noproxy", "");
    INIT_VALUE_ITEM(-1, proxy, test, lang.muxnetproxy.test, "test", "");

    reset_ui_groups();
    add_ui_groups(ui_objects, ui_objects_value, ui_objects_glyph, ui_objects_panel, 0);

    gen_step_movement(0, +1, 2, 0, 1);
    nav_moved = 1;
}

static void init_elements(void) {
    adjust_panels();
    header_and_footer_setup();

    setup_nav((struct nav_bar[]) {
        {nav_btn_lr, lang.generic.change}, {nav_btn_a, lang.generic.select}, {nav_btn_b, lang.generic.back}, {0}
    });

#define PROXY(NAME, UDATA) mux_set_data(ui_lbl_##NAME##_proxy, UDATA);
    PROXY_ELEMENTS
#undef PROXY

    overlay_display();
}

static void ui_refresh_task(mux_timer_t *timer __attribute__((unused))) {
    if (test_running && file_exist(PROXY_TEST_RESULT)) {
        char *result = read_line_char_from(PROXY_TEST_RESULT, 1);
        if (result && *result) {
            test_running = 0;

            char msg[MAX_BUFFER_SIZE];
            const int code = safe_atoi(result, 0);
            if (code >= 200 && code < 400) {
                snprintf(msg, sizeof(msg), "%s (HTTP %s)", lang.muxnetproxy.test_ok, result);
            } else if (code == 0) {
                snprintf(msg, sizeof(msg), "%s", lang.muxnetproxy.test_fail);
            } else {
                snprintf(msg, sizeof(msg), "%s (HTTP %s)", lang.muxnetproxy.test_fail, result);
            }

            mux_text_set(ui_val_test_proxy, msg);
        }

        free(result);
    }

    if (nav_moved) {
        if (mux_focus_list_count(ui_group) > 0) adjust_wallpaper_element(ui_group, 0, wall_general);
        adjust_panels();

        if (overlay_image) mux_to_front(overlay_image);

        mux_repaint(ui_pnl_content);
        nav_moved = 0;
    }
}

static void on_key_event(const struct input_event ev) {
    if (ev.code == KEY_ENTER && ev.value == 1) handle_keyboard_ok_press();
    ev.code == KEY_ESC &&ev.value == 1 ? handle_b() : process_key_event(&ev, ui_txt_entry_proxy);
}

int muxnetproxy_main(void) {
    fields_modified = 0;
    test_running = 0;

    remove(PROXY_TEST_RESULT);

    init_module(__func__);
    init_theme(1, 0);

    init_ui_common_screen(&theme, &device, &lang, lang.muxconnect.proxy);
    init_muxnetproxy(ui_screen, ui_pnl_content, &theme);
    init_elements();

    mux_set_data(ui_screen, mux_module);
    mux_text_set(ui_lbl_datetime, get_datetime());

    load_wallpaper(ui_screen, NULL, ui_img_wall, wall_general);

    init_fonts();
    init_navigation_group();

    restore_proxy_values();

    init_osk(ui_pnl_entry_proxy, ui_txt_entry_proxy, 1, 0, OSK_MAX);

    init_timer(ui_refresh_task, NULL);

    mux_input_options input_opts = {
        .swap_axis = theme.misc.navigation_type == 1,
        .press_handler =
            {
                [mux_input_a] = handle_a,
                [mux_input_b] = handle_b,
                [mux_input_x] = handle_x,
                [mux_input_y] = handle_y,
                [mux_input_dpad_up] = handle_up,
                [mux_input_dpad_down] = handle_down,
                [mux_input_dpad_left] = handle_left,
                [mux_input_dpad_right] = handle_right,
                [mux_input_l1] = handle_l1,
                [mux_input_r1] = handle_r1,
                [mux_input_select] = handle_select,
                [mux_input_start] = handle_start,
            },
        .release_handler =
            {
                [mux_input_menu] = handle_help,
            },
        .hold_handler = {
            [mux_input_b] = handle_b_hold,
            [mux_input_dpad_up] = handle_up_hold,
            [mux_input_dpad_down] = handle_down_hold,
            [mux_input_dpad_left] = handle_left_hold,
            [mux_input_dpad_right] = handle_right_hold,
            [mux_input_l1] = handle_l1,
            [mux_input_r1] = handle_r1,
        }
    };

    list_nav_set_callbacks(list_nav_cb_prev, list_nav_cb_next);
    init_input(&input_opts, 1);

    register_key_event_callback(on_key_event);
    orientation_introduce(mux_module, lang.muxconnect.proxy, lang.muxnetproxy.overview);

    mux_input_task(&input_opts);

    return 0;
}
