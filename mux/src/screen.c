#include "gpu.h"

#include <math.h>

#define DIRTY_MOST 32
#define REFRESH_MS 16

static mux_item_t *current, *top_layer, *system_layer;
static mux_timer_t *refresh_timer;
static mux_rect_t dirty[DIRTY_MOST];
static int dirty_count;
static bool painting;

mux_px_t mux_screen_width(void) {
    return gpu_display ? gpu_display->width : 0;
}

mux_px_t mux_screen_height(void) {
    return gpu_display ? gpu_display->height : 0;
}

mux_item_t *mux_get_screen(void) {
    return current;
}

mux_item_t *mux_get_overlay(void) {
    return top_layer;
}

mux_item_t *mux_get_top_overlay(void) {
    return system_layer;
}

mux_timer_t *mux_get_draw_timer(void) {
    return refresh_timer;
}

void screen_wake(void) {
    if (refresh_timer) mux_timer_release(refresh_timer);
}

void screen_invalidate(const mux_rect_t *area) {
    if (!gpu_display || painting) return;
    const mux_rect_t screen = {0, 0, gpu_display->width - 1, gpu_display->height - 1};
    mux_rect_t part;
    if (!area_meet(&part, area, &screen)) return;
    screen_wake();

    for (int i = 0; i < dirty_count; i++)
        if (area_holds(&dirty[i], &part)) return;
    for (int i = 0; i < dirty_count; i++)
        if (area_holds(&part, &dirty[i])) dirty[i--] = dirty[--dirty_count];
    if (dirty_count < DIRTY_MOST) {
        dirty[dirty_count++] = part;
        return;
    }
    mux_rect_t *all = &dirty[0];
    for (int i = 1; i < dirty_count; i++) {
        all->left = MUX_MIN(all->left, dirty[i].left);
        all->top = MUX_MIN(all->top, dirty[i].top);
        all->right = MUX_MAX(all->right, dirty[i].right);
        all->bottom = MUX_MAX(all->bottom, dirty[i].bottom);
    }
    dirty_count = 1;
    screen_invalidate(&part);
}

static mux_px_t extent(mux_item_t *item) {
    if (!item->overhang_dirty) return item->overhang;
    const look_t *look = look_of(item, MUX_BODY);
    mux_px_t most = 0;
    if (LOOK_NUM(look, SHADOW_BLUR) > 0 && LOOK_NUM(look, SHADOW_ALPHA) > MUX_ALPHA_FAINT) {
        const mux_px_t x = LOOK_NUM(look, SHADOW_X), y = LOOK_NUM(look, SHADOW_Y);
        most = LOOK_NUM(look, SHADOW_BLUR) / 2 + 1 + LOOK_NUM(look, SHADOW_SPREAD) + MUX_MAX(abs(x), abs(y));
    }
    if (LOOK_NUM(look, OUTLINE_WIDTH) > 0 && LOOK_NUM(look, OUTLINE_ALPHA) > MUX_ALPHA_FAINT)
        most = MUX_MAX(most, LOOK_NUM(look, OUTLINE_WIDTH) + LOOK_NUM(look, OUTLINE_GAP));
    if (item->tilt && item->tilt->reflect) most = MUX_MAX(most, mux_rect_height(&item->rect) * 2 / 5 + 2);
    for (const mux_kind_t *type = item->kind; type; type = type->base)
        if (type->extent) most = MUX_MAX(most, type->extent(item));
    if (item->listeners) mux_send(item, MUX_ON_OVERHANG, &most);
    item->overhang = (uint16_t) MUX_LIMIT(most, 0, 0xFFFF);
    item->overhang_dirty = false;
    return item->overhang;
}

void mux_update_overhang(mux_item_t *item) {
    item_changed(item, false, true);
}

mux_xy_t transform_pivot(const mux_item_t *item) {
    const look_t *look = look_of(item, MUX_BODY);
    mux_px_t x = LOOK_NUM(look, PIVOT_X), y = LOOK_NUM(look, PIVOT_Y);
    if (MUX_IS_PERCENT(x)) x = (x - MUX_PERCENT_BASE) * mux_rect_width(&item->rect) / 100;
    if (MUX_IS_PERCENT(y)) y = (y - MUX_PERCENT_BASE) * mux_rect_height(&item->rect) / 100;
    return (mux_xy_t) {item->rect.left + x, item->rect.top + y};
}

static bool transformed(const mux_item_t *item) {
    const look_t *look = look_of(item, MUX_BODY);
    return LOOK_NUM(look, ZOOM) != MUX_FULL_SIZE || LOOK_NUM(look, TURN) || (item->tilt && mux_is_tilted(item));
}

