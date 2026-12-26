#pragma once

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define MUX_MIN(a, b)           ((a) < (b) ? (a) : (b))
#define MUX_MAX(a, b)           ((a) > (b) ? (a) : (b))
#define MUX_LIMIT(x, low, high) MUX_MAX(low, MUX_MIN(x, high))

typedef int32_t mux_px_t;
typedef uint8_t mux_alpha_t;
typedef uint32_t mux_where_t;
typedef uint32_t mux_trait_t;
typedef uint32_t mux_status_t;

typedef struct mux_item mux_item_t;
typedef struct mux_kind mux_kind_t;
typedef struct mux_focus_list mux_focus_list_t;
typedef struct mux_motion mux_motion_t;
typedef struct mux_timer mux_timer_t;
typedef struct mux_signal mux_signal_t;
typedef struct mux_font mux_font_t;
typedef struct mux_painter mux_painter_t;
typedef struct mux_piece mux_piece_t;
typedef struct mux_loader mux_loader_t;
typedef struct mux_fade mux_fade_t;

typedef struct {
    mux_px_t x, y;
} mux_xy_t;

typedef struct {
    mux_px_t left, top, right, bottom;
} mux_rect_t;

typedef union {
    struct {
        uint8_t blue, green, red, alpha;
    };
    uint32_t full;
} mux_colour_t;

#define MUX_PX_MAX        ((mux_px_t) 0x1FFFFFFF)
#define MUX_PX_MIN        (-MUX_PX_MAX)
#define MUX_PERCENT_BASE  ((mux_px_t) 0x20001000)
#define MUX_PERCENT(x)    (MUX_PERCENT_BASE + (x))
#define MUX_IS_PERCENT(x) ((x) >= MUX_PERCENT_BASE - 1000 && (x) <= MUX_PERCENT_BASE + 1000)
#define MUX_HUG           ((mux_px_t) 0x20003000)
#define MUX_ROUND         0x7FFF
#define MUX_GRID_HUG      (MUX_PX_MAX - 101)
#define MUX_GRID_END      MUX_PX_MAX

#define MUX_ALPHA(percent) ((percent) * 255 / 100)
#define MUX_ALPHA_NONE     0
#define MUX_ALPHA_FAINT    2
#define MUX_ALPHA_FULL     255

enum {
    MUX_NORMAL = 0,
    MUX_CHECKED = 1 << 0,
    MUX_FOCUSED = 1 << 1,
    MUX_SCROLLED = 1 << 2,
    MUX_DISABLED = 1 << 3,
};

enum {
    MUX_BODY = 0 << 16,
    MUX_SCROLLBAR = 1 << 16,
    MUX_FILL = 2 << 16,
    MUX_CHOICE = 3 << 16,
    MUX_CELLS = 4 << 16,
    MUX_CARET = 5 << 16,
    MUX_HINT = 6 << 16,
};

enum {
    MUX_HIDDEN = 1 << 0,
    MUX_SCROLLS = 1 << 1,
    MUX_FOLLOWS_FOCUS = 1 << 2,
    MUX_SNAPS = 1 << 3,
    MUX_LOOSE = 1 << 4,
    MUX_FLOATS = 1 << 5,
    MUX_SPILLS = 1 << 6,
    MUX_STAYS_FLAT = 1 << 7,
    MUX_SHADOWLESS = 1 << 8,
};

typedef enum {
    MUX_AT_START,
    MUX_AT_TOP_LEFT,
    MUX_AT_TOP,
    MUX_AT_TOP_RIGHT,
    MUX_AT_BOTTOM_LEFT,
    MUX_AT_BOTTOM,
    MUX_AT_BOTTOM_RIGHT,
    MUX_AT_LEFT,
    MUX_AT_RIGHT,
    MUX_AT_CENTRE,
    MUX_AT_ABOVE_RIGHT,
} mux_anchor_t;

typedef enum {
    MUX_NO_WAY = 0,
    MUX_LEFTWARD = 1 << 0,
    MUX_RIGHTWARD = 1 << 1,
    MUX_UPWARD = 1 << 2,
    MUX_DOWNWARD = 1 << 3,
    MUX_HORIZONTAL = MUX_LEFTWARD | MUX_RIGHTWARD,
    MUX_VERTICAL = MUX_UPWARD | MUX_DOWNWARD,
    MUX_BOTH_WAYS = MUX_HORIZONTAL | MUX_VERTICAL,
} mux_axis_t;

typedef enum { MUX_SCROLLBAR_AUTO, MUX_SCROLLBAR_OFF, MUX_SCROLLBAR_ON } mux_scrollbar_t;
typedef enum { MUX_SNAP_NONE, MUX_SNAP_START, MUX_SNAP_CENTRE } mux_snap_t;

