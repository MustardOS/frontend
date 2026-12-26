#pragma once

#include "ui_muxshare.h"
#include <mux/mux.h>
#include <common/display/theme.h>

void init_muxnetproxy(mux_item_t *ui_screen, mux_item_t *ui_pnl_content, const struct theme_config *theme);

#define PROXY(NAME, UDATA)                                                                                             \
    extern mux_item_t *ui_pnl_##NAME##_proxy;                                                                          \
    extern mux_item_t *ui_lbl_##NAME##_proxy;                                                                          \
    extern mux_item_t *ui_ico_##NAME##_proxy;                                                                          \
    extern mux_item_t *ui_val_##NAME##_proxy;

PROXY_ELEMENTS
#undef PROXY

extern mux_item_t *ui_pnl_entry_proxy;
extern mux_item_t *ui_txt_entry_proxy;
