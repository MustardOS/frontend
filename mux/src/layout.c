#include "core.h"

#define UNSET           (-1)
#define SCROLL_TIME_MIN 200
#define SCROLL_TIME_MAX 400
#define SCROLLBAR_MIN   8
#define MAX_PASSES      8

#define OUT_OF_FLOW (MUX_HIDDEN | MUX_LOOSE | MUX_FLOATS)

typedef struct {
    mux_px_t left, top, right, bottom;
} frame_t;

typedef struct {
    mux_px_t w, h;
    bool fit_w, fit_h, settled;
} room_t;

typedef struct {
    mux_item_t *item;
    mux_px_t main, cross, at;
    uint8_t grow;
} flow_entry_t;

static mux_item_t *announced[32];
static uint32_t announced_count;
static bool running;

static frame_t frame_of(const look_t *look) {
    const mux_px_t border = LOOK_NUM(look, BORDER_WIDTH);
    return (frame_t) {LOOK_NUM(look, PADDING_LEFT) + border, LOOK_NUM(look, PADDING_TOP) + border,
                      LOOK_NUM(look, PADDING_RIGHT) + border, LOOK_NUM(look, PADDING_BOTTOM) + border};
}

mux_rect_t layout_content(const mux_item_t *item) {
    const frame_t frame = frame_of(look_of(item, MUX_BODY));
    return (mux_rect_t) {item->rect.left + frame.left, item->rect.top + frame.top, item->rect.right - frame.right,
                         item->rect.bottom - frame.bottom};
}

static mux_px_t pixels(const mux_px_t value, const mux_px_t room) {
    return MUX_IS_PERCENT(value) ? (value - MUX_PERCENT_BASE) * room / 100 : value;
}

void layout_dirty(mux_item_t *item) {
    item->layout_dirty = true;
    screen_wake();
    for (mux_item_t *parent = item->parent; parent && !parent->child_dirty; parent = parent->parent)
        parent->child_dirty = true;
}

void layout_shift(mux_item_t *item, const mux_px_t dx, const mux_px_t dy) {
    item->rect = area_moved(&item->rect, dx, dy);
    for (uint32_t i = 0; i < item->child_count; i++)
        layout_shift(item->children[i], dx, dy);
}

static void move_to(mux_item_t *item, const mux_px_t x, const mux_px_t y) {
    const mux_px_t dx = x - item->rect.left, dy = y - item->rect.top;
    if (!dx && !dy) return;
    mux_repaint(item);
    layout_shift(item, dx, dy);
    mux_repaint(item);
}

static void put(mux_item_t *item, const mux_px_t x, const mux_px_t y) {
    const mux_item_t *parent = item->parent;
    const mux_rect_t inside = layout_content(parent);
    const look_t *look = look_of(item, MUX_BODY);
    const bool floating = item->traits & MUX_FLOATS;
    const mux_px_t shift_x = pixels(LOOK_NUM(look, SHIFT_X), mux_rect_width(&item->rect));
    const mux_px_t shift_y = pixels(LOOK_NUM(look, SHIFT_Y), mux_rect_height(&item->rect));
    move_to(
        item, inside.left + x + shift_x + (floating ? 0 : parent->scroll.x),
        inside.top + y + shift_y + (floating ? 0 : parent->scroll.y)
    );
}

static void arrange(mux_item_t *item, mux_xy_t room, mux_xy_t given);

static bool needs_arranging(const mux_item_t *item, const mux_xy_t room, const mux_xy_t given) {
    if (item->layout_dirty || item->child_dirty || given.x != item->given.x || given.y != item->given.y) return true;
    if (room.x == item->room.x && room.y == item->room.y) return false;
    const look_t *look = look_of(item, MUX_BODY);
    return MUX_IS_PERCENT(LOOK_NUM(look, WIDTH)) || MUX_IS_PERCENT(LOOK_NUM(look, HEIGHT))
           || MUX_IS_PERCENT(LOOK_NUM(look, MIN_WIDTH)) || MUX_IS_PERCENT(LOOK_NUM(look, MAX_WIDTH));
}

static void size_child(mux_item_t *child, const room_t *room, const mux_px_t w, const mux_px_t h) {
    const mux_xy_t space = {room->fit_w ? UNSET : room->w, room->fit_h ? UNSET : room->h};
    const mux_xy_t given = {w, h};
    const bool changed = needs_arranging(child, space, given);
    child->room = space;
    child->given = given;
    if (changed) arrange(child, space, given);
}

bool layout_hugs(const mux_item_t *item) {
    return item->given.x == UNSET && LOOK_NUM(look_of(item, MUX_BODY), WIDTH) == MUX_HUG;
}

static int across(const mux_anchor_t align) {
    switch (align) {
        case MUX_AT_TOP:
        case MUX_AT_BOTTOM:
        case MUX_AT_CENTRE:
            return 1;
        case MUX_AT_TOP_RIGHT:
        case MUX_AT_BOTTOM_RIGHT:
        case MUX_AT_RIGHT:
            return 2;
        default:
            return 0;
    }
}