typedef enum { MUX_TEXT_NATURAL, MUX_TEXT_LEFT, MUX_TEXT_CENTRE, MUX_TEXT_RIGHT } mux_text_side_t;
typedef enum { MUX_LINE_NONE, MUX_LINE_UNDER, MUX_LINE_THROUGH } mux_text_line_t;
typedef enum { MUX_WRAPPED, MUX_ONE_LINE } mux_wrap_t;

enum {
    MUX_EDGE_NONE = 0,
    MUX_EDGE_BOTTOM = 1 << 0,
    MUX_EDGE_TOP = 1 << 1,
    MUX_EDGE_LEFT = 1 << 2,
    MUX_EDGE_RIGHT = 1 << 3,
    MUX_EDGE_ALL = 15,
};

typedef enum { MUX_BLEND_NONE, MUX_BLEND_DOWN, MUX_BLEND_ACROSS } mux_blend_t;
typedef enum { MUX_AS_FREE, MUX_AS_FLOW, MUX_AS_GRID } mux_layout_t;

typedef enum {
    MUX_FLOW_ACROSS = 0,
    MUX_FLOW_DOWN = 1,
    MUX_FLOW_ACROSS_WRAP = 2,
    MUX_FLOW_DOWN_WRAP = 3,
} mux_flow_t;

typedef enum {
    MUX_PACK_START,
    MUX_PACK_END,
    MUX_PACK_CENTRE,
    MUX_PACK_EVENLY,
    MUX_PACK_AROUND,
    MUX_PACK_BETWEEN,
} mux_pack_t;

typedef enum { MUX_CELL_START, MUX_CELL_CENTRE, MUX_CELL_END, MUX_CELL_STRETCH } mux_cell_side_t;

typedef union {
    int32_t num;
    mux_colour_t colour;
    const void *ptr;
} mux_value_t;

