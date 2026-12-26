#pragma once

#include <mux/mux.h>
#include <common/display/theme.h>
#include "ui_muxshare.h"

void init_muxpasscfg(mux_item_t *ui_screen, mux_item_t *ui_pnl_content, const struct theme_config *theme);

extern mux_item_t *ui_pnl_entry_passcfg;
extern mux_item_t *ui_txt_entry_passcfg;

#define PASSCFG(NAME, UDATA)                                                                                           \
    extern mux_item_t *ui_pnl_##NAME##_passcfg;                                                                        \
    extern mux_item_t *ui_lbl_##NAME##_passcfg;                                                                        \
    extern mux_item_t *ui_ico_##NAME##_passcfg;                                                                        \
    extern mux_item_t *ui_val_##NAME##_passcfg;

PASSCFG_ELEMENTS
#undef PASSCFG
