#include "ui_muxshare.h"
#include "ui_muxtweakgen.h"

#define TWEAKGEN(NAME, UDATA)                                                                                          \
    mux_item_t *ui_pnl_##NAME##_tweakgen;                                                                              \
    mux_item_t *ui_lbl_##NAME##_tweakgen;                                                                              \
    mux_item_t *ui_ico_##NAME##_tweakgen;                                                                              \
    mux_item_t *ui_dro_##NAME##_tweakgen;

TWEAKGEN_ELEMENTS
#undef TWEAKGEN

void init_muxtweakgen(mux_item_t *ui_pnl_content) {
#define TWEAKGEN(NAME, UDATA) CREATE_OPTION_ITEM(tweakgen, NAME);
    TWEAKGEN_ELEMENTS
#undef TWEAKGEN
}
