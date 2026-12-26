#pragma once

#include <mux/mux.h>
#include <common/display/theme.h>

void init_muxtext(mux_item_t *ui_screen, const struct theme_config *theme);

extern mux_item_t *ui_pnl_document_text;

extern mux_item_t *ui_txt_document_text;
