#pragma once

#include <mux/mux.h>

#define WASABI_PROGRESS_PART_CAPACITY 48

typedef struct {
    mux_item_t *bar;
    mux_item_t *back;
    mux_item_t *primary;
    mux_item_t *secondary;
    mux_item_t *marker;
    mux_item_t *parts[WASABI_PROGRESS_PART_CAPACITY];
    int part_count;
    int width;
    int shown;
    int shown_step;
    int style;
} wasabi_progress;

void wasabi_progress_init(wasabi_progress *progress, mux_item_t *parent, int width);
int wasabi_progress_update(wasabi_progress *progress, int value);
void wasabi_progress_reset(wasabi_progress *progress);
