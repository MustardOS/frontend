#include "ui_muxshare.h"
#include "ui_muxwebserv.h"
#include <common/platform/device.h>

#define WEBSERV(NAME, UDATA)                                                                                           \
    mux_item_t *ui_pnl_##NAME##_webserv;                                                                               \
    mux_item_t *ui_lbl_##NAME##_webserv;                                                                               \
    mux_item_t *ui_ico_##NAME##_webserv;                                                                               \
    mux_item_t *ui_val_##NAME##_webserv;

WEBSERV_ELEMENTS
#undef WEBSERV

mux_item_t *ui_pnl_entry_webserv;
mux_item_t *ui_txt_entry_webserv;

void init_muxwebserv(mux_item_t *ui_screen, mux_item_t *ui_pnl_content, const struct theme_config *theme) {
#define WEBSERV(NAME, UDATA) CREATE_VALUE_ITEM(webserv, NAME);
    WEBSERV_ELEMENTS
#undef WEBSERV

    ui_pnl_entry_webserv = mux_box_new(ui_screen);
    mux_set_width(ui_pnl_entry_webserv, device.mux.width);
    mux_set_height(ui_pnl_entry_webserv, device.mux.height);
    mux_set_anchor(ui_pnl_entry_webserv, MUX_AT_CENTRE);
    mux_set_flow(ui_pnl_entry_webserv, MUX_FLOW_DOWN_WRAP);
    mux_set_pack(ui_pnl_entry_webserv, MUX_PACK_CENTRE, MUX_PACK_CENTRE, MUX_PACK_CENTRE);
    mux_hide(ui_pnl_entry_webserv);
    mux_clear_trait(ui_pnl_entry_webserv, MUX_SCROLLS);
    mux_look_corner(ui_pnl_entry_webserv, 0, MUX_BODY);
    mux_look_back_colour(ui_pnl_entry_webserv, mux_hex(0x000000), MUX_BODY);
    mux_look_back_alpha(ui_pnl_entry_webserv, 128, MUX_BODY);
    mux_look_border_width(ui_pnl_entry_webserv, 0, MUX_BODY);
    mux_look_padding(ui_pnl_entry_webserv, 5, MUX_BODY);
    mux_look_row_gap(ui_pnl_entry_webserv, 5, MUX_BODY);
    mux_look_column_gap(ui_pnl_entry_webserv, 5, MUX_BODY);

    ui_txt_entry_webserv = mux_field_new(ui_pnl_entry_webserv);
    mux_set_width(ui_txt_entry_webserv, device.mux.width * 5 / 6);
    mux_set_height(ui_txt_entry_webserv, MUX_HUG);
    mux_set_anchor(ui_txt_entry_webserv, MUX_AT_CENTRE);
    mux_field_set_limit(ui_txt_entry_webserv, OSK_MAX);
    mux_field_set_one_line(ui_txt_entry_webserv, 1);
    mux_look_corner(ui_txt_entry_webserv, theme->osk.radius, MUX_BODY);
    mux_look_border_colour(ui_txt_entry_webserv, mux_hex(theme->osk.border), MUX_BODY);
    mux_look_border_alpha(ui_txt_entry_webserv, theme->osk.border_alpha, MUX_BODY);
    mux_look_border_width(ui_txt_entry_webserv, 2, MUX_BODY);
}
