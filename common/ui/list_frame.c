#include <stdio.h>
#include <common/ui/list_frame.h>
#include <module/muxshare.h>
#include <common/base/options.h>
#include <common/ui/nav.h>

// Room for every row a paged screen might hold
#define LIST_FRAME_ROWS_MAX 192

static struct theme_config *theme_ref = NULL;

static list_frame frames[LIST_FRAME_MAX];
static int frame_count = 0;
static int current = 0;

static mux_item_t *content = NULL;

static mux_item_t **row_panels = NULL;
static mux_item_t **row_labels = NULL;
static mux_item_t **row_glyphs = NULL;
static mux_item_t **row_values = NULL;
static int row_total = 0;

static int suppressed[LIST_FRAME_ROWS_MAX];
static int inert[LIST_FRAME_ROWS_MAX];

static mux_item_t *bar = NULL;
static mux_item_t *bar_label = NULL;
static mux_item_t *bar_glyph = NULL;
static mux_item_t *bar_glyph_right = NULL;
static mux_item_t *bar_value = NULL;
static int bar_hidden = 0;

void list_frame_reset(void) {
    frame_count = 0;
    bar_hidden = 0;
    current = 0;
    row_total = 0;
    content = NULL;
    bar = NULL;
    bar_label = NULL;
    bar_glyph = NULL;
    bar_glyph_right = NULL;
    bar_value = NULL;
}

int list_frame_active(void) {
    return frame_count > 0;
}

static int frame_has_rows(const int index) {
    const list_frame *f = &frames[index];

    for (int i = f->first; i < f->first + f->count && i < row_total; i++)
        if (!suppressed[i]) return 1;

    return 0;
}

static void show_row(const int i, const int visible) {
    mux_item_t *const parts[] = {
        row_panels ? row_panels[i] : NULL, row_labels ? row_labels[i] : NULL, row_glyphs ? row_glyphs[i] : NULL,
        row_values ? row_values[i] : NULL
    };

    for (size_t p = 0; p < sizeof(parts) / sizeof(parts[0]); p++) {
        if (!parts[p]) continue;

        if (visible)
            mux_show(parts[p]);
        else
            mux_hide(parts[p]);
    }
}

static mux_item_t *build_arrow(mux_item_t *parent, const char *name) {
    mux_item_t *img = mux_image_new(parent);

    apply_theme_list_glyph(theme_ref, img, "section", name);

    return img;
}

static void bar_focus_cb(mux_signal_t *e) {
    if (!bar_glyph_right || !mux_exists(bar_glyph_right)) return;

    if (e->kind == MUX_ON_FOCUS)
        mux_set_state(bar_glyph_right, MUX_FOCUSED);
    else
        mux_clear_state(bar_glyph_right, MUX_FOCUSED);
}

static void build_bar(mux_item_t *parent) {
    bar = mux_box_new(parent);

    apply_theme_list_panel(bar);

    mux_clear_trait(bar, MUX_SCROLLS);
    mux_set_trait(bar, MUX_STAYS_FLAT);

    bar_glyph = build_arrow(bar, "left");
    bar_label = mux_text_new(bar);

    apply_theme_list_item(theme_ref, bar_label, "");

    const mux_px_t inset = theme_ref->list_default.glyph_padding_left + theme_ref->mux.item.height;

    mux_set_width(bar_label, MUX_PERCENT(100));
    mux_set_anchor(bar_label, MUX_AT_CENTRE);
    mux_look_padding_left(bar_label, inset, MUX_BODY);
    mux_look_padding_right(bar_label, inset, MUX_BODY);
    mux_text_set_fit(bar_label, MUX_FIT_DOTS);
    mux_look_text_side(bar_label, MUX_TEXT_CENTRE, MUX_BODY);
    mux_text_set(bar_label, "");

    bar_glyph_right = build_arrow(bar, "right");
    mux_look_anchor(bar_glyph_right, MUX_AT_RIGHT, MUX_BODY);
    mux_look_x(bar_glyph_right, -theme_ref->list_default.glyph_padding_left, MUX_BODY);

    mux_listen(bar_glyph, MUX_ON_FOCUS, bar_focus_cb, NULL);
    mux_listen(bar_glyph, MUX_ON_LEAVE, bar_focus_cb, NULL);

    bar_value = mux_option_new(bar);

    mux_option_clear(bar_value);
    mux_set_trait(bar_value, MUX_FLOATS);
    mux_clear_trait(bar_value, MUX_FOLLOWS_FOCUS);
    mux_set_size(bar_value, 0, 0);
    mux_look_alpha(bar_value, MUX_ALPHA_NONE, MUX_BODY);

    mux_set_order(bar, 0);
}

