#include "muxshare.h"
#include <common/ui/orientation.h>
#include "ui/ui_muxpass.h"

#define PASSCODE_NOP "000000"

static int passcode_eq(const char *a, const char *b) {
    unsigned char diff = 0;

    for (size_t i = 0; i < PASSCODE_LEN; i++) {
        diff |= (unsigned char) a[i] ^ (unsigned char) b[i];
    }

    return diff == 0;
}

static int exit_status_muxpass = 0;

struct mux_passcode passcode;

static int p_type;

static char *p_code;
static char *p_msg;

static void init_navigation_group(void) {
    reset_ui_groups();

    for (size_t i = 0; i < PASSCODE_LEN; i++) {
        mux_focus_list_add(ui_group, ui_pass_rollers[i]);
    }
}

static void handle_a(void) {
    char try_code[PASSCODE_LEN + 1];
    for (size_t i = 0; i < PASSCODE_LEN; i++) {
        mux_wheel_get_text(ui_pass_rollers[i], &try_code[i], 2);
    }

    const int code_match = passcode_eq(try_code, p_code);
    const int safety_match =
        strcasecmp(passcode.code.safety, PASSCODE_NOP) != 0 && passcode_eq(try_code, passcode.code.safety);

    if (code_match || safety_match) {
        play_sound(snd_muos);
        exit_status_muxpass = 1;
        mux_input_stop();
    } else {
        play_sound(snd_error);
    }
}

static void handle_b(void) {
    if (msgbox_active) {
        handle_msgbox_dismiss();
        return;
    }

    if (p_type != pct_boot) play_sound(snd_back);

    exit_status_muxpass = 2;
    mux_input_stop();
}

static void handle_up(void) {
    if (msgbox_active) {
        scroll_help_content(1, 0);
        return;
    }

    play_sound(snd_navigate);

    mux_item_t *e_focused = mux_get_focused(ui_group);
    mux_wheel_set(e_focused, mux_wheel_get(e_focused) - 1);
}

static void handle_down(void) {
    if (msgbox_active) {
        scroll_help_content(-1, 0);
        return;
    }

    play_sound(snd_navigate);

    mux_item_t *e_focused = mux_get_focused(ui_group);
    mux_wheel_set(e_focused, mux_wheel_get(e_focused) + 1);
}

static void handle_left(void) {
    if (first_open) {
        first_open = 0;
    } else {
        play_sound(snd_navigate);
    }
    nav_prev(ui_group, 1);
}

static void handle_right(void) {
    if (first_open) {
        first_open = 0;
    } else {
        play_sound(snd_navigate);
    }
    nav_next(ui_group, 1);
}

static void adjust_panels(void) {
    adjust_panel_priority((mux_item_t *[]) {ui_pnl_footer, ui_pnl_header, NULL});
}

static void init_elements(void) {
    adjust_panels();
    header_and_footer_setup();

    setup_nav((struct nav_bar[]) {{nav_btn_a, lang.generic.check}, {nav_btn_b, lang.generic.back}, {0}});

    if (p_type == pct_boot) nav_show_text(nav_btn_b, lang.muxpass.shutdown);

    overlay_display();
}

int muxpass_main(const int auth_type) {
    p_type = auth_type;
    exit_status_muxpass = 0;

    init_module(__func__);
    load_passcode(&passcode);

    if (p_type == pct_boot) {
        p_code = passcode.code.boot;
        p_msg = passcode.message.boot;
    } else if (p_type == pct_config) {
        p_code = passcode.code.setting;
        p_msg = passcode.message.setting;
    } else if (p_type == pct_launch) {
        p_code = passcode.code.launch;
        p_msg = passcode.message.launch;
    } else {
        return 2;
    }

    if (strcasecmp(p_code, PASSCODE_NOP) == 0) return 1;

    init_theme(0, 0);

    init_ui_common_screen(&theme, &device, &lang, lang.muxpass.title);
    init_elements();
    init_fonts();
    init_muxpass(ui_pnl_content, load_font_pass_roller());

    if (strlen(p_msg) > 1) toast_message(p_msg, tst_wait_f);

    mux_set_data(ui_screen, mux_module);
    mux_text_set(ui_lbl_datetime, get_datetime());

    load_wallpaper(ui_screen, NULL, ui_img_wall, wall_general);

    init_navigation_group();

    init_timer(NULL, NULL);
    refresh_screen(ui_screen, 1);

    mux_input_options input_opts = {
        .swap_axis = theme.misc.navigation_type == 1,
        .press_handler =
            {
                [mux_input_a] = handle_a,
                [mux_input_b] = handle_b,
                [mux_input_dpad_up] = handle_up,
                [mux_input_dpad_down] = handle_down,
                [mux_input_dpad_left] = handle_left,
                [mux_input_dpad_right] = handle_right,
            },
        .release_handler = {0},
        .hold_handler = {
            [mux_input_dpad_up] = handle_up,
            [mux_input_dpad_down] = handle_down,
            [mux_input_dpad_left] = handle_left,
            [mux_input_dpad_right] = handle_right,
        }
    };

    init_input(&input_opts, 1);
    orientation_introduce(mux_module, lang.muxpass.title, lang.muxpass.overview);

    mux_input_task(&input_opts);

    return exit_status_muxpass;
}