#define MUX_PROPS(P)                                                                                                   \
    P(WIDTH, width, num, mux_px_t)                                                                                     \
    P(MIN_WIDTH, min_width, num, mux_px_t)                                                                             \
    P(MAX_WIDTH, max_width, num, mux_px_t)                                                                             \
    P(HEIGHT, height, num, mux_px_t)                                                                                   \
    P(X, x, num, mux_px_t)                                                                                             \
    P(Y, y, num, mux_px_t)                                                                                             \
    P(ANCHOR, anchor, num, mux_anchor_t)                                                                               \
    P(LAYOUT, layout, num, uint32_t)                                                                                   \
    P(PADDING_TOP, padding_top, num, mux_px_t)                                                                         \
    P(PADDING_BOTTOM, padding_bottom, num, mux_px_t)                                                                   \
    P(PADDING_LEFT, padding_left, num, mux_px_t)                                                                       \
    P(PADDING_RIGHT, padding_right, num, mux_px_t)                                                                     \
    P(ROW_GAP, row_gap, num, mux_px_t)                                                                                 \
    P(COLUMN_GAP, column_gap, num, mux_px_t)                                                                           \
    P(BORDER_WIDTH, border_width, num, mux_px_t)                                                                       \
    P(SHIFT_X, shift_x, num, mux_px_t)                                                                                 \
    P(SHIFT_Y, shift_y, num, mux_px_t)                                                                                 \
    P(FLOW, flow, num, mux_flow_t)                                                                                     \
    P(PACK_ALONG, pack_along, num, mux_pack_t)                                                                         \
    P(PACK_ACROSS, pack_across, num, mux_pack_t)                                                                       \
    P(PACK_LINES, pack_lines, num, mux_pack_t)                                                                         \
    P(GROW, grow, num, uint8_t)                                                                                        \
    P(GRID_COLUMNS, grid_columns, ptr, const mux_px_t *)                                                               \
    P(GRID_ROWS, grid_rows, ptr, const mux_px_t *)                                                                     \
    P(CELL_COLUMN, cell_column, num, mux_px_t)                                                                         \
    P(CELL_COLUMNS, cell_columns, num, mux_px_t)                                                                       \
    P(CELL_SIDE_X, cell_side_x, num, mux_cell_side_t)                                                                  \
    P(CELL_ROW, cell_row, num, mux_px_t)                                                                               \
    P(CELL_ROWS, cell_rows, num, mux_px_t)                                                                             \
    P(CELL_SIDE_Y, cell_side_y, num, mux_cell_side_t)                                                                  \
    P(FONT, font, ptr, const mux_font_t *)                                                                             \
    P(LETTER_GAP, letter_gap, num, mux_px_t)                                                                           \
    P(LINE_GAP, line_gap, num, mux_px_t)                                                                               \
    P(TEXT_SIDE, text_side, num, mux_text_side_t)                                                                      \
    P(TEXT_COLOUR, text_colour, colour, mux_colour_t)                                                                  \
    P(TEXT_ALPHA, text_alpha, num, mux_alpha_t)                                                                        \
    P(TEXT_LINE, text_line, num, mux_text_line_t)                                                                      \
    P(CORNER, corner, num, mux_px_t)                                                                                   \
    P(CLIP_CORNERS, clip_corners, num, bool)                                                                           \
    P(BACK_COLOUR, back_colour, colour, mux_colour_t)                                                                  \
    P(BACK_ALPHA, back_alpha, num, mux_alpha_t)                                                                        \
    P(BACK_BLEND, back_blend, colour, mux_colour_t)                                                                    \
    P(BACK_BLEND_WAY, back_blend_way, num, mux_blend_t)                                                                \
    P(BACK_BLEND_FROM, back_blend_from, num, mux_px_t)                                                                 \
    P(BACK_BLEND_TO, back_blend_to, num, mux_px_t)                                                                     \
    P(BACK_IMAGE, back_image, ptr, const void *)                                                                       \
    P(BACK_IMAGE_ALPHA, back_image_alpha, num, mux_alpha_t)                                                            \
    P(BACK_IMAGE_TILED, back_image_tiled, num, bool)                                                                   \
    P(BORDER_COLOUR, border_colour, colour, mux_colour_t)                                                              \
    P(BORDER_ALPHA, border_alpha, num, mux_alpha_t)                                                                    \
    P(BORDER_EDGES, border_edges, num, uint32_t)                                                                       \
    P(OUTLINE_WIDTH, outline_width, num, mux_px_t)                                                                     \
    P(OUTLINE_COLOUR, outline_colour, colour, mux_colour_t)                                                            \
    P(OUTLINE_ALPHA, outline_alpha, num, mux_alpha_t)                                                                  \
    P(OUTLINE_GAP, outline_gap, num, mux_px_t)                                                                         \
    P(SHADOW_BLUR, shadow_blur, num, mux_px_t)                                                                         \
    P(SHADOW_X, shadow_x, num, mux_px_t)                                                                               \
    P(SHADOW_Y, shadow_y, num, mux_px_t)                                                                               \
    P(SHADOW_SPREAD, shadow_spread, num, mux_px_t)                                                                     \
    P(SHADOW_COLOUR, shadow_colour, colour, mux_colour_t)                                                              \
    P(SHADOW_ALPHA, shadow_alpha, num, mux_alpha_t)                                                                    \
    P(IMAGE_ALPHA, image_alpha, num, mux_alpha_t)                                                                      \
    P(IMAGE_TINT, image_tint, colour, mux_colour_t)                                                                    \
    P(IMAGE_TINT_ALPHA, image_tint_alpha, num, mux_alpha_t)                                                            \
    P(ALPHA, alpha, num, mux_alpha_t)                                                                                  \
    P(WHOLE_ALPHA, whole_alpha, num, mux_alpha_t)                                                                      \
    P(ZOOM, zoom, num, mux_px_t)                                                                                       \
    P(TURN, turn, num, mux_px_t)                                                                                       \
    P(PIVOT_X, pivot_x, num, mux_px_t)                                                                                 \
    P(PIVOT_Y, pivot_y, num, mux_px_t)                                                                                 \
    P(MOTION, motion, ptr, const mux_motion_t *)                                                                       \
    P(MOTION_MS, motion_ms, num, uint32_t)                                                                             \
    P(MOTION_SPEED, motion_speed, num, uint32_t)                                                                       \
    P(FADE, fade, ptr, const mux_fade_t *)

typedef enum {
    MUX_PROP_NONE,
#define MUX_X(name, field, slot, type) MUX_PROP_##name,
    MUX_PROPS(MUX_X)
#undef MUX_X
        MUX_PROP_COUNT,
} mux_prop_t;

typedef struct {
    mux_value_t value;
    uint16_t state;
    uint8_t part;
    uint8_t prop;
} mux_rule_t;

typedef struct {
    mux_rule_t *rules;
    uint16_t count, room;
} mux_sheet_t;

typedef enum {
    MUX_ON_ANY,
    MUX_ON_PRESS,
    MUX_ON_SCROLL,
    MUX_ON_SCROLL_STOP,
    MUX_ON_FOCUS,
    MUX_ON_LEAVE,
    MUX_ON_CHANGE,
    MUX_ON_LAYOUT,
    MUX_ON_OVERHANG,
    MUX_ON_PAINT,
    MUX_ON_PAINT_AFTER,
    MUX_ON_REMOVE,
} mux_signal_kind_t;

typedef enum { MUX_JUMP, MUX_GLIDE } mux_pace_t;

typedef void (*mux_signal_fn)(mux_signal_t *signal);
typedef void (*mux_timer_fn)(mux_timer_t *timer);
typedef void (*mux_focus_fn)(const mux_focus_list_t *list);
typedef void (*mux_motion_fn)(void *target, int32_t value);
typedef int32_t (*mux_curve_fn)(const mux_motion_t *motion);
typedef void (*mux_motion_end_fn)(mux_motion_t *motion);

struct mux_signal {
    mux_item_t *item;
    void *data, *value;
    mux_signal_kind_t kind;
};

