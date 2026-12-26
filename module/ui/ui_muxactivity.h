#pragma once

#include <mux/mux.h>
#include <common/display/theme.h>

extern mux_item_t *ui_lbl_counter_activity;

void init_muxactivity(mux_item_t *ui_screen, const struct theme_config *theme);
