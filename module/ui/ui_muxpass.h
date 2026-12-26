#pragma once

#include <mux/mux.h>

#define PASSCODE_LEN 6

void init_muxpass(mux_item_t *ui_pnl_content, const mux_font_t *roller_font);

extern mux_item_t *ui_pass_rollers[PASSCODE_LEN];
