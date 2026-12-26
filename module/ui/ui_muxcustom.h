#pragma once

#include "ui_muxshare.h"
#include <mux/mux.h>

void init_muxcustom(mux_item_t *ui_pnl_content);

#define CUSTOM(NAME, UDATA)                                                                                            \
    extern mux_item_t *ui_pnl_##NAME##_custom;                                                                         \
    extern mux_item_t *ui_lbl_##NAME##_custom;                                                                         \
    extern mux_item_t *ui_ico_##NAME##_custom;                                                                         \
    extern mux_item_t *ui_dro_##NAME##_custom;

CUSTOM_ELEMENTS
#undef CUSTOM

#define VISUAL(NAME, UDATA)                                                                                            \
    extern mux_item_t *ui_pnl_##NAME##_visual;                                                                         \
    extern mux_item_t *ui_lbl_##NAME##_visual;                                                                         \
    extern mux_item_t *ui_ico_##NAME##_visual;                                                                         \
    extern mux_item_t *ui_dro_##NAME##_visual;

VISUAL_ELEMENTS
#undef VISUAL

#define FONT(NAME, UDATA)                                                                                              \
    extern mux_item_t *ui_pnl_##NAME##_font;                                                                           \
    extern mux_item_t *ui_lbl_##NAME##_font;                                                                           \
    extern mux_item_t *ui_ico_##NAME##_font;                                                                           \
    extern mux_item_t *ui_dro_##NAME##_font;

FONT_ELEMENTS
#undef FONT

extern const int font_size_values[];

extern const int font_size_count;
