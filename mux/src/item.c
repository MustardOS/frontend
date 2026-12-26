#include "core.h"

#define LIVE_START 1024

static struct {
    mux_item_t **slots;
    size_t room, used;
} live;

typedef struct running_signal {
    mux_signal_t signal;
    struct running_signal *outer;
} running_signal_t;

static running_signal_t *innermost;

static size_t live_slot(const mux_item_t *item) {
    return ((uintptr_t) item >> 4) * (size_t) 0x9E3779B97F4A7C15ull & (live.room - 1);
}

static void live_insert(mux_item_t *item) {
    size_t at = live_slot(item);
    while (live.slots[at])
        at = (at + 1) & (live.room - 1);
    live.slots[at] = item;
}

static void live_add(mux_item_t *item) {
    if ((live.used + 1) * 2 > live.room) {
        mux_item_t **old = live.slots;
        const size_t old_room = live.room;
        live.room = old_room ? old_room * 2 : LIVE_START;
        live.slots = calloc(live.room, sizeof(*live.slots));
        for (size_t i = 0; i < old_room; i++)
            if (old[i]) live_insert(old[i]);
        free(old);
    }
    live_insert(item);
    live.used++;
}

static void live_remove(const mux_item_t *item) {
    size_t at = live_slot(item);
    while (live.slots[at] != item) {
        if (!live.slots[at]) return;
        at = (at + 1) & (live.room - 1);
    }
    live.slots[at] = NULL;
    live.used--;

    for (size_t next = (at + 1) & (live.room - 1); live.slots[next]; next = (next + 1) & (live.room - 1)) {
        mux_item_t *moved = live.slots[next];
        live.slots[next] = NULL;
        live_insert(moved);
    }
}

bool mux_exists(const mux_item_t *item) {
    if (!item || !live.room) return 0;
    for (size_t at = live_slot(item); live.slots[at]; at = (at + 1) & (live.room - 1))
        if (live.slots[at] == item) return 1;
    return 0;
}

void item_each(void (*visit)(mux_item_t *item, void *data), void *data) {
    for (size_t i = 0; i < live.room; i++)
        if (live.slots[i]) visit(live.slots[i], data);
}

static void adopt(mux_item_t *parent, mux_item_t *item) {
    if (parent->child_count == parent->child_room) {
        parent->child_room = (uint16_t) (parent->child_room ? parent->child_room * 2 : 4);
        parent->children = realloc(parent->children, parent->child_room * sizeof(*parent->children));
    }
    parent->children[parent->child_count++] = item;
    item->parent = parent;
}

static void disown(mux_item_t *item) {
    mux_item_t *parent = item->parent;
    if (!parent) return;
    const uint32_t at = mux_get_order(item);
    memmove(parent->children + at, parent->children + at + 1, (parent->child_count - at - 1u) * sizeof(mux_item_t *));
    parent->child_count--;
    item->parent = NULL;
}

static void run_create(const mux_kind_t *type, mux_item_t *item) {
    if (type->base) run_create(type->base, item);
    if (type->create) type->create(item);
}

mux_item_t *item_create(const mux_kind_t *type, mux_item_t *parent) {
    mux_item_t *item = calloc(1, type->size);
    if (!item) return NULL;

    item->kind = type;
    item->traits = MUX_SNAPS | MUX_SCROLLS;
    item->scroll_dir = MUX_BOTH_WAYS;
    live_add(item);

    if (parent) {
        adopt(parent, item);
        const mux_rect_t inside = layout_content(parent);
        item->rect = (mux_rect_t) {inside.left, inside.top, inside.left - 1, inside.top - 1};
    } else {
        item->rect = (mux_rect_t) {0, 0, mux_screen_width() - 1, mux_screen_height() - 1};
    }

    run_create(type, item);
    layout_dirty(item);
    return item;
}

mux_item_t *mux_box_new(mux_item_t *parent) {
    return item_create(&mux_box_kind, parent);
}

