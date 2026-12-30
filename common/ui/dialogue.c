#include <common/ui/dialogue.h>
#include <common/ui/modal.h>
#include <common/ui/common.h>
#include <common/ui/footer.h>
#include <common/platform/audio.h>
#include <common/config/config.h>
#include <common/content/core/common.h>
#include <common/ui/transition.h>
#include <common/display/language.h>
#include <common/runtime/init.h>

static void dialogue_force_redraw(mux_dialogue *dlg) {
    if (!dlg || !dlg->panel) return;

    mux_layout_now(dlg->panel);

    const mux_item_t *parent = mux_get_parent(dlg->panel);
    mux_repaint(parent ? parent : dlg->panel);

    mux_draw_now();
}

static void panel_anim_y_cb(void *item, const int32_t y) {
    mux_set_y(item, y);
}

static void panel_anim_x_cb(void *item, const int32_t x) {
    mux_look_shift_x(item, x, MUX_BODY);
}

static void panel_anim_alpha_cb(void *item, const int32_t alpha) {
    mux_look_alpha(item, (mux_alpha_t) alpha, MUX_BODY);
}

static void dim_anim_alpha_cb(void *item, const int32_t alpha) {
    mux_look_back_alpha(item, (mux_alpha_t) alpha, MUX_BODY);
}

static void show_anim_ready_cb(mux_motion_t *a) {
    mux_dialogue *dlg = a->data;
    if (!dlg) return;

    mux_look_alpha(dlg->panel, MUX_ALPHA_FULL, MUX_BODY);
    mux_look_shift_x(dlg->panel, 0, MUX_BODY);

    dialogue_force_redraw(dlg);
}

static void dialogue_footer(const mux_dialogue *dlg, const char *nav_a, const char *nav_b) {
    mux_item_t *footer_row = mux_box_new(dlg->panel);
    mux_set_size(footer_row, MUX_PERCENT(100), MUX_HUG);
    mux_clear_trait(footer_row, MUX_SCROLLS);
    mux_look_back_alpha(footer_row, MUX_ALPHA_NONE, MUX_BODY);
    mux_look_border_width(footer_row, 0, MUX_BODY);
    mux_look_padding(footer_row, 0, MUX_BODY);
    mux_look_padding_top(footer_row, 8, MUX_BODY);
    mux_look_padding_bottom(footer_row, 8, MUX_BODY);
    mux_set_flow(footer_row, MUX_FLOW_ACROSS);
    mux_look_pack_along(footer_row, MUX_PACK_CENTRE, MUX_BODY);
    mux_look_pack_across(footer_row, MUX_PACK_CENTRE, MUX_BODY);

    create_button_hint(footer_row, nav_btn_a, nav_a);
    create_button_hint(footer_row, nav_btn_b, nav_b);
}

