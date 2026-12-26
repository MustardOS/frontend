#pragma once

#include "ui_muxshare.h"
#include <mux/mux.h>

void init_muxpower(mux_item_t *ui_pnl_content);

#define POWER(NAME, UDATA)                                                                                             \
    extern mux_item_t *ui_pnl_##NAME##_power;                                                                          \
    extern mux_item_t *ui_lbl_##NAME##_power;                                                                          \
    extern mux_item_t *ui_ico_##NAME##_power;                                                                          \
    extern mux_item_t *ui_dro_##NAME##_power;

POWER_ELEMENTS
#undef POWER
