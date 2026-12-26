#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <common/ui/nav/cell_art.h>
#include <common/runtime/init.h>
#include <common/ui/common.h>
#include <common/ui/grid.h>
#include <common/runtime/log.h>
#include <common/display/language.h>
#include <common/display/theme.h>
#include <common/config/config.h>
#include <common/content/core/common.h>
#include <module/muxshare.h>
#include <common/storage/fileio.h>
#include <json/json.h>
#include <common/ui/nav/grid_layout.h>
#include <common/ui/nav/grid_motion.h>

#define GRID_ANIM_SLOTS 16

#define GRID_ANIM_STEPS 1024

typedef struct {
    int cx, cy, w, h, rx, ry, angle, alpha;
} grid_slot_pose;

static grid_slot_pose slot_rest[GRID_ANIM_SLOTS];
static grid_slot_pose slot_from[GRID_ANIM_SLOTS];
static grid_slot_pose slot_now[GRID_ANIM_SLOTS];
static int slot_rest_count = 0;
static int32_t slot_last_v = GRID_ANIM_STEPS;
static int slot_orbit = 0;
static int slot_swing = 0;
static float slot_orbit_cx, slot_orbit_cy, slot_orbit_rx, slot_orbit_ry;

static int lerp(const int from, const int to, const int32_t v) {
    return from + (to - from) * v / GRID_ANIM_STEPS;
}

static void
slot_orbit_point(const grid_slot_pose *from, const grid_slot_pose *rest, const int32_t v, int *cx, int *cy) {
    const float fx = ((float) from->cx - slot_orbit_cx) / slot_orbit_rx;
    const float fy = ((float) from->cy - slot_orbit_cy) / slot_orbit_ry;
    const float tx = ((float) rest->cx - slot_orbit_cx) / slot_orbit_rx;
    const float ty = ((float) rest->cy - slot_orbit_cy) / slot_orbit_ry;

    const float from_angle = atan2f(fy, fx);
    float turn = atan2f(ty, tx) - from_angle;
    if (turn > (float) M_PI) turn -= 2.0f * (float) M_PI;
    if (turn < -(float) M_PI) turn += 2.0f * (float) M_PI;

    const float p = (float) v / GRID_ANIM_STEPS;
    const float from_radius = sqrtf(fx * fx + fy * fy);
    const float radius = from_radius + (sqrtf(tx * tx + ty * ty) - from_radius) * p;
    const float angle = from_angle + turn * p;

    *cx = (int) lroundf(slot_orbit_cx + cosf(angle) * radius * slot_orbit_rx);
    *cy = (int) lroundf(slot_orbit_cy + sinf(angle) * radius * slot_orbit_ry);
}

static grid_slot_pose slot_pose_at(const grid_slot_pose *from, const grid_slot_pose *rest, const int32_t v) {
    if (v == GRID_ANIM_STEPS) return *rest;

    grid_slot_pose pose;
    pose.cx = lerp(from->cx, rest->cx, v);
    pose.cy = lerp(from->cy, rest->cy, v);
    if (slot_orbit) slot_orbit_point(from, rest, v, &pose.cx, &pose.cy);

    pose.w = lerp(from->w, rest->w, v);
    pose.h = lerp(from->h, rest->h, v);
    pose.rx = lerp(from->rx, rest->rx, v);
    pose.ry = lerp(from->ry, rest->ry, v);
    pose.angle = lerp(from->angle, rest->angle, v);

    const int alpha = lerp(from->alpha, rest->alpha, v);
    pose.alpha = alpha < 0 ? 0 : alpha > 255 ? 255 : alpha;
    return pose;
}

static void slot_pose_apply(mux_item_t *panel, const grid_slot_pose *rest, const grid_slot_pose *pose) {
    const int side = rest->w > rest->h ? rest->w : rest->h;
    const int reshaped = abs(pose->w * rest->h - pose->h * rest->w) > side;
    const int w = reshaped ? pose->w : rest->w;
    const int h = reshaped ? pose->h : rest->h;
    if (mux_get_width(panel) != w || mux_get_height(panel) != h) {
        mux_set_size(panel, (mux_px_t) w, (mux_px_t) h);
        cell_art_resize(panel, w, h);
    }

    mux_look_shift_x(panel, (mux_px_t) (pose->cx - rest->cx - (w - rest->w) / 2), MUX_BODY);
    mux_look_shift_y(panel, (mux_px_t) (pose->cy - rest->cy - (h - rest->h) / 2), MUX_BODY);

    const int zoom = reshaped || rest->w <= 0 ? MUX_FULL_SIZE : pose->w * MUX_FULL_SIZE / rest->w;
    mux_look_zoom(panel, (mux_px_t) (zoom > 0 ? zoom : 1), MUX_BODY);
    cell_set_alpha(panel, (mux_alpha_t) pose->alpha);
    if (rest->angle || pose->angle) {
        mux_look_turn(panel, (mux_px_t) pose->angle, MUX_BODY);
    }

    const mux_tilt_t *attr = panel->tilt;
    if (attr && (attr->rotate_x != pose->rx || attr->rotate_y != pose->ry)) {
        mux_set_tilt(panel, (int16_t) pose->rx, (int16_t) pose->ry, attr->depth, attr->perspective, attr->reflect);
    }
}