void dialogue_init(
    mux_dialogue *dlg, struct theme_config *t, mux_item_t *parent, const char *title, const char *description,
    const char **options, int option_count, const char *nav_a, const char *nav_b
) {
    if (option_count > MUX_DIALOGUE_MAX_OPTIONS) option_count = MUX_DIALOGUE_MAX_OPTIONS;

    dlg->option_count = option_count;
    dlg->selected = 0;
    dlg->theme = t;

    dlg->dim = mux_box_new(parent);
    mux_set_size(dlg->dim, mux_screen_width(), mux_screen_height());
    mux_set_position(dlg->dim, 0, 0);
    mux_look_back_colour(dlg->dim, mux_hex(0x000000), MUX_BODY);
    mux_look_back_alpha(dlg->dim, t->dialogue.dim_alpha, MUX_BODY);
    mux_look_border_width(dlg->dim, 0, MUX_BODY);
    mux_look_corner(dlg->dim, 0, MUX_BODY);
    mux_hide(dlg->dim);
    dlg->dim_alpha = t->dialogue.dim_alpha;

    dlg->panel = mux_box_new(parent);
    mux_set_size(dlg->panel, MUX_PERCENT(60), MUX_HUG);
    mux_place(dlg->panel, MUX_AT_CENTRE, 0, 0);
    mux_look_back_colour(dlg->panel, mux_hex(t->dialogue.background), MUX_BODY);
    mux_look_back_alpha(dlg->panel, t->dialogue.background_alpha, MUX_BODY);
    mux_look_border_width(dlg->panel, 1, MUX_BODY);
    mux_look_border_colour(dlg->panel, mux_hex(t->dialogue.border), MUX_BODY);
    mux_look_border_alpha(dlg->panel, t->dialogue.border_alpha, MUX_BODY);
    mux_look_corner(dlg->panel, t->dialogue.radius.main, MUX_BODY);
    mux_look_padding(dlg->panel, 0, MUX_BODY);
    mux_look_padding_left(dlg->panel, 16, MUX_BODY);
    mux_look_padding_right(dlg->panel, 16, MUX_BODY);
    mux_set_flow(dlg->panel, MUX_FLOW_DOWN);
    mux_look_pack_along(dlg->panel, MUX_PACK_START, MUX_BODY);
    mux_clear_trait(dlg->panel, MUX_SCROLLS);
    mux_hide(dlg->panel);
    mux_shadow_zone_add(
        dlg->panel, mux_hex(t->dialogue.shadow_colour), (mux_alpha_t) t->dialogue.shadow_alpha,
        (int8_t) t->dialogue.shadow_x_offset, (int8_t) t->dialogue.shadow_y_offset,
        mux_hex(t->dialogue.shadow_colour_focus), (mux_alpha_t) t->dialogue.shadow_alpha_focus,
        (int8_t) t->dialogue.shadow_x_offset_focus, (int8_t) t->dialogue.shadow_y_offset_focus
    );

    dlg->title_label = mux_text_new(dlg->panel);
    mux_text_set(dlg->title_label, title);
    mux_set_width(dlg->title_label, MUX_PERCENT(100));
    mux_look_text_side(dlg->title_label, MUX_TEXT_CENTRE, MUX_BODY);
    mux_look_text_colour(dlg->title_label, mux_hex(t->dialogue.title), MUX_BODY);
    mux_look_back_alpha(dlg->title_label, MUX_ALPHA_NONE, MUX_BODY);
    mux_look_padding(dlg->title_label, 0, MUX_BODY);
    mux_look_padding_top(dlg->title_label, 8, MUX_BODY);
    mux_look_padding_bottom(dlg->title_label, 8, MUX_BODY);
    mux_look_border_edges(dlg->title_label, MUX_EDGE_BOTTOM, MUX_BODY);
    mux_look_border_colour(dlg->title_label, mux_hex(t->dialogue.border), MUX_BODY);
    mux_look_border_alpha(dlg->title_label, t->dialogue.border_alpha, MUX_BODY);
    mux_look_border_width(dlg->title_label, 1, MUX_BODY);

    dlg->description_label = NULL;
    if (description) {
        dlg->description_label = mux_text_new(dlg->panel);
        mux_text_set(dlg->description_label, description);
        mux_set_width(dlg->description_label, MUX_PERCENT(100));
        mux_look_text_side(dlg->description_label, MUX_TEXT_CENTRE, MUX_BODY);
        mux_look_text_colour(dlg->description_label, mux_hex(t->dialogue.content), MUX_BODY);
        mux_look_back_alpha(dlg->description_label, MUX_ALPHA_NONE, MUX_BODY);
        mux_look_padding(dlg->description_label, 0, MUX_BODY);
        mux_look_padding_top(dlg->description_label, 8, MUX_BODY);
        mux_look_padding_bottom(dlg->description_label, 8, MUX_BODY);
        mux_text_set_fit(dlg->description_label, MUX_FIT_WRAP);
    }

    if (description) {
        mux_item_t *sep_top = mux_box_new(dlg->panel);
        mux_set_size(sep_top, MUX_PERCENT(100), 1);
        mux_clear_trait(sep_top, MUX_SCROLLS);
        mux_look_back_colour(sep_top, mux_hex(t->dialogue.border), MUX_BODY);
        mux_look_back_alpha(sep_top, t->dialogue.border_alpha, MUX_BODY);
        mux_look_border_width(sep_top, 0, MUX_BODY);
        mux_look_corner(sep_top, 0, MUX_BODY);
        mux_look_padding(sep_top, 0, MUX_BODY);
    }

    mux_item_t *gap_top = mux_box_new(dlg->panel);
    mux_set_size(gap_top, MUX_PERCENT(100), 8);
    mux_clear_trait(gap_top, MUX_SCROLLS);
    mux_look_back_alpha(gap_top, MUX_ALPHA_NONE, MUX_BODY);
    mux_look_border_width(gap_top, 0, MUX_BODY);
    mux_look_padding(gap_top, 0, MUX_BODY);

    for (int i = 0; i < option_count; i++) {
        dlg->options[i] = mux_text_new(dlg->panel);
        mux_text_set(dlg->options[i], options[i]);
        mux_set_width(dlg->options[i], MUX_PERCENT(100));
        mux_look_text_side(dlg->options[i], MUX_TEXT_CENTRE, MUX_BODY);
        mux_look_padding_y(dlg->options[i], 6, MUX_BODY);
        mux_look_corner(dlg->options[i], t->dialogue.radius.selected, MUX_BODY);
        mux_look_text_colour(dlg->options[i], mux_hex(t->dialogue.content), MUX_BODY);
        mux_look_back_alpha(dlg->options[i], MUX_ALPHA_NONE, MUX_BODY);
    }

    mux_item_t *gap_bot = mux_box_new(dlg->panel);
    mux_set_size(gap_bot, MUX_PERCENT(100), 8);
    mux_clear_trait(gap_bot, MUX_SCROLLS);
    mux_look_back_alpha(gap_bot, MUX_ALPHA_NONE, MUX_BODY);
    mux_look_border_width(gap_bot, 0, MUX_BODY);
    mux_look_padding(gap_bot, 0, MUX_BODY);

    mux_item_t *sep_bot = mux_box_new(dlg->panel);
    mux_set_size(sep_bot, MUX_PERCENT(100), 1);
    mux_clear_trait(sep_bot, MUX_SCROLLS);
    mux_look_back_colour(sep_bot, mux_hex(t->dialogue.border), MUX_BODY);
    mux_look_back_alpha(sep_bot, t->dialogue.border_alpha, MUX_BODY);
    mux_look_border_width(sep_bot, 0, MUX_BODY);
    mux_look_corner(sep_bot, 0, MUX_BODY);
    mux_look_padding(sep_bot, 0, MUX_BODY);

    dialogue_footer(dlg, nav_a, nav_b);

    dlg->safe_default = 0;
    dlg->claimed = 0;

    dlg->cancel_index = -1;
    if (option_count > 0 && options[option_count - 1]) {
        const char *last = options[option_count - 1];

        if (strcmp(last, lang.generic.cancel) == 0 || strcmp(last, lang.generic.no) == 0) {
            dlg->cancel_index = option_count - 1;
            dlg->safe_default = option_count - 1;
        }
    }
}

