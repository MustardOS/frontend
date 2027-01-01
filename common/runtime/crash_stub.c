#include <common/runtime/crash.h>

void crash_init(const char *module_name) {
    (void) module_name;
}

void crash_set_content(const char *content_path, const char *core_path) {
    (void) content_path;
    (void) core_path;
}

void crash_out_of_memory(const int saved) {
    (void) saved;
}

void crash_ui_check(struct theme_config *t, const struct mux_lang *l, mux_item_t *layer, int *msgbox_active) {
    (void) t;
    (void) l;
    (void) layer;
    (void) msgbox_active;
}

int crash_ui_dismiss(void) {
    return 0;
}

int crash_ui_showing(void) {
    return 0;
}

void power_loss_ui_check(struct theme_config *t, const struct mux_lang *l, mux_item_t *layer, int *msgbox_active) {
    (void) t;
    (void) l;
    (void) layer;
    (void) msgbox_active;
}

int power_loss_ui_dismiss(void) {
    return 0;
}

int power_loss_ui_showing(void) {
    return 0;
}
