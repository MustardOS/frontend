#pragma once

#include "../mux.h"

#define PART(where)  ((uint8_t) ((where) >> 16))
#define STATE(where) ((uint16_t) (where))

#define DEFAULT_SIDE 120

#define LOOK_NUM(look, name)    ((look)->v[MUX_PROP_##name].num)
#define LOOK_COLOUR(look, name) ((look)->v[MUX_PROP_##name].colour)
#define LOOK_PTR(look, name)    ((look)->v[MUX_PROP_##name].ptr)

#define GLYPH_ID 0xF0000000u

#define ALPHA_MIX(a, b) ((mux_alpha_t) (((uint32_t) (a) * (b) + 127) / 255))

typedef struct mux_look {
    struct mux_look *next;
    uint16_t fixed;
    uint8_t part;
    bool fresh;
    mux_value_t v[MUX_PROP_COUNT];
} look_t;

typedef struct mux_listener {
    struct mux_listener *next;
    mux_signal_fn call;
    void *data;
    mux_signal_kind_t kind;
} listener_t;

typedef struct mux_sheet_link {
    struct mux_sheet_link *next;
    mux_sheet_t *sheet;
    uint16_t state;
    uint8_t part;
} sheet_link_t;

typedef struct {
    const mux_font_t *font;
    mux_px_t letter_gap, line_gap;
    mux_text_side_t side;
    bool rtl;
} text_shape_t;

typedef struct {
    uint32_t start, length;
    mux_px_t width, whole;
} text_line_t;

typedef struct {
    text_line_t *lines;
    uint32_t count, room;
    mux_px_t width, height;
} text_block_t;

typedef struct {
    const mux_font_t *font;
    uint32_t letter, byte;
    mux_px_t x, advance;
} text_glyph_t;

typedef struct {
    text_glyph_t *glyphs;
    uint32_t count, room;
    mux_px_t width;
} text_run_t;

typedef struct {
    text_shape_t shape;
    mux_colour_t colour;
    mux_shadow_t shadow;
    mux_alpha_t alpha;
    uint8_t line;
} text_paint_t;

struct mux_kind {
    const mux_kind_t *base;
    size_t size;
    mux_px_t width, height;
    void (*create)(mux_item_t *item);
    void (*destroy)(mux_item_t *item);
    void (*measure)(mux_item_t *item, mux_px_t room, mux_xy_t *size);
    void (*arranged)(mux_item_t *item);
    mux_px_t (*extent)(mux_item_t *item);
    void (*draw)(mux_item_t *item, mux_painter_t *painter, mux_alpha_t alpha);
    void (*draw_after)(mux_item_t *item, mux_painter_t *painter, mux_alpha_t alpha);
};

struct mux_focus_list {
    mux_item_t **members;
    uint32_t count, room;
    int32_t focus;
    mux_focus_fn watch;
};

mux_item_t *item_create(const mux_kind_t *type, mux_item_t *parent);
void item_each(void (*visit)(mux_item_t *item, void *data), void *data);
bool item_shown(const mux_item_t *item);
void item_changed(mux_item_t *item, bool layout, bool extent);

const look_t *look_of(const mux_item_t *item, uint32_t part);
const look_t *look_as(const mux_item_t *item, uint32_t part, uint16_t state);
bool sheet_has(const mux_sheet_t *sheet, mux_prop_t prop, mux_value_t *value);
void look_stale(mux_item_t *item, bool subtree, bool layout);
void look_release(mux_item_t *item);
void look_state(mux_item_t *item, uint16_t state);
text_shape_t look_text(const look_t *look);

void layout_dirty(mux_item_t *item);
void layout_run(mux_item_t *screen);
void layout_shift(mux_item_t *item, mux_px_t dx, mux_px_t dy);
mux_rect_t layout_content(const mux_item_t *item);
bool layout_hugs(const mux_item_t *item);
mux_px_t scroll_extent_x(const mux_item_t *item);
mux_px_t scroll_extent_y(const mux_item_t *item);
bool scroll_bars(const mux_item_t *item, mux_rect_t *vertical, mux_rect_t *horizontal);

void screen_wake(void);
void screen_invalidate(const mux_rect_t *area);
void screen_forget(const mux_item_t *root);
mux_rect_t screen_reach(const mux_item_t *item);
void screen_moved(mux_item_t *item);
mux_xy_t transform_pivot(const mux_item_t *item);