mux_rect_t screen_reach(const mux_item_t *item) {
    const mux_rect_t plain = area_grown(&item->rect, extent((mux_item_t *) item));
    const look_t *look = look_of(item, MUX_BODY);
    const mux_px_t zoom = LOOK_NUM(look, ZOOM), angle = LOOK_NUM(look, TURN);
    if ((zoom == MUX_FULL_SIZE && !angle) || (item->tilt && mux_is_tilted(item))) return plain;

    const mux_xy_t pivot = transform_pivot(item);
    const float turn = (float) angle * (float) M_PI / 1800.0f, scale = (float) zoom / MUX_FULL_SIZE;
    const float across = cosf(turn) * scale, down = sinf(turn) * scale;
    float x1 = 1e9f, y1 = 1e9f, x2 = -1e9f, y2 = -1e9f;
    for (int i = 0; i < 4; i++) {
        const float x = (float) ((i & 1 ? plain.right + 2 : plain.left - 1) - pivot.x);
        const float y = (float) ((i & 2 ? plain.bottom + 2 : plain.top - 1) - pivot.y);
        const float at_x = x * across - y * down, at_y = x * down + y * across;
        x1 = MUX_MIN(x1, at_x);
        x2 = MUX_MAX(x2, at_x);
        y1 = MUX_MIN(y1, at_y);
        y2 = MUX_MAX(y2, at_y);
    }
    return (mux_rect_t) {pivot.x + (mux_px_t) floorf(x1), pivot.y + (mux_px_t) floorf(y1),
                         pivot.x + (mux_px_t) ceilf(x2), pivot.y + (mux_px_t) ceilf(y2)};
}

static void invalidate_from(const mux_item_t *item, mux_rect_t area) {
    for (const mux_item_t *up = item->parent; up; up = up->parent) {
        if (up->traits & MUX_HIDDEN) return;
        if (!(up->traits & MUX_SPILLS) && !area_meet(&area, &area, &up->rect)) return;
        if (transformed(up)) area = screen_reach(up);
        item = up;
    }
    if (item == current || item == top_layer || item == system_layer) screen_invalidate(&area);
}

void screen_moved(mux_item_t *item) {
    if (gpu_display && item->drawn.left <= item->drawn.right && !(item->traits & MUX_HIDDEN))
        invalidate_from(item, item->drawn);
}

void mux_repaint(const mux_item_t *item) {
    if (!gpu_display || (item->traits & MUX_HIDDEN) || item->deleting) return;
    invalidate_from(item, screen_reach(item));
}

void screen_forget(const mux_item_t *root) {
    if (root == current) current = NULL;
    if (root == top_layer) top_layer = NULL;
    if (root == system_layer) system_layer = NULL;
}

void mux_show_screen(mux_item_t *screen) {
    current = screen;
    screen_invalidate(&screen->rect);
}

static void join_dirty(void) {
    for (int a = 0; a < dirty_count; a++) {
        for (int b = 0; b < dirty_count; b++) {
            if (a == b) continue;
            const mux_rect_t both = {
                MUX_MIN(dirty[a].left, dirty[b].left), MUX_MIN(dirty[a].top, dirty[b].top),
                MUX_MAX(dirty[a].right, dirty[b].right), MUX_MAX(dirty[a].bottom, dirty[b].bottom)
            };
            const int64_t apart = area_pixels(&dirty[a]) + area_pixels(&dirty[b]);
            if (!area_touches(&dirty[a], &dirty[b]) && area_pixels(&both) * 8 > apart * 9) continue;
            dirty[a] = both;
            dirty[b] = dirty[--dirty_count];
            a = -1;
            break;
        }
    }
}

static void refresh(mux_timer_t *timer) {
    if (painting) return;
    mux_item_t *screens[] = {current, top_layer, system_layer};
    for (int i = 0; i < 3; i++)
        if (screens[i]) layout_run(screens[i]);
    if (timer) mux_timer_hold(timer);
    if (!dirty_count) return;

    join_dirty();
    painting = true;
    gpu_begin();
    for (int i = 0; i < dirty_count; i++) {
        mux_painter_t painter;
        gpu_canvas(&painter, &dirty[i]);
        gpu_clear(&painter, &dirty[i]);
    }
    for (int i = 0; i < dirty_count; i++) {
        mux_painter_t painter;
        gpu_canvas(&painter, &dirty[i]);
        for (int k = 0; k < 3; k++)
            if (screens[k]) paint_item(&painter, screens[k], MUX_ALPHA_FULL);
    }
    gpu_end();
    image_sweep();
    dirty_count = 0;
    painting = false;
    if (gpu_display->present) gpu_display->present();
}

void mux_draw_now(void) {
    motion_tick();
    refresh(NULL);
}

void mux_start(void) {
    motion_init();
}

void mux_display_open(const mux_display_t *display) {
    gpu_open(display);
    refresh_timer = mux_timer_new(REFRESH_MS, refresh, NULL);
    current = mux_box_new(NULL);
    top_layer = mux_box_new(NULL);
    system_layer = mux_box_new(NULL);
    screen_invalidate(&current->rect);
}
