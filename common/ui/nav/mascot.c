#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <common/base/options.h>
#include <common/display/theme.h>
#include <common/runtime/init.h>
#include <common/ui/common.h>
#include <common/ui/grid.h>
#include <common/ui/image.h>
#include <module/muxshare.h>
#include <common/ui/nav/grid_layout.h>
#include <common/ui/nav/mascot.h>
#include <json/json.h>

#define MASCOT_FRAMES 32

static mux_item_t *mascot = NULL;
static mux_timer_t *frame_timer = NULL;
static char frame_paths[MASCOT_FRAMES][MAX_BUFFER_SIZE];
static int frame_count = 0;
static int frame_index = 0;
static int below = 1;

static char walk_paths[2][MASCOT_FRAMES][MAX_BUFFER_SIZE];
static int walk_count[2] = {0, 0};
static int walking = -1;
static int sprite_w = 0;
static int sprite_h = 0;

static mux_bitmap_t pointer_bitmap;
static uint8_t *pointer_pixels = NULL;

static int layout_number(const char *key, const int index) {
    const char *data = grid_layout_json();
    if (!data) return 0;

    const struct json value = json_object_get(json_parse(data), key);
    if (json_type(value) == JSON_ARRAY) return json_int(json_array_get(value, (size_t) index));
    return json_exists(value) && index == 0 ? json_int(value) : 0;
}

static int mascot_scale(void) {
    const int scale = layout_number("mascot_scale", 0);
    return scale > 0 ? scale : 100;
}

static int mascot_size(void) {
    return layout_number("mascot", 0) * mascot_scale() / 100;
}

static int layout_side(void) {
    const char *data = grid_layout_json();
    if (!data) return 0;

    const struct json side = json_object_get(json_parse(data), "mascot_side");
    if (json_string_compare(side, "above") == 0) return 1;
    if (json_string_compare(side, "below") == 0) return 2;
    return 0;
}

static int mascot_has_offset(void) {
    const char *data = grid_layout_json();
    return data && json_exists(json_object_get(json_parse(data), "mascot_offset"));
}

static int mascot_offset(const char *item, const int axis) {
    const char *data = grid_layout_json();
    if (!data) return 0;

    struct json offset = json_object_get(json_parse(data), "mascot_offset");
    if (json_type(offset) == JSON_OBJECT) offset = json_object_get(offset, item ? item : "");
    return json_type(offset) == JSON_ARRAY ? json_int(json_array_get(offset, (size_t) axis)) : 0;
}

static int find_frame(const char *element, char *embed) {
    char path[MAX_BUFFER_SIZE];
    if (!load_element_image_specifics(mux_dim, mux_module, "menu", element, element, "png", path, sizeof(path))) {
        return 0;
    }

    snprintf(embed, MAX_BUFFER_SIZE, "%s", path);
    return 1;
}

static int load_set(const char *folder, char paths[][MAX_BUFFER_SIZE]) {
    int count = 0;
    for (int i = 1; i <= MASCOT_FRAMES; i++) {
        char element[64];
        snprintf(element, sizeof(element), "%s/%d", folder, i);
        if (!find_frame(element, paths[count])) break;
        count++;
    }
    return count;
}

int mascot_sprite_height(void) {
    char path[MAX_BUFFER_SIZE];
    if (!find_frame("mascot/1", path) && !find_frame("mascot", path)) return 0;

    mux_image_info_t header;
    return mux_image_probe(path, &header) ? header.height : 0;
}

static void load_frames(void) {
    frame_count = load_set("mascot", frame_paths);
    if (!frame_count && find_frame("mascot", frame_paths[0])) frame_count = 1;

    walk_count[0] = load_set("walk_left", walk_paths[0]);
    walk_count[1] = load_set("walk_right", walk_paths[1]);
}

static const mux_bitmap_t *pointer_image(const int size) {
    const int w = size, h = size * 3 / 4;
    free(pointer_pixels);
    pointer_pixels = calloc((size_t) w * h, 4);
    if (!pointer_pixels) return NULL;

    const uint32_t colour = theme.grid.cell_focus.background & 0xFFFFFF;
    uint32_t *out = (uint32_t *) pointer_pixels;
    for (int y = 0; y < h; y++) {
        const float half = (float) w / 2.0f * (float) (y + 1) / (float) h;
        for (int x = 0; x < w; x++) {
            const float from_centre = (float) x + 0.5f - (float) w / 2.0f;
            float cover = half - (from_centre < 0 ? -from_centre : from_centre) + 0.5f;
            cover = cover < 0.0f ? 0.0f : cover > 1.0f ? 1.0f : cover;
            out[(size_t) y * w + x] = colour | ((uint32_t) (255.0f * cover) << 24);
        }
    }

    pointer_bitmap.info.format = MUX_PIXELS_ALPHA;
    pointer_bitmap.info.width = (uint32_t) w;
    pointer_bitmap.info.height = (uint32_t) h;
    pointer_bitmap.size = (uint32_t) (w * h * 4);
    pointer_bitmap.data = pointer_pixels;
    return &pointer_bitmap;
}

static void frame_step(mux_timer_t *timer) {
    if (!mascot || !mux_exists(mascot)) {
        mux_timer_stop(timer);
        frame_timer = NULL;
        mascot = NULL;
        return;
    }

    if (walking >= 0 && walk_count[walking]) {
        frame_index = (frame_index + 1) % walk_count[walking];
        mux_image_set(mascot, walk_paths[walking][frame_index]);
        return;
    }
    if (frame_count < 2) return;

    frame_index = (frame_index + 1) % frame_count;
    mux_image_set(mascot, frame_paths[frame_index]);
}

