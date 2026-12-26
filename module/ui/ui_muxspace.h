#pragma once

#include "ui_muxshare.h"
#include <mux/mux.h>

void init_muxspace(mux_item_t *ui_pnl_content);

#define SPACE(NAME, UDATA)                                                                                             \
    extern mux_item_t *ui_pnl_##NAME##_space;                                                                          \
    extern mux_item_t *ui_lbl_##NAME##_space;                                                                          \
    extern mux_item_t *ui_ico_##NAME##_space;                                                                          \
    extern mux_item_t *ui_val_##NAME##_space;                                                                          \
    extern mux_item_t *ui_pnl_##NAME##_bar_space;                                                                      \
    extern mux_item_t *ui_bar_##NAME##_space;

SPACE_ELEMENTS
#undef SPACE

#define SPACE_ROW(NAME, GLYPH, KEY)                                                                                    \
    extern mux_item_t *ui_pnl_##NAME##_space;                                                                          \
    extern mux_item_t *ui_lbl_##NAME##_space;                                                                          \
    extern mux_item_t *ui_ico_##NAME##_space;                                                                          \
    extern mux_item_t *ui_val_##NAME##_space;

SPACE_ROW_ELEMENTS
#undef SPACE_ROW