static void slot_anim_exec(void *var, const int32_t v) {
    mux_item_t *grid = var;
    slot_last_v = v;

    for (int i = 0; i < slot_rest_count; i++) {
        mux_item_t *panel = mux_get_child(grid, i);
        if (!panel) continue;

        const grid_slot_pose pose = slot_pose_at(&slot_from[i], &slot_rest[i], v);
        slot_pose_apply(panel, &slot_rest[i], &pose);
    }
}

static int32_t slot_path_swing(const mux_motion_t *a) {
    return mux_curve_bend(a, 600, 1150);
}

static void slot_anim_settle(void) {
    const int running = mux_motion_find(ui_pnl_grid, slot_anim_exec) != NULL;

    for (int i = 0; i < slot_rest_count; i++) {
        slot_now[i] = running ? slot_pose_at(&slot_from[i], &slot_rest[i], slot_last_v) : slot_rest[i];
    }

    if (!running) return;
    mux_motion_stop(ui_pnl_grid, slot_anim_exec);
    slot_anim_exec(ui_pnl_grid, GRID_ANIM_STEPS);
}

static float orbit_value(const struct json root, const char *key, const float fallback) {
    const struct json value = json_object_get(root, key);
    return json_exists(value) ? (float) json_int(value) : fallback;
}

static void slot_capture_rest(const int count) {
    mux_layout_now(ui_pnl_grid);
    slot_rest_count = 0;

    for (int i = 0; i < count && i < GRID_ANIM_SLOTS; i++) {
        mux_item_t *panel = mux_get_child(ui_pnl_grid, i);
        if (!panel) break;

        grid_slot_pose *pose = &slot_rest[i];
        pose->w = mux_get_width(panel);
        pose->h = mux_get_height(panel);
        pose->cx = mux_get_x(panel) + pose->w / 2;
        pose->cy = mux_get_y(panel) + pose->h / 2;
        pose->rx = panel->tilt ? panel->tilt->rotate_x : 0;
        pose->ry = panel->tilt ? panel->tilt->rotate_y : 0;
        pose->angle = mux_get_look_turn(panel, MUX_BODY);
        pose->alpha = cell_alpha(panel);

        mux_look_pivot_x(panel, (mux_px_t) (pose->w / 2), MUX_BODY);
        mux_look_pivot_y(panel, (mux_px_t) (pose->h / 2), MUX_BODY);
        slot_rest_count = i + 1;
    }

    slot_orbit = 0;
    slot_swing = 0;
    const char *data = grid_layout_json();
    if (!data || slot_rest_count < 3) return;
    const struct json root = json_parse(data);
    const struct json motion = json_object_get(root, "motion");
    slot_swing = json_string_compare(motion, "swing") == 0;
    if (json_string_compare(motion, "orbit") != 0) return;

    int min_x = slot_rest[0].cx, max_x = min_x, min_y = slot_rest[0].cy, max_y = min_y;
    for (int i = 1; i < slot_rest_count; i++) {
        if (slot_rest[i].cx < min_x) min_x = slot_rest[i].cx;
        if (slot_rest[i].cx > max_x) max_x = slot_rest[i].cx;
        if (slot_rest[i].cy < min_y) min_y = slot_rest[i].cy;
        if (slot_rest[i].cy > max_y) max_y = slot_rest[i].cy;
    }
    if (max_x - min_x < 2 || max_y - min_y < 2) return;

    slot_orbit_cx = orbit_value(root, "centre_x", (float) (min_x + max_x) / 2.0f);
    slot_orbit_cy = orbit_value(root, "centre_y", (float) (min_y + max_y) / 2.0f);
    slot_orbit_rx = orbit_value(root, "radius_x", (float) (max_x - min_x) / 2.0f);
    slot_orbit_ry = orbit_value(root, "radius_y", (float) (max_y - min_y) / 2.0f);
    slot_orbit = 1;
    slot_swing = 1;
}