void dialogue_init_unsaved(
    mux_dialogue *dlg, struct theme_config *t, mux_item_t *parent, const char *title, const char *description,
    const char *save_label, const char *discard_label, const char *nav_a, const char *nav_b
) {
    const char *opts[mux_unsaved_nope] = {save_label, discard_label};
    dialogue_init(dlg, t, parent, title, description, opts, mux_unsaved_nope, nav_a, nav_b);
}

void dialogue_init_confirm(
    mux_dialogue *dlg, struct theme_config *t, mux_item_t *parent, const char *title, const char *description,
    const char *confirm_label, const char *cancel_label, const char *nav_a, const char *nav_b
) {
    const char *opts[mux_confirm_cnt] = {confirm_label, cancel_label};
    dialogue_init(dlg, t, parent, title, description, opts, mux_confirm_cnt, nav_a, nav_b);

    dlg->safe_default = mux_confirm_nah;
    dlg->selected = mux_confirm_nah;
    dlg->cancel_index = mux_confirm_nah;
}

void dialogue_init_assign_scope(
    mux_dialogue *dlg, struct theme_config *t, mux_item_t *parent, const char *title, const int is_dir,
    const int is_app, const int at_root, const char *nav_a, const char *nav_b
) {
    const char *opts[4];
    int n = 0;

    if (!is_dir) {
        dlg->option_data[n] = casn_single;
        opts[n] = lang.generic.scope_content;
        n++;
    }

    if (!is_app) {
        dlg->option_data[n] = casn_dir;
        opts[n] = lang.generic.scope_directory;
        n++;

        if (!at_root) {
            dlg->option_data[n] = casn_parent;
            opts[n] = lang.generic.scope_subdirs;
            n++;
        }
    }

    dlg->option_data[n] = -1;
    opts[n] = lang.generic.scope_none;
    n++;

    dialogue_init(dlg, t, parent, title, lang.generic.assign_desc, opts, n, nav_a, nav_b);

    dlg->cancel_index = n - 1;
}

void dialogue_init_warn(
    mux_dialogue *dlg, struct theme_config *t, mux_item_t *parent, const char *description, const char *nav_a,
    const char *nav_b
) {
    const char *opts[] = {lang.generic.understand, lang.generic.cancel};
    dialogue_init(dlg, t, parent, lang.generic.warning, description, opts, 2, nav_a, nav_b);

    dlg->cancel_index = 1;
    dlg->safe_default = 1;
}

void dialogue_init_remove(
    mux_dialogue *dlg, struct theme_config *t, mux_item_t *parent, const char *description, const char *nav_a,
    const char *nav_b
) {
    const char *opts[mux_remove_cnt] = {lang.generic.remove, lang.generic.skip_confirm, lang.generic.cancel};
    dialogue_init(dlg, t, parent, lang.generic.confirm, description, opts, mux_remove_cnt, nav_a, nav_b);

    dlg->safe_default = mux_remove_nah;
    dlg->selected = mux_remove_nah;
    dlg->cancel_index = mux_remove_nah;
}

void dialogue_init_choice(
    mux_dialogue *dlg, struct theme_config *t, mux_item_t *parent, const char *title, const char *description,
    const char **options, const int option_count, const char *nav_a, const char *nav_b
) {
    dialogue_init(dlg, t, parent, title, description, options, option_count, nav_a, nav_b);

    if (dlg->option_count <= 0) return;

    dlg->option_row = mux_box_new(dlg->panel);
    mux_clear_looks(dlg->option_row);
    mux_set_width(dlg->option_row, MUX_PERCENT(100));
    mux_set_height(dlg->option_row, MUX_HUG);
    mux_clear_trait(dlg->option_row, MUX_SCROLLS);
    mux_set_flow(dlg->option_row, MUX_FLOW_ACROSS);
    mux_set_pack(dlg->option_row, MUX_PACK_EVENLY, MUX_PACK_CENTRE, MUX_PACK_CENTRE);
    mux_set_order(dlg->option_row, (int32_t) mux_get_order(dlg->options[0]));

    for (int i = 0; i < dlg->option_count; i++) {
        mux_set_parent(dlg->options[i], dlg->option_row);
        mux_set_width(dlg->options[i], MUX_HUG);
        mux_look_padding_x(dlg->options[i], 12, MUX_BODY);
        mux_set_grow(dlg->options[i], 1);
    }
}

