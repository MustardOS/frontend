#include "muxshare.h"
#include <common/base/totp.h>
#include <common/platform/sysinfo.h>
#include <common/ui/orientation.h>
#include <qrcodegen/qrcodegen.h>
#include "ui/ui_muxwebcode.h"

#define WEBCODE_SECRET OPT_PATH "config/system/landing_secret"

#define QR_VERSION_MOST 10

/* What the screen has to say, decided once on entry. Only state_code shows a code. */
enum webcode_state { state_code, state_no_service, state_no_auth, state_unavailable };

static enum webcode_state screen_state;
static unsigned char code_secret[TOTP_SECRET_SIZE];
static int64_t shown_window = -1;
static int shown_remaining = -1;

static void dashboard_local_address(char *out, const size_t out_size) {
    out[0] = '\0';
    if (!config.web.mdns) return;

    const char *port = config.web.landing_port[0] ? config.web.landing_port : "80";
    const int standard = strcmp(port, "80") == 0;
    char *effective_name = read_line_char_from(RUN_PATH "mdns_name", 1);
    if (effective_name && *effective_name) {
        if (standard)
            snprintf(out, out_size, "http://%s.local", effective_name);
        else
            snprintf(out, out_size, "http://%s.local:%s", effective_name, port);
    }
    free(effective_name);
}

static int dashboard_ip_address(char *out, const size_t out_size) {
    const char *port = config.web.landing_port[0] ? config.web.landing_port : "80";
    const int standard = strcmp(port, "80") == 0;

    char address[64];
    if (!get_any_ipv4_address(address, sizeof(address)) || !address[0]) {
        out[0] = '\0';
        return 0;
    }

    if (standard)
        snprintf(out, out_size, "http://%s", address);
    else
        snprintf(out, out_size, "http://%s:%s", address, port);
    return 1;
}

static int show_address_code(const char *address) {
    static uint32_t *pixels;
    uint8_t scratch[qrcodegen_BUFFER_LEN_FOR_VERSION(QR_VERSION_MOST)];
    uint8_t code[qrcodegen_BUFFER_LEN_FOR_VERSION(QR_VERSION_MOST)];
    if (!qrcodegen_encodeText(
            address, scratch, code, qrcodegen_Ecc_MEDIUM, qrcodegen_VERSION_MIN, QR_VERSION_MOST, qrcodegen_Mask_AUTO,
            true
        ))
        return 0;

    mux_layout_now(ui_qr_address_webcode);
    const int size = mux_get_width(ui_qr_address_webcode);
    const int scale = size / qrcodegen_getSize(code);
    const int margin = (size - qrcodegen_getSize(code) * scale) / 2;
    if (!pixels) pixels = malloc((size_t) size * (size_t) size * sizeof(*pixels));
    if (!pixels || scale <= 0) return 0;

    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            const int dark =
                x >= margin && y >= margin && qrcodegen_getModule(code, (x - margin) / scale, (y - margin) / scale);
            pixels[y * size + x] = dark ? 0xFF000000u : 0xFFFFFFFFu;
        }
    }
    canvas_set_pixels(ui_qr_address_webcode, pixels, size, size, MUX_PIXELS_SOLID);
    return 1;
}

/* Spaces the digits apart so the code stays readable from across a room. */
static void format_code(const char *code, char *out, const size_t out_size) {
    size_t written = 0;

    for (size_t i = 0; code[i] && written + 2 < out_size; ++i) {
        if (i && written + 3 < out_size) out[written++] = ' ';
        out[written++] = code[i];
    }
    out[written] = '\0';
}

static void refresh_code(void) {
    if (screen_state != state_code) return;

    const int64_t now = (int64_t) time(NULL);
    const int64_t window = totp_window(now);
    const int remaining = totp_remaining(now);

    if (window != shown_window) {
        char code[16];
        char spaced[32];

        totp_code(code_secret, window, code, sizeof(code));
        format_code(code, spaced, sizeof(spaced));
        mux_text_set(ui_lbl_code_webcode, spaced);
        shown_window = window;
    }

    /* Only touch the bar and its caption on a whole second, so the screen is not being
       redrawn sixty times over for a countdown that moves once. */
    if (remaining == shown_remaining) return;
    shown_remaining = remaining;

    mux_bar_set(ui_bar_expiry_webcode, remaining);

    char expiry[MAX_BUFFER_SIZE];
    snprintf(expiry, sizeof(expiry), lang.muxwebcode.expires, remaining);
    mux_text_set(ui_lbl_expiry_webcode, expiry);
}

