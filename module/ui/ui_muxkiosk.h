#pragma once

#include "ui_muxshare.h"
#include <mux/mux.h>

void init_muxkiosk(mux_item_t *ui_pnl_content);

#define KIOSK(NAME, UDATA)                                                                                             \
    extern mux_item_t *ui_pnl_##NAME##_kiosk;                                                                          \
    extern mux_item_t *ui_lbl_##NAME##_kiosk;                                                                          \
    extern mux_item_t *ui_ico_##NAME##_kiosk;                                                                          \
    extern mux_item_t *ui_dro_##NAME##_kiosk;

KIOSK_ELEMENTS
#undef KIOSK
