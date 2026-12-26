#include "ui_muxtext.h"

mux_item_t *ui_pnl_document_text;

mux_item_t *ui_txt_document_text;

void init_muxtext(mux_item_t *ui_screen, const struct theme_config *theme) {
    ui_pnl_document_text = mux_box_new(ui_screen);
    mux_set_size(ui_pnl_document_text, MUX_PERCENT(100), MUX_PERCENT(100));
    mux_set_scrollbar(ui_pnl_document_text, MUX_SCROLLBAR_OFF);
    mux_clear_trait(ui_pnl_document_text, MUX_SCROLLS);
    mux_look_back_alpha(ui_pnl_document_text, 0, 0);
    mux_look_border_width(ui_pnl_document_text, 0, 0);
    mux_look_padding(ui_pnl_document_text, 3, 0);

    ui_txt_document_text = mux_field_new(ui_pnl_document_text);
    mux_set_size(ui_txt_document_text, MUX_PERCENT(100), MUX_PERCENT(100));
    mux_field_set(ui_txt_document_text, "Loading...");
    mux_look_text_colour(ui_txt_document_text, mux_hex(theme->list_default.text), 0);
    mux_look_back_alpha(ui_txt_document_text, 0, 0);
    mux_look_border_width(ui_txt_document_text, 0, 0);
    mux_look_padding(ui_txt_document_text, 3, 0);
}
