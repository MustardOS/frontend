#include "gpu.h"

typedef struct {
    mux_item_t item;
    const void *source;
    char *path;
    mux_px_t w, h, zoom;
    mux_xy_t pivot;
} image_t;

static mux_rect_t zoomed_area(const image_t *box) {
    const look_t *look = look_of(&box->item, MUX_BODY);
    const mux_px_t w = mux_get_width(&box->item), h = mux_get_height(&box->item);
    const mux_px_t border = LOOK_NUM(look, BORDER_WIDTH);
    const mux_px_t x = box->pivot.x + LOOK_NUM(look, PADDING_LEFT) + border;
    const mux_px_t y = box->pivot.y + LOOK_NUM(look, PADDING_TOP) + border;
    const mux_rect_t area = paint_zoomed(w, h, box->zoom, (mux_xy_t) {x, y});
    return area_moved(&area, box->item.rect.left, box->item.rect.top);
}

static void measure(mux_item_t *item, const mux_px_t room, mux_xy_t *size) {
    (void) room;
    const image_t *box = (const image_t *) item;
    *size = (mux_xy_t) {box->w, box->h};
}

static mux_px_t extent(mux_item_t *item) {
    const image_t *box = (const image_t *) item;
    const mux_shadow_t effect = mux_get_image_shadow(item);
    const mux_px_t cast = effect.enabled ? MUX_MAX(abs(effect.x), abs(effect.y)) : 0;
    if (box->zoom == MUX_FULL_SIZE) return cast;
    const mux_rect_t area = zoomed_area(box);
    const mux_px_t across = MUX_MAX(item->rect.left - area.left, area.right - item->rect.right);
    const mux_px_t down = MUX_MAX(item->rect.top - area.top, area.bottom - item->rect.bottom);
    return MUX_MAX(0, MUX_MAX(across, down)) + cast;
}

static void draw(mux_item_t *item, mux_painter_t *painter, const mux_alpha_t alpha) {
    const image_t *box = (const image_t *) item;
    const mux_rect_t whole = zoomed_area(box), inside = layout_content(item);
    paint_box(painter, item, MUX_BODY, &whole, alpha);
    if (!box->source || box->w <= 0 || box->h <= 0) return;

    const look_t *look = look_of(item, MUX_BODY);
    const bool rounded = LOOK_NUM(look, CLIP_CORNERS) && LOOK_NUM(look, CORNER);
    const mux_rect_t piece = paint_zoomed(box->w, box->h, box->zoom, box->pivot);
    const mux_px_t step_x = mux_rect_width(&piece), step_y = mux_rect_height(&piece);
    const bool fills = step_x == mux_rect_width(&inside) && step_y == mux_rect_height(&inside)
                       && mux_rect_width(&inside) == mux_get_width(item)
                       && mux_rect_height(&inside) == mux_get_height(item);
    const mux_image_look_t spec = {
        .tint = LOOK_COLOUR(look, IMAGE_TINT),
        .tint_alpha = (mux_alpha_t) LOOK_NUM(look, IMAGE_TINT_ALPHA),
        .shadow = mux_get_image_shadow(item),
        .zoom = box->zoom,
        .pivot = box->pivot,
        .alpha = ALPHA_MIX((mux_alpha_t) LOOK_NUM(look, IMAGE_ALPHA), alpha),
        .keep_colours = rounded && fills,
    };

    const mux_px_t cast = spec.shadow.enabled ? MUX_MAX(abs(spec.shadow.x), abs(spec.shadow.y)) : 0;
    const mux_rect_t window = {
        whole.left + inside.left - item->rect.left - cast, whole.top + inside.top - item->rect.top - cast,
        whole.right + inside.right - item->rect.right + cast, whole.bottom + inside.bottom - item->rect.bottom + cast
    };
    const mux_px_t right = inside.left + mux_rect_width(&whole) - 1;
    const mux_px_t bottom = inside.top + mux_rect_height(&whole) - 1;
    mux_rect_t previous;
    if (!paint_narrow(painter, &window, &previous)) return;
    mux_painter_t layer, *onto = rounded && gpu_layer(painter, &layer, &painter->clip) ? &layer : painter;
    for (mux_px_t y = inside.top; y < bottom; y += step_y)
        for (mux_px_t x = inside.left; x < right; x += step_x)
            mux_draw_image(onto, &spec, &(mux_rect_t) {x, y, x + box->w - 1, y + box->h - 1}, box->source);
    if (onto == &layer) paint_rounded(painter, &layer, &whole, LOOK_NUM(look, CORNER));
    paint_restore(painter, &previous);
}

static void create(mux_item_t *item) {
    image_t *box = (image_t *) item;
    box->zoom = MUX_FULL_SIZE;
}

static void destroy(mux_item_t *item) {
    free(((image_t *) item)->path);
}

const mux_kind_t mux_image_kind = {
    .base = &mux_box_kind,
    .size = sizeof(image_t),
    .width = MUX_HUG,
    .height = MUX_HUG,
    .create = create,
    .destroy = destroy,
    .measure = measure,
    .extent = extent,
    .draw = draw
};

mux_item_t *mux_image_new(mux_item_t *parent) {
    return item_create(&mux_image_kind, parent);
}

void mux_image_set(mux_item_t *item, const void *source) {
    image_t *box = (image_t *) item;
    const mux_source_t type = mux_source_of(source);
    mux_image_info_t info = {0};
    if (type != MUX_SOURCE_NONE) mux_image_probe(source, &info);

    char *path = type == MUX_SOURCE_FILE ? strdup(source) : NULL;
    free(box->path);
    box->path = path;
    box->source = type == MUX_SOURCE_MEMORY ? source : path;
    const mux_px_t w = (mux_px_t) info.width, h = (mux_px_t) info.height;
    const bool resized = w != box->w || h != box->h;
    box->w = w;
    box->h = h;
    box->pivot = (mux_xy_t) {w / 2, h / 2};
    item_changed(item, resized, resized || box->zoom != MUX_FULL_SIZE);
}

void mux_image_set_pivot(mux_item_t *item, const mux_px_t x, const mux_px_t y) {
    ((image_t *) item)->pivot = (mux_xy_t) {x, y};
    item_changed(item, false, true);
}

void mux_image_set_zoom(mux_item_t *item, const uint16_t zoom) {
    image_t *box = (image_t *) item;
    if (box->zoom == zoom) return;
    box->zoom = zoom;
    item_changed(item, false, true);
}

const void *mux_image_get(const mux_item_t *item) {
    return ((const image_t *) item)->source;
}

uint16_t mux_image_get_zoom(const mux_item_t *item) {
    return (uint16_t) ((const image_t *) item)->zoom;
}