struct mux_timer {
    mux_timer_t *next;
    mux_timer_fn call;
    void *data;
    uint32_t every, last_run;
    int32_t times;
    bool held, removed;
};

struct mux_motion {
    mux_motion_t *next;
    void *target, *data;
    mux_motion_fn apply;
    mux_curve_fn curve;
    mux_motion_end_fn done, ended;
    int32_t from, to;
    uint32_t time, delay;
    uint32_t back_time, back_delay, again_delay;
    uint16_t times;
    int32_t value, at;
    uint32_t last_run;
    bool started, returning, removed;
};

struct mux_fade {
    const mux_prop_t *props;
    mux_curve_fn curve;
    uint32_t time, delay;
};

typedef struct {
    int16_t rotate_x, rotate_y, depth, perspective;
    uint8_t reflect, anchor;
} mux_tilt_t;

struct mux_item {
    const mux_kind_t *kind;
    mux_item_t *parent;
    mux_item_t **children;
    mux_focus_list_t *focus_list;
    void *data;
    mux_rect_t rect, drawn;
    mux_xy_t scroll;
    mux_trait_t traits;
    uint16_t child_count, child_room;
    uint16_t state;
    uint16_t overhang;
    mux_xy_t room, given;
    struct mux_look *looks;
    struct mux_listener *listeners;
    struct mux_sheet_link *sheets;
    mux_tilt_t *tilt;
    mux_sheet_t own;
    uint8_t scrollbar_mode, scroll_dir, snap_y;
    bool layout_dirty, child_dirty, overhang_dirty, deleting, scroll_checked;
};

typedef struct {
    mux_colour_t back_colour, back_blend, border_colour, outline_colour, shadow_colour;
    const void *back_image;
    mux_px_t corner, border_width, outline_width, outline_gap;
    mux_px_t back_blend_from, back_blend_to;
    mux_px_t shadow_blur, shadow_x, shadow_y, shadow_spread;
    uint8_t border_edges, back_blend_way;
    mux_alpha_t back_alpha, border_alpha, outline_alpha, shadow_alpha, back_image_alpha;
    bool back_image_tiled;
} mux_box_look_t;

typedef struct {
    mux_colour_t colour;
    mux_px_t x, y;
    mux_alpha_t alpha;
    bool enabled;
} mux_shadow_t;

typedef struct {
    mux_colour_t tint;
    mux_shadow_t shadow;
    mux_px_t zoom;
    mux_xy_t pivot;
    mux_alpha_t alpha, tint_alpha;
    bool keep_colours;
} mux_image_look_t;

typedef struct {
    float x, y, u, v;
} mux_corner_t;

typedef struct {
    const mux_font_t *source;
    uint32_t glyph;
    uint16_t advance, width, height;
    int16_t offset_x, offset_y;
    bool missing;
} mux_letter_t;

struct mux_font {
    bool (*get_letter)(const mux_font_t *font, mux_letter_t *out, uint32_t letter, uint32_t next);
    const uint8_t *(*get_pixels)(const mux_font_t *font, uint32_t letter);
    void (*release)(mux_font_t *font);
    const mux_font_t *fallback;
    void *face, *data;
    mux_px_t height, baseline;
    mux_px_t underline_position, underline_thickness;
    uint32_t serial;
};

typedef enum { MUX_PIXELS_NONE, MUX_PIXELS_SOLID, MUX_PIXELS_ALPHA } mux_pixels_t;
typedef enum { MUX_SOURCE_NONE, MUX_SOURCE_MEMORY, MUX_SOURCE_FILE } mux_source_t;

#define MUX_FULL_SIZE   256
#define MUX_PIXEL_BYTES 4

typedef struct {
    uint32_t format, width, height;
} mux_image_info_t;

typedef struct {
    mux_image_info_t info;
    uint32_t size;
    const uint8_t *data;
} mux_bitmap_t;

typedef struct {
    const void *source;
    const uint8_t *pixels;
    void *data;
    mux_loader_t *loader;
    mux_image_info_t info;
    mux_source_t from;
} mux_loading_t;

typedef bool (*mux_probe_fn)(const void *source, mux_image_info_t *info);
typedef bool (*mux_open_fn)(mux_loading_t *loading);
typedef void (*mux_close_fn)(mux_loading_t *loading);

typedef enum {
    MUX_FIT_WRAP,
    MUX_FIT_DOTS,
    MUX_FIT_SWAY,
    MUX_FIT_LOOP,
    MUX_FIT_CUT,
} mux_text_fit_t;

typedef enum { MUX_BAR_FROM_START, MUX_BAR_BETWEEN } mux_bar_span_t;
typedef enum { MUX_RICH_CUT, MUX_RICH_DOTS } mux_rich_overflow_t;
typedef enum { MUX_RICH_FIXED, MUX_RICH_ONE_LINE, MUX_RICH_WRAP } mux_rich_fit_t;