static int down(const mux_anchor_t align) {
    switch (align) {
        case MUX_AT_LEFT:
        case MUX_AT_RIGHT:
        case MUX_AT_CENTRE:
            return 1;
        case MUX_AT_BOTTOM_LEFT:
        case MUX_AT_BOTTOM:
        case MUX_AT_BOTTOM_RIGHT:
            return 2;
        default:
            return 0;
    }
}

static mux_px_t offset(const int side, const mux_px_t room, const mux_px_t size) {
    return side == 0 ? 0 : side == 1 ? room / 2 - size / 2 : room - size;
}

static void place_freely(mux_item_t *child, const room_t *room, mux_xy_t *used) {
    size_child(child, room, UNSET, UNSET);
    const look_t *look = look_of(child, MUX_BODY);
    const mux_anchor_t align = (mux_anchor_t) LOOK_NUM(look, ANCHOR);
    const mux_px_t w = mux_rect_width(&child->rect), h = mux_rect_height(&child->rect);
    const bool open_w = room->fit_w && !room->settled, open_h = room->fit_h && !room->settled;
    const mux_px_t x = pixels(LOOK_NUM(look, X), open_w ? 0 : room->w);
    const mux_px_t y = pixels(LOOK_NUM(look, Y), open_h ? 0 : room->h);
    const int side_x = across(align), side_y = down(align);
    put(child, x + offset(side_x, open_w ? w : room->w, w), y + offset(side_y, open_h ? h : room->h, h));

    if (child->traits & (MUX_HIDDEN | MUX_FLOATS)) return;
    if (!side_x)
        used->x = MUX_MAX(used->x, x + w + LOOK_NUM(look, SHIFT_X));
    else if (!y)
        used->x = MUX_MAX(used->x, w);
    if (!side_y)
        used->y = MUX_MAX(used->y, y + h + LOOK_NUM(look, SHIFT_Y));
    else if (!y)
        used->y = MUX_MAX(used->y, h);
}

static void spread(mux_pack_t place, const mux_px_t spare, const int count, mux_px_t *start, mux_px_t *gap) {
    if (count < 2 && place >= MUX_PACK_EVENLY) place = MUX_PACK_CENTRE;
    switch (place) {
        case MUX_PACK_CENTRE:
            *start += spare / 2;
            break;
        case MUX_PACK_END:
            *start += spare;
            break;
        case MUX_PACK_BETWEEN:
            *gap = spare / (count - 1);
            break;
        case MUX_PACK_AROUND:
            *gap += spare / count;
            *start += *gap / 2;
            break;
        case MUX_PACK_EVENLY:
            *gap = spare / (count + 1);
            *start += *gap;
            break;
        default:
            break;
    }
}

static mux_px_t
fill_track(flow_entry_t *entries, const int count, const room_t *room, const bool row, const mux_px_t gap) {
    mux_px_t spare = (row ? room->w : room->h) - gap * (count - 1), cross = 0;
    uint32_t shares = 0;
    for (int i = 0; i < count; i++) {
        shares += entries[i].grow;
        if (!entries[i].grow) spare -= entries[i].main;
    }
    const bool grows = shares;

    mux_px_t used = gap * (count - 1);
    for (int i = 0; i < count; i++) {
        flow_entry_t *entry = &entries[i];
        if (entry->grow) {
            const mux_px_t part = MUX_MAX(0, spare / (mux_px_t) shares * entry->grow);
            spare -= part;
            shares -= entry->grow;
            size_child(entry->item, room, row ? part : UNSET, row ? UNSET : part);
            const mux_rect_t *box = &entry->item->rect;
            entry->main = row ? mux_rect_width(box) : mux_rect_height(box);
            entry->cross = row ? mux_rect_height(box) : mux_rect_width(box);
        }
        used += entry->main;
        cross = MUX_MAX(cross, entry->cross);
    }
    entries[0].at = grows ? (row ? room->w : room->h) : used;
    return cross;
}

