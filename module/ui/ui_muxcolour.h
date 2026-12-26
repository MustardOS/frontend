#pragma once

#include "ui_muxshare.h"
#include <mux/mux.h>

void init_muxcolour(mux_item_t *ui_pnl_content);

#define COLOUR(NAME, UDATA)                                                                                            \
    extern mux_item_t *ui_pnl_##NAME##_colour;                                                                         \
    extern mux_item_t *ui_lbl_##NAME##_colour;                                                                         \
    extern mux_item_t *ui_ico_##NAME##_colour;                                                                         \
    extern mux_item_t *ui_dro_##NAME##_colour;

COLOUR_ELEMENTS
#undef COLOUR