static void bob_exec(void *var, const int32_t v) {
    mux_look_shift_y(var, (mux_px_t) v, MUX_BODY);
}

static void start_bob(const int size) {
    const char *data = grid_layout_json();
    const struct json bounce = data ? json_object_get(json_parse(data), "mascot_bounce") : (struct json) {0};
    const int set = json_type(bounce) == JSON_ARRAY;
    const int height = set ? size * json_int(json_array_get(bounce, 0)) / 100 : size / 12 + 1;
    const int speed = set ? json_int(json_array_get(bounce, 1)) : 420;
    if (height <= 0 || speed <= 0) return;

    mux_motion_start(&(mux_motion_t) {.target = mascot,
                                      .apply = bob_exec,
                                      .to = -height,
                                      .time = (uint32_t) speed,
                                      .back_time = (uint32_t) speed,
                                      .times = MUX_FOREVER,
                                      .curve = mux_curve_in_out});
}

static void create(mux_item_t *screen, const int size) {
    sprite_w = sprite_h = 0;
    mascot = mux_image_new(screen);
    mux_set_trait(mascot, MUX_FLOATS);
    load_frames();
    frame_index = 0;

    if (frame_count) {
        mux_image_info_t header;
        mux_image_set(mascot, frame_paths[0]);
        if (mux_image_probe(frame_paths[0], &header) && header.width && header.height) {
            sprite_w = (int) header.width * mascot_scale() / 100;
            sprite_h = (int) header.height * mascot_scale() / 100;
        }
        mux_image_set_pivot(mascot, 0, 0);
        mux_image_set_zoom(mascot, (uint16_t) (MUX_FULL_SIZE * mascot_scale() / 100));
        frame_timer = mux_timer_new(120, frame_step, NULL);
    } else {
        mux_image_set(mascot, pointer_image(size));
        mux_look_pivot_x(mascot, size / 2, MUX_BODY);
        mux_look_pivot_y(mascot, size * 3 / 8, MUX_BODY);
    }

    start_bob(size);
}

static void move_exec_x(void *var, const int32_t v) {
    mux_set_x(var, (mux_px_t) v);
}

static void move_exec_y(void *var, const int32_t v) {
    mux_set_y(var, (mux_px_t) v);
}

static void walk_done(mux_motion_t *anim) {
    (void) anim;
    walking = -1;
    frame_index = 0;
    if (mascot && mux_exists(mascot) && frame_count) mux_image_set(mascot, frame_paths[0]);
}

static void move_to(const mux_px_t x, const mux_px_t y, const int animate) {
    mux_motion_stop(mascot, move_exec_x);
    mux_motion_stop(mascot, move_exec_y);
    if (!animate) {
        mux_set_position(mascot, x, y);
        return;
    }

    const mux_px_t from[] = {mux_get_x(mascot), mux_get_y(mascot)};
    if (x != from[0]) {
        walking = x < from[0] ? 0 : 1;
        frame_index = 0;
    }
    const mux_px_t to[] = {x, y};
    const mux_motion_fn exec[] = {move_exec_x, move_exec_y};
    for (int axis = 0; axis < 2; axis++) {
        mux_motion_t anim = {
            .target = mascot,
            .apply = exec[axis],
            .from = from[axis],
            .to = to[axis],
            .time = (uint32_t) (theme.grid.animation_time > 0 ? theme.grid.animation_time : 300),
            .curve = mux_curve_in_out
        };
        if (axis == 0) anim.done = walk_done;
        mux_motion_start(&anim);
    }
}

void mascot_remove(void) {
    if (frame_timer) mux_timer_stop(frame_timer);
    frame_timer = NULL;
    if (mascot && mux_exists(mascot)) mux_remove(mascot);
    mascot = NULL;
}

void mascot_follow(mux_item_t *screen, mux_item_t *target) {
    const int size = mascot_size();
    if (size <= 0 || !target) {
        mascot_remove();
        return;
    }

    const int created = !mascot || !mux_exists(mascot) || mux_get_root(mascot) != screen;
    if (created) {
        mascot_remove();
        create(screen, size);
    }
    if (!created) {
        mux_motion_stop(mascot, bob_exec);
        mux_look_shift_y(mascot, 0, MUX_BODY);
        start_bob(size);
    }

    if (ui_pnl_grid) mux_set_order(mascot, mux_get_order(ui_pnl_grid) + 1);

    mux_layout_now(target);
    mux_rect_t area;
    mux_get_rect(target, &area);
    const int centre_x = (area.left + area.right) / 2;
    const int centre_y = (area.top + area.bottom) / 2;
    const int side = layout_side();
    below = side ? side == 2 : centre_y < mux_get_height(screen) / 2;

    if (!frame_count) {
        mux_look_turn(mascot, below ? 0 : 1800, MUX_BODY);
    }

    const int gap = size / 8;
    const int item = (int) IFU(mux_get_data(target));
    const char *name = item >= 0 && (size_t) item < item_count ? items[item].glyph_icon : NULL;
    const int sprite = frame_count && sprite_w && !mascot_has_offset();
    const int width = sprite ? sprite_w : size;
    const int height = sprite ? sprite_h : frame_count ? size : size * 3 / 4;
    const int perched = sprite && side;
    const int top =
        below ? area.bottom + (perched ? -height / 4 : gap) : area.top - height + (perched ? height / 4 : -gap);
    const int nudge_x = layout_number("mascot_nudge", 0);
    const int nudge_y = layout_number("mascot_nudge", 1);
    const mux_px_t x = (mux_px_t) (centre_x - width / 2 + mascot_offset(name, 0) + nudge_x);
    const mux_px_t y = (mux_px_t) (top + mascot_offset(name, 1) + nudge_y);
    move_to(x, y, !created);
}