void dialogue_set_description(mux_dialogue *dlg, const char *text) {
    if (!dlg) return;

    mux_item_t *target = dlg->description_label;
    if (!target && dlg->option_count == 0) target = dlg->options[0];

    if (!target || !mux_exists(target)) return;

    mux_text_set(target, text);
    mux_layout_now(dlg->panel);

    mux_set_y(dlg->panel, (mux_screen_height() - mux_get_height(dlg->panel)) / 2);
}

void dialogue_init_message(
    mux_dialogue *dlg, struct theme_config *t, mux_item_t *parent, const char *title, const char *description,
    const char *message, const char *nav_b
) {
    dlg->option_count = 0;
    dlg->cancel_index = -1;
    dlg->selected = 0;
    dlg->theme = t;

    dlg->dim = mux_box_new(parent);
    mux_set_size(dlg->dim, mux_screen_width(), mux_screen_height());
    mux_set_position(dlg->dim, 0, 0);
    mux_look_back_colour(dlg->dim, mux_hex(0x000000), MUX_BODY);
    mux_look_back_alpha(dlg->dim, t->dialogue.dim_alpha, MUX_BODY);
    mux_look_border_width(dlg->dim, 0, MUX_BODY);
    mux_look_corner(dlg->dim, 0, MUX_BODY);
    mux_hide(dlg->dim);
    dlg->dim_alpha = t->dialogue.dim_alpha;

    dlg->panel = mux_box_new(parent);
    mux_set_size(dlg->panel, MUX_PERCENT(60), MUX_HUG);
    mux_place(dlg->panel, MUX_AT_CENTRE, 0, 0);
    mux_look_back_colour(dlg->panel, mux_hex(t->dialogue.background), MUX_BODY);
    mux_look_back_alpha(dlg->panel, t->dialogue.background_alpha, MUX_BODY);
    mux_look_border_width(dlg->panel, 1, MUX_BODY);
    mux_look_border_colour(dlg->panel, mux_hex(t->dialogue.border), MUX_BODY);
    mux_look_border_alpha(dlg->panel, t->dialogue.border_alpha, MUX_BODY);
    mux_look_corner(dlg->panel, t->dialogue.radius.main, MUX_BODY);
    mux_look_padding(dlg->panel, 0, MUX_BODY);
    mux_look_padding_left(dlg->panel, 16, MUX_BODY);
    mux_look_padding_right(dlg->panel, 16, MUX_BODY);
    mux_set_flow(dlg->panel, MUX_FLOW_DOWN);
    mux_look_pack_along(dlg->panel, MUX_PACK_START, MUX_BODY);
    mux_clear_trait(dlg->panel, MUX_SCROLLS);
    mux_hide(dlg->panel);
    mux_shadow_zone_add(
        dlg->panel, mux_hex(t->dialogue.shadow_colour), (mux_alpha_t) t->dialogue.shadow_alpha,
        (int8_t) t->dialogue.shadow_x_offset, (int8_t) t->dialogue.shadow_y_offset,
        mux_hex(t->dialogue.shadow_colour_focus), (mux_alpha_t) t->dialogue.shadow_alpha_focus,
        (int8_t) t->dialogue.shadow_x_offset_focus, (int8_t) t->dialogue.shadow_y_offset_focus
    );

    dlg->title_label = mux_text_new(dlg->panel);
    mux_text_set(dlg->title_label, title);
    mux_set_width(dlg->title_label, MUX_PERCENT(100));
    mux_look_text_side(dlg->title_label, MUX_TEXT_CENTRE, MUX_BODY);
    mux_look_text_colour(dlg->title_label, mux_hex(t->dialogue.title), MUX_BODY);
    mux_look_back_alpha(dlg->title_label, MUX_ALPHA_NONE, MUX_BODY);
    mux_look_padding(dlg->title_label, 0, MUX_BODY);
    mux_look_padding_top(dlg->title_label, 8, MUX_BODY);
    mux_look_padding_bottom(dlg->title_label, 8, MUX_BODY);
    mux_look_border_edges(dlg->title_label, MUX_EDGE_BOTTOM, MUX_BODY);
    mux_look_border_colour(dlg->title_label, mux_hex(t->dialogue.border), MUX_BODY);
    mux_look_border_alpha(dlg->title_label, t->dialogue.border_alpha, MUX_BODY);
    mux_look_border_width(dlg->title_label, 1, MUX_BODY);

    dlg->description_label = NULL;
    if (description) {
        dlg->description_label = mux_text_new(dlg->panel);
        mux_text_set(dlg->description_label, description);
        mux_set_width(dlg->description_label, MUX_PERCENT(100));
        mux_look_text_side(dlg->description_label, MUX_TEXT_CENTRE, MUX_BODY);
        mux_look_text_colour(dlg->description_label, mux_hex(t->dialogue.content), MUX_BODY);
        mux_look_back_alpha(dlg->description_label, MUX_ALPHA_NONE, MUX_BODY);
        mux_look_padding(dlg->description_label, 0, MUX_BODY);
        mux_look_padding_top(dlg->description_label, 8, MUX_BODY);
        mux_look_padding_bottom(dlg->description_label, 8, MUX_BODY);
        mux_text_set_fit(dlg->description_label, MUX_FIT_WRAP);
    }

    if (description) {
        mux_item_t *sep_top = mux_box_new(dlg->panel);
        mux_set_size(sep_top, MUX_PERCENT(100), 1);
        mux_clear_trait(sep_top, MUX_SCROLLS);
        mux_look_back_colour(sep_top, mux_hex(t->dialogue.border), MUX_BODY);
        mux_look_back_alpha(sep_top, t->dialogue.border_alpha, MUX_BODY);
        mux_look_border_width(sep_top, 0, MUX_BODY);
        mux_look_corner(sep_top, 0, MUX_BODY);
        mux_look_padding(sep_top, 0, MUX_BODY);
    }

    mux_item_t *gap_top = mux_box_new(dlg->panel);
    mux_set_size(gap_top, MUX_PERCENT(100), 8);
    mux_clear_trait(gap_top, MUX_SCROLLS);
    mux_look_back_alpha(gap_top, MUX_ALPHA_NONE, MUX_BODY);
    mux_look_border_width(gap_top, 0, MUX_BODY);
    mux_look_padding(gap_top, 0, MUX_BODY);

    dlg->options[0] = mux_text_new(dlg->panel);
    mux_text_set(dlg->options[0], message);
    mux_set_width(dlg->options[0], MUX_PERCENT(100));
    mux_look_text_side(dlg->options[0], MUX_TEXT_CENTRE, MUX_BODY);
    mux_look_text_colour(dlg->options[0], mux_hex(t->dialogue.content), MUX_BODY);
    mux_look_back_alpha(dlg->options[0], MUX_ALPHA_NONE, MUX_BODY);
    mux_look_padding(dlg->options[0], 0, MUX_BODY);
    mux_look_padding_y(dlg->options[0], 6, MUX_BODY);
    mux_text_set_fit(dlg->options[0], MUX_FIT_WRAP);

    mux_item_t *gap_bot = mux_box_new(dlg->panel);
    mux_set_size(gap_bot, MUX_PERCENT(100), 8);
    mux_clear_trait(gap_bot, MUX_SCROLLS);
    mux_look_back_alpha(gap_bot, MUX_ALPHA_NONE, MUX_BODY);
    mux_look_border_width(gap_bot, 0, MUX_BODY);
    mux_look_padding(gap_bot, 0, MUX_BODY);

    mux_item_t *sep_bot = mux_box_new(dlg->panel);
    mux_set_size(sep_bot, MUX_PERCENT(100), 1);
    mux_clear_trait(sep_bot, MUX_SCROLLS);
    mux_look_back_colour(sep_bot, mux_hex(t->dialogue.border), MUX_BODY);
    mux_look_back_alpha(sep_bot, t->dialogue.border_alpha, MUX_BODY);
    mux_look_border_width(sep_bot, 0, MUX_BODY);
    mux_look_corner(sep_bot, 0, MUX_BODY);
    mux_look_padding(sep_bot, 0, MUX_BODY);

    dialogue_footer(dlg, NULL, nav_b);
}