static void place_flow(mux_item_t *item, const look_t *look, const room_t *room, mux_xy_t *used) {
    const mux_flow_t flow = (mux_flow_t) LOOK_NUM(look, FLOW);
    const bool row = !(flow & MUX_FLOW_DOWN), wraps = flow & MUX_FLOW_ACROSS_WRAP;
    const mux_px_t entry_gap = row ? LOOK_NUM(look, COLUMN_GAP) : LOOK_NUM(look, ROW_GAP);
    const mux_px_t track_gap = row ? LOOK_NUM(look, ROW_GAP) : LOOK_NUM(look, COLUMN_GAP);
    const bool fit_main = row ? room->fit_w : room->fit_h, fit_cross = row ? room->fit_h : room->fit_w;
    const mux_px_t main_room = row ? room->w : room->h, cross_room = row ? room->h : room->w;

    flow_entry_t *entries = malloc((item->child_count + 1u) * sizeof(*entries));
    int count = 0;
    for (uint32_t i = 0; i < item->child_count; i++) {
        mux_item_t *child = item->children[i];
        if (child->traits & OUT_OF_FLOW) {
            place_freely(child, room, used);
            continue;
        }
        flow_entry_t *entry = &entries[count++];
        entry->item = child;
        entry->grow = fit_main ? 0 : (uint8_t) LOOK_NUM(look_of(child, MUX_BODY), GROW);
        if (!entry->grow) size_child(child, room, UNSET, UNSET);
        const mux_px_t w = mux_rect_width(&child->rect), h = mux_rect_height(&child->rect);
        entry->main = entry->grow ? 0 : row ? w : h;
        entry->cross = row ? h : w;
    }

    struct {
        int first, count;
        mux_px_t cross;
    } *tracks = malloc((size_t) (count + 1) * sizeof(*tracks));
    int track_count = 0;
    mux_px_t cross_total = 0, main_total = 0;

    for (int at = 0; at < count;) {
        int end = at;
        mux_px_t length = 0;
        while (end < count) {
            if (end > at && wraps && !fit_main && length + entries[end].main > main_room) break;
            length += entries[end++].main + entry_gap;
        }
        const mux_px_t cross = fill_track(&entries[at], end - at, room, row, entry_gap);
        tracks[track_count].first = at;
        tracks[track_count].count = end - at;
        tracks[track_count++].cross = cross;
        cross_total += cross;
        main_total = MUX_MAX(main_total, entries[at].at);
        at = end;
    }

    mux_px_t cross_at = 0, between = 0;
    cross_total += track_gap * MUX_MAX(0, track_count - 1);
    if ((!fit_cross || room->settled) && track_count) {
        const mux_pack_t place = (mux_pack_t) LOOK_NUM(look, PACK_LINES);
        spread(place, cross_room - cross_total, track_count, &cross_at, &between);
    }

    for (int t = 0; t < track_count; t++) {
        flow_entry_t *first = &entries[tracks[t].first];
        mux_px_t main_at = 0, extra = 0;
        if (!fit_main || room->settled) {
            const mux_pack_t place = (mux_pack_t) LOOK_NUM(look, PACK_ALONG);
            spread(place, main_room - first->at, tracks[t].count, &main_at, &extra);
        }
        const mux_pack_t cross_place = (mux_pack_t) LOOK_NUM(look, PACK_ACROSS);
        for (int i = 0; i < tracks[t].count; i++) {
            const flow_entry_t *entry = &first[i];
            const mux_px_t spare = tracks[t].cross - entry->cross;
            const mux_px_t side = cross_place == MUX_PACK_CENTRE ? (spare + (tracks[t].cross & 1)) / 2
                                  : cross_place == MUX_PACK_END  ? spare
                                                                 : 0;
            put(entry->item, row ? main_at : cross_at + side, row ? cross_at + side : main_at);
            main_at += entry->main + entry_gap + extra;
        }
        cross_at += tracks[t].cross + track_gap + between;
    }

    used->x = MUX_MAX(used->x, row ? main_total : cross_total);
    used->y = MUX_MAX(used->y, row ? cross_total : main_total);
    free(tracks);
    free(entries);
}

static uint32_t track_count_of(const mux_px_t *tracks) {
    uint32_t count = 0;
    while (tracks && tracks[count] != MUX_GRID_END)
        count++;
    return count;
}

static mux_px_t *grid_tracks(
    const mux_item_t *item, const mux_px_t *wanted, const uint32_t count, const mux_px_t gap, const bool columns,
    mux_px_t **starts, mux_px_t *total
) {
    mux_px_t *sizes = calloc(count * 2u + 1u, sizeof(*sizes));
    *starts = sizes + count;
    mux_px_t at = 0;
    for (uint32_t track = 0; track < count; track++) {
        mux_px_t size = wanted[track];
        if (size == MUX_GRID_HUG) {
            size = 0;
            for (uint32_t i = 0; i < item->child_count; i++) {
                const mux_item_t *child = item->children[i];
                if (child->traits & OUT_OF_FLOW) continue;
                const look_t *look = look_of(child, MUX_BODY);
                const uint32_t cell = (uint32_t) (columns ? LOOK_NUM(look, CELL_COLUMN) : LOOK_NUM(look, CELL_ROW));
                const mux_px_t span = columns ? LOOK_NUM(look, CELL_COLUMNS) : LOOK_NUM(look, CELL_ROWS);
                if (cell != track || span != 1) continue;
                const mux_rect_t *box = &child->rect;
                size = MUX_MAX(size, columns ? mux_rect_width(box) : mux_rect_height(box));
            }
        }
        sizes[track] = size;
        (*starts)[track] = at;
        at += size + gap;
    }
    *total = count ? at - gap : 0;
    return sizes;
}

static mux_px_t cell_offset(const mux_cell_side_t align, const mux_px_t spare) {
    return align == MUX_CELL_CENTRE ? spare / 2 : align == MUX_CELL_END ? spare : 0;
}

