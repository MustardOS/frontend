#pragma once

#include "ui_muxshare.h"
#include <mux/mux.h>

void init_muxhdmi(mux_item_t *ui_pnl_content);

#define HDMI(NAME, UDATA)                                                                                              \
    extern mux_item_t *ui_pnl_##NAME##_hdmi;                                                                           \
    extern mux_item_t *ui_lbl_##NAME##_hdmi;                                                                           \
    extern mux_item_t *ui_ico_##NAME##_hdmi;                                                                           \
    extern mux_item_t *ui_dro_##NAME##_hdmi;

HDMI_ELEMENTS
#undef HDMI
