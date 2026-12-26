#include "core.h"

typedef struct {
    mux_item_t item;
    char **options;
    uint16_t count, chosen;
} wheel_t;

static uint16_t around(const wheel_t *roller, const int32_t index) {
    const int32_t count = roller->count;
    return (uint16_t) ((index % count + count) % count);
}

static mux_px_t widest_option(const wheel_t *roller, const text_shape_t *shape) {
    mux_px_t widest = 0;
    for (uint32_t i = 0; i < roller->count; i++)
        widest = MUX_MAX(widest, text_width(roller->options[i], UINT32_MAX, shape));
    return widest;
}

static void measure(mux_item_t *item, const mux_px_t room, mux_xy_t *size) {
    (void) room;
    const text_shape_t shape = look_text(look_of(item, MUX_CHOICE));
    *size = (mux_xy_t) {widest_option((const wheel_t *) item, &shape), 0};
}

static void write_options(
    mux_painter_t *painter, const wheel_t *roller, const text_paint_t *paint, const mux_rect_t *inside,
    const mux_px_t column, const mux_px_t step, const mux_rect_t *window
) {
    static text_run_t run;
    mux_rect_t previous;
    if (!roller->count || !paint->alpha || !paint_narrow(painter, window, &previous)) return;
    const uint8_t align = paint->shape.side;
    const mux_px_t left = inside->left + text_shift(align, mux_rect_width(inside) - column);
    const mux_px_t high = paint->shape.font->height;
    const mux_px_t middle = inside->top + mux_rect_height(inside) / 2 - high / 2;
    const mux_px_t before = (middle - window->top + step - 1) / step, after = (window->bottom - middle) / step;
    for (mux_px_t row = -before; row <= after; row++) {
        const char *text = roller->options[around(roller, roller->chosen + row)];
        text_run_shape(&run, text, (uint32_t) strlen(text), &paint->shape);
        paint_run(painter, paint, &run, left + text_shift(align, column - run.width), middle + row * step);
    }
    paint_restore(painter, &previous);
}

static void draw(mux_item_t *item, mux_painter_t *painter, const mux_alpha_t alpha) {
    const wheel_t *roller = (const wheel_t *) item;
    const text_paint_t plain = paint_text_look(item, MUX_BODY, alpha);
    const text_paint_t chosen = paint_text_look(item, MUX_CHOICE, alpha);
    const mux_px_t space = plain.shape.line_gap, step = MUX_MAX(1, plain.shape.font->height + space);
    const mux_px_t tall = (plain.shape.font->height + chosen.shape.font->height) / 2 + space;
    const mux_px_t top = item->rect.top + mux_get_height(item) / 2 - tall / 2;
    const mux_rect_t band = {item->rect.left, top, item->rect.right, top + tall}, inside = layout_content(item);

    paint_box(painter, item, MUX_BODY, &item->rect, alpha);
    paint_box(painter, item, MUX_CHOICE, &band, alpha);
    const mux_rect_t above = {item->rect.left, item->rect.top, item->rect.right, band.top - 1};
    const mux_rect_t below = {item->rect.left, band.bottom + 1, item->rect.right, item->rect.bottom};
    const mux_px_t column = widest_option(roller, &plain.shape);
    write_options(painter, roller, &plain, &inside, column, step, &above);
    write_options(painter, roller, &plain, &inside, column, step, &below);
    write_options(painter, roller, &chosen, &inside, mux_rect_width(&inside), step, &band);
}

static void drop_options(wheel_t *roller) {
    for (uint32_t i = 0; i < roller->count; i++)
        free(roller->options[i]);
    free(roller->options);
    roller->options = NULL;
    roller->count = 0;
}

static void create(mux_item_t *item) {
    item->traits &= ~MUX_SCROLLS;
}

static void destroy(mux_item_t *item) {
    drop_options((wheel_t *) item);
}

const mux_kind_t mux_wheel_kind = {
    .base = &mux_box_kind,
    .size = sizeof(wheel_t),
    .width = MUX_HUG,
    .height = DEFAULT_SIDE,
    .create = create,
    .destroy = destroy,
    .measure = measure,
    .draw = draw
};

mux_item_t *mux_wheel_new(mux_item_t *parent) {
    return item_create(&mux_wheel_kind, parent);
}

void mux_wheel_set_list(mux_item_t *item, const char *options) {
    wheel_t *roller = (wheel_t *) item;
    drop_options(roller);
    char *all = strdup(options), *rest = all, *line;
    while ((line = strsep(&rest, "\n"))) {
        roller->options = realloc(roller->options, (roller->count + 1u) * sizeof(*roller->options));
        roller->options[roller->count++] = text_prepare(line);
    }
    free(all);
    roller->chosen = 0;
    item_changed(item, true, false);
}

void mux_wheel_set(mux_item_t *item, const uint16_t index) {
    wheel_t *roller = (wheel_t *) item;
    if (!roller->count) return;
    const uint16_t wanted = around(roller, (int16_t) index);
    if (wanted == roller->chosen) return;
    roller->chosen = wanted;
    mux_repaint(item);
}

uint16_t mux_wheel_get(const mux_item_t *item) {
    return ((const wheel_t *) item)->chosen;
}

void mux_wheel_get_text(const mux_item_t *item, char *text, const uint32_t size) {
    const wheel_t *roller = (const wheel_t *) item;
    if (!size) return;
    const char *option = roller->count ? roller->options[roller->chosen] : "";
    const size_t length = strnlen(option, size - 1);
    memcpy(text, option, length);
    text[length] = '\0';
}