void dialogue_init_accept(
    mux_dialogue *dlg, struct theme_config *t, mux_item_t *parent, const char *title, const char *description,
    const char *nav_a
) {
    dlg->option_count = 0;
    dlg->cancel_index = -1;
    dlg->selected = 0;
    dlg->theme = t;
    dlg->options[0] = NULL;

    dlg->dim = mux_box_new(parent);
    mux_set_size(dlg->dim, mux_screen_width(), mux_screen_height());
    mux_set_position(dlg->dim, 0, 0);
    mux_look_back_colour(dlg->dim, mux_hex(0x000000), MUX_BODY);
    mux_look_back_alpha(dlg->dim, t->dialogue.dim_alpha, MUX_BODY);
    mux_look_border_width(dlg->dim, 0, MUX_BODY);
    mux_look_corner(dlg->dim, 0, MUX_BODY);
    mux_hide(dlg->dim);
    dlg->dim_alpha = t->dialogue.dim_alpha;

    dlg->panel = mux_box_new(parent);
    mux_set_size(dlg->panel, MUX_PERCENT(60), MUX_HUG);
    mux_place(dlg->panel, MUX_AT_CENTRE, 0, 0);
    mux_look_back_colour(dlg->panel, mux_hex(t->dialogue.background), MUX_BODY);
    mux_look_back_alpha(dlg->panel, t->dialogue.background_alpha, MUX_BODY);
    mux_look_border_width(dlg->panel, 1, MUX_BODY);
    mux_look_border_colour(dlg->panel, mux_hex(t->dialogue.border), MUX_BODY);
    mux_look_border_alpha(dlg->panel, t->dialogue.border_alpha, MUX_BODY);
    mux_look_corner(dlg->panel, t->dialogue.radius.main, MUX_BODY);
    mux_look_padding(dlg->panel, 0, MUX_BODY);
    mux_look_padding_left(dlg->panel, 16, MUX_BODY);
    mux_look_padding_right(dlg->panel, 16, MUX_BODY);
    mux_set_flow(dlg->panel, MUX_FLOW_DOWN);
    mux_look_pack_along(dlg->panel, MUX_PACK_START, MUX_BODY);
    mux_clear_trait(dlg->panel, MUX_SCROLLS);
    mux_hide(dlg->panel);
    mux_shadow_zone_add(
        dlg->panel, mux_hex(t->dialogue.shadow_colour), (mux_alpha_t) t->dialogue.shadow_alpha,
        (int8_t) t->dialogue.shadow_x_offset, (int8_t) t->dialogue.shadow_y_offset,
        mux_hex(t->dialogue.shadow_colour_focus), (mux_alpha_t) t->dialogue.shadow_alpha_focus,
        (int8_t) t->dialogue.shadow_x_offset_focus, (int8_t) t->dialogue.shadow_y_offset_focus
    );

    dlg->title_label = mux_text_new(dlg->panel);
    mux_text_set(dlg->title_label, title);
    mux_set_width(dlg->title_label, MUX_PERCENT(100));
    mux_look_text_side(dlg->title_label, MUX_TEXT_CENTRE, MUX_BODY);
    mux_look_text_colour(dlg->title_label, mux_hex(t->dialogue.title), MUX_BODY);
    mux_look_back_alpha(dlg->title_label, MUX_ALPHA_NONE, MUX_BODY);
    mux_look_padding(dlg->title_label, 0, MUX_BODY);
    mux_look_padding_top(dlg->title_label, 8, MUX_BODY);
    mux_look_padding_bottom(dlg->title_label, 8, MUX_BODY);
    mux_look_border_edges(dlg->title_label, MUX_EDGE_BOTTOM, MUX_BODY);
    mux_look_border_colour(dlg->title_label, mux_hex(t->dialogue.border), MUX_BODY);
    mux_look_border_alpha(dlg->title_label, t->dialogue.border_alpha, MUX_BODY);
    mux_look_border_width(dlg->title_label, 1, MUX_BODY);

    dlg->description_label = NULL;
    if (description) {
        dlg->description_label = mux_text_new(dlg->panel);
        mux_text_set(dlg->description_label, description);
        mux_set_width(dlg->description_label, MUX_PERCENT(100));
        mux_look_text_side(dlg->description_label, MUX_TEXT_CENTRE, MUX_BODY);
        mux_look_text_colour(dlg->description_label, mux_hex(t->dialogue.content), MUX_BODY);
        mux_look_back_alpha(dlg->description_label, MUX_ALPHA_NONE, MUX_BODY);
        mux_look_padding(dlg->description_label, 0, MUX_BODY);
        mux_look_padding_top(dlg->description_label, 8, MUX_BODY);
        mux_look_padding_bottom(dlg->description_label, 8, MUX_BODY);
        mux_text_set_fit(dlg->description_label, MUX_FIT_WRAP);
    }

    mux_item_t *sep = mux_box_new(dlg->panel);
    mux_set_size(sep, MUX_PERCENT(100), 1);
    mux_clear_trait(sep, MUX_SCROLLS);
    mux_look_back_colour(sep, mux_hex(t->dialogue.border), MUX_BODY);
    mux_look_back_alpha(sep, t->dialogue.border_alpha, MUX_BODY);
    mux_look_border_width(sep, 0, MUX_BODY);
    mux_look_corner(sep, 0, MUX_BODY);
    mux_look_padding(sep, 0, MUX_BODY);

    mux_item_t *gap = mux_box_new(dlg->panel);
    mux_set_size(gap, MUX_PERCENT(100), 8);
    mux_clear_trait(gap, MUX_SCROLLS);
    mux_look_back_alpha(gap, MUX_ALPHA_NONE, MUX_BODY);
    mux_look_border_width(gap, 0, MUX_BODY);
    mux_look_padding(gap, 0, MUX_BODY);

    dialogue_footer(dlg, nav_a, NULL);
}

