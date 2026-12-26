#include "ui_muxshare.h"
#include "ui_muxpower.h"

#define POWER(NAME, UDATA)                                                                                             \
    mux_item_t *ui_pnl_##NAME##_power;                                                                                 \
    mux_item_t *ui_lbl_##NAME##_power;                                                                                 \
    mux_item_t *ui_ico_##NAME##_power;                                                                                 \
    mux_item_t *ui_dro_##NAME##_power;

POWER_ELEMENTS
#undef POWER

void init_muxpower(mux_item_t *ui_pnl_content) {
#define POWER(NAME, UDATA) CREATE_OPTION_ITEM(power, NAME);
    POWER_ELEMENTS
#undef POWER
}
