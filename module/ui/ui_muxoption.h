#pragma once

#include "ui_muxshare.h"
#include <mux/mux.h>

void init_muxoption(mux_item_t *ui_pnl_content);

#define OPTION(NAME, UDATA)                                                                                            \
    extern mux_item_t *ui_pnl_##NAME##_option;                                                                         \
    extern mux_item_t *ui_lbl_##NAME##_option;                                                                         \
    extern mux_item_t *ui_ico_##NAME##_option;                                                                         \
    extern mux_item_t *ui_val_##NAME##_option;

OPTION_ELEMENTS
#undef OPTION
