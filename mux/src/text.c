#include "core.h"

#include <stdarg.h>
#include <stdio.h>

#define DOTS        "..."
#define DOT_COUNT   3
#define HOLD_MS     768
#define END_GAP     24
#define LOOP_SPACES 3
#define SLOW_PIXELS (DEFAULT_SIDE / 3)

typedef struct {
    mux_item_t item;
    char *text, *short_text;
    text_shape_t asked, shape;
    text_block_t block, short_block;
    text_run_t run;
    mux_px_t room;
    mux_xy_t shift;
    mux_text_fit_t mode;
    bool broken, shaped, renewed;
} text_item_t;

static bool runs_on(const text_item_t *label) {
    return label->mode >= MUX_FIT_SWAY || layout_hugs(&label->item);
}

static const char *shown_text(const text_item_t *label) {
    return label->short_text ? label->short_text : label->text;
}

static const text_block_t *shown_block(const text_item_t *label) {
    return label->short_text ? &label->short_block : &label->block;
}

static void break_lines(text_item_t *label, const mux_px_t room) {
    const text_shape_t asked = look_text(look_of(&label->item, MUX_BODY));
    const bool same = label->broken && asked.font == label->asked.font && asked.side == label->asked.side
                      && asked.letter_gap == label->asked.letter_gap && asked.line_gap == label->asked.line_gap;
    if (same && label->block.width <= room && room <= label->room) return;
    label->asked = label->shape = asked;
    text_settle(&label->shape, label->text);
    text_break(&label->block, label->text, &label->shape, room);
    label->room = room;
    label->broken = true;
    label->shaped = false;
}

static void measure(mux_item_t *item, const mux_px_t room, mux_xy_t *size) {
    text_item_t *label = (text_item_t *) item;
    break_lines(label, runs_on(label) ? MUX_PX_MAX : room);
    *size = (mux_xy_t) {label->block.width, label->block.height};
}

static void shorten(text_item_t *label, const mux_px_t room, const mux_px_t height) {
    char *old = label->short_text;
    label->short_text = NULL;
    const mux_font_t *font = label->shape.font;
    const bool over = label->block.width > room || label->block.height > MUX_MAX(height, font->height);
    if (label->mode == MUX_FIT_DOTS && over && mux_letter_count(label->text) > DOT_COUNT) {
        const mux_px_t dot = mux_font_get_letter_width(font, '.', '.'), space = label->shape.line_gap;
        const mux_px_t fits = (height + space) / MUX_MAX(1, font->height + space);
        const uint32_t last = (uint32_t) MUX_LIMIT(fits, 1, (mux_px_t) label->block.count) - 1;
        const uint32_t start = label->block.lines[last].start;
        const uint32_t length = last + 1 < label->block.count ? label->block.lines[last + 1].start - start
                                                              : (uint32_t) strlen(label->text + start);
        const mux_px_t left = room - (dot + label->shape.letter_gap) * DOT_COUNT - dot;
        const uint32_t kept = start + text_fit(label->text + start, length, &label->shape, left);
        label->short_text = malloc(kept + sizeof(DOTS));
        memcpy(label->short_text, label->text, kept);
        memcpy(label->short_text + kept, DOTS, sizeof(DOTS));
        if (!old || strcmp(old, label->short_text) != 0) label->shaped = false;
        text_break(&label->short_block, label->short_text, &label->shape, room);
    } else if (old) {
        label->shaped = false;
    }
    free(old);
}

static void slide_x(void *item, const int32_t x) {
    text_item_t *label = item;
    if (label->shift.x == x) return;
    label->shift.x = x;
    mux_repaint(item);
}

static void slide_y(void *item, const int32_t y) {
    text_item_t *label = item;
    if (label->shift.y == y) return;
    label->shift.y = y;
    mux_repaint(item);
}