static void label_fade_exec(void *var, const int32_t v) {
    mux_look_alpha(var, (mux_alpha_t) v, MUX_BODY);
}

static void fade_in_current_label(void) {
    if (!ui_lbl_grid_current_item) return;

    mux_motion_start(&(mux_motion_t) {.target = ui_lbl_grid_current_item,
                                      .apply = label_fade_exec,
                                      .to = 255,
                                      .time = (uint32_t) theme.grid.animation_time,
                                      .curve = mux_curve_out});
}

static uint32_t step_tick = 0;
static uint32_t step_ms = 0;

static uint32_t paced_step_time(void) {
    const uint32_t full = (uint32_t) theme.grid.animation_time;
    const uint32_t since = mux_clock_since(step_tick);
    step_tick = mux_clock();
    return since < full ? MUX_MAX(since, 60) : full;
}

static void animate_carousel_step(const int direction) {
    const int step = direction < 0 ? -1 : 1;
    step_ms = paced_step_time();

    for (int i = 0; i < slot_rest_count; i++) {
        const int source = i + step;
        if (source >= 0 && source < slot_rest_count) {
            slot_from[i] = slot_now[source];
            continue;
        }

        const int inner = i - step;
        slot_from[i] = slot_rest[i];
        if (!slot_orbit && inner >= 0 && inner < slot_rest_count) {
            slot_from[i].cx += slot_rest[i].cx - slot_rest[inner].cx;
            slot_from[i].cy += slot_rest[i].cy - slot_rest[inner].cy;
        }
        slot_from[i].alpha = 0;
    }

    const int last = slot_rest_count - 1;
    if (slot_orbit && last > 0 && slot_rest[0].cx == slot_rest[last].cx && slot_rest[0].cy == slot_rest[last].cy) {
        const int incoming = step > 0 ? last : 0;
        slot_from[incoming] = slot_from[last - incoming];
    }

    slot_anim_exec(ui_pnl_grid, 0);

    mux_motion_start(&(mux_motion_t) {.target = ui_pnl_grid,
                                      .apply = slot_anim_exec,
                                      .to = GRID_ANIM_STEPS,
                                      .time = step_ms,
                                      .curve = slot_swing ? slot_path_swing : mux_curve_out});
}

static mux_item_t *ghosts[2];
static grid_slot_pose ghost_from[2], ghost_to[2];
static int ghost_slot[2];

static void ghost_exec(void *var, const int32_t v) {
    const int side = var == ghosts[1];
    if (ghosts[side] != var) return;

    const grid_slot_pose pose = slot_pose_at(&ghost_from[side], &ghost_to[side], v);
    slot_pose_apply(var, &slot_rest[ghost_slot[side]], &pose);
}

static void ghost_done(mux_motion_t *anim) {
    mux_remove_later(anim->target);
}

static void ghost_deleted(mux_signal_t *e) {
    const mux_item_t *ghost = e->item;
    for (int side = 0; side < 2; side++) {
        if (ghosts[side] == ghost) ghosts[side] = NULL;
    }
}

void grid_motion_carousel_ghost(mux_item_t *ghost, const int direction) {
    const int side = direction > 0 ? 0 : 1;
    const int leave = side ? slot_rest_count - 1 : 0;
    const int inner = side ? leave - 1 : leave + 1;
    if (!ghost) return;
    if (slot_orbit || inner < 0 || inner >= slot_rest_count || slot_now[leave].alpha <= MUX_ALPHA_FAINT) {
        mux_remove(ghost);
        return;
    }

    if (ghosts[side]) mux_remove(ghosts[side]);
    ghosts[side] = ghost;
    ghost_slot[side] = leave;
    ghost_from[side] = slot_now[leave];
    ghost_to[side] = slot_rest[leave];
    ghost_to[side].cx += slot_rest[leave].cx - slot_rest[inner].cx;
    ghost_to[side].cy += slot_rest[leave].cy - slot_rest[inner].cy;
    ghost_to[side].alpha = 0;
    mux_listen(ghost, MUX_ON_REMOVE, ghost_deleted, NULL);
    ghost_exec(ghost, 0);

    mux_motion_start(&(mux_motion_t) {.target = ghost,
                                      .apply = ghost_exec,
                                      .to = GRID_ANIM_STEPS,
                                      .time = step_ms,
                                      .curve = slot_swing ? slot_path_swing : mux_curve_out,
                                      .done = ghost_done});
}

typedef struct {
    mux_item_t *panel;
    mux_px_t x, y, w, h, radius;
} swell_rest;