static void place_grid(mux_item_t *item, const look_t *look, const room_t *room, mux_xy_t *used) {
    const mux_px_t *columns = LOOK_PTR(look, GRID_COLUMNS), *rows = LOOK_PTR(look, GRID_ROWS);
    const mux_px_t column_gap = LOOK_NUM(look, COLUMN_GAP), row_gap = LOOK_NUM(look, ROW_GAP);
    const uint32_t column_count = track_count_of(columns), row_count = track_count_of(rows);

    for (uint32_t i = 0; i < item->child_count; i++) {
        mux_item_t *child = item->children[i];
        mux_xy_t ignored = {0, 0};
        if (child->traits & OUT_OF_FLOW)
            place_freely(child, room, &ignored);
        else
            size_child(child, room, UNSET, UNSET);
    }
    if (!column_count || !row_count) return;

    mux_px_t *x, *y, total_w, total_h;
    mux_px_t *widths = grid_tracks(item, columns, column_count, column_gap, true, &x, &total_w);
    mux_px_t *heights = grid_tracks(item, rows, row_count, row_gap, false, &y, &total_h);

    for (uint32_t i = 0; i < item->child_count; i++) {
        mux_item_t *child = item->children[i];
        if (child->traits & OUT_OF_FLOW) continue;
        const look_t *cell = look_of(child, MUX_BODY);
        const uint32_t column = (uint32_t) LOOK_NUM(cell, CELL_COLUMN);
        const uint32_t row = (uint32_t) LOOK_NUM(cell, CELL_ROW);
        const uint32_t column_span = (uint32_t) LOOK_NUM(cell, CELL_COLUMNS);
        const uint32_t row_span = (uint32_t) LOOK_NUM(cell, CELL_ROWS);
        if (!column_span || !row_span || column + column_span > column_count || row + row_span > row_count) continue;

        const uint32_t last_column = column + column_span - 1, last_row = row + row_span - 1;
        const mux_px_t w = x[last_column] + widths[last_column] - x[column];
        const mux_px_t h = y[last_row] + heights[last_row] - y[row];
        const mux_cell_side_t place_x = (mux_cell_side_t) LOOK_NUM(cell, CELL_SIDE_X);
        const mux_cell_side_t place_y = (mux_cell_side_t) LOOK_NUM(cell, CELL_SIDE_Y);
        const bool stretch_w = place_x == MUX_CELL_STRETCH, stretch_h = place_y == MUX_CELL_STRETCH;
        if (stretch_w || stretch_h) size_child(child, room, stretch_w ? w : UNSET, stretch_h ? h : UNSET);
        put(child, x[column] + cell_offset(place_x, w - mux_rect_width(&child->rect)),
            y[row] + cell_offset(place_y, h - mux_rect_height(&child->rect)));
    }

    used->x = MUX_MAX(used->x, total_w);
    used->y = MUX_MAX(used->y, total_h);
    free(widths);
    free(heights);
}

static void place_children(mux_item_t *item, const look_t *look, const room_t *room, mux_xy_t *used) {
    switch (LOOK_NUM(look, LAYOUT)) {
        case MUX_AS_FLOW:
            place_flow(item, look, room, used);
            break;
        case MUX_AS_GRID:
            place_grid(item, look, room, used);
            break;
        default:
            for (uint32_t i = 0; i < item->child_count; i++)
                place_freely(item->children[i], room, used);
            break;
    }
}

static void resize(mux_item_t *item, const mux_px_t w, const mux_px_t h) {
    if (mux_rect_width(&item->rect) == w && mux_rect_height(&item->rect) == h) return;
    mux_repaint(item);
    item->rect.right = item->rect.left + w - 1;
    item->rect.bottom = item->rect.top + h - 1;
    item->overhang_dirty = true;
    mux_repaint(item);
}

static mux_px_t limited(const look_t *look, const mux_px_t w, const mux_px_t room) {
    const mux_px_t low = pixels(LOOK_NUM(look, MIN_WIDTH), room), high = pixels(LOOK_NUM(look, MAX_WIDTH), room);
    return MUX_MAX(low, MUX_MIN(w, high));
}

static void keep_scroll(mux_item_t *item) {
    if (item->snap_y != MUX_SNAP_NONE || (!item->scroll.x && !item->scroll.y)) return;
    const mux_px_t below = mux_get_hidden_below(item), above = -item->scroll.y;
    if (below < 0 && above > 0) mux_scroll_by(item, 0, MUX_MIN(above, -below), MUX_JUMP);
}

