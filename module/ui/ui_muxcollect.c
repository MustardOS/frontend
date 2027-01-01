#include "ui_muxcollect.h"
#include <common/platform/device.h>
#include <common/ui/common.h>

mux_item_t *ui_lbl_counter_collect;

mux_item_t *ui_pnl_entry_collect;
mux_item_t *ui_txt_entry_collect;

void init_muxcollect(mux_item_t *ui_screen, const struct theme_config *theme) {
    ui_lbl_counter_collect = mux_text_new(ui_screen);
    mux_text_set(ui_lbl_counter_collect, "");
    mux_set_width(ui_lbl_counter_collect, MUX_HUG);
    mux_set_height(ui_lbl_counter_collect, MUX_HUG);
    mux_set_anchor(ui_lbl_counter_collect, MUX_AT_CENTRE);
    mux_text_set(ui_lbl_counter_collect, "");
    mux_hide(ui_lbl_counter_collect);
    mux_clear_trait(ui_lbl_counter_collect, MUX_SCROLLS);
    mux_look_text_colour(ui_lbl_counter_collect, mux_hex(theme->counter.text), MUX_BODY);
    mux_look_text_alpha(ui_lbl_counter_collect, theme->counter.text_alpha, MUX_BODY);
    mux_look_text_side(ui_lbl_counter_collect, MUX_TEXT_CENTRE, MUX_BODY);
    mux_look_back_colour(ui_lbl_counter_collect, mux_hex(theme->counter.background), MUX_BODY);
    mux_look_back_alpha(ui_lbl_counter_collect, theme->counter.background_alpha, MUX_BODY);
    mux_look_border_colour(ui_lbl_counter_collect, mux_hex(theme->counter.border_colour), MUX_BODY);
    mux_look_border_alpha(ui_lbl_counter_collect, theme->counter.border_alpha, MUX_BODY);
    mux_look_border_width(ui_lbl_counter_collect, theme->counter.border_width, MUX_BODY);
    mux_look_padding_left(ui_lbl_counter_collect, theme->counter.padding_around, MUX_BODY);
    mux_look_padding_right(ui_lbl_counter_collect, theme->counter.padding_around, MUX_BODY);
    mux_look_padding_top(ui_lbl_counter_collect, theme->counter.padding_around, MUX_BODY);
    mux_look_padding_bottom(ui_lbl_counter_collect, theme->counter.padding_around, MUX_BODY);
    mux_look_corner(ui_lbl_counter_collect, theme->counter.radius, MUX_BODY);
    mux_set_y(ui_lbl_counter_collect, theme->counter.padding_top);
    apply_counter_shadow(ui_lbl_counter_collect, theme);

    switch (theme->counter.alignment) {
        case 1:
            mux_set_anchor(ui_lbl_counter_collect, MUX_AT_TOP);
            break;
        case 2:
            mux_set_anchor(ui_lbl_counter_collect, MUX_AT_TOP_RIGHT);
            mux_set_x(ui_lbl_counter_collect, -theme->counter.padding_side);
            break;
        default:
            mux_set_anchor(ui_lbl_counter_collect, MUX_AT_TOP_LEFT);
            mux_set_x(ui_lbl_counter_collect, theme->counter.padding_side);
            break;
    }

    ui_pnl_entry_collect = mux_box_new(ui_screen);
    mux_set_width(ui_pnl_entry_collect, device.mux.width);
    mux_set_height(ui_pnl_entry_collect, device.mux.height);
    mux_set_anchor(ui_pnl_entry_collect, MUX_AT_CENTRE);
    mux_set_flow(ui_pnl_entry_collect, MUX_FLOW_DOWN_WRAP);
    mux_set_pack(ui_pnl_entry_collect, MUX_PACK_CENTRE, MUX_PACK_CENTRE, MUX_PACK_CENTRE);
    mux_hide(ui_pnl_entry_collect);
    mux_clear_trait(ui_pnl_entry_collect, MUX_SCROLLS);
    mux_look_corner(ui_pnl_entry_collect, 0, MUX_BODY);
    mux_look_back_colour(ui_pnl_entry_collect, mux_hex(0x000000), MUX_BODY);
    mux_look_back_alpha(ui_pnl_entry_collect, 128, MUX_BODY);
    mux_look_border_width(ui_pnl_entry_collect, 0, MUX_BODY);
    mux_look_padding_left(ui_pnl_entry_collect, 5, MUX_BODY);
    mux_look_padding_right(ui_pnl_entry_collect, 5, MUX_BODY);
    mux_look_padding_top(ui_pnl_entry_collect, 5, MUX_BODY);
    mux_look_padding_bottom(ui_pnl_entry_collect, 5, MUX_BODY);
    mux_look_row_gap(ui_pnl_entry_collect, 5, MUX_BODY);
    mux_look_column_gap(ui_pnl_entry_collect, 5, MUX_BODY);

    ui_txt_entry_collect = mux_field_new(ui_pnl_entry_collect);
    mux_set_width(ui_txt_entry_collect, device.mux.width * 5 / 6);
    mux_set_height(ui_txt_entry_collect, MUX_HUG);
    mux_set_anchor(ui_txt_entry_collect, MUX_AT_CENTRE);
    mux_field_set_limit(ui_txt_entry_collect, 1024);
    mux_field_set_one_line(ui_txt_entry_collect, 1);
    mux_look_corner(ui_txt_entry_collect, theme->osk.radius, MUX_BODY);
    mux_look_border_colour(ui_txt_entry_collect, mux_hex(theme->osk.border), MUX_BODY);
    mux_look_border_alpha(ui_txt_entry_collect, theme->osk.border_alpha, MUX_BODY);
    mux_look_border_width(ui_txt_entry_collect, 2, MUX_BODY);
}
