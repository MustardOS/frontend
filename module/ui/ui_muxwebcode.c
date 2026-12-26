#include "ui_muxshare.h"
#include "ui_muxwebcode.h"

#include <common/display/theme.h>
#include <common/platform/device.h>
#include <common/ui/image.h>

mux_item_t *ui_lbl_code_webcode;
mux_item_t *ui_pnl_expiry_webcode;
mux_item_t *ui_bar_expiry_webcode;
mux_item_t *ui_lbl_expiry_webcode;
mux_item_t *ui_pnl_qr_webcode;
mux_item_t *ui_qr_address_webcode;
mux_item_t *ui_lbl_local_address_webcode;
mux_item_t *ui_lbl_ip_address_webcode;
mux_item_t *ui_lbl_notice_webcode;

static mux_item_t *make_label(mux_item_t *parent, const int alpha) {
    mux_item_t *label = mux_text_new(parent);

    mux_text_set(label, "");
    mux_set_width(label, MUX_PERCENT(100));
    mux_set_height(label, MUX_HUG);
    mux_text_set_fit(label, MUX_FIT_WRAP);
    mux_clear_trait(label, MUX_SCROLLS);
    mux_look_text_colour(label, mux_hex(theme.list_default.text), MUX_BODY);
    mux_look_text_alpha(label, alpha, MUX_BODY);
    mux_look_text_side(label, MUX_TEXT_CENTRE, MUX_BODY);

    return label;
}

void init_muxwebcode(mux_item_t *ui_pnl_content, const mux_font_t *code_font) {
    mux_set_flow(ui_pnl_content, MUX_FLOW_ACROSS);
    mux_set_pack(ui_pnl_content, MUX_PACK_CENTRE, MUX_PACK_CENTRE, MUX_PACK_CENTRE);
    mux_clear_trait(ui_pnl_content, MUX_SCROLLS);
    mux_look_column_gap(ui_pnl_content, 16, MUX_BODY);
    mux_look_padding_left(ui_pnl_content, 20, MUX_BODY);

    int qr_size = device.mux.height <= 240 ? 96 : device.mux.height <= 480 ? 144 : 192;
    ui_pnl_qr_webcode = mux_box_new(ui_pnl_content);
    mux_set_size(ui_pnl_qr_webcode, qr_size + 16, qr_size + 16);
    mux_clear_trait(ui_pnl_qr_webcode, MUX_SCROLLS);
    mux_look_back_colour(ui_pnl_qr_webcode, mux_hex(0xffffff), MUX_BODY);
    mux_look_back_alpha(ui_pnl_qr_webcode, MUX_ALPHA_FULL, MUX_BODY);
    mux_look_border_width(ui_pnl_qr_webcode, 0, MUX_BODY);
    mux_look_corner(ui_pnl_qr_webcode, device.mux.height <= 480 ? 8 : 12, MUX_BODY);
    mux_look_padding(ui_pnl_qr_webcode, 8, MUX_BODY);

    ui_qr_address_webcode = canvas_create(ui_pnl_qr_webcode);
    mux_set_size(ui_qr_address_webcode, qr_size, qr_size);
    mux_set_trait(ui_qr_address_webcode, MUX_SHADOWLESS);
    mux_place_centre(ui_qr_address_webcode);

    mux_item_t *ui_pnl_details_webcode = mux_box_new(ui_pnl_content);
    mux_set_width(ui_pnl_details_webcode, 1);
    mux_set_height(ui_pnl_details_webcode, MUX_HUG);
    mux_set_grow(ui_pnl_details_webcode, 1);
    mux_set_flow(ui_pnl_details_webcode, MUX_FLOW_DOWN);
    mux_set_pack(ui_pnl_details_webcode, MUX_PACK_CENTRE, MUX_PACK_CENTRE, MUX_PACK_CENTRE);
    mux_clear_trait(ui_pnl_details_webcode, MUX_SCROLLS);
    mux_look_back_alpha(ui_pnl_details_webcode, 0, MUX_BODY);
    mux_look_border_width(ui_pnl_details_webcode, 0, MUX_BODY);
    mux_look_padding(ui_pnl_details_webcode, 0, MUX_BODY);
    mux_look_row_gap(ui_pnl_details_webcode, 10, MUX_BODY);

    ui_lbl_code_webcode = make_label(ui_pnl_details_webcode, theme.list_default.text_alpha);
    mux_look_letter_gap(ui_lbl_code_webcode, device.mux.width >= 1280 ? 16 : 10, MUX_BODY);
    if (code_font) mux_look_font(ui_lbl_code_webcode, code_font, MUX_BODY);

    ui_pnl_expiry_webcode = mux_box_new(ui_pnl_details_webcode);
    mux_set_width(ui_pnl_expiry_webcode, MUX_PERCENT(60));
    mux_set_height(ui_pnl_expiry_webcode, 10);
    mux_clear_trait(ui_pnl_expiry_webcode, MUX_SCROLLS);
    mux_look_back_alpha(ui_pnl_expiry_webcode, 0, MUX_BODY);
    mux_look_border_width(ui_pnl_expiry_webcode, 0, MUX_BODY);
    mux_look_padding(ui_pnl_expiry_webcode, 0, MUX_BODY);

    ui_bar_expiry_webcode = mux_bar_new(ui_pnl_expiry_webcode);
    mux_set_width(ui_bar_expiry_webcode, MUX_PERCENT(100));
    mux_set_height(ui_bar_expiry_webcode, 10);
    mux_set_anchor(ui_bar_expiry_webcode, MUX_AT_CENTRE);
    mux_look_back_colour(ui_bar_expiry_webcode, mux_hex(theme.verbose_boot.text), MUX_BODY);
    mux_look_back_alpha(ui_bar_expiry_webcode, 25, MUX_BODY);
    mux_look_back_colour(ui_bar_expiry_webcode, mux_hex(theme.verbose_boot.text), MUX_FILL);
    mux_look_back_alpha(ui_bar_expiry_webcode, MUX_ALPHA_FULL, MUX_FILL);

    ui_lbl_expiry_webcode = make_label(ui_pnl_details_webcode, theme.list_default.text_alpha / 2);
    ui_lbl_local_address_webcode = make_label(ui_pnl_details_webcode, theme.list_default.text_alpha);
    ui_lbl_ip_address_webcode = make_label(ui_pnl_details_webcode, theme.list_default.text_alpha);
    ui_lbl_notice_webcode = make_label(ui_pnl_details_webcode, theme.list_default.text_alpha);
}
