#pragma once

#include "ui_muxshare.h"
#include <mux/mux.h>

extern mux_item_t *ui_lbl_code_webcode;
extern mux_item_t *ui_pnl_expiry_webcode;
extern mux_item_t *ui_bar_expiry_webcode;
extern mux_item_t *ui_lbl_expiry_webcode;
extern mux_item_t *ui_pnl_qr_webcode;
extern mux_item_t *ui_qr_address_webcode;
extern mux_item_t *ui_lbl_local_address_webcode;
extern mux_item_t *ui_lbl_ip_address_webcode;
extern mux_item_t *ui_lbl_notice_webcode;

void init_muxwebcode(mux_item_t *ui_pnl_content, const mux_font_t *code_font);