static void
slide(text_item_t *label, const mux_motion_fn move, const bool wanted, const int32_t from, const int32_t to) {
    const mux_motion_t *moving = mux_motion_find(label, move);
    if (!wanted) {
        if (moving) mux_motion_stop(label, move);
        move(label, 0);
        return;
    }
    const look_t *look = look_of(&label->item, MUX_BODY);
    const mux_motion_t *hint = LOOK_PTR(look, MOTION);
    const bool bounces = label->mode == MUX_FIT_SWAY;
    const int32_t low = MUX_MIN(from, to), high = MUX_MAX(from, to);
    if (moving && MUX_MIN(moving->from, moving->to) == low && MUX_MAX(moving->from, moving->to) == high
        && !(label->renewed && hint))
        return;

    const mux_px_t speed = LOOK_NUM(look, MOTION_SPEED);
    mux_motion_t motion = {
        .target = label,
        .apply = move,
        .from = from,
        .to = to,
        .time = motion_time((uint32_t) (speed ? speed : SLOW_PIXELS), to - from),
        .times = MUX_FOREVER
    };
    if (hint)
        motion.delay = hint->delay;
    else if (moving && moving->at < (int32_t) motion.time)
        motion.at = moving->at;
    if (bounces) {
        motion.back_time = motion.time;
        motion.back_delay = motion.again_delay = HOLD_MS;
    } else if (hint) {
        motion.again_delay = hint->again_delay;
    }
    mux_motion_start(&motion);
}

static mux_px_t loop_gap(const text_item_t *label) {
    return mux_font_get_letter_width(label->shape.font, ' ', ' ') * LOOP_SPACES;
}

static void arranged(mux_item_t *item) {
    text_item_t *label = (text_item_t *) item;
    const mux_rect_t inside = layout_content(item);
    const mux_px_t w = mux_rect_width(&inside), h = mux_rect_height(&inside);
    break_lines(label, runs_on(label) ? MUX_PX_MAX : w);
    shorten(label, w, h);

    const bool slides = label->mode == MUX_FIT_SWAY || label->mode == MUX_FIT_LOOP;
    const bool bounces = label->mode == MUX_FIT_SWAY;
    const bool wide = slides && label->block.width > w, tall = slides && !wide && label->block.height > h;
    if (!slides && !label->shift.x && !label->shift.y) return;

    const int32_t far_x = bounces ? w - label->block.width - END_GAP : -label->block.width - loop_gap(label);
    const int32_t far_y = -label->block.height - label->shape.font->height + (bounces ? h : 0);
    slide(label, slide_x, wide, label->shape.rtl ? far_x : 0, label->shape.rtl ? 0 : far_x);
    slide(label, slide_y, tall, 0, far_y);
    label->renewed = false;
}

static void write_text(
    mux_painter_t *painter, text_item_t *label, const text_paint_t *paint, const mux_rect_t *area, const mux_px_t x,
    const mux_px_t y
) {
    const mux_rect_t to = area_moved(area, x, y);
    const text_block_t *block = shown_block(label);
    if (block->count != 1) {
        paint_block(painter, paint, &to, shown_text(label), block);
        return;
    }
    const text_line_t *line = &block->lines[0];
    if (!label->shaped) text_run_shape(&label->run, shown_text(label) + line->start, line->length, &label->shape);
    label->shaped = true;
    const mux_px_t shift = text_shift(paint->shape.side, mux_rect_width(&to) - line->width);
    paint_run(painter, paint, &label->run, to.left + shift, to.top);
}

