#pragma once

#include "ui_muxshare.h"
#include <mux/mux.h>

void init_muxdistemp(mux_item_t *ui_pnl_content);

#define DISTEMP(NAME, UDATA)                                                                                           \
    extern mux_item_t *ui_pnl_##NAME##_distemp;                                                                        \
    extern mux_item_t *ui_lbl_##NAME##_distemp;                                                                        \
    extern mux_item_t *ui_ico_##NAME##_distemp;                                                                        \
    extern mux_item_t *ui_dro_##NAME##_distemp;

DISTEMP_ELEMENTS
#undef DISTEMP
