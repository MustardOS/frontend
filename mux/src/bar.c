#include "core.h"

#define THINNEST 4

typedef struct {
    mux_item_t item;
    int32_t low, high, from, value;
    mux_bar_span_t mode;
} bar_t;

static void draw(mux_item_t *item, mux_painter_t *painter, const mux_alpha_t alpha) {
    const bar_t *bar = (const bar_t *) item;
    paint_box(painter, item, MUX_BODY, &item->rect, alpha);
    if (bar->high <= bar->low) return;

    const look_t *look = look_of(item, MUX_BODY);
    const mux_px_t w = mux_get_width(item), h = mux_get_height(item);
    const bool across = w >= h;
    mux_rect_t track = {
        item->rect.left + LOOK_NUM(look, PADDING_LEFT), item->rect.top + LOOK_NUM(look, PADDING_TOP),
        item->rect.right - LOOK_NUM(look, PADDING_RIGHT), item->rect.bottom - LOOK_NUM(look, PADDING_BOTTOM)
    };
    const mux_rect_t shape = track;
    if (across && mux_rect_height(&track) < THINNEST) {
        track.top = item->rect.top + h / 2 - THINNEST / 2;
        track.bottom = track.top + THINNEST;
    } else if (!across && mux_rect_width(&track) < THINNEST) {
        track.left = item->rect.left + w / 2 - THINNEST / 2;
        track.right = track.left + THINNEST;
    }

    const int64_t length = across ? mux_rect_width(&track) : mux_rect_height(&track);
    const int64_t range = bar->high - bar->low;
    const int32_t from = bar->mode == MUX_BAR_BETWEEN ? MUX_MIN(bar->from, bar->value) : bar->low;
    const mux_px_t start = (mux_px_t) (length * (MUX_LIMIT(from, bar->low, bar->high) - bar->low) / range);
    const mux_px_t end = (mux_px_t) (length * (MUX_LIMIT(bar->value, bar->low, bar->high) - bar->low) / range);
    mux_rect_t part = track;
    if (across) {
        part.left = track.left + start;
        part.right = MUX_MIN(track.left + end, track.right);
    } else {
        part.top = track.bottom - end + 1;
        part.bottom = track.bottom - start;
    }
    const mux_px_t shown = across ? mux_rect_width(&part) : mux_rect_height(&part);
    if (shown <= 1) return;

    const mux_px_t curve = MUX_MIN(LOOK_NUM(look, CORNER), MUX_MIN(w, h) / 2);
    const mux_px_t own = LOOK_NUM(look_of(item, MUX_FILL), CORNER);
    if (curve <= 0 || (own >= curve && shown >= curve * 2)) {
        paint_box(painter, item, MUX_FILL, &part, alpha);
        return;
    }
    const mux_box_look_t spec = paint_box_as(item, MUX_FILL, item->state, alpha);
    paint_inside(painter, &shape, curve, &spec, &part);
}

static void create(mux_item_t *item) {
    item->traits &= ~MUX_SCROLLS;
    ((bar_t *) item)->high = 100;
}

const mux_kind_t mux_bar_kind = {
    .base = &mux_box_kind,
    .size = sizeof(bar_t),
    .width = DEFAULT_SIDE * 2,
    .height = DEFAULT_SIDE / 10,
    .create = create,
    .draw = draw
};

mux_item_t *mux_bar_new(mux_item_t *parent) {
    return item_create(&mux_bar_kind, parent);
}

static void take(mux_item_t *item, int32_t *field, const int32_t value) {
    if (*field == value) return;
    *field = value;
    mux_repaint(item);
}

void mux_bar_set(mux_item_t *item, const int32_t value) {
    take(item, &((bar_t *) item)->value, value);
}

void mux_bar_set_start(mux_item_t *item, const int32_t value) {
    take(item, &((bar_t *) item)->from, value);
}

void mux_bar_set_limits(mux_item_t *item, const int32_t low, const int32_t high) {
    take(item, &((bar_t *) item)->low, low);
    take(item, &((bar_t *) item)->high, high);
}

void mux_bar_set_span(mux_item_t *item, const mux_bar_span_t mode) {
    bar_t *bar = (bar_t *) item;
    if (bar->mode == mode) return;
    bar->mode = mode;
    mux_repaint(item);
}
