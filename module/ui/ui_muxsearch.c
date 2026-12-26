#include "ui_muxshare.h"
#include "ui_muxsearch.h"
#include <common/platform/device.h>

#define SEARCH(NAME, UDATA)                                                                                            \
    mux_item_t *ui_pnl_##NAME##_search;                                                                                \
    mux_item_t *ui_lbl_##NAME##_search;                                                                                \
    mux_item_t *ui_ico_##NAME##_search;                                                                                \
    mux_item_t *ui_val_##NAME##_search;

SEARCH_ELEMENTS
#undef SEARCH

mux_item_t *ui_pnl_entry_search;
mux_item_t *ui_txt_entry_search;

void init_muxsearch(mux_item_t *ui_screen, mux_item_t *ui_pnl_content, const struct theme_config *theme) {
#define SEARCH(NAME, UDATA) CREATE_VALUE_ITEM(search, NAME);
    SEARCH_ELEMENTS
#undef SEARCH

    ui_pnl_entry_search = mux_box_new(ui_screen);
    mux_set_width(ui_pnl_entry_search, device.mux.width);
    mux_set_height(ui_pnl_entry_search, device.mux.height);
    mux_set_anchor(ui_pnl_entry_search, MUX_AT_CENTRE);
    mux_set_flow(ui_pnl_entry_search, MUX_FLOW_DOWN_WRAP);
    mux_set_pack(ui_pnl_entry_search, MUX_PACK_CENTRE, MUX_PACK_CENTRE, MUX_PACK_CENTRE);
    mux_hide(ui_pnl_entry_search);
    mux_clear_trait(ui_pnl_entry_search, MUX_SCROLLS);
    mux_look_corner(ui_pnl_entry_search, 0, MUX_BODY);
    mux_look_back_colour(ui_pnl_entry_search, mux_hex(0x000000), MUX_BODY);
    mux_look_back_alpha(ui_pnl_entry_search, 128, MUX_BODY);
    mux_look_border_width(ui_pnl_entry_search, 0, MUX_BODY);
    mux_look_padding_left(ui_pnl_entry_search, 5, MUX_BODY);
    mux_look_padding_right(ui_pnl_entry_search, 5, MUX_BODY);
    mux_look_padding_top(ui_pnl_entry_search, 5, MUX_BODY);
    mux_look_padding_bottom(ui_pnl_entry_search, 5, MUX_BODY);
    mux_look_row_gap(ui_pnl_entry_search, 5, MUX_BODY);
    mux_look_column_gap(ui_pnl_entry_search, 5, MUX_BODY);

    ui_txt_entry_search = mux_field_new(ui_pnl_entry_search);
    mux_set_width(ui_txt_entry_search, device.mux.width * 5 / 6);
    mux_set_height(ui_txt_entry_search, MUX_HUG);
    mux_set_anchor(ui_txt_entry_search, MUX_AT_CENTRE);
    mux_field_set_limit(ui_txt_entry_search, 1024);
    mux_field_set_one_line(ui_txt_entry_search, 1);
    mux_look_corner(ui_txt_entry_search, theme->osk.radius, MUX_BODY);
    mux_look_border_colour(ui_txt_entry_search, mux_hex(theme->osk.border), MUX_BODY);
    mux_look_border_alpha(ui_txt_entry_search, theme->osk.border_alpha, MUX_BODY);
    mux_look_border_width(ui_txt_entry_search, 2, MUX_BODY);
}
