#pragma once

#include "ui_muxshare.h"
#include <mux/mux.h>
#include <common/display/theme.h>

void init_muxlink(mux_item_t *ui_pnl_content);

#define LINK(NAME, UDATA)                                                                                              \
    extern mux_item_t *ui_pnl_##NAME##_link;                                                                           \
    extern mux_item_t *ui_lbl_##NAME##_link;                                                                           \
    extern mux_item_t *ui_ico_##NAME##_link;                                                                           \
    extern mux_item_t *ui_val_##NAME##_link;

LINK_ELEMENTS
#undef LINK
