#include "ui_muxshare.h"
#include "ui_muxbtdev.h"
#include <common/platform/device.h>

#define BTDEV_INFO(NAME, UDATA)                                                                                        \
    mux_item_t *ui_pnl_##NAME##_btdev;                                                                                 \
    mux_item_t *ui_lbl_##NAME##_btdev;                                                                                 \
    mux_item_t *ui_ico_##NAME##_btdev;                                                                                 \
    mux_item_t *ui_val_##NAME##_btdev;

BTDEV_INFO_ELEMENTS
#undef BTDEV_INFO

#define BTDEV_ACT(NAME, UDATA)                                                                                         \
    mux_item_t *ui_pnl_##NAME##_btdev;                                                                                 \
    mux_item_t *ui_lbl_##NAME##_btdev;                                                                                 \
    mux_item_t *ui_ico_##NAME##_btdev;                                                                                 \
    mux_item_t *ui_dro_##NAME##_btdev;

BTDEV_ACT_ELEMENTS
#undef BTDEV_ACT

mux_item_t *ui_pnl_entry_btdev;
mux_item_t *ui_txt_entry_btdev;

void init_muxbtdev(mux_item_t *ui_screen, mux_item_t *ui_pnl_content, const struct theme_config *theme) {
#define BTDEV_INFO(NAME, UDATA) CREATE_VALUE_ITEM(btdev, NAME);
    BTDEV_INFO_ELEMENTS
#undef BTDEV_INFO

#define BTDEV_ACT(NAME, UDATA) CREATE_OPTION_ITEM(btdev, NAME);
    BTDEV_ACT_ELEMENTS
#undef BTDEV_ACT

    ui_pnl_entry_btdev = mux_box_new(ui_screen);
    mux_set_width(ui_pnl_entry_btdev, device.mux.width);
    mux_set_height(ui_pnl_entry_btdev, device.mux.height);
    mux_set_anchor(ui_pnl_entry_btdev, MUX_AT_CENTRE);
    mux_set_flow(ui_pnl_entry_btdev, MUX_FLOW_DOWN_WRAP);
    mux_set_pack(ui_pnl_entry_btdev, MUX_PACK_CENTRE, MUX_PACK_CENTRE, MUX_PACK_CENTRE);
    mux_hide(ui_pnl_entry_btdev);
    mux_clear_trait(ui_pnl_entry_btdev, MUX_SCROLLS);
    mux_look_corner(ui_pnl_entry_btdev, 0, MUX_BODY);
    mux_look_back_colour(ui_pnl_entry_btdev, mux_hex(0x000000), MUX_BODY);
    mux_look_back_alpha(ui_pnl_entry_btdev, 128, MUX_BODY);
    mux_look_border_width(ui_pnl_entry_btdev, 0, MUX_BODY);
    mux_look_padding_left(ui_pnl_entry_btdev, 5, MUX_BODY);
    mux_look_padding_right(ui_pnl_entry_btdev, 5, MUX_BODY);
    mux_look_padding_top(ui_pnl_entry_btdev, 5, MUX_BODY);
    mux_look_padding_bottom(ui_pnl_entry_btdev, 5, MUX_BODY);
    mux_look_row_gap(ui_pnl_entry_btdev, 5, MUX_BODY);
    mux_look_column_gap(ui_pnl_entry_btdev, 5, MUX_BODY);

    ui_txt_entry_btdev = mux_field_new(ui_pnl_entry_btdev);
    mux_set_width(ui_txt_entry_btdev, device.mux.width * 5 / 6);
    mux_set_height(ui_txt_entry_btdev, MUX_HUG);
    mux_set_anchor(ui_txt_entry_btdev, MUX_AT_CENTRE);
    mux_field_set_limit(ui_txt_entry_btdev, OSK_MAX);
    mux_field_set_one_line(ui_txt_entry_btdev, 1);
    mux_look_corner(ui_txt_entry_btdev, theme->osk.radius, MUX_BODY);
    mux_look_border_colour(ui_txt_entry_btdev, mux_hex(theme->osk.border), MUX_BODY);
    mux_look_border_alpha(ui_txt_entry_btdev, theme->osk.border_alpha, MUX_BODY);
    mux_look_border_width(ui_txt_entry_btdev, 2, MUX_BODY);
}