static void dialogue_play_dismiss(const mux_dialogue *dlg) {
    if (dlg->silent) return;

    const int backed_out = dlg->cancelled || (dlg->cancel_index >= 0 && dlg->selected == dlg->cancel_index);
    if (!backed_out && dlg->silent_answer) return;

    play_sound(backed_out ? snd_info_close : snd_confirm);
}

static int dialogue_input(void *owner, const mux_input_type type, const mux_input_action action) {
    mux_dialogue *dlg = owner;
    if (action == mux_input_release) return 1;

    const int forward = type == mux_input_dpad_down || type == mux_input_dpad_right;
    const int across = type == mux_input_dpad_left || type == mux_input_dpad_right;

    if (type == mux_input_a || type == mux_input_b) {
        if (action != mux_input_press || hold_call) return 1;

        void (*answer)(int selected) = type == mux_input_a ? dlg->answer : NULL;
        dlg->answer = NULL;

        if (type == mux_input_b) dialogue_mark_cancelled(dlg);
        dialogue_dismiss(dlg);

        if (answer) answer(dlg->selected);
    } else if (type != mux_input_x) {
        const int step = forward ? +1 : -1;
        const int fires = across ? swap_axis : !swap_axis;

        if (action == mux_input_press)
            dialogue_handle_dpad(dlg, dlg->theme, step, fires);
        else
            dialogue_handle_dpad_hold(dlg, dlg->theme, step, fires);
    }

    return 1;
}

