#pragma once

#include "ui_muxshare.h"
#include <mux/mux.h>
#include <common/display/theme.h>

void init_muxnetwork(mux_item_t *ui_screen, mux_item_t *ui_pnl_content, const struct theme_config *theme);

#define NETWORK(NAME, UDATA)                                                                                           \
    extern mux_item_t *ui_pnl_##NAME##_network;                                                                        \
    extern mux_item_t *ui_lbl_##NAME##_network;                                                                        \
    extern mux_item_t *ui_ico_##NAME##_network;                                                                        \
    extern mux_item_t *ui_val_##NAME##_network;

NETWORK_ELEMENTS
#undef NETWORK

extern mux_item_t *ui_pnl_entry_network;
extern mux_item_t *ui_txt_entry_network;
