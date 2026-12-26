#pragma once

#include "ui_muxshare.h"
#include <mux/mux.h>

void init_muxdevice(mux_item_t *ui_pnl_content);

#define DEVICE(NAME, UDATA)                                                                                            \
    extern mux_item_t *ui_pnl_##NAME##_device;                                                                         \
    extern mux_item_t *ui_lbl_##NAME##_device;                                                                         \
    extern mux_item_t *ui_ico_##NAME##_device;                                                                         \
    extern mux_item_t *ui_dro_##NAME##_device;

DEVICE_ELEMENTS
#undef DEVICE
