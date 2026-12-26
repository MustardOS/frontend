#pragma once

#include "ui_muxshare.h"
#include <mux/mux.h>
#include <common/display/theme.h>

void init_muxsearch(mux_item_t *ui_screen, mux_item_t *ui_pnl_content, const struct theme_config *theme);

#define SEARCH(NAME, UDATA)                                                                                            \
    extern mux_item_t *ui_pnl_##NAME##_search;                                                                         \
    extern mux_item_t *ui_lbl_##NAME##_search;                                                                         \
    extern mux_item_t *ui_ico_##NAME##_search;                                                                         \
    extern mux_item_t *ui_val_##NAME##_search;

SEARCH_ELEMENTS
#undef SEARCH

extern mux_item_t *ui_pnl_entry_search;
extern mux_item_t *ui_txt_entry_search;
