#include "ui_muxcharge.h"
#include <common/runtime/init.h>
#include <common/ui/common.h>
#include <common/platform/device.h>
#include <common/display/theme.h>

mux_item_t *ui_scr_charge_charge;
mux_item_t *ui_blank_charge;

mux_item_t *ui_img_wall_charge;

mux_item_t *ui_pnl_wall_charge;
mux_item_t *ui_pnl_charge_charge;

mux_item_t *ui_lbl_capacity_charge;
mux_item_t *ui_lbl_voltage_charge;
mux_item_t *ui_lbl_boot_charge;

void init_muxcharge(void) {
    ui_scr_charge_charge = mux_box_new(NULL);

    ui_blank_charge = mux_box_new(ui_scr_charge_charge);
    mux_set_width(ui_blank_charge, device.mux.width);
    mux_set_height(ui_blank_charge, device.mux.height);
    mux_set_anchor(ui_blank_charge, MUX_AT_CENTRE);
    mux_look_back_colour(ui_blank_charge, mux_hex(0x000000), MUX_BODY);
    mux_look_back_alpha(ui_blank_charge, 0, MUX_BODY);

    apply_gradient_to_ui_screen(ui_scr_charge_charge, &theme, &device);

    mux_clear_trait(ui_scr_charge_charge, MUX_SCROLLS);
    mux_set_scrollbar(ui_scr_charge_charge, MUX_SCROLLBAR_OFF);
    mux_look_back_colour(ui_scr_charge_charge, mux_hex(theme.system.background), MUX_BODY);
    mux_look_back_alpha(
        ui_scr_charge_charge,
        theme.system.background_gradient_direction == MUX_BLEND_NONE ? theme.system.background_alpha : 0, MUX_BODY
    );

    ui_pnl_wall_charge = mux_box_new(ui_scr_charge_charge);
    mux_set_width(ui_pnl_wall_charge, device.mux.width);
    mux_set_height(ui_pnl_wall_charge, device.mux.height);
    mux_set_anchor(ui_pnl_wall_charge, MUX_AT_CENTRE);
    mux_clear_trait(ui_pnl_wall_charge, MUX_SCROLLS);
    mux_look_back_colour(ui_pnl_wall_charge, mux_hex(theme.charger.background), MUX_BODY);
    mux_look_back_alpha(ui_pnl_wall_charge, theme.charger.background_alpha, MUX_BODY);
    mux_look_border_width(ui_pnl_wall_charge, 0, MUX_BODY);

    ui_img_wall_charge = mux_image_new(ui_pnl_wall_charge);
    mux_image_set(ui_img_wall_charge, &ui_img_blank);
    mux_set_anchor(ui_img_wall_charge, MUX_AT_CENTRE);
    mux_clear_trait(ui_img_wall_charge, MUX_SCROLLS);

    ui_pnl_charge_charge = mux_box_new(ui_scr_charge_charge);
    mux_set_width(ui_pnl_charge_charge, device.mux.width);
    mux_set_height(ui_pnl_charge_charge, device.mux.height / 4);
    mux_set_x(ui_pnl_charge_charge, 0);
    mux_set_y(ui_pnl_charge_charge, theme.charger.y_pos);
    mux_set_anchor(ui_pnl_charge_charge, MUX_AT_CENTRE);
    mux_set_flow(ui_pnl_charge_charge, MUX_FLOW_ACROSS_WRAP);
    mux_set_pack(ui_pnl_charge_charge, MUX_PACK_EVENLY, MUX_PACK_CENTRE, MUX_PACK_CENTRE);
    mux_clear_trait(ui_pnl_charge_charge, MUX_SCROLLS);
    mux_look_corner(ui_pnl_charge_charge, 0, MUX_BODY);
    mux_look_back_colour(ui_pnl_charge_charge, mux_hex(theme.charger.background), MUX_BODY);
    mux_look_back_alpha(ui_pnl_charge_charge, theme.charger.background_alpha, MUX_BODY);
    mux_look_border_width(ui_pnl_charge_charge, 0, MUX_BODY);
    mux_look_row_gap(ui_pnl_charge_charge, 15, MUX_BODY);
    mux_look_column_gap(ui_pnl_charge_charge, 30, MUX_BODY);
    mux_look_text_side(ui_pnl_charge_charge, MUX_TEXT_CENTRE, MUX_BODY);

    ui_lbl_capacity_charge = mux_text_new(ui_pnl_charge_charge);
    mux_text_set(ui_lbl_capacity_charge, "");
    mux_set_height(ui_lbl_capacity_charge, MUX_HUG);
    mux_set_width(ui_lbl_capacity_charge, MUX_HUG);
    mux_set_anchor(ui_lbl_capacity_charge, MUX_AT_CENTRE);
    mux_text_set_fit(ui_lbl_capacity_charge, MUX_FIT_CUT);
    mux_clear_trait(ui_lbl_capacity_charge, MUX_SNAPS | MUX_SCROLLS);
    mux_set_scrollbar(ui_lbl_capacity_charge, MUX_SCROLLBAR_OFF);
    mux_set_scroll_axis(ui_lbl_capacity_charge, MUX_LEFTWARD);
    mux_look_text_colour(ui_lbl_capacity_charge, mux_hex(theme.charger.text), MUX_BODY);
    mux_look_text_alpha(ui_lbl_capacity_charge, theme.charger.text_alpha, MUX_BODY);
    mux_look_text_side(ui_lbl_capacity_charge, MUX_TEXT_CENTRE, MUX_BODY);

    ui_lbl_voltage_charge = mux_text_new(ui_pnl_charge_charge);
    mux_text_set(ui_lbl_voltage_charge, "");
    mux_set_height(ui_lbl_voltage_charge, MUX_HUG);
    mux_set_width(ui_lbl_voltage_charge, MUX_HUG);
    mux_set_anchor(ui_lbl_voltage_charge, MUX_AT_CENTRE);
    mux_text_set_fit(ui_lbl_voltage_charge, MUX_FIT_CUT);
    mux_clear_trait(ui_lbl_voltage_charge, MUX_SNAPS | MUX_SCROLLS);
    mux_set_scrollbar(ui_lbl_voltage_charge, MUX_SCROLLBAR_OFF);
    mux_set_scroll_axis(ui_lbl_voltage_charge, MUX_LEFTWARD);
    mux_look_text_colour(ui_lbl_voltage_charge, mux_hex(theme.charger.text), MUX_BODY);
    mux_look_text_alpha(ui_lbl_voltage_charge, theme.charger.text_alpha, MUX_BODY);
    mux_look_text_side(ui_lbl_voltage_charge, MUX_TEXT_CENTRE, MUX_BODY);

    ui_lbl_boot_charge = mux_text_new(ui_pnl_charge_charge);
    mux_text_set(ui_lbl_boot_charge, "");
    mux_set_height(ui_lbl_boot_charge, MUX_HUG);
    mux_set_width(ui_lbl_boot_charge, MUX_HUG);
    mux_set_anchor(ui_lbl_boot_charge, MUX_AT_CENTRE);
    mux_text_set_fit(ui_lbl_boot_charge, MUX_FIT_CUT);
    mux_clear_trait(ui_lbl_boot_charge, MUX_SNAPS | MUX_SCROLLS);
    mux_set_scrollbar(ui_lbl_boot_charge, MUX_SCROLLBAR_OFF);
    mux_set_scroll_axis(ui_lbl_boot_charge, MUX_LEFTWARD);
    mux_look_text_colour(ui_lbl_boot_charge, mux_hex(theme.charger.text), MUX_BODY);
    mux_look_text_alpha(ui_lbl_boot_charge, theme.charger.text_alpha, MUX_BODY);
    mux_look_text_side(ui_lbl_boot_charge, MUX_TEXT_CENTRE, MUX_BODY);

    mux_show_screen(ui_scr_charge_charge);
}