static void draw(mux_item_t *item, mux_painter_t *painter, const mux_alpha_t alpha) {
    text_item_t *label = (text_item_t *) item;
    paint_box(painter, item, MUX_BODY, &item->rect, alpha);
    text_paint_t paint = paint_text_look(item, MUX_BODY, alpha);
    if (!label->text[0] || !paint.alpha) return;

    const mux_rect_t inside = layout_content(item);
    const mux_px_t w = mux_rect_width(&inside), h = mux_rect_height(&inside);
    const text_block_t *block = shown_block(label);
    paint.shape = label->shape;
    if (label->mode != MUX_FIT_SWAY && label->mode != MUX_FIT_LOOP) {
        write_text(painter, label, &paint, &inside, 0, label->mode == MUX_FIT_WRAP ? item->scroll.y : 0);
        return;
    }

    mux_rect_t previous;
    if (!paint_narrow(painter, &inside, &previous)) return;
    if (block->width > w) paint.shape.side = MUX_TEXT_LEFT;
    write_text(painter, label, &paint, &inside, label->shift.x, label->shift.y);
    if (label->mode == MUX_FIT_LOOP && block->width > w)
        write_text(painter, label, &paint, &inside, label->shift.x + block->width + loop_gap(label), label->shift.y);
    else if (label->mode == MUX_FIT_LOOP && block->height > h)
        write_text(
            painter, label, &paint, &inside, label->shift.x, label->shift.y + block->height + label->shape.font->height
        );
    paint_restore(painter, &previous);
}

mux_xy_t text_end(const mux_item_t *item) {
    const text_item_t *label = (const text_item_t *) item;
    const text_block_t *block = &label->block;
    if (!block->count) return (mux_xy_t) {0, 0};
    const text_line_t *line = &block->lines[block->count - 1];
    const mux_px_t step = label->shape.font->height + label->shape.line_gap;
    return (mux_xy_t) {text_shift(label->shape.side, mux_get_inner_width(item) - line->width) + line->whole,
                       (mux_px_t) (block->count - 1) * step};
}

static void create(mux_item_t *item) {
    ((text_item_t *) item)->text = strdup("");
}

static void destroy(mux_item_t *item) {
    text_item_t *label = (text_item_t *) item;
    free(label->text);
    free(label->short_text);
    text_block_free(&label->block);
    text_block_free(&label->short_block);
    text_run_free(&label->run);
}

const mux_kind_t mux_text_kind = {
    .base = &mux_box_kind,
    .size = sizeof(text_item_t),
    .width = MUX_HUG,
    .height = MUX_HUG,
    .create = create,
    .destroy = destroy,
    .measure = measure,
    .arranged = arranged,
    .extent = paint_text_extent,
    .draw = draw
};

mux_item_t *mux_text_new(mux_item_t *parent) {
    return item_create(&mux_text_kind, parent);
}

static void take_text(mux_item_t *item, char *text) {
    text_item_t *label = (text_item_t *) item;
    free(label->text);
    label->text = text;
    label->broken = label->shaped = false;
    label->renewed = true;
    item_changed(item, true, false);
}

void mux_text_set(mux_item_t *item, const char *text) {
    if (!text || strcmp(text, ((text_item_t *) item)->text) == 0) return;
    take_text(item, text_prepare(text));
}

void mux_text_print(mux_item_t *item, const char *format, ...) {
    va_list arguments;
    va_start(arguments, format);
    char *text = NULL;
    const int length = vasprintf(&text, format, arguments);
    va_end(arguments);
    if (length < 0) return;
    mux_text_set(item, text);
    free(text);
}

void mux_text_set_fit(mux_item_t *item, const mux_text_fit_t mode) {
    text_item_t *label = (text_item_t *) item;
    if (label->mode == mode) return;
    mux_motion_stop(item, slide_x);
    mux_motion_stop(item, slide_y);
    label->shift = (mux_xy_t) {0, 0};
    label->mode = mode;
    label->broken = false;
    item_changed(item, true, false);
}

char *mux_text_get(const mux_item_t *item) {
    return ((const text_item_t *) item)->text;
}

mux_text_fit_t mux_text_get_fit(const mux_item_t *item) {
    return ((const text_item_t *) item)->mode;
}

bool mux_text_is_dotted(const mux_item_t *item) {
    return ((const text_item_t *) item)->short_text != NULL;
}

mux_px_t mux_text_get_scrolled(const mux_item_t *item) {
    return ((const text_item_t *) item)->shift.x;
}
