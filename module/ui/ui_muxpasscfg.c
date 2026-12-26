#include "ui_muxshare.h"
#include "ui_muxpasscfg.h"
#include <common/platform/device.h>

#define PASSCFG(NAME, UDATA)                                                                                           \
    mux_item_t *ui_pnl_##NAME##_passcfg;                                                                               \
    mux_item_t *ui_lbl_##NAME##_passcfg;                                                                               \
    mux_item_t *ui_ico_##NAME##_passcfg;                                                                               \
    mux_item_t *ui_val_##NAME##_passcfg;

PASSCFG_ELEMENTS
#undef PASSCFG

mux_item_t *ui_pnl_entry_passcfg;
mux_item_t *ui_txt_entry_passcfg;

void init_muxpasscfg(mux_item_t *ui_screen, mux_item_t *ui_pnl_content, const struct theme_config *theme) {
#define PASSCFG(NAME, UDATA) CREATE_VALUE_ITEM(passcfg, NAME);
    PASSCFG_ELEMENTS
#undef PASSCFG

    ui_pnl_entry_passcfg = mux_box_new(ui_screen);
    mux_set_width(ui_pnl_entry_passcfg, device.mux.width);
    mux_set_height(ui_pnl_entry_passcfg, device.mux.height);
    mux_set_anchor(ui_pnl_entry_passcfg, MUX_AT_CENTRE);
    mux_set_flow(ui_pnl_entry_passcfg, MUX_FLOW_DOWN_WRAP);
    mux_set_pack(ui_pnl_entry_passcfg, MUX_PACK_CENTRE, MUX_PACK_CENTRE, MUX_PACK_CENTRE);
    mux_hide(ui_pnl_entry_passcfg);
    mux_clear_trait(ui_pnl_entry_passcfg, MUX_SCROLLS);
    mux_look_corner(ui_pnl_entry_passcfg, 0, MUX_BODY);
    mux_look_back_colour(ui_pnl_entry_passcfg, mux_hex(0x000000), MUX_BODY);
    mux_look_back_alpha(ui_pnl_entry_passcfg, 128, MUX_BODY);
    mux_look_border_width(ui_pnl_entry_passcfg, 0, MUX_BODY);
    mux_look_padding(ui_pnl_entry_passcfg, 5, MUX_BODY);
    mux_look_row_gap(ui_pnl_entry_passcfg, 5, MUX_BODY);
    mux_look_column_gap(ui_pnl_entry_passcfg, 5, MUX_BODY);

    ui_txt_entry_passcfg = mux_field_new(ui_pnl_entry_passcfg);
    mux_set_width(ui_txt_entry_passcfg, device.mux.width * 5 / 6);
    mux_set_height(ui_txt_entry_passcfg, MUX_HUG);
    mux_set_anchor(ui_txt_entry_passcfg, MUX_AT_CENTRE);
    mux_field_set_limit(ui_txt_entry_passcfg, 6);
    mux_field_set_one_line(ui_txt_entry_passcfg, 1);
    mux_look_corner(ui_txt_entry_passcfg, theme->osk.radius, MUX_BODY);
    mux_look_border_colour(ui_txt_entry_passcfg, mux_hex(theme->osk.border), MUX_BODY);
    mux_look_border_alpha(ui_txt_entry_passcfg, theme->osk.border_alpha, MUX_BODY);
    mux_look_border_width(ui_txt_entry_passcfg, 2, MUX_BODY);
}
