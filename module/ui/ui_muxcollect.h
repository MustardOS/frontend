#pragma once

#include <mux/mux.h>
#include <common/display/theme.h>

void init_muxcollect(mux_item_t *ui_screen, const struct theme_config *theme);

extern mux_item_t *ui_lbl_counter_collect;

extern mux_item_t *ui_pnl_entry_collect;
extern mux_item_t *ui_txt_entry_collect;