void motion_init(void);
void motion_tick(void);
uint32_t motion_time(uint32_t speed, int32_t way);
void motion_forget(const void *target);
void motion_forget_where(bool (*match)(const mux_motion_t *motion, const void *data), const void *data);
void look_fades_forget(const mux_item_t *item);

uint32_t text_next(const char *text, uint32_t *at);
uint32_t text_peek(const char *text);
uint32_t text_previous(const char *text, uint32_t at);
uint32_t text_offset(const char *text, uint32_t letters);
uint32_t text_encode(uint32_t letter, char *out);
char *text_prepare(const char *text);
void text_settle(text_shape_t *shape, const char *text);
void text_break(text_block_t *block, const char *text, const text_shape_t *shape, mux_px_t room);
void text_flow(text_block_t *block, const char *text, const text_shape_t *shape, mux_px_t first, mux_px_t room);
uint32_t text_fit(const char *text, uint32_t length, const text_shape_t *shape, mux_px_t room);
void text_block_free(text_block_t *block);
void text_run_shape(text_run_t *run, const char *text, uint32_t length, const text_shape_t *shape);
void text_run_free(text_run_t *run);
mux_px_t text_shift(mux_text_side_t align, mux_px_t spare);
mux_px_t text_width(const char *text, uint32_t length, const text_shape_t *shape);
text_glyph_t *text_run_room(text_run_t *run, uint32_t count);
bool font_shapes(const mux_font_t *font);
bool font_shape_run(const mux_font_t *font, const char *text, uint32_t length, text_run_t *run);

void image_sweep(void);

text_paint_t paint_text_look(const mux_item_t *item, uint32_t part, mux_alpha_t alpha);
text_paint_t paint_text_as(const mux_item_t *item, uint32_t part, uint16_t state, mux_alpha_t alpha);
mux_box_look_t paint_box_as(const mux_item_t *item, uint32_t part, uint16_t state, mux_alpha_t alpha);
void paint_rounded(mux_painter_t *painter, const mux_painter_t *layer, const mux_rect_t *shape, mux_px_t radius);
mux_rect_t paint_zoomed(mux_px_t w, mux_px_t h, mux_px_t zoom, mux_xy_t pivot);
void paint_inside(
    mux_painter_t *painter, const mux_rect_t *shape, mux_px_t radius, const mux_box_look_t *spec, const mux_rect_t *area
);
mux_xy_t text_end(const mux_item_t *label);
void paint_box(
    mux_painter_t *painter, const mux_item_t *item, uint32_t part, const mux_rect_t *area, mux_alpha_t alpha
);
void paint_run(mux_painter_t *painter, const text_paint_t *paint, const text_run_t *run, mux_px_t x, mux_px_t y);
void paint_block(
    mux_painter_t *painter, const text_paint_t *paint, const mux_rect_t *area, const char *text,
    const text_block_t *block
);
void paint_forget_font(const mux_font_t *font);
void paint_item(mux_painter_t *painter, mux_item_t *item, mux_alpha_t alpha);
mux_px_t paint_text_extent(mux_item_t *item);
bool paint_narrow(mux_painter_t *painter, const mux_rect_t *to, mux_rect_t *previous);
void paint_restore(mux_painter_t *painter, const mux_rect_t *previous);

static inline bool area_meet(mux_rect_t *out, const mux_rect_t *a, const mux_rect_t *b) {
    const mux_rect_t both = {
        MUX_MAX(a->left, b->left), MUX_MAX(a->top, b->top), MUX_MIN(a->right, b->right), MUX_MIN(a->bottom, b->bottom)
    };
    *out = both;
    return both.left <= both.right && both.top <= both.bottom;
}

static inline bool area_touches(const mux_rect_t *a, const mux_rect_t *b) {
    return a->left <= b->right && b->left <= a->right && a->top <= b->bottom && b->top <= a->bottom;
}

static inline bool area_holds(const mux_rect_t *outer, const mux_rect_t *inner) {
    return outer->left <= inner->left && outer->top <= inner->top && outer->right >= inner->right
           && outer->bottom >= inner->bottom;
}

static inline mux_rect_t area_grown(const mux_rect_t *area, const mux_px_t by) {
    return (mux_rect_t) {area->left - by, area->top - by, area->right + by, area->bottom + by};
}

static inline mux_rect_t area_moved(const mux_rect_t *area, const mux_px_t x, const mux_px_t y) {
    return (mux_rect_t) {area->left + x, area->top + y, area->right + x, area->bottom + y};
}

static inline int64_t area_pixels(const mux_rect_t *area) {
    return (int64_t) mux_rect_width(area) * mux_rect_height(area);
}
