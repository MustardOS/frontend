#include "ui_muxshare.h"
#include "ui_muxinstall.h"

#define INSTALL(NAME, UDATA)                                                                                           \
    mux_item_t *ui_pnl_##NAME##_install;                                                                               \
    mux_item_t *ui_lbl_##NAME##_install;                                                                               \
    mux_item_t *ui_ico_##NAME##_install;

INSTALL_ELEMENTS
#undef INSTALL

void init_muxinstall(mux_item_t *ui_pnl_content) {
#define INSTALL(NAME, UDATA) CREATE_STATIC_ITEM(install, NAME);
    INSTALL_ELEMENTS
#undef INSTALL
}
