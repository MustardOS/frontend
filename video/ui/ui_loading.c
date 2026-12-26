#include "ui_loading.h"

#include <common/config/capability.h>
#include <common/display/theme.h>
#include <common/platform/display.h>
#include <common/ui/common.h>
#include <common/ui/font.h>
#include <mux/mux.h>

static mux_item_t *loading_dim;
static mux_item_t *loading_panel;
static mux_item_t *loading_label;
static mux_item_t *loading_separator;
static mux_item_t *loading_detail;

static void style_plain(mux_item_t *object) {
    mux_clear_trait(object, MUX_SCROLLS);
    mux_look_padding(object, 0, MUX_BODY);
    mux_look_border_width(object, 0, MUX_BODY);
}

void video_loading_prepare_content(void) {
    if (!ui_screen || !mux_exists(ui_screen)) return;
    mux_look_back_alpha(ui_screen, MUX_ALPHA_NONE, MUX_BODY);
    set_gradient_visible(0);
    if (ui_pnl_wall && mux_exists(ui_pnl_wall)) mux_hide(ui_pnl_wall);
    if (ui_pnl_header && mux_exists(ui_pnl_header)) mux_hide(ui_pnl_header);
    if (ui_pnl_content && mux_exists(ui_pnl_content)) mux_hide(ui_pnl_content);
    if (ui_pnl_footer && mux_exists(ui_pnl_footer)) mux_hide(ui_pnl_footer);
    display_clear_ui_layer();
    mux_repaint(ui_screen);
    mux_draw_now();
    display_set_ui_hidden(0);
}

static void
video_loading_show_detail_alpha(const char *message, const char *detail, const mux_alpha_t background_alpha) {
    if (!message || !message[0] || !ui_screen || !mux_exists(ui_screen) || !capable(cap_loading)) return;
    if (loading_label && mux_exists(loading_label)) {
        mux_text_set(loading_label, message);
        mux_look_back_alpha(loading_dim, background_alpha, MUX_BODY);
        if (detail && detail[0]) {
            mux_text_set(loading_detail, detail);
            mux_show(loading_separator);
            mux_show(loading_detail);
        } else {
            mux_hide(loading_separator);
            mux_hide(loading_detail);
        }
        mux_to_front(loading_dim);
        mux_to_front(loading_panel);
        mux_repaint(ui_screen);
        mux_draw_now();
        display_composite_frame();
        return;
    }

    loading_dim = mux_box_new(ui_screen);
    style_plain(loading_dim);
    mux_set_size(loading_dim, mux_screen_width(), mux_screen_height());
    mux_place(loading_dim, MUX_AT_CENTRE, 0, 0);
    mux_look_back_colour(loading_dim, mux_hex(0x000000), MUX_BODY);
    mux_look_back_alpha(loading_dim, background_alpha, MUX_BODY);

    loading_panel = mux_box_new(ui_screen);
    mux_clear_trait(loading_panel, MUX_SCROLLS);
    mux_set_width(loading_panel, MUX_PERCENT(70));
    mux_set_height(loading_panel, MUX_HUG);
    mux_place(loading_panel, MUX_AT_CENTRE, 0, 0);
    mux_look_back_colour(loading_panel, mux_hex(theme.dialogue.background), MUX_BODY);
    mux_look_back_alpha(loading_panel, theme.dialogue.background_alpha, MUX_BODY);
    mux_look_border_width(loading_panel, 1, MUX_BODY);
    mux_look_border_colour(loading_panel, mux_hex(theme.dialogue.border), MUX_BODY);
    mux_look_border_alpha(loading_panel, theme.dialogue.border_alpha, MUX_BODY);
    mux_look_corner(loading_panel, theme.dialogue.radius.main, MUX_BODY);
    mux_look_padding(loading_panel, 18, MUX_BODY);
    mux_look_row_gap(loading_panel, 8, MUX_BODY);
    mux_set_flow(loading_panel, MUX_FLOW_DOWN);
    mux_set_pack(loading_panel, MUX_PACK_CENTRE, MUX_PACK_CENTRE, MUX_PACK_CENTRE);

    loading_label = mux_text_new(loading_panel);
    mux_text_set(loading_label, message);
    mux_text_set_fit(loading_label, MUX_FIT_WRAP);
    mux_set_width(loading_label, MUX_PERCENT(100));
    mux_look_text_side(loading_label, MUX_TEXT_CENTRE, MUX_BODY);
    mux_look_text_colour(loading_label, mux_hex(theme.dialogue.content), MUX_BODY);

    loading_separator = mux_box_new(loading_panel);
    style_plain(loading_separator);
    mux_set_size(loading_separator, MUX_PERCENT(45), 1);
    mux_look_back_colour(loading_separator, mux_hex(theme.dialogue.border), MUX_BODY);
    mux_look_back_alpha(loading_separator, theme.dialogue.border_alpha, MUX_BODY);

    loading_detail = mux_text_new(loading_panel);
    mux_text_set_fit(loading_detail, MUX_FIT_WRAP);
    mux_set_width(loading_detail, MUX_PERCENT(100));
    mux_look_text_side(loading_detail, MUX_TEXT_CENTRE, MUX_BODY);
    mux_look_text_colour(loading_detail, mux_hex(theme.dialogue.content), MUX_BODY);
    if (detail && detail[0]) {
        mux_text_set(loading_detail, detail);
    } else {
        mux_hide(loading_separator);
        mux_hide(loading_detail);
    }

    mux_to_front(loading_dim);
    mux_to_front(loading_panel);
    mux_layout_now(ui_screen);
    mux_repaint(ui_screen);
    mux_draw_now();
    display_composite_frame();
}

void video_loading_show_detail(const char *message, const char *detail, const int opaque) {
    video_loading_show_detail_alpha(message, detail, opaque ? MUX_ALPHA_FULL : theme.dialogue.dim_alpha);
}

void video_loading_show_transparent(const char *message, const char *detail) {
    video_loading_show_detail_alpha(message, detail, MUX_ALPHA_NONE);
}

void video_loading_show(const char *message) {
    video_loading_show_detail(message, NULL, 0);
}

void video_loading_hide(void) {
    if (loading_panel && mux_exists(loading_panel)) mux_remove(loading_panel);
    if (loading_dim && mux_exists(loading_dim)) mux_remove(loading_dim);
    loading_panel = NULL;
    loading_dim = NULL;
    loading_label = NULL;
    loading_separator = NULL;
    loading_detail = NULL;
    if (ui_screen && mux_exists(ui_screen)) {
        mux_repaint(ui_screen);
        mux_draw_now();
    }
}