static void arrange(mux_item_t *item, const mux_xy_t room, const mux_xy_t given) {
    const bool own_change = item->layout_dirty;
    item->layout_dirty = false;
    item->child_dirty = false;

    const look_t *look = look_of(item, MUX_BODY);
    const frame_t frame = frame_of(look);
    const mux_px_t frame_w = frame.left + frame.right, frame_h = frame.top + frame.bottom;
    const mux_px_t want_w = LOOK_NUM(look, WIDTH), want_h = LOOK_NUM(look, HEIGHT);
    const bool fit_w = given.x == UNSET && want_w == MUX_HUG;
    const bool fit_h = given.y == UNSET && want_h == MUX_HUG;
    const mux_px_t limit_room = MUX_MAX(0, room.x);

    mux_px_t w = given.x != UNSET                            ? given.x
                 : fit_w                                     ? frame_w
                 : MUX_IS_PERCENT(want_w) && room.x == UNSET ? frame_w
                                                             : pixels(want_w, room.x);
    mux_px_t h = given.y != UNSET                            ? given.y
                 : fit_h                                     ? frame_h
                 : MUX_IS_PERCENT(want_h) && room.y == UNSET ? frame_h
                                                             : pixels(want_h, room.y);
    if (!fit_w) w = limited(look, w, limit_room);

    mux_xy_t used = {0, 0};
    const mux_kind_t *type = item->kind;
    while (type && !type->measure)
        type = type->base;
    if (type && (fit_w || fit_h)) {
        const mux_px_t widest = pixels(LOOK_NUM(look, MAX_WIDTH), limit_room);
        type->measure(item, fit_w ? (widest == MUX_PX_MAX ? widest : widest - frame_w) : w - frame_w, &used);
    }

    if (!fit_w && !fit_h) resize(item, w, h);
    if (item->child_count) {
        const room_t inside = {w - frame_w, h - frame_h, fit_w, fit_h, false};
        place_children(item, look, &inside, &used);
    }

    if (fit_w) w = limited(look, used.x + frame_w, limit_room);
    if (fit_h) h = used.y + frame_h;
    if (fit_w || fit_h) {
        resize(item, w, h);
        if (item->child_count) {
            const room_t inside = {w - frame_w, h - frame_h, fit_w, fit_h, true};
            mux_xy_t again = {0, 0};
            place_children(item, look, &inside, &again);
        }
    }

    keep_scroll(item);
    for (type = item->kind; type; type = type->base)
        if (type->arranged) {
            type->arranged(item);
            break;
        }
    if (own_change) mux_repaint(item);
    if (LOOK_NUM(look, LAYOUT) && item->listeners && announced_count < sizeof(announced) / sizeof(announced[0]))
        announced[announced_count++] = item;
}

void layout_run(mux_item_t *screen) {
    if (running || (!screen->layout_dirty && !screen->child_dirty)) return;
    running = true;
    for (int pass = 0; pass < MAX_PASSES && (screen->layout_dirty || screen->child_dirty); pass++) {
        announced_count = 0;
        const mux_xy_t whole = {mux_screen_width(), mux_screen_height()};
        arrange(screen, whole, whole);
        const uint32_t count = announced_count;
        mux_item_t *told[sizeof(announced) / sizeof(announced[0])];
        memcpy(told, announced, sizeof(told));
        for (uint32_t i = 0; i < count; i++)
            if (mux_exists(told[i])) mux_send(told[i], MUX_ON_LAYOUT, NULL);
    }
    running = false;
}

void mux_layout_now(const mux_item_t *item) {
    layout_run(mux_get_root(item));
}

void mux_layout_later(mux_item_t *item) {
    layout_dirty(item);
}

void mux_set_x(mux_item_t *item, const mux_px_t x) {
    mux_look_x(item, x, MUX_BODY);
}

void mux_set_y(mux_item_t *item, const mux_px_t y) {
    mux_look_y(item, y, MUX_BODY);
}

void mux_set_position(mux_item_t *item, const mux_px_t x, const mux_px_t y) {
    mux_set_x(item, x);
    mux_set_y(item, y);
}

void mux_set_width(mux_item_t *item, const mux_px_t w) {
    mux_look_width(item, w, MUX_BODY);
}

void mux_set_height(mux_item_t *item, const mux_px_t h) {
    mux_look_height(item, h, MUX_BODY);
}

void mux_set_size(mux_item_t *item, const mux_px_t w, const mux_px_t h) {
    mux_set_width(item, w);
    mux_set_height(item, h);
}

void mux_set_anchor(mux_item_t *item, const mux_anchor_t align) {
    mux_look_anchor(item, align, MUX_BODY);
}

void mux_place(mux_item_t *item, const mux_anchor_t align, const mux_px_t x, const mux_px_t y) {
    mux_set_anchor(item, align);
    mux_set_position(item, x, y);
}

