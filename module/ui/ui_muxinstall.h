#pragma once

#include "ui_muxshare.h"
#include <mux/mux.h>

void init_muxinstall(mux_item_t *ui_pnl_content);

#define INSTALL(NAME, UDATA)                                                                                           \
    extern mux_item_t *ui_pnl_##NAME##_install;                                                                        \
    extern mux_item_t *ui_lbl_##NAME##_install;                                                                        \
    extern mux_item_t *ui_ico_##NAME##_install;

INSTALL_ELEMENTS
#undef INSTALL
