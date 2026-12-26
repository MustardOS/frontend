#include "ui_muxactivity.h"
#include <common/ui/common.h>

mux_item_t *ui_lbl_counter_activity;

void init_muxactivity(mux_item_t *ui_screen, const struct theme_config *theme) {
    ui_lbl_counter_activity = mux_text_new(ui_screen);
    mux_text_set(ui_lbl_counter_activity, "");
    mux_set_width(ui_lbl_counter_activity, MUX_HUG);
    mux_set_height(ui_lbl_counter_activity, MUX_HUG);
    mux_set_anchor(ui_lbl_counter_activity, MUX_AT_CENTRE);
    mux_text_set(ui_lbl_counter_activity, "");
    mux_hide(ui_lbl_counter_activity);
    mux_clear_trait(ui_lbl_counter_activity, MUX_SCROLLS);
    mux_look_text_colour(ui_lbl_counter_activity, mux_hex(theme->counter.text), MUX_BODY);
    mux_look_text_alpha(ui_lbl_counter_activity, theme->counter.text_alpha, MUX_BODY);
    mux_look_text_side(ui_lbl_counter_activity, MUX_TEXT_CENTRE, MUX_BODY);
    mux_look_back_colour(ui_lbl_counter_activity, mux_hex(theme->counter.background), MUX_BODY);
    mux_look_back_alpha(ui_lbl_counter_activity, theme->counter.background_alpha, MUX_BODY);
    mux_look_border_colour(ui_lbl_counter_activity, mux_hex(theme->counter.border_colour), MUX_BODY);
    mux_look_border_alpha(ui_lbl_counter_activity, theme->counter.border_alpha, MUX_BODY);
    mux_look_border_width(ui_lbl_counter_activity, theme->counter.border_width, MUX_BODY);
    mux_look_padding_left(ui_lbl_counter_activity, theme->counter.padding_around, MUX_BODY);
    mux_look_padding_right(ui_lbl_counter_activity, theme->counter.padding_around, MUX_BODY);
    mux_look_padding_top(ui_lbl_counter_activity, theme->counter.padding_around, MUX_BODY);
    mux_look_padding_bottom(ui_lbl_counter_activity, theme->counter.padding_around, MUX_BODY);
    mux_look_corner(ui_lbl_counter_activity, theme->counter.radius, MUX_BODY);
    mux_set_y(ui_lbl_counter_activity, theme->counter.padding_top);
    apply_counter_shadow(ui_lbl_counter_activity, theme);
    switch (theme->counter.alignment) {
        case 1:
            mux_set_anchor(ui_lbl_counter_activity, MUX_AT_TOP);
            break;
        case 2:
            mux_set_anchor(ui_lbl_counter_activity, MUX_AT_TOP_RIGHT);
            mux_set_x(ui_lbl_counter_activity, -theme->counter.padding_side);
            break;
        default:
            mux_set_anchor(ui_lbl_counter_activity, MUX_AT_TOP_LEFT);
            mux_set_x(ui_lbl_counter_activity, theme->counter.padding_side);
            break;
    }
}
