#include "ui_muxshare.h"
#include "ui_muxappcon.h"

#define APPCON(NAME, UDATA)                                                                                            \
    mux_item_t *ui_pnl_##NAME##_appcon;                                                                                \
    mux_item_t *ui_lbl_##NAME##_appcon;                                                                                \
    mux_item_t *ui_ico_##NAME##_appcon;                                                                                \
    mux_item_t *ui_val_##NAME##_appcon;

APPCON_ELEMENTS
#undef APPCON

void init_muxappcon(mux_item_t *ui_pnl_content) {
#define APPCON(NAME, UDATA) CREATE_VALUE_ITEM(appcon, NAME);
    APPCON_ELEMENTS
#undef APPCON
}