#define MUX_FOREVER 0xFFFF

typedef struct {
    uint32_t tag;
    float value;
} mux_font_axis_t;

struct mux_piece {
    mux_piece_t *next;
    mux_item_t *owner;
    char *text;
    mux_sheet_t looks;
};

extern const mux_kind_t mux_box_kind, mux_text_kind, mux_image_kind, mux_bar_kind, mux_option_kind;
extern const mux_kind_t mux_wheel_kind, mux_field_kind, mux_keys_kind, mux_rich_kind;

void mux_start(void);
void mux_draw_now(void);
mux_timer_t *mux_get_draw_timer(void);
mux_px_t mux_screen_width(void);
mux_px_t mux_screen_height(void);

mux_item_t *mux_get_screen(void);
mux_item_t *mux_get_overlay(void);
mux_item_t *mux_get_top_overlay(void);
void mux_show_screen(mux_item_t *screen);

mux_item_t *mux_box_new(mux_item_t *parent);
void mux_remove(mux_item_t *item);
void mux_remove_later(mux_item_t *item);
void mux_remove_children(mux_item_t *item);
bool mux_exists(const mux_item_t *item);
bool mux_is_kind(const mux_item_t *item, const mux_kind_t *kind);

void mux_set_parent(mux_item_t *item, mux_item_t *parent);
void mux_set_order(mux_item_t *item, int32_t place);
mux_item_t *mux_get_root(const mux_item_t *item);
mux_item_t *mux_get_parent(const mux_item_t *item);
mux_item_t *mux_get_child(const mux_item_t *item, int32_t place);
uint32_t mux_get_child_count(const mux_item_t *item);
uint32_t mux_get_order(const mux_item_t *item);

static inline void mux_to_front(mux_item_t *item) {
    mux_set_order(item, -1);
}

static inline void mux_to_back(mux_item_t *item) {
    mux_set_order(item, 0);
}

static inline void mux_set_data(mux_item_t *item, void *data) {
    item->data = data;
}

static inline void *mux_get_data(const mux_item_t *item) {
    return item->data;
}

void mux_set_trait(mux_item_t *item, mux_trait_t traits);
void mux_clear_trait(mux_item_t *item, mux_trait_t traits);
bool mux_has_trait(const mux_item_t *item, mux_trait_t traits);
bool mux_has_any_trait(const mux_item_t *item, mux_trait_t traits);
void mux_set_state(mux_item_t *item, mux_status_t state);
void mux_clear_state(mux_item_t *item, mux_status_t state);
bool mux_has_state(const mux_item_t *item, mux_status_t state);

static inline void mux_hide(mux_item_t *item) {
    mux_set_trait(item, MUX_HIDDEN);
}

static inline void mux_show(mux_item_t *item) {
    mux_clear_trait(item, MUX_HIDDEN);
}

static inline bool mux_is_hidden(const mux_item_t *item) {
    return mux_has_trait(item, MUX_HIDDEN);
}

void mux_listen(mux_item_t *item, mux_signal_kind_t kind, mux_signal_fn call, void *data);
bool mux_send(mux_item_t *item, mux_signal_kind_t kind, void *value);
void mux_signal_overhang(mux_signal_t *signal, mux_px_t size);
mux_painter_t *mux_signal_painter(const mux_signal_t *signal);

mux_focus_list_t *mux_focus_list_new(void);
void mux_focus_list_free(mux_focus_list_t *list);
void mux_focus_list_add(mux_focus_list_t *list, mux_item_t *item);
void mux_focus_list_remove(mux_item_t *item);
void mux_focus_list_clear(mux_focus_list_t *list);
void mux_focus_list_watch(mux_focus_list_t *list, mux_focus_fn call);
uint32_t mux_focus_list_count(const mux_focus_list_t *list);
void mux_focus(mux_item_t *item);
void mux_focus_next(mux_focus_list_t *list);
void mux_focus_previous(mux_focus_list_t *list);
mux_item_t *mux_get_focused(const mux_focus_list_t *list);

void mux_set_position(mux_item_t *item, mux_px_t x, mux_px_t y);
void mux_set_x(mux_item_t *item, mux_px_t x);
void mux_set_y(mux_item_t *item, mux_px_t y);
void mux_set_size(mux_item_t *item, mux_px_t width, mux_px_t height);
void mux_set_width(mux_item_t *item, mux_px_t width);
void mux_set_height(mux_item_t *item, mux_px_t height);
void mux_set_anchor(mux_item_t *item, mux_anchor_t anchor);
void mux_place(mux_item_t *item, mux_anchor_t anchor, mux_px_t x, mux_px_t y);
void mux_place_by(mux_item_t *item, const mux_item_t *base, mux_anchor_t anchor, mux_px_t x, mux_px_t y);
void mux_set_layout(mux_item_t *item, mux_layout_t layout);
void mux_layout_later(mux_item_t *item);
void mux_layout_now(const mux_item_t *item);
void mux_get_rect(const mux_item_t *item, mux_rect_t *rect);
mux_px_t mux_get_x(const mux_item_t *item);
mux_px_t mux_get_y(const mux_item_t *item);
mux_px_t mux_get_width(const mux_item_t *item);
mux_px_t mux_get_height(const mux_item_t *item);
mux_px_t mux_get_inner_width(const mux_item_t *item);
mux_px_t mux_get_inner_height(const mux_item_t *item);

