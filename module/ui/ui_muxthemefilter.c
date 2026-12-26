#include "ui_muxshare.h"
#include "ui_muxthemefilter.h"
#include <common/platform/device.h>

#define THEMEFILTER(NAME, UDATA)                                                                                       \
    mux_item_t *ui_pnl_##NAME##_themefilter;                                                                           \
    mux_item_t *ui_lbl_##NAME##_themefilter;                                                                           \
    mux_item_t *ui_ico_##NAME##_themefilter;                                                                           \
    mux_item_t *ui_dro_##NAME##_themefilter;

THEMEFILTER_ELEMENTS
#undef THEMEFILTER

mux_item_t *ui_pnl_lookup_themefilter;
mux_item_t *ui_lbl_lookup_themefilter;
mux_item_t *ui_ico_lookup_themefilter;
mux_item_t *ui_val_lookup_themefilter;

mux_item_t *ui_pnl_entry_themefilter;
mux_item_t *ui_txt_entry_themefilter;

void init_muxthemefilter(mux_item_t *ui_screen, mux_item_t *ui_pnl_content, const struct theme_config *theme) {
#define THEMEFILTER(NAME, UDATA) CREATE_OPTION_ITEM(themefilter, NAME);
    THEMEFILTER_ELEMENTS
#undef THEMEFILTER

    CREATE_VALUE_ITEM(themefilter, lookup);

    ui_pnl_entry_themefilter = mux_box_new(ui_screen);
    mux_set_width(ui_pnl_entry_themefilter, device.mux.width);
    mux_set_height(ui_pnl_entry_themefilter, device.mux.height);
    mux_set_anchor(ui_pnl_entry_themefilter, MUX_AT_CENTRE);
    mux_set_flow(ui_pnl_entry_themefilter, MUX_FLOW_DOWN_WRAP);
    mux_set_pack(ui_pnl_entry_themefilter, MUX_PACK_CENTRE, MUX_PACK_CENTRE, MUX_PACK_CENTRE);
    mux_hide(ui_pnl_entry_themefilter);
    mux_clear_trait(ui_pnl_entry_themefilter, MUX_SCROLLS);
    mux_look_corner(ui_pnl_entry_themefilter, 0, MUX_BODY);
    mux_look_back_colour(ui_pnl_entry_themefilter, mux_hex(0x000000), MUX_BODY);
    mux_look_back_alpha(ui_pnl_entry_themefilter, 128, MUX_BODY);
    mux_look_border_width(ui_pnl_entry_themefilter, 0, MUX_BODY);
    mux_look_padding_left(ui_pnl_entry_themefilter, 5, MUX_BODY);
    mux_look_padding_right(ui_pnl_entry_themefilter, 5, MUX_BODY);
    mux_look_padding_top(ui_pnl_entry_themefilter, 5, MUX_BODY);
    mux_look_padding_bottom(ui_pnl_entry_themefilter, 5, MUX_BODY);
    mux_look_row_gap(ui_pnl_entry_themefilter, 5, MUX_BODY);
    mux_look_column_gap(ui_pnl_entry_themefilter, 5, MUX_BODY);

    ui_txt_entry_themefilter = mux_field_new(ui_pnl_entry_themefilter);
    mux_set_width(ui_txt_entry_themefilter, device.mux.width * 5 / 6);
    mux_set_height(ui_txt_entry_themefilter, MUX_HUG);
    mux_set_anchor(ui_txt_entry_themefilter, MUX_AT_CENTRE);
    mux_field_set_limit(ui_txt_entry_themefilter, 1024);
    mux_field_set_one_line(ui_txt_entry_themefilter, 1);
    mux_look_corner(ui_txt_entry_themefilter, theme->osk.radius, MUX_BODY);
    mux_look_border_colour(ui_txt_entry_themefilter, mux_hex(theme->osk.border), MUX_BODY);
    mux_look_border_alpha(ui_txt_entry_themefilter, theme->osk.border_alpha, MUX_BODY);
    mux_look_border_width(ui_txt_entry_themefilter, 2, MUX_BODY);
}
