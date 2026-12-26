#pragma once

#include "ui_muxshare.h"
#include <mux/mux.h>

void init_muxtweakgen(mux_item_t *ui_pnl_content);

#define TWEAKGEN(NAME, UDATA)                                                                                          \
    extern mux_item_t *ui_pnl_##NAME##_tweakgen;                                                                       \
    extern mux_item_t *ui_lbl_##NAME##_tweakgen;                                                                       \
    extern mux_item_t *ui_ico_##NAME##_tweakgen;                                                                       \
    extern mux_item_t *ui_dro_##NAME##_tweakgen;

TWEAKGEN_ELEMENTS
#undef TWEAKGEN