static inline void mux_place_centre(mux_item_t *item) {
    mux_place(item, MUX_AT_CENTRE, 0, 0);
}

void mux_set_flow(mux_item_t *item, mux_flow_t flow);
void mux_set_pack(mux_item_t *item, mux_pack_t along, mux_pack_t across, mux_pack_t lines);
void mux_set_grow(mux_item_t *item, uint8_t grow);
void mux_set_cell(
    mux_item_t *item, mux_cell_side_t side_x, uint8_t column, uint8_t columns, mux_cell_side_t side_y, uint8_t row,
    uint8_t rows
);

void mux_set_scrollbar(mux_item_t *item, mux_scrollbar_t mode);
void mux_set_scroll_axis(mux_item_t *item, mux_axis_t axis);
void mux_set_snap(mux_item_t *item, mux_snap_t snap);
void mux_snap_now(mux_item_t *item, mux_pace_t pace);
mux_px_t mux_get_scrolled_x(const mux_item_t *item);
mux_px_t mux_get_scrolled_y(const mux_item_t *item);
mux_px_t mux_get_hidden_above(const mux_item_t *item);
mux_px_t mux_get_hidden_below(const mux_item_t *item);
void mux_scroll_by(mux_item_t *item, mux_px_t x, mux_px_t y, mux_pace_t pace);
void mux_scroll_to(mux_item_t *item, mux_px_t x, mux_px_t y, mux_pace_t pace);
void mux_scroll_to_x(mux_item_t *item, mux_px_t x, mux_pace_t pace);
void mux_scroll_to_y(mux_item_t *item, mux_px_t y, mux_pace_t pace);
void mux_scroll_into_view(mux_item_t *item, mux_pace_t pace);

void mux_repaint(const mux_item_t *item);
void mux_update_overhang(mux_item_t *item);

void mux_set_tilt(
    mux_item_t *item, int16_t rotate_x, int16_t rotate_y, int16_t depth, int16_t perspective, mux_alpha_t reflect
);
void mux_set_tilt_anchor(mux_item_t *item, int anchor);
bool mux_is_tilted(const mux_item_t *item);

void mux_set_look(mux_item_t *item, mux_prop_t prop, mux_value_t value, mux_where_t where);
void mux_clear_look(mux_item_t *item, mux_prop_t prop, mux_where_t where);
void mux_clear_looks(mux_item_t *item);
mux_value_t mux_get_look(const mux_item_t *item, uint32_t part, mux_prop_t prop);
bool mux_get_own_look(const mux_item_t *item, mux_prop_t prop, mux_value_t *value, mux_where_t where);
mux_alpha_t mux_get_shown_alpha(const mux_item_t *item, uint32_t part);

void mux_sheet_clear(mux_sheet_t *sheet);
void mux_sheet_set(mux_sheet_t *sheet, mux_prop_t prop, mux_value_t value);
void mux_sheet_changed(mux_sheet_t *sheet);
void mux_add_sheet(mux_item_t *item, mux_sheet_t *sheet, mux_where_t where);
void mux_remove_sheet(mux_item_t *item, mux_sheet_t *sheet, mux_where_t where);

#define MUX_X(name, field, slot, type)                                                                                 \
    static inline void mux_look_##field(mux_item_t *item, const type value, const mux_where_t where) {                 \
        mux_set_look(item, MUX_PROP_##name, (mux_value_t) {.slot = value}, where);                                     \
    }                                                                                                                  \
    static inline type mux_get_look_##field(const mux_item_t *item, const uint32_t part) {                             \
        return mux_get_look(item, part, MUX_PROP_##name).slot;                                                         \
    }                                                                                                                  \
    static inline void mux_sheet_##field(mux_sheet_t *sheet, const type value) {                                       \
        mux_sheet_set(sheet, MUX_PROP_##name, (mux_value_t) {.slot = value});                                          \
    }
MUX_PROPS(MUX_X)
#undef MUX_X

static inline void mux_look_padding_x(mux_item_t *item, const mux_px_t padding, const mux_where_t where) {
    mux_look_padding_left(item, padding, where);
    mux_look_padding_right(item, padding, where);
}

static inline void mux_look_padding_y(mux_item_t *item, const mux_px_t padding, const mux_where_t where) {
    mux_look_padding_top(item, padding, where);
    mux_look_padding_bottom(item, padding, where);
}

