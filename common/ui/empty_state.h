#pragma once

#include <mux/mux.h>
#include <common/platform/device.h>
#include <common/display/theme.h>
#include <common/ui/footer.h>

void empty_state_init(struct theme_config *t, struct mux_device *d, mux_item_t *parent);

void empty_state_show(const char *headline, const char *guidance);

void empty_state_show_action(const char *headline, const char *guidance, nav_button button, const char *label);

void empty_state_hide(void);

void empty_state_reset(void);
