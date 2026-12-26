#include "ui_muxshare.h"
#include "ui_muxbackup.h"

#define BACKUP(NAME, UDATA)                                                                                            \
    mux_item_t *ui_pnl_##NAME##_backup;                                                                                \
    mux_item_t *ui_lbl_##NAME##_backup;                                                                                \
    mux_item_t *ui_ico_##NAME##_backup;                                                                                \
    mux_item_t *ui_dro_##NAME##_backup;

BACKUP_ELEMENTS
#undef BACKUP

void init_muxbackup(mux_item_t *ui_pnl_content) {
#define BACKUP(NAME, UDATA) CREATE_OPTION_ITEM(backup, NAME);
    BACKUP_ELEMENTS
#undef BACKUP
}
