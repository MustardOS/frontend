#pragma once

#include "ui_muxshare.h"
#include <mux/mux.h>

void init_muxinfo(mux_item_t *ui_pnl_content);

#define INFO(NAME, UDATA)                                                                                              \
    extern mux_item_t *ui_pnl_##NAME##_info;                                                                           \
    extern mux_item_t *ui_lbl_##NAME##_info;                                                                           \
    extern mux_item_t *ui_ico_##NAME##_info;

INFO_ELEMENTS
#undef INFO