static void destroy(mux_item_t *item) {
    if (item->deleting) return;
    item->deleting = true;
    mux_send(item, MUX_ON_REMOVE, NULL);
    if (item->focus_list) mux_focus_list_remove(item);

    while (item->child_count)
        destroy(item->children[item->child_count - 1]);

    for (const mux_kind_t *type = item->kind; type; type = type->base)
        if (type->destroy) type->destroy(item);

    motion_forget(item);
    look_fades_forget(item);
    for (running_signal_t *running = innermost; running; running = running->outer)
        if (running->signal.item == item) running->signal.item = NULL;

    while (item->listeners) {
        listener_t *next = item->listeners->next;
        free(item->listeners);
        item->listeners = next;
    }

    screen_forget(item);
    look_release(item);
    disown(item);
    live_remove(item);
    free(item->tilt);
    free(item->children);
    free(item);
}

void mux_remove(mux_item_t *item) {
    if (!mux_exists(item)) return;
    mux_item_t *parent = item->parent;
    mux_repaint(item);
    destroy(item);
    if (parent && !parent->deleting) layout_dirty(parent);
}

void mux_remove_children(mux_item_t *item) {
    if (!item->child_count) return;
    mux_repaint(item);
    while (item->child_count)
        destroy(item->children[0]);
    item->scroll = (mux_xy_t) {0, 0};
    layout_dirty(item);
}

static void delete_later(mux_timer_t *timer) {
    mux_remove(timer->data);
}

void mux_remove_later(mux_item_t *item) {
    mux_timer_set_times(mux_timer_new(0, delete_later, item), 1);
}

bool mux_is_kind(const mux_item_t *item, const mux_kind_t *type) {
    return item && item->kind == type;
}

mux_item_t *mux_get_parent(const mux_item_t *item) {
    return item ? item->parent : NULL;
}

mux_item_t *mux_get_root(const mux_item_t *item) {
    while (item->parent)
        item = item->parent;
    return (mux_item_t *) item;
}

mux_item_t *mux_get_child(const mux_item_t *item, const int32_t index) {
    const int32_t at = index < 0 ? item->child_count + index : index;
    return at >= 0 && at < item->child_count ? item->children[at] : NULL;
}

uint32_t mux_get_child_count(const mux_item_t *item) {
    return item->child_count;
}

uint32_t mux_get_order(const mux_item_t *item) {
    const mux_item_t *parent = item->parent;
    for (uint32_t i = 0; parent && i < parent->child_count; i++)
        if (parent->children[i] == item) return i;
    return 0;
}

void mux_set_parent(mux_item_t *item, mux_item_t *parent) {
    if (!parent || item->parent == parent) return;
    mux_item_t *old = item->parent;
    mux_repaint(item);
    disown(item);
    adopt(parent, item);
    if (old) layout_dirty(old);
    look_stale(item, true, true);
    layout_dirty(item);
    mux_repaint(item);
}

void mux_set_order(mux_item_t *item, const int32_t index) {
    mux_item_t *parent = item->parent;
    if (!parent) return;
    const int32_t from = (int32_t) mux_get_order(item);
    int32_t to = index < 0 ? parent->child_count + index : index;
    to = MUX_LIMIT(to, 0, parent->child_count - 1);
    if (from == to) return;

    if (to > from)
        memmove(parent->children + from, parent->children + from + 1, (size_t) (to - from) * sizeof(mux_item_t *));
    else
        memmove(parent->children + to + 1, parent->children + to, (size_t) (from - to) * sizeof(mux_item_t *));
    parent->children[to] = item;
    layout_dirty(parent);
    mux_repaint(parent);
}

bool item_shown(const mux_item_t *item) {
    for (; item; item = item->parent)
        if (item->traits & MUX_HIDDEN) return false;
    return true;
}

void item_changed(mux_item_t *item, const bool layout, const bool extent) {
    if (extent) {
        screen_moved(item);
        item->overhang_dirty = true;
    }
    mux_repaint(item);
    if (layout) layout_dirty(item);
}

void mux_set_trait(mux_item_t *item, const mux_trait_t traits) {
    const mux_trait_t fresh = traits & ~item->traits;
    if (!fresh) return;
    if (fresh & MUX_HIDDEN) mux_repaint(item);
    item->traits |= traits;
    if (fresh & (MUX_HIDDEN | MUX_LOOSE | MUX_FLOATS)) {
        layout_dirty(item->parent ? item->parent : item);
        layout_dirty(item);
    } else
        mux_repaint(item);
}

