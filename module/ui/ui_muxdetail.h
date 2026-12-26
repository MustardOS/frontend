#pragma once

#include "ui_muxshare.h"
#include <mux/mux.h>
#include <common/display/theme.h>

void init_muxdetail(mux_item_t *ui_screen, mux_item_t *ui_pnl_content, const struct theme_config *theme);

extern mux_item_t *ui_pnl_entry_detail;
extern mux_item_t *ui_txt_entry_detail;

#define DETAIL(NAME, UDATA)                                                                                            \
    extern mux_item_t *ui_pnl_##NAME##_detail;                                                                         \
    extern mux_item_t *ui_lbl_##NAME##_detail;                                                                         \
    extern mux_item_t *ui_ico_##NAME##_detail;                                                                         \
    extern mux_item_t *ui_val_##NAME##_detail;

DETAIL_ELEMENTS
#undef DETAIL
