#pragma once

#include "ui_muxshare.h"
#include <mux/mux.h>

void init_muxlaunch(mux_item_t *ui_pnl_content);

#define LAUNCH(NAME, UDATA)                                                                                            \
    extern mux_item_t *ui_pnl_##NAME##_launch;                                                                         \
    extern mux_item_t *ui_lbl_##NAME##_launch;                                                                         \
    extern mux_item_t *ui_ico_##NAME##_launch;

LAUNCH_ELEMENTS
#undef LAUNCH
