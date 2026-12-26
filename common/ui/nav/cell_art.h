#pragma once

#include <mux/mux.h>

void cell_art_apply(mux_item_t *panel, const char *item, int w, int h, int slant, int focused, int native);

void cell_art_item(mux_item_t *panel, const char *item);

void cell_art_resize(mux_item_t *panel, int w, int h);

mux_alpha_t cell_alpha(const mux_item_t *panel);

void cell_set_alpha(mux_item_t *panel, mux_alpha_t alpha);

void cell_art_forget(void);