void mux_place_by(
    mux_item_t *item, const mux_item_t *base, const mux_anchor_t align, const mux_px_t x, const mux_px_t y
) {
    mux_layout_now(item);
    if (!base) base = item->parent;
    if (!base || !item->parent) return;

    const mux_rect_t inside = base == item->parent ? layout_content(base) : base->rect;
    const mux_rect_t origin = layout_content(item->parent);
    const mux_px_t w = mux_rect_width(&item->rect), h = mux_rect_height(&item->rect);
    const mux_px_t room_w = mux_rect_width(&inside), room_h = mux_rect_height(&inside);

    mux_xy_t at;
    if (align == MUX_AT_ABOVE_RIGHT)
        at = (mux_xy_t) {room_w - w, -h};
    else
        at = (mux_xy_t) {offset(across(align), room_w, w), offset(down(align), room_h, h)};
    mux_set_anchor(item, MUX_AT_TOP_LEFT);
    mux_set_position(
        item, inside.left - origin.left - item->parent->scroll.x + at.x + x,
        inside.top - origin.top - item->parent->scroll.y + at.y + y
    );
}

void mux_set_layout(mux_item_t *item, const mux_layout_t layout) {
    mux_look_layout(item, layout, MUX_BODY);
}

void mux_set_flow(mux_item_t *item, const mux_flow_t flow) {
    mux_look_flow(item, flow, MUX_BODY);
    mux_set_layout(item, MUX_AS_FLOW);
}

void mux_set_pack(mux_item_t *item, const mux_pack_t main, const mux_pack_t cross, const mux_pack_t tracks) {
    mux_look_pack_along(item, main, MUX_BODY);
    mux_look_pack_across(item, cross, MUX_BODY);
    mux_look_pack_lines(item, tracks, MUX_BODY);
}

void mux_set_grow(mux_item_t *item, const uint8_t grow) {
    mux_look_grow(item, grow, MUX_BODY);
}

void mux_set_cell(
    mux_item_t *item, const mux_cell_side_t column_align, const uint8_t column, const uint8_t column_span,
    const mux_cell_side_t row_align, const uint8_t row, const uint8_t row_span
) {
    mux_look_cell_side_x(item, column_align, MUX_BODY);
    mux_look_cell_column(item, column, MUX_BODY);
    mux_look_cell_columns(item, column_span, MUX_BODY);
    mux_look_cell_side_y(item, row_align, MUX_BODY);
    mux_look_cell_row(item, row, MUX_BODY);
    mux_look_cell_rows(item, row_span, MUX_BODY);
}

void mux_get_rect(const mux_item_t *item, mux_rect_t *rect) {
    *rect = item->rect;
}

mux_px_t mux_get_x(const mux_item_t *item) {
    if (!item->parent) return item->rect.left;
    return item->rect.left - layout_content(item->parent).left - item->parent->scroll.x;
}

mux_px_t mux_get_y(const mux_item_t *item) {
    if (!item->parent) return item->rect.top;
    return item->rect.top - layout_content(item->parent).top - item->parent->scroll.y;
}

mux_px_t mux_get_width(const mux_item_t *item) {
    return mux_rect_width(&item->rect);
}

mux_px_t mux_get_height(const mux_item_t *item) {
    return mux_rect_height(&item->rect);
}

mux_px_t mux_get_inner_width(const mux_item_t *item) {
    const mux_rect_t inside = layout_content(item);
    return mux_rect_width(&inside);
}

mux_px_t mux_get_inner_height(const mux_item_t *item) {
    const mux_rect_t inside = layout_content(item);
    return mux_rect_height(&inside);
}

static void natural_size(const mux_item_t *item, mux_xy_t *size) {
    *size = (mux_xy_t) {0, 0};
    const mux_rect_t inside = layout_content(item);
    for (const mux_kind_t *type = item->kind; type; type = type->base) {
        if (!type->measure) continue;
        type->measure((mux_item_t *) item, mux_rect_width(&inside), size);
        return;
    }
}

mux_px_t scroll_extent_x(const mux_item_t *item) {
    mux_xy_t size;
    natural_size(item, &size);
    const mux_rect_t inside = layout_content(item);
    mux_px_t past = size.x - mux_rect_width(&inside);
    for (uint32_t i = 0; i < item->child_count; i++) {
        const mux_item_t *child = item->children[i];
        if (child->traits & (MUX_HIDDEN | MUX_FLOATS)) continue;
        past = MUX_MAX(past, child->rect.right - inside.right);
    }
    return past;
}

mux_px_t scroll_extent_y(const mux_item_t *item) {
    mux_xy_t size;
    natural_size(item, &size);
    const mux_rect_t inside = layout_content(item);
    mux_px_t past = size.y - mux_rect_height(&inside) + item->scroll.y;
    bool any = size.y > 0;
    for (uint32_t i = 0; i < item->child_count; i++) {
        const mux_item_t *child = item->children[i];
        if (child->traits & (MUX_HIDDEN | MUX_FLOATS)) continue;
        const mux_px_t reach = child->rect.bottom - inside.bottom;
        past = any ? MUX_MAX(past, reach) : reach;
        any = true;
    }
    return past;
}

mux_px_t mux_get_scrolled_x(const mux_item_t *item) {
    return -item->scroll.x;
}

mux_px_t mux_get_scrolled_y(const mux_item_t *item) {
    return -item->scroll.y;
}

mux_px_t mux_get_hidden_above(const mux_item_t *item) {
    return -item->scroll.y;
}

