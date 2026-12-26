#pragma once

#include "ui_muxshare.h"
#include <mux/mux.h>
#include <common/display/theme.h>

void init_muxwebserv(mux_item_t *ui_screen, mux_item_t *ui_pnl_content, const struct theme_config *theme);

#define WEBSERV(NAME, UDATA)                                                                                           \
    extern mux_item_t *ui_pnl_##NAME##_webserv;                                                                        \
    extern mux_item_t *ui_lbl_##NAME##_webserv;                                                                        \
    extern mux_item_t *ui_ico_##NAME##_webserv;                                                                        \
    extern mux_item_t *ui_val_##NAME##_webserv;

WEBSERV_ELEMENTS
#undef WEBSERV

extern mux_item_t *ui_pnl_entry_webserv;
extern mux_item_t *ui_txt_entry_webserv;
