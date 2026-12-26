#pragma once

#include "ui_muxshare.h"
#include <mux/mux.h>

void init_muxadjust(mux_item_t *ui_pnl_content);

#define ADJUST(NAME, UDATA)                                                                                            \
    extern mux_item_t *ui_pnl_##NAME##_adjust;                                                                         \
    extern mux_item_t *ui_lbl_##NAME##_adjust;                                                                         \
    extern mux_item_t *ui_ico_##NAME##_adjust;                                                                         \
    extern mux_item_t *ui_dro_##NAME##_adjust;

ADJUST_ELEMENTS
#undef ADJUST