mux_px_t mux_get_hidden_below(const mux_item_t *item) {
    return scroll_extent_y(item);
}

void mux_set_scrollbar(mux_item_t *item, const mux_scrollbar_t mode) {
    if (item->scrollbar_mode == mode) return;
    item->scrollbar_mode = (uint8_t) mode;
    mux_repaint(item);
}

void mux_set_scroll_axis(mux_item_t *item, const mux_axis_t dir) {
    item->scroll_dir = (uint8_t) dir;
}

void mux_set_snap(mux_item_t *item, const mux_snap_t snap) {
    item->snap_y = (uint8_t) snap;
}

static bool scroll_now(mux_item_t *item, const mux_px_t dx, const mux_px_t dy) {
    if (!dx && !dy) return true;
    item->scroll.x += dx;
    item->scroll.y += dy;
    for (uint32_t i = 0; i < item->child_count; i++)
        if (!(item->children[i]->traits & MUX_FLOATS)) layout_shift(item->children[i], dx, dy);
    if (mux_send(item, MUX_ON_SCROLL, NULL) != true) return false;
    mux_repaint(item);
    return true;
}

static void scroll_step_x(void *var, const int32_t x) {
    scroll_now(var, x - ((mux_item_t *) var)->scroll.x, 0);
}

static void scroll_step_y(void *var, const int32_t y) {
    scroll_now(var, 0, y - ((mux_item_t *) var)->scroll.y);
}

static void scroll_over(mux_motion_t *motion) {
    mux_send(motion->target, MUX_ON_SCROLL_STOP, NULL);
}

static void scroll_animated(
    mux_item_t *item, const mux_motion_fn step, const mux_px_t from, const mux_px_t by, const mux_px_t length
) {
    const uint32_t time = motion_time((uint32_t) length / 2, by);
    mux_motion_start(&(mux_motion_t) {.target = item,
                                      .apply = step,
                                      .from = from,
                                      .to = from + by,
                                      .time = MUX_LIMIT(time, SCROLL_TIME_MIN, SCROLL_TIME_MAX),
                                      .curve = mux_curve_out,
                                      .done = scroll_over});
}

void mux_scroll_by(mux_item_t *item, const mux_px_t x, const mux_px_t y, const mux_pace_t motion) {
    if (!x && !y) return;
    if (motion == MUX_GLIDE) {
        if (x) scroll_animated(item, scroll_step_x, item->scroll.x, x, mux_screen_width());
        if (y) scroll_animated(item, scroll_step_y, item->scroll.y, y, mux_screen_height());
        return;
    }
    mux_motion_stop(item, scroll_step_x);
    mux_motion_stop(item, scroll_step_y);
    if (scroll_now(item, x, y)) mux_send(item, MUX_ON_SCROLL_STOP, NULL);
}

static mux_px_t bounded(const mux_px_t now, const mux_px_t wanted, const mux_px_t most) {
    return MUX_LIMIT(wanted, -MUX_MAX(0, most), 0) - now;
}

void mux_scroll_to(mux_item_t *item, const mux_px_t x, const mux_px_t y, const mux_pace_t motion) {
    mux_layout_now(item);
    const mux_px_t dx = bounded(item->scroll.x, -x, scroll_extent_x(item) - item->scroll.x);
    const mux_px_t dy = bounded(item->scroll.y, -y, scroll_extent_y(item) - item->scroll.y);
    mux_scroll_by(item, dx, dy, motion);
}

void mux_scroll_to_x(mux_item_t *item, const mux_px_t x, const mux_pace_t motion) {
    mux_motion_stop(item, scroll_step_x);
    mux_layout_now(item);
    mux_scroll_by(item, bounded(item->scroll.x, -x, scroll_extent_x(item) - item->scroll.x), 0, motion);
}

void mux_scroll_to_y(mux_item_t *item, const mux_px_t y, const mux_pace_t motion) {
    mux_motion_stop(item, scroll_step_y);
    mux_layout_now(item);
    mux_scroll_by(item, 0, bounded(item->scroll.y, -y, scroll_extent_y(item) - item->scroll.y), motion);
}

static mux_px_t reveal(
    const mux_px_t low, const mux_px_t high, const mux_px_t inside_low, const mux_px_t inside_high,
    const mux_snap_t snap
) {
    if (snap == MUX_SNAP_START) return inside_low - low;
    if (snap == MUX_SNAP_CENTRE) return inside_low + (inside_high - inside_low + 1) / 2 - (low + (high - low + 1) / 2);
    const mux_px_t before = inside_low - low, after = high - inside_high;
    if (before > 0 && after > 0) return 0;
    return before > 0 ? before : after > 0 ? -after : 0;
}

