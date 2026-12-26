#pragma once

#include "ui_muxshare.h"
#include <mux/mux.h>

void init_muxappcon(mux_item_t *ui_pnl_content);

#define APPCON(NAME, UDATA)                                                                                            \
    extern mux_item_t *ui_pnl_##NAME##_appcon;                                                                         \
    extern mux_item_t *ui_lbl_##NAME##_appcon;                                                                         \
    extern mux_item_t *ui_ico_##NAME##_appcon;                                                                         \
    extern mux_item_t *ui_val_##NAME##_appcon;

APPCON_ELEMENTS
#undef APPCON
