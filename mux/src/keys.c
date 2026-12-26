#include "core.h"

typedef struct {
    char *text;
    mux_rect_t area;
    uint8_t width;
} cap_t;

typedef struct {
    mux_item_t item;
    const char **map;
    cap_t *keys;
    uint16_t count, rows, chosen;
} keys_t;

static bool row_ends(const char *text) {
    return !text || !text[0] || strcmp(text, "\n") == 0;
}

static bool map_ends(const char *text) {
    return !text || !text[0];
}

static void arranged(mux_item_t *item) {
    const keys_t *grid = (const keys_t *) item;
    if (!grid->rows) return;
    const look_t *look = look_of(item, MUX_BODY);
    const mux_rect_t inside = layout_content(item);
    const mux_px_t left = inside.left - item->rect.left, top = inside.top - item->rect.top;
    const mux_px_t row_gap = LOOK_NUM(look, ROW_GAP), key_gap = LOOK_NUM(look, COLUMN_GAP);
    const mux_px_t tall = mux_rect_height(&inside) - row_gap * (grid->rows - 1);

    const char **text = grid->map;
    cap_t *key = grid->keys;
    for (mux_px_t row = 0; row < grid->rows; row++, text++) {
        mux_px_t count = 0, units = 0, unit = 0;
        for (; !row_ends(text[count]); count++)
            units += key[count].width;
        const mux_px_t wide = MUX_MAX(0, mux_rect_width(&inside) - key_gap * (count - 1));
        const mux_px_t y1 = top + tall * row / grid->rows + row * row_gap;
        const mux_px_t y2 = top + tall * (row + 1) / grid->rows + row * row_gap - 1;
        for (mux_px_t i = 0; i < count; i++, key++, text++) {
            const mux_px_t shift = left + i * key_gap;
            key->area.left = shift + wide * unit / units;
            unit += key->width;
            key->area = (mux_rect_t) {key->area.left, y1, shift + wide * unit / units - 1, y2};
        }
    }
}

static void draw(mux_item_t *item, mux_painter_t *painter, const mux_alpha_t alpha) {
    static text_run_t run;
    const keys_t *grid = (const keys_t *) item;
    paint_box(painter, item, MUX_BODY, &item->rect, alpha);

    const mux_box_look_t boxes[] = {
        paint_box_as(item, MUX_CELLS, MUX_NORMAL, alpha),
        paint_box_as(item, MUX_CELLS, MUX_CHECKED, alpha),
    };
    const text_paint_t paints[] = {
        paint_text_as(item, MUX_CELLS, MUX_NORMAL, alpha),
        paint_text_as(item, MUX_CELLS, MUX_CHECKED, alpha),
    };
    for (uint32_t i = 0; i < grid->count; i++) {
        const cap_t *key = &grid->keys[i];
        const mux_rect_t area = area_moved(&key->area, item->rect.left, item->rect.top);
        const bool chosen = i == grid->chosen;
        const text_paint_t *paint = &paints[chosen];
        mux_draw_box(painter, &boxes[chosen], &area);
        text_run_shape(&run, key->text, (uint32_t) strlen(key->text), &paint->shape);
        paint_run(
            painter, paint, &run, area.left + (mux_rect_width(&area) - run.width) / 2,
            area.top + (mux_rect_height(&area) - paint->shape.font->height) / 2
        );
    }
}

static void drop_keys(keys_t *grid) {
    for (uint32_t i = 0; i < grid->count; i++)
        free(grid->keys[i].text);
}

static void create(mux_item_t *item) {
    ((keys_t *) item)->chosen = UINT16_MAX;
}

static void destroy(mux_item_t *item) {
    keys_t *grid = (keys_t *) item;
    drop_keys(grid);
    free(grid->keys);
}

const mux_kind_t mux_keys_kind = {
    .base = &mux_box_kind,
    .size = sizeof(keys_t),
    .width = DEFAULT_SIDE * 2,
    .height = DEFAULT_SIDE,
    .create = create,
    .destroy = destroy,
    .arranged = arranged,
    .extent = paint_text_extent,
    .draw = draw
};

mux_item_t *mux_keys_new(mux_item_t *parent) {
    return item_create(&mux_keys_kind, parent);
}

void mux_keys_set(mux_item_t *item, const char *map[]) {
    keys_t *grid = (keys_t *) item;
    uint16_t count = 0, rows = 1;
    for (const char **text = map; !map_ends(*text); text++) {
        if (row_ends(*text))
            rows++;
        else
            count++;
    }

    drop_keys(grid);
    if (count != grid->count) {
        grid->keys = realloc(grid->keys, count * sizeof(*grid->keys));
        for (uint32_t i = 0; i < count; i++)
            grid->keys[i].width = 1;
    }
    grid->map = map;
    grid->count = count;
    grid->rows = rows;
    cap_t *key = grid->keys;
    for (const char **text = map; !map_ends(*text); text++)
        if (!row_ends(*text)) (key++)->text = text_prepare(*text);
    item_changed(item, true, false);
}

const char **mux_keys_get(const mux_item_t *item) {
    return ((const keys_t *) item)->map;
}

void mux_keys_set_picked(mux_item_t *item, const uint16_t button) {
    keys_t *grid = (keys_t *) item;
    if (grid->chosen == button) return;
    grid->chosen = button;
    mux_repaint(item);
}

uint16_t mux_keys_get_picked(const mux_item_t *item) {
    return ((const keys_t *) item)->chosen;
}

void mux_keys_set_width(mux_item_t *item, const uint16_t button, const uint8_t width) {
    const keys_t *grid = (const keys_t *) item;
    if (button >= grid->count || grid->keys[button].width == width) return;
    grid->keys[button].width = width;
    item_changed(item, true, false);
}

const char *mux_keys_get_text(const mux_item_t *item, const uint16_t button) {
    const keys_t *grid = (const keys_t *) item;
    return button < grid->count ? grid->keys[button].text : NULL;
}