void dialogue_show(mux_dialogue *dlg) {
    dlg->cancelled = 0;
    dlg->silent = 0;

    if (!dlg->claimed) {
        modal_claim_input(
            dlg->menu_closes ? MODAL_MASK_MENU_CLOSES : MODAL_MASK_DIALOGUE, dlg->answer ? dialogue_input : NULL, dlg
        );
        dlg->claimed = 1;
    }

    mux_motion_stop(dlg->panel, panel_anim_y_cb);
    mux_motion_stop(dlg->panel, panel_anim_x_cb);
    mux_motion_stop(dlg->panel, panel_anim_alpha_cb);
    mux_motion_stop(dlg->dim, dim_anim_alpha_cb);
    mux_look_alpha(dlg->panel, MUX_ALPHA_NONE, MUX_BODY);
    mux_look_shift_x(dlg->panel, 0, MUX_BODY);

    mux_to_front(dlg->dim);
    mux_to_front(dlg->panel);

    mux_look_back_alpha(dlg->dim, dlg->dim_alpha, MUX_BODY);
    mux_show(dlg->dim);
    mux_show(dlg->panel);

    if (dlg->theme) dialogue_refresh(dlg, dlg->theme);

    mux_px_t panel_h = 0;
    static const uint8_t dlg_width_pct[] = {60, 75, 90};
    const mux_px_t dlg_max_h = mux_screen_height() * 92 / 100;
    for (size_t i = 0; i < sizeof(dlg_width_pct) / sizeof(dlg_width_pct[0]); i++) {
        if (dlg_width_pct[i] < dlg->min_width) continue;
        mux_set_width(dlg->panel, MUX_PERCENT(dlg_width_pct[i]));
        mux_layout_now(dlg->panel);
        panel_h = mux_get_height(dlg->panel);
        if (panel_h <= dlg_max_h) break;
    }

    const mux_px_t target_y = (mux_screen_height() - panel_h) / 2;
    mux_look_anchor(dlg->panel, MUX_AT_TOP, 0);

    page_nav_blocked = 1;
    timer_suspend_all();

    const int diag_transition = config.visual.element_transition;

    mux_curve_fn path;
    uint32_t duration;
    switch (diag_transition) {
        case TSN_BOUNCE_RIGHT:
        case TSN_BOUNCE_LEFT:
        case TSN_BOUNCE_UP:
        case TSN_BOUNCE_DOWN:
            path = mux_curve_bounce;
            duration = 450;
            break;
        case TSN_SHOOT_RIGHT:
        case TSN_SHOOT_LEFT:
        case TSN_SHOOT_UP:
        case TSN_SHOOT_DOWN:
            path = mux_curve_overshoot;
            duration = 350;
            break;
        default:
            path = mux_curve_out;
            duration = 250;
            break;
    }

    mux_motion_t ap = {.target = dlg->panel};

    switch (diag_transition) {
        case TSN_FADE_IN:
            mux_set_y(dlg->panel, target_y);
            ap.apply = panel_anim_alpha_cb;
            ap.from = MUX_ALPHA_NONE;
            ap.to = MUX_ALPHA_FULL;
            break;
        case TSN_SLIDE_RIGHT:
        case TSN_BOUNCE_RIGHT:
        case TSN_SHOOT_RIGHT:
            mux_look_alpha(dlg->panel, MUX_ALPHA_FULL, MUX_BODY);
            mux_set_y(dlg->panel, target_y);
            mux_look_shift_x(dlg->panel, mux_screen_width(), MUX_BODY);
            ap.apply = panel_anim_x_cb;
            ap.from = mux_screen_width();
            ap.to = 0;
            break;
        case TSN_SLIDE_LEFT:
        case TSN_BOUNCE_LEFT:
        case TSN_SHOOT_LEFT:
            mux_look_alpha(dlg->panel, MUX_ALPHA_FULL, MUX_BODY);
            mux_set_y(dlg->panel, target_y);
            mux_look_shift_x(dlg->panel, -mux_screen_width(), MUX_BODY);
            ap.apply = panel_anim_x_cb;
            ap.from = -mux_screen_width();
            ap.to = 0;
            break;
        case TSN_SLIDE_DOWN:
        case TSN_BOUNCE_DOWN:
        case TSN_SHOOT_DOWN:
            mux_look_alpha(dlg->panel, MUX_ALPHA_FULL, MUX_BODY);
            mux_set_y(dlg->panel, -panel_h);
            ap.apply = panel_anim_y_cb;
            ap.from = -panel_h;
            ap.to = target_y;
            break;
        case TSN_DISABLED:
        default:
            mux_look_alpha(dlg->panel, MUX_ALPHA_FULL, MUX_BODY);
            mux_set_y(dlg->panel, target_y);
            dialogue_force_redraw(dlg);
            goto skip_panel_anim;
        case TSN_SLIDE_UP:
        case TSN_BOUNCE_UP:
        case TSN_SHOOT_UP:
            mux_look_alpha(dlg->panel, MUX_ALPHA_FULL, MUX_BODY);
            mux_set_y(dlg->panel, mux_screen_height());
            ap.apply = panel_anim_y_cb;
            ap.from = mux_screen_height();
            ap.to = target_y;
            break;
    }

    ap.data = dlg;
    ap.done = show_anim_ready_cb;
    ap.time = duration;
    ap.curve = path;

    mux_motion_start(&ap);
skip_panel_anim:;
}

