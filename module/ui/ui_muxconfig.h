#pragma once

#include "ui_muxshare.h"
#include <mux/mux.h>

void init_muxconfig(mux_item_t *ui_pnl_content);

#define CONFIG(NAME, UDATA)                                                                                            \
    extern mux_item_t *ui_pnl_##NAME##_config;                                                                         \
    extern mux_item_t *ui_lbl_##NAME##_config;                                                                         \
    extern mux_item_t *ui_ico_##NAME##_config;

CONFIG_ELEMENTS
#undef CONFIG