static inline void mux_look_padding(mux_item_t *item, const mux_px_t padding, const mux_where_t where) {
    mux_look_padding_x(item, padding, where);
    mux_look_padding_y(item, padding, where);
}

static inline void mux_look_gap(mux_item_t *item, const mux_px_t gap, const mux_where_t where) {
    mux_look_row_gap(item, gap, where);
    mux_look_column_gap(item, gap, where);
}

mux_item_t *mux_text_new(mux_item_t *parent);
void mux_text_set(mux_item_t *item, const char *text);
__attribute__((format(printf, 2, 3))) void mux_text_print(mux_item_t *item, const char *format, ...);
void mux_text_set_fit(mux_item_t *item, mux_text_fit_t fit);
char *mux_text_get(const mux_item_t *item);
mux_text_fit_t mux_text_get_fit(const mux_item_t *item);
bool mux_text_is_dotted(const mux_item_t *item);
mux_px_t mux_text_get_scrolled(const mux_item_t *item);

mux_item_t *mux_image_new(mux_item_t *parent);
void mux_image_set(mux_item_t *item, const void *source);
void mux_image_set_pivot(mux_item_t *item, mux_px_t x, mux_px_t y);
void mux_image_set_zoom(mux_item_t *item, uint16_t zoom);
const void *mux_image_get(const mux_item_t *item);
uint16_t mux_image_get_zoom(const mux_item_t *item);

mux_item_t *mux_bar_new(mux_item_t *parent);
void mux_bar_set(mux_item_t *item, int32_t value);
void mux_bar_set_start(mux_item_t *item, int32_t value);
void mux_bar_set_limits(mux_item_t *item, int32_t low, int32_t high);
void mux_bar_set_span(mux_item_t *item, mux_bar_span_t span);

mux_item_t *mux_option_new(mux_item_t *parent);
void mux_option_set_list(mux_item_t *item, const char *list);
void mux_option_add(mux_item_t *item, const char *text);
void mux_option_insert(mux_item_t *item, const char *text, uint32_t place);
void mux_option_clear(mux_item_t *item);
void mux_option_set(mux_item_t *item, uint16_t place);
void mux_option_set_way(mux_item_t *item, mux_axis_t axis);
void mux_option_set_scroll(mux_item_t *item, mux_text_fit_t fit);
uint16_t mux_option_get(const mux_item_t *item);
uint16_t mux_option_get_count(const mux_item_t *item);
void mux_option_get_text(const mux_item_t *item, char *text, uint32_t size);
int32_t mux_option_find(const mux_item_t *item, const char *text);

mux_item_t *mux_wheel_new(mux_item_t *parent);
void mux_wheel_set_list(mux_item_t *item, const char *list);
void mux_wheel_set(mux_item_t *item, uint16_t place);
uint16_t mux_wheel_get(const mux_item_t *item);
void mux_wheel_get_text(const mux_item_t *item, char *text, uint32_t size);

mux_item_t *mux_field_new(mux_item_t *parent);
void mux_field_add_letter(mux_item_t *item, uint32_t letter);
void mux_field_add_text(mux_item_t *item, const char *text);
void mux_field_remove_letter(mux_item_t *item);
void mux_field_set(mux_item_t *item, const char *text);
void mux_field_set_hint(mux_item_t *item, const char *text);
void mux_field_set_secret(mux_item_t *item, bool enabled);
void mux_field_set_one_line(mux_item_t *item, bool enabled);
void mux_field_set_limit(mux_item_t *item, uint32_t length);
const char *mux_field_get(const mux_item_t *item);
mux_item_t *mux_field_get_text_item(const mux_item_t *item);

mux_item_t *mux_keys_new(mux_item_t *parent);
void mux_keys_set(mux_item_t *item, const char *labels[]);
const char **mux_keys_get(const mux_item_t *item);
void mux_keys_set_picked(mux_item_t *item, uint16_t key);
uint16_t mux_keys_get_picked(const mux_item_t *item);
void mux_keys_set_width(mux_item_t *item, uint16_t key, uint8_t width);
const char *mux_keys_get_text(const mux_item_t *item, uint16_t key);

mux_item_t *mux_rich_new(mux_item_t *parent);
mux_piece_t *mux_rich_add(mux_item_t *item);
void mux_rich_remove(mux_item_t *item, mux_piece_t *piece);
mux_piece_t *mux_rich_get(const mux_item_t *item, int32_t place);
void mux_rich_set_overflow(mux_item_t *item, mux_rich_overflow_t overflow);
void mux_rich_set_fit(mux_item_t *item, mux_rich_fit_t fit);
void mux_rich_update(mux_item_t *item);
void mux_piece_set(mux_piece_t *piece, const char *text);

uint32_t mux_clock(void);
uint32_t mux_clock_since(uint32_t since);

