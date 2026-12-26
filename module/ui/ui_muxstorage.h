#pragma once

#include "ui_muxshare.h"
#include <mux/mux.h>

void init_muxstorage(mux_item_t *ui_pnl_content);

#define STORAGE(NAME, UDATA)                                                                                           \
    extern mux_item_t *ui_pnl_##NAME##_storage;                                                                        \
    extern mux_item_t *ui_lbl_##NAME##_storage;                                                                        \
    extern mux_item_t *ui_ico_##NAME##_storage;                                                                        \
    extern mux_item_t *ui_val_##NAME##_storage;

STORAGE_ELEMENTS
#undef STORAGE
