#include "ui_muxmessage.h"
#include <common/platform/device.h>
#include <common/display/theme.h>
#include <common/ui/common.h>

mux_item_t *ui_scr_message;

mux_item_t *ui_img_wall;

mux_item_t *ui_pnl_wall;

mux_item_t *ui_pnl_message;

mux_item_t *ui_lbl_message;

mux_item_t *ui_bar_progress;

void init_muxmessage(void) {
    ui_scr_message = mux_box_new(NULL);
    mux_set_scrollbar(ui_scr_message, MUX_SCROLLBAR_OFF);
    mux_look_back_colour(ui_scr_message, mux_hex(theme.verbose_boot.background), MUX_BODY);
    mux_look_back_alpha(ui_scr_message, theme.verbose_boot.background_alpha, MUX_BODY);

    ui_pnl_wall = mux_box_new(ui_scr_message);
    mux_set_width(ui_pnl_wall, device.mux.width);
    mux_set_height(ui_pnl_wall, device.mux.height);
    mux_set_anchor(ui_pnl_wall, MUX_AT_CENTRE);
    mux_clear_trait(ui_pnl_wall, MUX_SCROLLS);
    mux_look_corner(ui_pnl_wall, 0, MUX_BODY);
    mux_look_back_colour(ui_pnl_wall, mux_hex(theme.verbose_boot.background), MUX_BODY);
    mux_look_back_alpha(ui_pnl_wall, theme.verbose_boot.background_alpha, MUX_BODY);
    mux_look_border_width(ui_pnl_wall, 0, MUX_BODY);

    ui_img_wall = mux_image_new(ui_pnl_wall);
    mux_image_set(ui_img_wall, &ui_img_blank);
    mux_set_anchor(ui_img_wall, MUX_AT_CENTRE);
    mux_clear_trait(ui_img_wall, MUX_SCROLLS);

    ui_pnl_message = mux_box_new(ui_scr_message);
    mux_set_width(ui_pnl_message, device.mux.width);
    mux_set_height(ui_pnl_message, device.mux.height / 3);
    mux_set_x(ui_pnl_message, 0);
    mux_set_y(ui_pnl_message, theme.verbose_boot.y_pos);
    mux_set_anchor(ui_pnl_message, MUX_AT_CENTRE);
    mux_clear_trait(ui_pnl_message, MUX_SCROLLS);
    mux_look_back_colour(ui_pnl_message, mux_hex(theme.verbose_boot.background), MUX_BODY);
    mux_look_back_alpha(ui_pnl_message, theme.verbose_boot.background_alpha, MUX_BODY);
    mux_look_border_edges(ui_pnl_message, MUX_EDGE_NONE, MUX_BODY);

    ui_lbl_message = mux_text_new(ui_pnl_message);
    mux_text_set(ui_lbl_message, "");
    mux_set_width(ui_lbl_message, device.mux.width - 25);
    mux_set_height(ui_lbl_message, device.mux.height / 3);
    mux_set_anchor(ui_lbl_message, MUX_AT_CENTRE);
    mux_text_set(ui_lbl_message, "");
    mux_set_scrollbar(ui_lbl_message, MUX_SCROLLBAR_OFF);
    mux_set_scroll_axis(ui_lbl_message, MUX_LEFTWARD);
    mux_look_text_colour(ui_lbl_message, mux_hex(theme.verbose_boot.text), MUX_BODY);
    mux_look_text_alpha(ui_lbl_message, theme.verbose_boot.text_alpha, MUX_BODY);
    mux_look_text_side(ui_lbl_message, MUX_TEXT_CENTRE, MUX_BODY);

    ui_bar_progress = mux_bar_new(ui_scr_message);
    mux_bar_set_limits(ui_bar_progress, 0, 100);
    mux_set_y(ui_bar_progress, 0);
    mux_set_size(ui_bar_progress, device.mux.width, device.mux.height <= 480 ? 12 : 24);
    mux_look_padding(ui_bar_progress, 0, MUX_BODY);
    mux_look_corner(ui_bar_progress, 0, MUX_BODY);
    mux_look_back_colour(ui_bar_progress, mux_hex(theme.verbose_boot.text), MUX_BODY);
    mux_look_back_alpha(ui_bar_progress, 25, MUX_BODY);
    mux_look_back_colour(ui_bar_progress, mux_hex(theme.verbose_boot.text), MUX_FILL);
    mux_look_back_alpha(ui_bar_progress, 255, MUX_FILL);

    mux_show_screen(ui_scr_message);
}
