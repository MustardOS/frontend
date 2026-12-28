#pragma once

#include <mux/mux.h>
#include <common/display/theme.h>

#define LIST_FRAME_MAX 32

typedef struct {
    const char *label;
    int first;
    int count;
} list_frame;

int list_frame_init(
    struct theme_config *t, mux_item_t *parent, const list_frame *frames, int frame_count, mux_item_t **panels,
    mux_item_t **labels, mux_item_t **glyphs, mux_item_t **values, int total_rows
);

void list_frame_replace(const list_frame *list, int count, int selected);

int list_frame_active(void);

int list_frame_focused(void);

void list_frame_set_bar_hidden(int hidden);

void list_frame_help(void);

void list_frame_remember(const mux_item_t *label);

void list_frame_remember_section(void);

void list_frame_remember_section_key(const char *key);

int list_frame_current_row(void);

int list_frame_current(void);

void list_frame_set_inert(int row, int inert);

int list_frame_set_suppressed(int row, int suppress);

int list_frame_steps_to_row(int row);

int list_frame_row_of(const mux_item_t *label);

int list_frame_restore(void);

int list_frame_restore_key(const char *key);

void list_frame_apply(void);

void list_frame_reposition(void);

void list_frame_refresh_text_geometry(void);

int list_frame_move(int direction);

int list_frame_go(int index);

void list_frame_reset(void);
