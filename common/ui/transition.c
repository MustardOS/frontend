#include <common/ui/transition.h>
#include <common/ui/common.h>
#include <common/platform/device.h>

#define SCROLL_STOP_MS 350

#define FADE_IN_MS   200
#define SLIDE_IN_MS  250
#define BOUNCE_IN_MS 450
#define SHOOT_IN_MS  320

static mux_timer_t *scroll_stop_timer = NULL;
static int is_scrolling = 0;

static void (*scroll_stop_cb)(void) = NULL;

static void alpha_anim_cb(void *item, const int32_t alpha) {
    mux_look_alpha(item, (mux_alpha_t) alpha, MUX_BODY);
}

static void translate_x_anim_cb(void *item, const int32_t x) {
    mux_look_shift_x(item, x, MUX_BODY);
}

static void translate_y_anim_cb(void *item, const int32_t y) {
    mux_look_shift_y(item, y, MUX_BODY);
}

static void slide_in_x(const mux_px_t start_x, const mux_curve_fn path, const uint32_t duration) {
    mux_look_shift_x(ui_pnl_box, start_x, MUX_BODY);
    mux_look_shift_y(ui_pnl_box, 0, MUX_BODY);

    mux_look_alpha(ui_pnl_box, MUX_ALPHA_FULL, MUX_BODY);

    mux_motion_start(&(mux_motion_t) {
        .target = ui_pnl_box, .apply = translate_x_anim_cb, .from = start_x, .time = duration, .curve = path
    });
}

static void slide_in_y(const mux_px_t start_y, const mux_curve_fn path, const uint32_t duration) {
    mux_look_shift_x(ui_pnl_box, 0, MUX_BODY);
    mux_look_shift_y(ui_pnl_box, start_y, MUX_BODY);

    mux_look_alpha(ui_pnl_box, MUX_ALPHA_FULL, MUX_BODY);

    mux_motion_start(&(mux_motion_t) {
        .target = ui_pnl_box, .apply = translate_y_anim_cb, .from = start_y, .time = duration, .curve = path
    });
}

static void scroll_stop_timer_cb(mux_timer_t *timer) {
    (void) timer;

    mux_timer_hold(scroll_stop_timer);
    is_scrolling = 0;

    if (scroll_stop_cb) scroll_stop_cb();
}

void transition_box_art_init(void (*on_scroll_stop)(void)) {
    scroll_stop_cb = on_scroll_stop;
    is_scrolling = 0;

    if (!scroll_stop_timer) {
        scroll_stop_timer = mux_timer_new(SCROLL_STOP_MS, scroll_stop_timer_cb, NULL);
        mux_timer_hold(scroll_stop_timer);
    }
}

void transition_box_art_nav_activity(void) {
    if (!scroll_stop_timer) return;

    if (!is_scrolling) {
        is_scrolling = 1;

        mux_motion_stop(ui_pnl_box, alpha_anim_cb);
        mux_motion_stop(ui_pnl_box, translate_x_anim_cb);
        mux_motion_stop(ui_pnl_box, translate_y_anim_cb);

        mux_look_alpha(ui_pnl_box, MUX_ALPHA_NONE, MUX_BODY);

        mux_look_shift_x(ui_pnl_box, 0, MUX_BODY);
        mux_look_shift_y(ui_pnl_box, 0, MUX_BODY);

        mux_timer_release(scroll_stop_timer);
    } else {
        mux_timer_restart(scroll_stop_timer);
    }
}

void transition_box_art_key_released(void) {
    if (!is_scrolling || !scroll_stop_timer) return;
    mux_timer_restart(scroll_stop_timer);
}

void transition_box_art_apply_in(const int type) {
    if (!ui_pnl_box) return;

    mux_motion_stop(ui_pnl_box, alpha_anim_cb);
    mux_motion_stop(ui_pnl_box, translate_x_anim_cb);
    mux_motion_stop(ui_pnl_box, translate_y_anim_cb);

    const mux_px_t w = device.mux.width;
    const mux_px_t h = device.mux.height;

    switch (type) {
        case TSN_FADE_IN:
            mux_look_shift_x(ui_pnl_box, 0, MUX_BODY);
            mux_look_shift_y(ui_pnl_box, 0, MUX_BODY);

            mux_motion_start(&(mux_motion_t) {.target = ui_pnl_box,
                                              .apply = alpha_anim_cb,
                                              .from = MUX_ALPHA_NONE,
                                              .to = MUX_ALPHA_FULL,
                                              .time = FADE_IN_MS,
                                              .curve = mux_curve_out});
            break;

        case TSN_SLIDE_RIGHT:
            slide_in_x(w, mux_curve_out, SLIDE_IN_MS);
            break;
        case TSN_SLIDE_LEFT:
            slide_in_x(-w, mux_curve_out, SLIDE_IN_MS);
            break;
        case TSN_SLIDE_UP:
            slide_in_y(h, mux_curve_out, SLIDE_IN_MS);
            break;
        case TSN_SLIDE_DOWN:
            slide_in_y(-h, mux_curve_out, SLIDE_IN_MS);
            break;

        case TSN_BOUNCE_RIGHT:
            slide_in_x(w, mux_curve_bounce, BOUNCE_IN_MS);
            break;
        case TSN_BOUNCE_LEFT:
            slide_in_x(-w, mux_curve_bounce, BOUNCE_IN_MS);
            break;
        case TSN_BOUNCE_UP:
            slide_in_y(h, mux_curve_bounce, BOUNCE_IN_MS);
            break;
        case TSN_BOUNCE_DOWN:
            slide_in_y(-h, mux_curve_bounce, BOUNCE_IN_MS);
            break;

        case TSN_SHOOT_RIGHT:
            slide_in_x(w, mux_curve_overshoot, SHOOT_IN_MS);
            break;
        case TSN_SHOOT_LEFT:
            slide_in_x(-w, mux_curve_overshoot, SHOOT_IN_MS);
            break;
        case TSN_SHOOT_UP:
            slide_in_y(h, mux_curve_overshoot, SHOOT_IN_MS);
            break;
        case TSN_SHOOT_DOWN:
            slide_in_y(-h, mux_curve_overshoot, SHOOT_IN_MS);
            break;

        default:
            mux_look_alpha(ui_pnl_box, MUX_ALPHA_FULL, MUX_BODY);

            mux_look_shift_x(ui_pnl_box, 0, MUX_BODY);
            mux_look_shift_y(ui_pnl_box, 0, MUX_BODY);
            break;
    }
}