int list_frame_init(
    struct theme_config *t, mux_item_t *parent, const list_frame *list, const int count, mux_item_t **panels,
    mux_item_t **labels, mux_item_t **glyphs, mux_item_t **values, const int total_rows
) {
    list_frame_reset();

    if (!t || !parent || !list) {
        LOG_ERROR(mux_module, "list frame refused: missing theme, parent or section list");
        return 0;
    }

    if (count <= 0 || count > LIST_FRAME_MAX) {
        LOG_ERROR(mux_module, "list frame refused: %d sections, limit is %d", count, LIST_FRAME_MAX);
        return 0;
    }

    if (total_rows <= 0 || total_rows > LIST_FRAME_ROWS_MAX) {
        LOG_ERROR(mux_module, "list frame refused: %d rows, limit is %d", total_rows, LIST_FRAME_ROWS_MAX);
        return 0;
    }

    theme_ref = t;
    content = parent;

    for (int i = 0; i < count; i++)
        frames[i] = list[i];

    frame_count = count;

    row_panels = panels;
    row_labels = labels;
    row_glyphs = glyphs;
    row_values = values;
    row_total = total_rows;

    for (int i = 0; i < total_rows; i++) {
        suppressed[i] = panels && panels[i] && mux_is_hidden(panels[i]);
        inert[i] = 0;
    }

    // Rows are created in whatever order their element lists are declared, which need
    // not be the order they are navigated in, so put the panels into row order
    for (int i = 0; i < total_rows; i++)
        if (panels && panels[i]) mux_set_order(panels[i], i);

    build_bar(parent);

    return 1;
}

void list_frame_apply(void) {
    if (!list_frame_active()) return;

    const list_frame *f = &frames[current];

    reset_ui_groups();

    for (int i = 0; i < row_total; i++) {
        const int in_frame = i >= f->first && i < f->first + f->count;
        show_row(i, in_frame && !suppressed[i]);
    }

    ui_count_static = 0;

    if (bar && bar_hidden) {
        mux_hide(bar);
    } else if (bar) {
        mux_show(bar);
    }

    if (bar && !bar_hidden) {
        mux_focus_list_add(ui_group, bar_label);
        mux_focus_list_add(ui_group_value, bar_value);
        mux_focus_list_add(ui_group_glyph, bar_glyph);
        mux_focus_list_add(ui_group_panel, bar);

        ui_count_static++;
    }

    for (int i = f->first; i < f->first + f->count && i < row_total; i++) {
        if (suppressed[i] || inert[i]) continue;

        if (row_labels && row_labels[i]) mux_focus_list_add(ui_group, row_labels[i]);
        if (row_values && row_values[i]) mux_focus_list_add(ui_group_value, row_values[i]);
        if (row_glyphs && row_glyphs[i]) mux_focus_list_add(ui_group_glyph, row_glyphs[i]);
        if (row_panels && row_panels[i]) mux_focus_list_add(ui_group_panel, row_panels[i]);

        ui_count_static++;
    }

    if (bar_label) {
        int position = 0;
        int shown = 0;
        for (int i = 0; i < frame_count; i++) {
            if (!frame_has_rows(i)) continue;
            shown++;
            if (i <= current) position = shown;
        }

        char text[MAX_BUFFER_SIZE];
        snprintf(text, sizeof(text), "%s  %d / %d", f->label ? f->label : "", position, shown);
        mux_text_set(bar_label, text);
    }

    if (bar) mux_set_order(bar, 0);

    current_item_index = 0;

    list_frame_reposition();
}

void list_frame_replace(const list_frame *list, const int count, const int selected) {
    if (!list_frame_active() || !list || count <= 0 || count > LIST_FRAME_MAX) return;

    for (int i = 0; i < count; i++)
        frames[i] = list[i];

    frame_count = count;
    current = selected >= 0 && selected < count ? selected : 0;

    list_frame_apply();
}

void list_frame_reposition(void) {
    if (!list_frame_active() || !content || !mux_exists(content)) return;

    mux_layout_now(content);

    update_scroll_position(
        theme_ref->mux.item.count, theme_ref->mux.item.panel, ui_count_static, current_item_index, content
    );

    set_option_label_scroll_mode(mux_get_focused(ui_group));
    set_option_value_scroll_mode(mux_get_focused(ui_group_value));

    nav_refresh_list_overflow(content);

    nav_moved = 1;
}

static void refresh_text_geometry(mux_item_t *item) {
    if (!item || !mux_exists(item)) return;
    if (!mux_is_kind(item, &mux_text_kind) && !mux_is_kind(item, &mux_option_kind)) return;

    const mux_font_t *font = mux_get_look_font(item, MUX_BODY);
    if (font) mux_set_height(item, font->height);
}

void list_frame_refresh_text_geometry(void) {
    if (!list_frame_active()) return;

    refresh_text_geometry(bar_label);
    for (int i = 0; i < row_total; i++) {
        if (row_labels) refresh_text_geometry(row_labels[i]);
        if (row_values) refresh_text_geometry(row_values[i]);
    }

    mux_layout_now(content);
    list_frame_reposition();
}

