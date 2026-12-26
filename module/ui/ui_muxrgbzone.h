#pragma once

#include "ui_muxshare.h"
#include <mux/mux.h>

void init_muxrgbzone(mux_item_t *ui_pnl_content);

#define RGBZONE(NAME, UDATA)                                                                                           \
    extern mux_item_t *ui_pnl_##NAME##_rgbzone;                                                                        \
    extern mux_item_t *ui_lbl_##NAME##_rgbzone;                                                                        \
    extern mux_item_t *ui_ico_##NAME##_rgbzone;                                                                        \
    extern mux_item_t *ui_dro_##NAME##_rgbzone;

RGBZONE_ELEMENTS
#undef RGBZONE