static swell_rest swell_cells[GRID_ANIM_SLOTS];
static int swell_count = 0;

static const swell_rest *swell_find(const mux_item_t *panel) {
    for (int i = 0; i < swell_count; i++) {
        if (swell_cells[i].panel == panel) return &swell_cells[i];
    }
    return NULL;
}

static void swell_exec(void *var, const int32_t v) {
    const swell_rest *rest = swell_find(var);
    if (!rest) return;

    const mux_px_t w = (mux_px_t) (rest->w * v / MUX_FULL_SIZE);
    const mux_px_t h = (mux_px_t) (rest->h * v / MUX_FULL_SIZE);
    mux_set_size(var, w, h);
    mux_set_position(var, (mux_px_t) (rest->x - (w - rest->w) / 2), (mux_px_t) (rest->y - (h - rest->h) / 2));
    mux_look_corner(var, (mux_px_t) (rest->radius * v / MUX_FULL_SIZE), MUX_BODY);
}

static int32_t swell_now(const mux_item_t *panel, const swell_rest *rest) {
    return rest->w > 0 ? mux_get_width(panel) * MUX_FULL_SIZE / rest->w : MUX_FULL_SIZE;
}

static void swell_panel(mux_item_t *panel, const int32_t target, const uint32_t time, const mux_curve_fn path) {
    const swell_rest *rest = swell_find(panel);
    if (!rest) return;

    const int32_t current = swell_now(panel, rest);
    if (current == target && !mux_motion_find(panel, swell_exec)) return;

    mux_motion_stop(panel, swell_exec);
    if (!time) {
        swell_exec(panel, target);
        return;
    }

    mux_motion_start(&(mux_motion_t) {
        .target = panel, .apply = swell_exec, .from = current, .to = target, .time = time, .curve = path
    });
}

static void swell_capture(void) {
    mux_layout_now(ui_pnl_grid);
    const uint32_t count = mux_get_child_count(ui_pnl_grid);

    swell_count = 0;
    for (uint32_t i = 0; i < count && swell_count < GRID_ANIM_SLOTS; i++) {
        mux_item_t *panel = mux_get_child(ui_pnl_grid, (int32_t) i);
        swell_cells[swell_count++] = (swell_rest) {panel,
                                                   mux_get_x(panel),
                                                   mux_get_y(panel),
                                                   mux_get_width(panel),
                                                   mux_get_height(panel),
                                                   mux_get_look_corner(panel, MUX_BODY)};
    }
}

static int focus_zoom(void) {
    const char *data = grid_layout_json();
    if (!data) return 0;

    const struct json value = json_object_get(json_parse(data), "focus_zoom");
    return json_exists(value) ? json_int(value) : 0;
}

void grid_motion_reset(void) {
    swell_count = 0;
    slot_rest_count = 0;
    slot_last_v = GRID_ANIM_STEPS;
}

static int grid_motion_enabled(void) {
    return theme.grid.animation_time > 0 && !config.visual.reduce_motion;
}

int grid_motion_owns(const mux_item_t *item) {
    return item && ui_pnl_grid && mux_get_parent(item) == ui_pnl_grid && is_carousel_grid_mode()
           && grid_motion_enabled();
}

int grid_motion_carousel_prepare(const int count) {
    if (!grid_motion_enabled()) return 0;

    slot_anim_settle();
    if (slot_rest_count != count) {
        slot_capture_rest(count);
        for (int i = 0; i < slot_rest_count; i++)
            slot_now[i] = slot_rest[i];
    }

    return slot_rest_count == count;
}

void grid_motion_carousel_step(const int direction) {
    animate_carousel_step(direction);
    fade_in_current_label();
}

void grid_motion_swell_focused(void) {
    const int zoom = focus_zoom();
    if (zoom <= 0 || !ui_pnl_grid || is_carousel_grid_mode()) return;

    if (!swell_count) swell_capture();
    const mux_item_t *focused = mux_get_focused(ui_group_panel);
    const uint32_t time = grid_motion_enabled() ? (uint32_t) theme.grid.animation_time : 0;
    const uint32_t count = mux_get_child_count(ui_pnl_grid);

    for (uint32_t i = 0; i < count; i++) {
        mux_item_t *panel = mux_get_child(ui_pnl_grid, (int32_t) i);
        if (panel == focused) {
            swell_panel(panel, MUX_FULL_SIZE * zoom / 100, time, mux_curve_overshoot);
        } else {
            swell_panel(panel, MUX_FULL_SIZE, time, mux_curve_out);
        }
    }
}
