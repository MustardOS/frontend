#include "ui_muxshare.h"
#include "ui_muxspace.h"

#include <common/platform/device.h>
#include <common/display/theme.h>

#define SPACE(NAME, UDATA)                                                                                             \
    mux_item_t *ui_pnl_##NAME##_space;                                                                                 \
    mux_item_t *ui_lbl_##NAME##_space;                                                                                 \
    mux_item_t *ui_ico_##NAME##_space;                                                                                 \
    mux_item_t *ui_val_##NAME##_space;                                                                                 \
    mux_item_t *ui_pnl_##NAME##_bar_space;                                                                             \
    mux_item_t *ui_bar_##NAME##_space;

SPACE_ELEMENTS
#undef SPACE

#define SPACE_ROW(NAME, GLYPH, KEY)                                                                                    \
    mux_item_t *ui_pnl_##NAME##_space;                                                                                 \
    mux_item_t *ui_lbl_##NAME##_space;                                                                                 \
    mux_item_t *ui_ico_##NAME##_space;                                                                                 \
    mux_item_t *ui_val_##NAME##_space;

SPACE_ROW_ELEMENTS
#undef SPACE_ROW

void init_muxspace(mux_item_t *ui_pnl_content) {
#define SPACE(NAME, UDATA) CREATE_BAR_ITEM(space, NAME);
    SPACE_ELEMENTS
#undef SPACE

#define SPACE_ROW(NAME, GLYPH, KEY) CREATE_VALUE_ITEM(space, NAME);
    SPACE_ROW_ELEMENTS
#undef SPACE_ROW
}