static void ui_refresh_task(mux_timer_t *timer) {
    refresh_code();
    ui_gen_refresh_task(timer);
}

static void handle_b(void) {
    if (hold_call) return;

    if (msgbox_active) {
        handle_msgbox_dismiss();
        return;
    }

    play_sound(snd_back);
    write_text_to_file(MUOS_PDI_LOAD, "w", CHAR, "webcode");

    mux_input_stop();
}

static void handle_help(void) {
    if (msgbox_active || hold_call) return;

    play_sound(snd_info_open);
    show_info_box(lang.muxconnect.webcode, lang.muxwebcode.overview, 0);
}

static void init_elements(void) {
    header_and_footer_setup();

    setup_nav((struct nav_bar[]) {{nav_btn_b, lang.generic.back}, {0}});

    overlay_display();
}

/* Works out what to show, and reads the secret only when a code is actually wanted. */
static void resolve_state(void) {
    if (!config.web.landing) {
        screen_state = state_no_service;
        return;
    }
    if (!config.web.landing_auth) {
        screen_state = state_no_auth;
        return;
    }

    screen_state = totp_secret_load(WEBCODE_SECRET, code_secret) ? state_code : state_unavailable;
}

static void apply_state(void) {
    const int showing_code = screen_state == state_code;
    const int showing_service = screen_state != state_no_service;

    mux_item_t *const code_parts[] = {ui_lbl_code_webcode, ui_pnl_expiry_webcode, ui_lbl_expiry_webcode};

    for (size_t i = 0; i < A_SIZE(code_parts); ++i) {
        if (showing_code)
            mux_show(code_parts[i]);
        else
            mux_hide(code_parts[i]);
    }

    if (showing_code)
        mux_hide(ui_lbl_notice_webcode);
    else
        mux_show(ui_lbl_notice_webcode);

    if (showing_code) {
        mux_bar_set_limits(ui_bar_expiry_webcode, 0, TOTP_STEP);
        refresh_code();
    }

    if (!showing_code) {
        mux_text_set(
            ui_lbl_notice_webcode, screen_state == state_no_service ? lang.muxwebcode.no_service
                                   : screen_state == state_no_auth  ? lang.muxwebcode.no_auth
                                                                    : lang.muxwebcode.unavailable
        );
    }

    char local_address[MAX_BUFFER_SIZE];
    char ip_address[MAX_BUFFER_SIZE];
    dashboard_local_address(local_address, sizeof(local_address));
    const int has_ip_address = showing_service && dashboard_ip_address(ip_address, sizeof(ip_address));

    if (showing_service && local_address[0]) {
        mux_text_print(ui_lbl_local_address_webcode, "%s: %s", lang.muxwebcode.local_address, local_address);
        mux_show(ui_lbl_local_address_webcode);
    } else {
        mux_hide(ui_lbl_local_address_webcode);
    }

    if (has_ip_address) {
        mux_text_print(ui_lbl_ip_address_webcode, "%s: %s", lang.muxwebcode.ip_address, ip_address);
        mux_show(ui_lbl_ip_address_webcode);

        if (show_address_code(ip_address))
            mux_show(ui_pnl_qr_webcode);
        else
            mux_hide(ui_pnl_qr_webcode);
    } else {
        mux_hide(ui_lbl_ip_address_webcode);
        mux_hide(ui_pnl_qr_webcode);
        if (showing_service && showing_code) {
            mux_text_set(ui_lbl_notice_webcode, lang.muxwebcode.no_address);
            mux_show(ui_lbl_notice_webcode);
        }
    }
}

int muxwebcode_main(void) {
    init_module(__func__);
    init_theme(1, 0);

    init_ui_common_screen(&theme, &device, &lang, lang.muxconnect.webcode);
    init_fonts();
    init_muxwebcode(ui_pnl_content, load_font_pass_roller());

    mux_set_data(ui_screen, mux_module);
    mux_text_set(ui_lbl_datetime, get_datetime());

    load_wallpaper(ui_screen, NULL, ui_img_wall, wall_general);

    init_elements();

    resolve_state();
    apply_state();

    init_timer(ui_refresh_task, NULL);

    mux_input_options input_opts = {
        .swap_axis = theme.misc.navigation_type == 1,
        .press_handler = {[mux_input_b] = handle_b},
        .release_handler = {[mux_input_menu] = handle_help}
    };

    init_input(&input_opts, 1);
    orientation_introduce(mux_module, lang.muxconnect.webcode, lang.muxwebcode.overview);

    mux_input_task(&input_opts);

    return 0;
}