void transition_box_art_destroy(void) {
    if (scroll_stop_timer) {
        mux_timer_stop(scroll_stop_timer);
        scroll_stop_timer = NULL;
    }

    if (ui_pnl_box) {
        mux_motion_stop(ui_pnl_box, alpha_anim_cb);
        mux_motion_stop(ui_pnl_box, translate_x_anim_cb);
        mux_motion_stop(ui_pnl_box, translate_y_anim_cb);

        mux_look_alpha(ui_pnl_box, MUX_ALPHA_FULL, MUX_BODY);

        mux_look_shift_x(ui_pnl_box, 0, MUX_BODY);
        mux_look_shift_y(ui_pnl_box, 0, MUX_BODY);
    }

    is_scrolling = 0;
    scroll_stop_cb = NULL;
}

static void panel_in_x_cb(void *var, const int32_t value) {
    mux_look_shift_x(var, value, MUX_BODY);
}

static void panel_in_y_cb(void *var, const int32_t value) {
    mux_look_shift_y(var, value, MUX_BODY);
}

static void panel_in_alpha_cb(void *var, const int32_t value) {
    mux_look_alpha(var, (mux_alpha_t) value, MUX_BODY);
}

void transition_panel_play_in(mux_item_t *panel, const int type) {
    if (!panel || !mux_exists(panel)) return;

    mux_look_shift_x(panel, 0, MUX_BODY);
    mux_look_shift_y(panel, 0, MUX_BODY);
    mux_look_alpha(panel, MUX_ALPHA_FULL, MUX_BODY);

    if (type < TSN_FADE_IN || type >= TSN_DISABLED) return;

    mux_curve_fn path;
    uint32_t duration;

    switch (type) {
        case TSN_BOUNCE_RIGHT:
        case TSN_BOUNCE_LEFT:
        case TSN_BOUNCE_UP:
        case TSN_BOUNCE_DOWN:
            path = mux_curve_bounce;
            duration = 450;
            break;
        case TSN_SHOOT_RIGHT:
        case TSN_SHOOT_LEFT:
        case TSN_SHOOT_UP:
        case TSN_SHOOT_DOWN:
            path = mux_curve_overshoot;
            duration = 350;
            break;
        default:
            path = mux_curve_out;
            duration = 250;
            break;
    }

    mux_motion_t ap = {.target = panel};

    switch (type) {
        case TSN_SLIDE_RIGHT:
        case TSN_BOUNCE_RIGHT:
        case TSN_SHOOT_RIGHT:
            mux_look_shift_x(panel, mux_screen_width(), MUX_BODY);
            ap.apply = panel_in_x_cb;
            ap.from = mux_screen_width();
            ap.to = 0;
            break;
        case TSN_SLIDE_LEFT:
        case TSN_BOUNCE_LEFT:
        case TSN_SHOOT_LEFT:
            mux_look_shift_x(panel, -mux_screen_width(), MUX_BODY);
            ap.apply = panel_in_x_cb;
            ap.from = -mux_screen_width();
            ap.to = 0;
            break;
        case TSN_SLIDE_UP:
        case TSN_BOUNCE_UP:
        case TSN_SHOOT_UP:
            mux_look_shift_y(panel, mux_screen_height(), MUX_BODY);
            ap.apply = panel_in_y_cb;
            ap.from = mux_screen_height();
            ap.to = 0;
            break;
        case TSN_SLIDE_DOWN:
        case TSN_BOUNCE_DOWN:
        case TSN_SHOOT_DOWN:
            mux_look_shift_y(panel, -mux_screen_height(), MUX_BODY);
            ap.apply = panel_in_y_cb;
            ap.from = -mux_screen_height();
            ap.to = 0;
            break;
        case TSN_FADE_IN:
            mux_look_alpha(panel, MUX_ALPHA_NONE, MUX_BODY);
            ap.apply = panel_in_alpha_cb;
            ap.from = MUX_ALPHA_NONE;
            ap.to = MUX_ALPHA_FULL;
            break;
        default:
            return;
    }

    ap.curve = path;
    ap.time = duration;
    mux_motion_start(&ap);
}
