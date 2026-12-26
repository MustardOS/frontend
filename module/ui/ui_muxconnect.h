#pragma once

#include "ui_muxshare.h"
#include <mux/mux.h>

void init_muxconnect(mux_item_t *ui_pnl_content);

#define CONNECT(NAME, UDATA)                                                                                           \
    extern mux_item_t *ui_pnl_##NAME##_connect;                                                                        \
    extern mux_item_t *ui_lbl_##NAME##_connect;                                                                        \
    extern mux_item_t *ui_ico_##NAME##_connect;                                                                        \
    extern mux_item_t *ui_dro_##NAME##_connect;

CONNECT_ELEMENTS
#undef CONNECT
