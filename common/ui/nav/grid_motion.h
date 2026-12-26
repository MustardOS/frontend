#pragma once

#include <mux/mux.h>

void grid_motion_reset(void);

int grid_motion_owns(const mux_item_t *item);

int grid_motion_carousel_prepare(int count);

void grid_motion_carousel_step(int direction);

void grid_motion_carousel_ghost(mux_item_t *ghost, int direction);

void grid_motion_swell_focused(void);