int list_frame_focused(void) {
    return list_frame_active() && !bar_hidden && current_item_index == 0;
}

void list_frame_set_bar_hidden(const int hidden) {
    bar_hidden = hidden;
}

void list_frame_help(void) {
    if (!list_frame_active()) return;

    show_info_box(frames[current].label ? frames[current].label : "", lang.generic.section_help, 0);
}

static void marker_path(char *out, const char *key) {
    snprintf(out, MAX_BUFFER_SIZE, "%s%s", MUOS_SFI_LOAD, key && *key ? key : mux_module);
}

static void marker_write(const char *key, const int row) {
    char path[MAX_BUFFER_SIZE];
    marker_path(path, key);

    char value[64];
    snprintf(value, sizeof(value), "%d\n%d", current, row);

    write_text_to_file(path, "w", CHAR, value);
}

int list_frame_row_of(const mux_item_t *label) {
    if (!label || !row_labels) return -1;

    for (int i = 0; i < row_total; i++)
        if (row_labels[i] == label) return i;

    return -1;
}

void list_frame_set_inert(const int row, const int value) {
    if (row < 0 || row >= LIST_FRAME_ROWS_MAX) return;

    inert[row] = value ? 1 : 0;
}

int list_frame_set_suppressed(const int row, const int suppress) {
    if (row < 0 || row >= LIST_FRAME_ROWS_MAX) return 0;

    const int state = suppress ? 1 : 0;
    if (suppressed[row] == state) return 0;

    suppressed[row] = state;

    return 1;
}

int list_frame_steps_to_row(const int row) {
    if (!list_frame_active() || row < 0 || row >= row_total) return 0;

    const list_frame *f = &frames[current];

    if (row < f->first || row >= f->first + f->count) return 0;
    if (suppressed[row] || inert[row]) return 0;

    int steps = bar_hidden ? 0 : 1;
    for (int i = f->first; i < row; i++)
        if (!suppressed[i] && !inert[i]) steps++;

    return steps;
}

void list_frame_remember(const mux_item_t *label) {
    if (!list_frame_active() || !label || !row_labels) return;
    if (!config.settings.advanced.remember_section) return;

    for (int i = 0; i < row_total; i++) {
        if (row_labels[i] != label) continue;

        marker_write(NULL, i);

        return;
    }
}

void list_frame_remember_section(void) {
    list_frame_remember_section_key(NULL);
}

void list_frame_remember_section_key(const char *key) {
    if (!list_frame_active()) return;
    if (!config.settings.advanced.remember_section) return;

    marker_write(key, -1);
}

int list_frame_restore(void) {
    return list_frame_restore_key(NULL);
}

int list_frame_restore_key(const char *key) {
    if (!list_frame_active()) return 0;

    char path[MAX_BUFFER_SIZE];
    marker_path(path, key);

    if (!file_exist(path)) {
        list_frame_apply();
        return 0;
    }

    if (!config.settings.advanced.remember_section) {
        remove(path);
        list_frame_apply();
        return 0;
    }

    const int frame = read_line_int_from(path, 1);
    const int row = read_line_int_from(path, 2);

    remove(path);

    if (frame < 0 || frame >= frame_count || !frame_has_rows(frame)) {
        list_frame_apply();
        return 0;
    }

    current = frame;
    list_frame_apply();

    return list_frame_steps_to_row(row);
}

int list_frame_current(void) {
    return list_frame_active() ? current : -1;
}

int list_frame_current_row(void) {
    if (!list_frame_active() || current_item_index < (bar_hidden ? 0 : 1)) return -1;

    const list_frame *f = &frames[current];

    int seen = bar_hidden ? -1 : 0;
    for (int i = f->first; i < f->first + f->count && i < row_total; i++) {
        if (suppressed[i] || inert[i]) continue;
        if (++seen == current_item_index) return i;
    }

    return -1;
}

int list_frame_go(const int index) {
    if (!list_frame_active() || bar_hidden || index < 0 || index >= frame_count) return 0;
    if (index == current || !frame_has_rows(index)) return 0;

    current = index;
    list_frame_apply();

    return 1;
}

int list_frame_move(const int direction) {
    if (!list_frame_active() || bar_hidden || direction == 0) return 0;

    const int step = direction < 0 ? -1 : 1;
    int next = current;

    for (int tried = 0; tried < frame_count; tried++) {
        next += step;

        if (next < 0)
            next = frame_count - 1;
        else if (next >= frame_count)
            next = 0;

        if (next == current) break;
        if (!frame_has_rows(next)) continue;

        current = next;
        list_frame_apply();

        return 1;
    }

    return 0;
}
