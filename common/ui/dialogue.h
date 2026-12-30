#pragma once

#include <mux/mux.h>
#include <common/display/theme.h>

#define MUX_DIALOGUE_MAX_OPTIONS 8

typedef struct {
    mux_item_t *dim;
    mux_item_t *panel;
    mux_item_t *title_label;
    mux_item_t *description_label;
    mux_item_t *option_row;
    mux_item_t *options[MUX_DIALOGUE_MAX_OPTIONS];
    int option_count;
    int selected;
    mux_alpha_t dim_alpha;
    struct theme_config *theme;
    int option_data[MUX_DIALOGUE_MAX_OPTIONS];
    int safe_default;
    int claimed;
    int cancelled;
    int silent;
    int silent_answer;
    int min_width;
    int cancel_index;
    int active;
    int menu_closes;
    void (*answer)(int selected);
} mux_dialogue;

typedef enum { mux_unsaved_save = 0, mux_unsaved_discard, mux_unsaved_nope } mux_unsaved_opt;

typedef enum { mux_confirm_yep = 0, mux_confirm_nah, mux_confirm_cnt } mux_confirm_opt;

typedef enum { mux_remove_yep = 0, mux_remove_skip, mux_remove_nah, mux_remove_cnt } mux_remove_opt;

void dialogue_init(
    mux_dialogue *dlg, struct theme_config *t, mux_item_t *parent, const char *title, const char *description,
    const char **options, int option_count, const char *nav_a, const char *nav_b
);

void dialogue_init_unsaved(
    mux_dialogue *dlg, struct theme_config *t, mux_item_t *parent, const char *title, const char *description,
    const char *save_label, const char *discard_label, const char *nav_a, const char *nav_b
);

void dialogue_init_confirm(
    mux_dialogue *dlg, struct theme_config *t, mux_item_t *parent, const char *title, const char *description,
    const char *confirm_label, const char *cancel_label, const char *nav_a, const char *nav_b
);

void dialogue_init_warn(
    mux_dialogue *dlg, struct theme_config *t, mux_item_t *parent, const char *description, const char *nav_a,
    const char *nav_b
);

void dialogue_init_remove(
    mux_dialogue *dlg, struct theme_config *t, mux_item_t *parent, const char *description, const char *nav_a,
    const char *nav_b
);

void dialogue_init_choice(
    mux_dialogue *dlg, struct theme_config *t, mux_item_t *parent, const char *title, const char *description,
    const char **options, int option_count, const char *nav_a, const char *nav_b
);

void dialogue_set_description(mux_dialogue *dlg, const char *text);

void dialogue_init_message(
    mux_dialogue *dlg, struct theme_config *t, mux_item_t *parent, const char *title, const char *description,
    const char *message, const char *nav_b
);

void dialogue_init_accept(
    mux_dialogue *dlg, struct theme_config *t, mux_item_t *parent, const char *title, const char *description,
    const char *nav_a
);

void dialogue_init_assign_scope(
    mux_dialogue *dlg, struct theme_config *t, mux_item_t *parent, const char *title, int is_dir, int is_app,
    int at_root, const char *nav_a, const char *nav_b
);

void dialogue_show(mux_dialogue *dlg);

void dialogue_hide(mux_dialogue *dlg);

void dialogue_hide_chained(mux_dialogue *dlg);

void dialogue_navigate(mux_dialogue *dlg, struct theme_config *t, int delta);

void dialogue_refresh(const mux_dialogue *dlg, const struct theme_config *t);

void dialogue_open(mux_dialogue *dlg, struct theme_config *t);

void dialogue_open_at(mux_dialogue *dlg, struct theme_config *t, int selected);

int dialogue_active(const mux_dialogue *dlg);

void dialogue_dismiss(mux_dialogue *dlg);

void dialogue_dismiss_chained(mux_dialogue *dlg);

void dialogue_cancel(mux_dialogue *dlg);

void dialogue_mark_cancelled(mux_dialogue *dlg);

void dialogue_mark_silent(mux_dialogue *dlg);

void dialogue_handle_dpad(mux_dialogue *dlg, struct theme_config *t, int direction, int should_fire);

void dialogue_handle_dpad_hold(mux_dialogue *dlg, struct theme_config *t, int direction, int should_fire);

void dialogue_ask(mux_dialogue *dlg, struct theme_config *t, void (*answer)(int selected));