void mux_scroll_into_view(mux_item_t *item, const mux_pace_t motion) {
    mux_layout_now(item);
    mux_item_t *parent = item->parent;
    if (!parent || !(parent->traits & MUX_SCROLLS)) return;
    mux_motion_stop(parent, scroll_step_x);
    mux_motion_stop(parent, scroll_step_y);

    const mux_rect_t inside = layout_content(parent);
    mux_px_t dx = reveal(item->rect.left, item->rect.right, inside.left, inside.right, MUX_SNAP_NONE);
    mux_px_t dy = reveal(item->rect.top, item->rect.bottom, inside.top, inside.bottom, parent->snap_y);
    if (!(parent->scroll_dir & MUX_HORIZONTAL)) dx = 0;
    if (!(parent->scroll_dir & MUX_VERTICAL)) dy = 0;
    if (dx > 0) dx = MUX_MIN(dx, -parent->scroll.x);
    if (dy > 0) dy = MUX_MIN(dy, -parent->scroll.y);
    mux_scroll_by(parent, dx, dy, motion);
}

void mux_snap_now(mux_item_t *item, const mux_pace_t motion) {
    mux_layout_now(item);
    if (item->snap_y == MUX_SNAP_NONE) return;
    const look_t *look = look_of(item, MUX_BODY);
    const mux_px_t top = item->rect.top + LOOK_NUM(look, PADDING_TOP);
    const mux_px_t bottom = item->rect.bottom - LOOK_NUM(look, PADDING_BOTTOM);
    const bool centred = item->snap_y == MUX_SNAP_CENTRE;
    const mux_px_t goal = centred ? top + (bottom - top + 1) / 2 : top;

    mux_px_t nearest = MUX_PX_MAX;
    for (uint32_t i = 0; i < item->child_count; i++) {
        const mux_item_t *child = item->children[i];
        if (!(child->traits & MUX_SNAPS) || (child->traits & OUT_OF_FLOW)) continue;
        const mux_px_t spot = child->rect.top + (centred ? mux_rect_height(&child->rect) / 2 : 0);
        if (spot < item->rect.top || spot > item->rect.bottom) continue;
        if (abs(goal - spot) < abs(nearest)) nearest = goal - spot;
    }
    if (nearest != MUX_PX_MAX) mux_scroll_by(item, 0, nearest, motion);
}

static mux_rect_t bar_along(
    const mux_px_t low, const mux_px_t high, const mux_px_t before, const mux_px_t after, const mux_px_t start,
    const mux_px_t end
) {
    const mux_px_t length = high - low + 1, track = length - start - end;
    const mux_px_t whole = MUX_MAX(1, length + before + after);
    const mux_px_t size = MUX_LIMIT(track * length / whole, SCROLLBAR_MIN, track);
    const mux_px_t spare = track - size, hidden = before + after;
    const mux_px_t at = low + start + (hidden > 0 ? spare - spare * after / hidden : 0);
    const mux_px_t first = MUX_MAX(at, low + start), last = MUX_MIN(at + size - 1, high - end);
    return (mux_rect_t) {first, first, last, last};
}

bool scroll_bars(const mux_item_t *item, mux_rect_t *vertical, mux_rect_t *horizontal) {
    const mux_rect_t none = {0, 0, -1, -1};
    *vertical = none;
    *horizontal = none;
    if (item->scrollbar_mode == MUX_SCROLLBAR_OFF || !(item->traits & MUX_SCROLLS)) return false;

    const look_t *look = look_of(item, MUX_SCROLLBAR);
    const mux_px_t thickness = LOOK_NUM(look, WIDTH);
    if (thickness <= 0 || thickness == MUX_HUG) return false;
    const bool always = item->scrollbar_mode == MUX_SCROLLBAR_ON;

    const mux_px_t above = -item->scroll.y, below = scroll_extent_y(item);
    const mux_px_t before = -item->scroll.x, after = scroll_extent_x(item);
    const bool down = (item->scroll_dir & MUX_VERTICAL) && (always || above > 0 || below > 0);
    const bool across = (item->scroll_dir & MUX_HORIZONTAL) && (always || before > 0 || after > 0);
    const mux_px_t shared = down && across ? thickness : 0;
    if (down) {
        const mux_rect_t bar = bar_along(
            item->rect.top, item->rect.bottom, above, below, LOOK_NUM(look, PADDING_TOP),
            LOOK_NUM(look, PADDING_BOTTOM) + shared
        );
        const mux_px_t right = item->rect.right - LOOK_NUM(look, PADDING_RIGHT);
        *vertical = (mux_rect_t) {right - thickness + 1, bar.top, right, bar.bottom};
    }
    if (across) {
        const mux_rect_t bar = bar_along(
            item->rect.left, item->rect.right, before, after, LOOK_NUM(look, PADDING_LEFT),
            LOOK_NUM(look, PADDING_RIGHT) + shared
        );
        const mux_px_t bottom = item->rect.bottom - LOOK_NUM(look, PADDING_BOTTOM);
        *horizontal = (mux_rect_t) {bar.left, bottom - thickness + 1, bar.right, bottom};
    }
    return vertical->left <= vertical->right || horizontal->left <= horizontal->right;
}
