#include "core.h"

#define PEEK_MS 1500
#define BULLET  0x2022

typedef struct {
    mux_item_t item;
    mux_item_t *label;
    mux_timer_t *peek;
    char *text, *hint;
    text_block_t hint_block;
    uint32_t most;
    bool one_line, hidden;
} field_t;

static uint32_t cover_letter(const field_t *field) {
    mux_letter_t glyph;
    const mux_font_t *font = LOOK_PTR(look_of(&field->item, MUX_BODY), FONT);
    return mux_font_get_letter(font, &glyph, BULLET, 0) ? BULLET : '*';
}

static void show_text(field_t *field, const bool peeking) {
    if (!field->hidden) {
        mux_text_set(field->label, field->text);
        return;
    }
    char cover[4];
    const uint32_t size = text_encode(cover_letter(field), cover), letters = mux_letter_count(field->text);
    const uint32_t covered = peeking && letters ? letters - 1 : letters;
    const char *last = field->text + text_offset(field->text, covered);
    char *shown = malloc(covered * size + strlen(last) + 1), *end = shown;
    for (uint32_t i = 0; i < covered; i++, end += size)
        memcpy(end, cover, size);
    strcpy(end, last);
    mux_text_set(field->label, shown);
    free(shown);
}

static void peek_over(mux_timer_t *timer) {
    field_t *field = timer->data;
    field->peek = NULL;
    show_text(field, false);
}

static void stop_peek(field_t *field) {
    if (field->peek) mux_timer_stop(field->peek);
    field->peek = NULL;
}

static void follow_end(field_t *field) {
    mux_item_t *item = &field->item;
    mux_layout_now(item);
    const mux_xy_t end = text_end(field->label);
    const mux_font_t *font = LOOK_PTR(look_of(item, MUX_BODY), FONT);
    const mux_px_t high = font->height, w = mux_get_inner_width(item), h = mux_get_inner_height(item);
    if (end.y < -item->scroll.y)
        mux_scroll_to_y(item, end.y, MUX_GLIDE);
    else if (end.y + high + item->scroll.y > h)
        mux_scroll_to_y(item, end.y - h + high, MUX_GLIDE);
    if (end.x < -item->scroll.x)
        mux_scroll_to_x(item, end.x, MUX_GLIDE);
    else if (end.x + high + item->scroll.x > w)
        mux_scroll_to_x(item, end.x - w + high, MUX_GLIDE);
}

static void text_changed(field_t *field, const bool peeking) {
    stop_peek(field);
    if (field->hidden && peeking) {
        field->peek = mux_timer_new(PEEK_MS, peek_over, field);
        mux_timer_set_times(field->peek, 1);
    }
    show_text(field, field->hidden && peeking);
    mux_repaint(&field->item);
    follow_end(field);
    mux_send(&field->item, MUX_ON_CHANGE, NULL);
}

static bool append(field_t *field, const char *text) {
    const size_t had = strlen(field->text);
    uint32_t letters = field->most ? mux_letter_count(field->text) : 0;
    char *joined = realloc(field->text, had + strlen(text) + 1), *end = joined + had;
    field->text = joined;
    for (uint32_t at = 0; text[at];) {
        const uint32_t start = at, letter = text_next(text, &at);
        if (field->one_line && (letter == '\n' || letter == '\r')) continue;
        if (field->most && letters++ >= field->most) break;
        memcpy(end, text + start, at - start);
        end += at - start;
    }
    *end = '\0';
    return end > joined + had;
}

static void draw(mux_item_t *item, mux_painter_t *painter, const mux_alpha_t alpha) {
    field_t *field = (field_t *) item;
    paint_box(painter, item, MUX_BODY, &item->rect, alpha);
    if (field->text[0] || !field->hint) return;
    text_paint_t paint = paint_text_look(item, MUX_HINT, alpha);
    text_settle(&paint.shape, field->hint);
    const mux_rect_t inside = layout_content(item);
    text_break(&field->hint_block, field->hint, &paint.shape, field->one_line ? MUX_PX_MAX : mux_rect_width(&inside));
    paint_block(painter, &paint, &inside, field->hint, &field->hint_block);
}

static void create(mux_item_t *item) {
    field_t *field = (field_t *) item;
    item->traits |= MUX_FOLLOWS_FOCUS;
    field->text = strdup("");
    field->label = mux_text_new(item);
    mux_set_width(field->label, MUX_PERCENT(100));
}

static void destroy(mux_item_t *item) {
    field_t *field = (field_t *) item;
    stop_peek(field);
    text_block_free(&field->hint_block);
    free(field->text);
    free(field->hint);
}

const mux_kind_t mux_field_kind = {
    .base = &mux_box_kind,
    .size = sizeof(field_t),
    .width = DEFAULT_SIDE * 2,
    .height = DEFAULT_SIDE,
    .create = create,
    .destroy = destroy,
    .draw = draw
};

mux_item_t *mux_field_new(mux_item_t *parent) {
    return item_create(&mux_field_kind, parent);
}

void mux_field_add_text(mux_item_t *item, const char *text) {
    field_t *field = (field_t *) item;
    if (append(field, text)) text_changed(field, true);
}

void mux_field_add_letter(mux_item_t *item, const uint32_t letter) {
    char text[5] = {0};
    text_encode(letter, text);
    mux_field_add_text(item, text);
}

void mux_field_remove_letter(mux_item_t *item) {
    field_t *field = (field_t *) item;
    const uint32_t length = (uint32_t) strlen(field->text);
    if (!length) return;
    field->text[text_previous(field->text, length)] = '\0';
    text_changed(field, false);
}

void mux_field_set(mux_item_t *item, const char *text) {
    field_t *field = (field_t *) item;
    char *old = field->text;
    field->text = strdup("");
    append(field, text);
    free(old);
    text_changed(field, false);
}

void mux_field_set_hint(mux_item_t *item, const char *text) {
    field_t *field = (field_t *) item;
    free(field->hint);
    field->hint = text && text[0] ? text_prepare(text) : NULL;
    mux_repaint(item);
}

void mux_field_set_secret(mux_item_t *item, const bool enabled) {
    field_t *field = (field_t *) item;
    if (field->hidden == (enabled != 0)) return;
    field->hidden = enabled != 0;
    stop_peek(field);
    show_text(field, false);
}

void mux_field_set_one_line(mux_item_t *item, const bool enabled) {
    field_t *field = (field_t *) item;
    if (field->one_line == (enabled != 0)) return;
    field->one_line = enabled != 0;
    mux_set_width(field->label, enabled ? MUX_HUG : MUX_PERCENT(100));
    mux_look_min_width(field->label, enabled ? MUX_PERCENT(100) : 0, 0);
    if (enabled)
        mux_set_height(item, MUX_HUG);
    else
        mux_clear_look(item, MUX_PROP_HEIGHT, 0);
    mux_scroll_to(item, 0, 0, MUX_JUMP);
}

void mux_field_set_limit(mux_item_t *item, const uint32_t length) {
    ((field_t *) item)->most = length;
}

const char *mux_field_get(const mux_item_t *item) {
    return ((const field_t *) item)->text;
}

mux_item_t *mux_field_get_text_item(const mux_item_t *item) {
    return ((const field_t *) item)->label;
}
