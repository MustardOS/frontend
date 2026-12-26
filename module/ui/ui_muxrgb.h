#pragma once

#include "ui_muxshare.h"
#include <mux/mux.h>

void init_muxrgb(mux_item_t *ui_pnl_content);

#define RGB(NAME, UDATA)                                                                                               \
    extern mux_item_t *ui_pnl_##NAME##_rgb;                                                                            \
    extern mux_item_t *ui_lbl_##NAME##_rgb;                                                                            \
    extern mux_item_t *ui_ico_##NAME##_rgb;

RGB_ELEMENTS
#undef RGB

#define RGBMODE(NAME, UDATA)                                                                                           \
    extern mux_item_t *ui_pnl_##NAME##_rgb;                                                                            \
    extern mux_item_t *ui_lbl_##NAME##_rgb;                                                                            \
    extern mux_item_t *ui_ico_##NAME##_rgb;                                                                            \
    extern mux_item_t *ui_dro_##NAME##_rgb;

RGBMODE_ELEMENTS
#undef RGBMODE
