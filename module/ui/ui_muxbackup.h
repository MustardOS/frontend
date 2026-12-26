#pragma once

#include "ui_muxshare.h"
#include <mux/mux.h>

void init_muxbackup(mux_item_t *ui_pnl_content);

#define BACKUP(NAME, UDATA)                                                                                            \
    extern mux_item_t *ui_pnl_##NAME##_backup;                                                                         \
    extern mux_item_t *ui_lbl_##NAME##_backup;                                                                         \
    extern mux_item_t *ui_ico_##NAME##_backup;                                                                         \
    extern mux_item_t *ui_dro_##NAME##_backup;

BACKUP_ELEMENTS
#undef BACKUP