mux_timer_t *mux_timer_new(uint32_t every, mux_timer_fn call, void *data);
void mux_timer_stop(mux_timer_t *timer);
void mux_timer_hold(mux_timer_t *timer);
void mux_timer_release(mux_timer_t *timer);
void mux_timer_make_due(mux_timer_t *timer);
void mux_timer_restart(mux_timer_t *timer);
void mux_timer_set_call(mux_timer_t *timer, mux_timer_fn call);
void mux_timer_set_every(mux_timer_t *timer, uint32_t every);
void mux_timer_set_times(mux_timer_t *timer, int32_t times);
uint32_t mux_run_timers(void);

mux_motion_t *mux_motion_start(const mux_motion_t *motion);
bool mux_motion_stop(void *target, mux_motion_fn apply);
mux_motion_t *mux_motion_find(void *target, mux_motion_fn apply);
uint16_t mux_motion_count(void);

int32_t mux_curve_even(const mux_motion_t *motion);
int32_t mux_curve_out(const mux_motion_t *motion);
int32_t mux_curve_in_out(const mux_motion_t *motion);
int32_t mux_curve_overshoot(const mux_motion_t *motion);
int32_t mux_curve_bounce(const mux_motion_t *motion);
int32_t mux_curve_bend(const mux_motion_t *motion, uint32_t first, uint32_t second);

static inline mux_px_t mux_rect_width(const mux_rect_t *rect) {
    return rect->right - rect->left + 1;
}

static inline mux_px_t mux_rect_height(const mux_rect_t *rect) {
    return rect->bottom - rect->top + 1;
}

static inline mux_colour_t mux_hex(const uint32_t rgb) {
    return (mux_colour_t) {.full = 0xFF000000u | (rgb & 0xFFFFFFu)};
}

static inline mux_colour_t mux_rgb(const uint8_t red, const uint8_t green, const uint8_t blue) {
    return mux_hex((uint32_t) red << 16 | (uint32_t) green << 8 | blue);
}

mux_colour_t mux_colour_mix(mux_colour_t top, mux_colour_t under, uint8_t share);

mux_font_t *mux_font_open_file(const char *path);
mux_font_t *mux_font_open_data(const void *data, size_t size, mux_px_t pixels, unsigned int face);
void mux_font_close(mux_font_t *font);
bool mux_font_set_axes(mux_font_t *font, const mux_font_axis_t *axes, uint32_t count);
bool mux_font_get_letter(const mux_font_t *font, mux_letter_t *out, uint32_t letter, uint32_t next);
uint16_t mux_font_get_letter_width(const mux_font_t *font, uint32_t letter, uint32_t next);

uint32_t mux_letter_count(const char *text);
void mux_measure_text(
    mux_xy_t *size, const char *text, const mux_font_t *font, mux_px_t letter_gap, mux_px_t line_gap, mux_px_t room,
    mux_wrap_t wrap
);
mux_px_t mux_measure_line(const char *text, uint32_t length, const mux_font_t *font, mux_px_t letter_gap);

mux_source_t mux_source_of(const void *source);
mux_bitmap_t *mux_bitmap_new(mux_px_t width, mux_px_t height, mux_pixels_t format);
void mux_bitmap_free(mux_bitmap_t *bitmap);
void mux_loader_add(mux_probe_fn probe, mux_open_fn open, mux_close_fn close);
bool mux_image_probe(const void *source, mux_image_info_t *info);
bool mux_image_open(mux_loading_t *loading, const void *source);
void mux_image_close(mux_loading_t *loading);
void mux_image_forget(const void *source);

void mux_box_look_init(mux_box_look_t *look);
void mux_image_look_init(mux_image_look_t *look);
void mux_draw_box(mux_painter_t *painter, const mux_box_look_t *look, const mux_rect_t *rect);
void mux_draw_image(mux_painter_t *painter, const mux_image_look_t *look, const mux_rect_t *rect, const void *source);
void mux_draw_quad(
    mux_painter_t *painter, const void *source, const mux_corner_t corners[4], mux_colour_t colour, mux_alpha_t alpha
);
void mux_draw_item(mux_painter_t *painter, mux_item_t *item);

void mux_set_text_shadow(
    int enabled, mux_colour_t colour, mux_alpha_t alpha, int16_t x, int16_t y, mux_colour_t focus_colour,
    mux_alpha_t focus_alpha, int16_t focus_x, int16_t focus_y
);
void mux_set_image_shadow(
    int enabled, mux_colour_t colour, mux_alpha_t alpha, int16_t x, int16_t y, mux_colour_t focus_colour,
    mux_alpha_t focus_alpha, int16_t focus_x, int16_t focus_y
);

mux_shadow_t mux_get_image_shadow(const mux_item_t *item);
void mux_shadow_zone_add(
    mux_item_t *container, mux_colour_t colour, mux_alpha_t alpha, int8_t x, int8_t y, mux_colour_t focus_colour,
    mux_alpha_t focus_alpha, int8_t focus_x, int8_t focus_y
);
void mux_shadow_zone_remove(const mux_item_t *container);