void dialogue_hide_chained(mux_dialogue *dlg) {
    dialogue_play_dismiss(dlg);

    if (dlg->claimed) {
        modal_release();
        dlg->claimed = 0;
    }

    mux_motion_stop(dlg->panel, panel_anim_y_cb);
    mux_motion_stop(dlg->panel, panel_anim_x_cb);
    mux_motion_stop(dlg->panel, panel_anim_alpha_cb);
    mux_motion_stop(dlg->dim, dim_anim_alpha_cb);

    mux_hide(dlg->dim);
    mux_hide(dlg->panel);
    mux_look_alpha(dlg->panel, MUX_ALPHA_FULL, MUX_BODY);
    mux_look_shift_x(dlg->panel, 0, MUX_BODY);
    page_nav_blocked = 0;
    timer_resume_all();
}

void dialogue_hide(mux_dialogue *dlg) {
    dialogue_play_dismiss(dlg);

    if (dlg->claimed) {
        modal_release();
        dlg->claimed = 0;
    }

    page_nav_blocked = 0;
    mux_motion_stop(dlg->panel, panel_anim_y_cb);
    mux_motion_stop(dlg->panel, panel_anim_x_cb);
    mux_motion_stop(dlg->panel, panel_anim_alpha_cb);
    mux_motion_stop(dlg->dim, dim_anim_alpha_cb);

    mux_hide(dlg->dim);
    mux_hide(dlg->panel);
    mux_look_alpha(dlg->panel, MUX_ALPHA_FULL, MUX_BODY);
    mux_look_shift_x(dlg->panel, 0, MUX_BODY);
    mux_draw_now();
    timer_resume_all();
}

static void dialogue_step(mux_dialogue *dlg, struct theme_config *t, const int delta, const int wrap) {
    if (dlg->option_count <= 0) return;

    int target = dlg->selected + delta;

    if (target < 0 || target >= dlg->option_count) {
        if (!wrap) return;
        target = (target + dlg->option_count) % dlg->option_count;
    }

    dlg->selected = target;
    dialogue_refresh(dlg, t);
}

void dialogue_navigate(mux_dialogue *dlg, struct theme_config *t, const int delta) {
    dialogue_step(dlg, t, delta, 1);
}

void dialogue_refresh(const mux_dialogue *dlg, const struct theme_config *t) {
    for (int i = 0; i < dlg->option_count; i++) {
        const int sel = i == dlg->selected;
        mux_look_text_colour(dlg->options[i], mux_hex(sel ? t->dialogue.option : t->dialogue.content), MUX_BODY);
        mux_look_back_colour(dlg->options[i], mux_hex(t->dialogue.selection), MUX_BODY);
        mux_look_back_alpha(dlg->options[i], sel ? t->dialogue.selection_alpha : MUX_ALPHA_NONE, MUX_BODY);
        if (sel) {
            mux_set_state(dlg->options[i], MUX_CHECKED);
        } else {
            mux_clear_state(dlg->options[i], MUX_CHECKED);
        }
    }
}

int dialogue_active(const mux_dialogue *dlg) {
    return dlg && dlg->active;
}

void dialogue_open_at(mux_dialogue *dlg, struct theme_config *t, const int selected) {
    dlg->active = 1;
    dlg->selected = selected;
    dialogue_show(dlg);
    dialogue_refresh(dlg, t);
}

void dialogue_open(mux_dialogue *dlg, struct theme_config *t) {
    dialogue_open_at(dlg, t, dlg->safe_default);
}

void dialogue_dismiss(mux_dialogue *dlg) {
    dlg->active = 0;
    dialogue_hide(dlg);
}

void dialogue_dismiss_chained(mux_dialogue *dlg) {
    dlg->active = 0;
    dialogue_hide_chained(dlg);
}

void dialogue_cancel(mux_dialogue *dlg) {
    dialogue_mark_cancelled(dlg);
    dialogue_dismiss(dlg);
}

void dialogue_mark_cancelled(mux_dialogue *dlg) {
    if (dlg) dlg->cancelled = 1;
}

void dialogue_mark_silent(mux_dialogue *dlg) {
    if (dlg) dlg->silent = 1;
}

void dialogue_handle_dpad(mux_dialogue *dlg, struct theme_config *t, const int direction, const int should_fire) {
    if (!should_fire) return;

    dialogue_step(dlg, t, direction, 1);
    play_sound(snd_navigate);
}

void dialogue_handle_dpad_hold(mux_dialogue *dlg, struct theme_config *t, const int direction, const int should_fire) {
    if (!should_fire) return;

    const int before = dlg->selected;
    dialogue_step(dlg, t, direction, 0);

    if (dlg->selected != before) play_sound(snd_navigate);
}

void dialogue_ask(mux_dialogue *dlg, struct theme_config *t, void (*answer)(int selected)) {
    dlg->answer = answer;
    dialogue_open(dlg, t);
}
