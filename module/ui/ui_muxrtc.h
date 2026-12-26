#pragma once

#include "ui_muxshare.h"
#include <mux/mux.h>

void init_muxrtc(mux_item_t *ui_screen, mux_item_t *ui_pnl_content);

extern mux_item_t *ui_pnl_entry_rtc;
extern mux_item_t *ui_txt_entry_rtc;

#define RTC(NAME, UDATA)                                                                                               \
    extern mux_item_t *ui_pnl_##NAME##_rtc;                                                                            \
    extern mux_item_t *ui_lbl_##NAME##_rtc;                                                                            \
    extern mux_item_t *ui_ico_##NAME##_rtc;                                                                            \
    extern mux_item_t *ui_val_##NAME##_rtc;

RTC_ELEMENTS
#undef RTC