void mux_clear_trait(mux_item_t *item, const mux_trait_t traits) {
    const mux_trait_t gone = traits & item->traits;
    if (!gone) return;
    item->traits &= ~traits;
    if (gone & (MUX_HIDDEN | MUX_LOOSE | MUX_FLOATS)) {
        layout_dirty(item->parent ? item->parent : item);
        layout_dirty(item);
    }
    mux_repaint(item);
}

bool mux_has_trait(const mux_item_t *item, const mux_trait_t traits) {
    return (item->traits & traits) == traits;
}

bool mux_has_any_trait(const mux_item_t *item, const mux_trait_t traits) {
    return (item->traits & traits) != 0;
}

void mux_set_state(mux_item_t *item, const mux_status_t state) {
    look_state(item, (uint16_t) (item->state | state));
}

void mux_clear_state(mux_item_t *item, const mux_status_t state) {
    look_state(item, (uint16_t) (item->state & ~state));
}

bool mux_has_state(const mux_item_t *item, const mux_status_t state) {
    return (item->state & state) != 0;
}

void mux_set_tilt(
    mux_item_t *item, const int16_t rotate_x, const int16_t rotate_y, const int16_t depth, const int16_t perspective,
    const mux_alpha_t reflect
) {
    if (!item->tilt) {
        if (!rotate_x && !rotate_y && !depth && !reflect) return;
        item->tilt = calloc(1, sizeof(*item->tilt));
    }

    mux_tilt_t next = {rotate_x, rotate_y, depth, perspective, reflect, item->tilt->anchor};
    if (memcmp(&next, item->tilt, sizeof(next)) == 0) return;
    *item->tilt = next;
    item_changed(item, false, true);
}

void mux_set_tilt_anchor(mux_item_t *item, const int anchor) {
    if (!item->tilt) {
        if (!anchor) return;
        item->tilt = calloc(1, sizeof(*item->tilt));
    }
    const uint8_t next = (uint8_t) (anchor < 0 || anchor > 2 ? 0 : anchor);
    if (item->tilt->anchor == next) return;
    item->tilt->anchor = next;
    mux_repaint(item);
}

bool mux_is_tilted(const mux_item_t *item) {
    const mux_tilt_t *tilt = item ? item->tilt : NULL;
    return tilt && (tilt->rotate_x || tilt->rotate_y || tilt->depth || tilt->reflect);
}

void mux_listen(mux_item_t *item, const mux_signal_kind_t kind, const mux_signal_fn call, void *data) {
    listener_t *added = malloc(sizeof(*added));
    *added = (listener_t) {.call = call, .kind = kind, .data = data};
    listener_t **end = &item->listeners;
    while (*end)
        end = &(*end)->next;
    *end = added;
}

static void focus_changed(mux_item_t *item, const bool focused) {
    if (!focused) {
        mux_clear_state(item, MUX_FOCUSED);
        return;
    }
    mux_set_state(item, MUX_FOCUSED);
    if (item->traits & MUX_FOLLOWS_FOCUS) mux_scroll_into_view(item, MUX_GLIDE);
}

bool mux_send(mux_item_t *item, const mux_signal_kind_t kind, void *value) {
    if (!item) return true;

    running_signal_t running = {.signal = {.item = item, .kind = kind, .value = value}, .outer = innermost};
    innermost = &running;

    if (kind == MUX_ON_FOCUS || kind == MUX_ON_LEAVE) focus_changed(item, kind == MUX_ON_FOCUS);

    for (listener_t *listener = running.signal.item ? item->listeners : NULL, *next; listener; listener = next) {
        next = listener->next;
        if (listener->kind != kind && listener->kind != MUX_ON_ANY) continue;
        running.signal.data = listener->data;
        listener->call(&running.signal);
        if (!running.signal.item) break;
    }

    innermost = running.outer;
    return running.signal.item;
}

void mux_signal_overhang(mux_signal_t *signal, const mux_px_t size) {
    mux_px_t *widest = signal->value;
    if (signal->kind == MUX_ON_OVERHANG && size > *widest) *widest = size;
}

mux_painter_t *mux_signal_painter(const mux_signal_t *signal) {
    return signal->kind == MUX_ON_PAINT || signal->kind == MUX_ON_PAINT_AFTER ? signal->value : NULL;
}

