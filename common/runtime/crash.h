#pragma once

#include <common/ui/dialogue.h>
#include <common/display/language.h>

void crash_init(const char *module_name);

void crash_ui_check(struct theme_config *t, const struct mux_lang *l, mux_item_t *layer, int *msgbox_active);

void crash_ui_apply_font(const mux_item_t *source);

int crash_ui_dismiss(void);

int crash_ui_showing(void);

void power_loss_ui_apply_font(const mux_item_t *source);

void power_loss_ui_check(struct theme_config *t, const struct mux_lang *l, mux_item_t *layer, int *msgbox_active);

int power_loss_ui_dismiss(void);

int power_loss_ui_showing(void);
