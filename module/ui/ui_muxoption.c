#include "ui_muxshare.h"
#include "ui_muxoption.h"

#define OPTION(NAME, UDATA)                                                                                            \
    mux_item_t *ui_pnl_##NAME##_option;                                                                                \
    mux_item_t *ui_lbl_##NAME##_option;                                                                                \
    mux_item_t *ui_ico_##NAME##_option;                                                                                \
    mux_item_t *ui_val_##NAME##_option;

OPTION_ELEMENTS
#undef OPTION

void init_muxoption(mux_item_t *ui_pnl_content) {
#define OPTION(NAME, UDATA) CREATE_VALUE_ITEM(option, NAME);
    OPTION_ELEMENTS
#undef OPTION
}