mux_focus_list_t *mux_focus_list_new(void) {
    mux_focus_list_t *list = calloc(1, sizeof(*list));
    list->focus = -1;
    return list;
}

mux_item_t *mux_get_focused(const mux_focus_list_t *list) {
    return list && list->focus >= 0 ? list->members[list->focus] : NULL;
}

uint32_t mux_focus_list_count(const mux_focus_list_t *list) {
    return list->count;
}

void mux_focus_list_watch(mux_focus_list_t *list, const mux_focus_fn call) {
    list->watch = call;
}

static void group_focus(mux_focus_list_t *list, const int32_t index, const bool announce_first) {
    mux_item_t *old = mux_get_focused(list);
    mux_item_t *item = list->members[index];
    if (old && old != item && mux_send(old, MUX_ON_LEAVE, NULL) != true) return;
    list->focus = index;
    if (announce_first && list->watch) list->watch(list);
    if (mux_send(item, MUX_ON_FOCUS, NULL) != true) return;
    if (!announce_first && list->watch) list->watch(list);
}

static void group_step(mux_focus_list_t *list, const int32_t by) {
    const int32_t count = (int32_t) list->count;
    int32_t at = list->focus >= 0 ? list->focus : by > 0 ? count - 1 : 0;
    for (int32_t tried = 0; tried < count; tried++) {
        at = (at + by + count) % count;
        const mux_item_t *item = list->members[at];
        if ((item->state & MUX_DISABLED) || (item->traits & MUX_HIDDEN)) continue;
        if (at != list->focus) group_focus(list, at, false);
        return;
    }
}

void mux_focus_next(mux_focus_list_t *list) {
    if (list->count) group_step(list, 1);
}

void mux_focus_previous(mux_focus_list_t *list) {
    if (list->count) group_step(list, -1);
}

void mux_focus(mux_item_t *item) {
    mux_focus_list_t *list = item ? item->focus_list : NULL;
    for (uint32_t i = 0; list && i < list->count; i++) {
        if (list->members[i] != item) continue;
        group_focus(list, (int32_t) i, true);
        return;
    }
}

void mux_focus_list_add(mux_focus_list_t *list, mux_item_t *item) {
    if (!list || !item || item->focus_list == list) return;
    if (item->focus_list) mux_focus_list_remove(item);
    if (list->count == list->room) {
        list->room = list->room ? list->room * 2 : 32;
        list->members = realloc(list->members, list->room * sizeof(*list->members));
    }
    list->members[list->count++] = item;
    item->focus_list = list;
    if (list->count == 1) group_focus(list, 0, false);
}

void mux_focus_list_remove(mux_item_t *item) {
    mux_focus_list_t *list = item->focus_list;
    if (!list) return;

    uint32_t at = 0;
    while (list->members[at] != item)
        at++;

    if (list->focus == (int32_t) at) {
        if (list->count > 1) group_step(list, 1);
        if (list->focus == (int32_t) at) {
            list->focus = -1;
            mux_send(item, MUX_ON_LEAVE, NULL);
        }
    }

    memmove(list->members + at, list->members + at + 1, (list->count - at - 1) * sizeof(*list->members));
    list->count--;
    if (list->focus > (int32_t) at) list->focus--;
    item->focus_list = NULL;
}

void mux_focus_list_clear(mux_focus_list_t *list) {
    mux_item_t *focused = mux_get_focused(list);
    list->focus = -1;
    for (uint32_t i = 0; i < list->count; i++)
        list->members[i]->focus_list = NULL;
    list->count = 0;
    if (focused) mux_send(focused, MUX_ON_LEAVE, NULL);
}

void mux_focus_list_free(mux_focus_list_t *list) {
    if (!list) return;
    mux_focus_list_clear(list);
    free(list->members);
    free(list);
}

static void draw_box(mux_item_t *item, mux_painter_t *painter, const mux_alpha_t alpha) {
    paint_box(painter, item, MUX_BODY, &item->rect, alpha);
}

const mux_kind_t mux_box_kind = {
    .size = sizeof(mux_item_t), .width = DEFAULT_SIDE, .height = DEFAULT_SIDE, .draw = draw_box
};
