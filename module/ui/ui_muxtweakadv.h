#pragma once

#include "ui_muxshare.h"
#include <mux/mux.h>

void init_muxtweakadv(mux_item_t *ui_pnl_content);

#define TWEAKADV(NAME, UDATA)                                                                                          \
    extern mux_item_t *ui_pnl_##NAME##_tweakadv;                                                                       \
    extern mux_item_t *ui_lbl_##NAME##_tweakadv;                                                                       \
    extern mux_item_t *ui_ico_##NAME##_tweakadv;                                                                       \
    extern mux_item_t *ui_dro_##NAME##_tweakadv;

TWEAKADV_ELEMENTS
#undef TWEAKADV

extern const int accelerate_values[];

extern const int repeat_delay_values[];

extern const int repeat_ignore_values[];

extern const int fan_speed_values[];

extern const int low_space_values[];

extern const int swap_values[];

extern const int rumble_strength_values[];

extern const int battery_offset_values[];
