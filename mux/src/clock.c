#include "core.h"

#include <time.h>

#define CURVE_ONE 1024

static mux_timer_t *timers;
static mux_timer_t *motion_timer;
static mux_motion_t *motions;
static bool walking_timers, walking_motions;

static uint64_t clock_ms(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t) now.tv_sec * 1000u + (uint64_t) now.tv_nsec / 1000000u;
}

uint32_t mux_clock(void) {
    static uint64_t start;
    const uint64_t now = clock_ms();
    if (!start) start = now - 1;
    return (uint32_t) (now - start);
}

uint32_t mux_clock_since(const uint32_t since) {
    return mux_clock() - since;
}

mux_timer_t *mux_timer_new(const uint32_t every, const mux_timer_fn call, void *data) {
    mux_timer_t *timer = malloc(sizeof(*timer));
    if (!timer) return NULL;
    *timer = (mux_timer_t) {timers, call, data, every, mux_clock(), -1, false, false};
    timers = timer;
    return timer;
}

static void sweep_timers(void) {
    for (mux_timer_t **at = &timers; *at;) {
        mux_timer_t *timer = *at;
        if (!timer->removed) {
            at = &timer->next;
            continue;
        }
        *at = timer->next;
        free(timer);
    }
}

void mux_timer_stop(mux_timer_t *timer) {
    if (!timer) return;
    timer->removed = true;
    if (!walking_timers) sweep_timers();
}

void mux_timer_hold(mux_timer_t *timer) {
    timer->held = true;
}

void mux_timer_release(mux_timer_t *timer) {
    timer->held = false;
}

void mux_timer_make_due(mux_timer_t *timer) {
    timer->last_run = mux_clock() - timer->every - 1;
}

void mux_timer_restart(mux_timer_t *timer) {
    timer->last_run = mux_clock();
}

void mux_timer_set_call(mux_timer_t *timer, const mux_timer_fn call) {
    timer->call = call;
}

void mux_timer_set_every(mux_timer_t *timer, const uint32_t every) {
    timer->every = every;
}

void mux_timer_set_times(mux_timer_t *timer, const int32_t times) {
    timer->times = times;
}

static uint32_t timer_wait(const mux_timer_t *timer) {
    const uint32_t passed = mux_clock_since(timer->last_run);
    return passed >= timer->every ? 0 : timer->every - passed;
}

static void run_timer(mux_timer_t *timer) {
    timer->last_run = mux_clock();
    const bool wanted = timer->times != 0;
    if (timer->times > 0) timer->times--;
    if (timer->call && wanted) timer->call(timer);
    if (timer->times == 0) timer->removed = true;
}

uint32_t mux_run_timers(void) {
    if (walking_timers) return 1;
    walking_timers = true;
    for (mux_timer_t *timer = timers; timer; timer = timer->next)
        if (!timer->removed && !timer->held && !timer_wait(timer)) run_timer(timer);
    walking_timers = false;
    sweep_timers();

    uint32_t wait = UINT32_MAX;
    for (const mux_timer_t *timer = timers; timer; timer = timer->next)
        if (!timer->held) wait = MUX_MIN(wait, timer_wait(timer));
    return wait;
}

int32_t mux_curve_bend(const mux_motion_t *motion, const uint32_t first, const uint32_t second) {
    const double at = (double) motion->at / MUX_MAX(1, motion->time), left = 1.0 - at;
    const double share = 3.0 * left * left * at * first + 3.0 * left * at * at * second + at * at * at * CURVE_ONE;
    return motion->from + (int32_t) (share * (motion->to - motion->from) / CURVE_ONE);
}

int32_t mux_curve_even(const mux_motion_t *motion) {
    const int64_t way = motion->to - motion->from;
    return motion->from + (int32_t) (way * motion->at / MUX_MAX(1, (int64_t) motion->time));
}

int32_t mux_curve_out(const mux_motion_t *motion) {
    return mux_curve_bend(motion, 900, 950);
}

int32_t mux_curve_in_out(const mux_motion_t *motion) {
    return mux_curve_bend(motion, 50, 952);
}

int32_t mux_curve_overshoot(const mux_motion_t *motion) {
    return mux_curve_bend(motion, 1000, 1300);
}

int32_t mux_curve_bounce(const mux_motion_t *motion) {
    static const struct {
        float from, to, height;
    } hops[] = {{-0.4f, 0.4f, 1.0f}, {0.4f, 0.8f, 0.05f}, {0.8f, 1.0f, 0.025f}};
    const float at = MUX_LIMIT((float) motion->at / (float) MUX_MAX(1, motion->time), 0.0f, 1.0f);
    const int hop = at < hops[0].to ? 0 : at < hops[1].to ? 1 : 2;
    const float side = (2.0f * at - hops[hop].from - hops[hop].to) / (hops[hop].to - hops[hop].from);
    const float above = hops[hop].height * (1.0f - side * side);
    return motion->to - (int32_t) (above * (float) (motion->to - motion->from));
}

uint32_t motion_time(const uint32_t speed, const int32_t way) {
    const uint32_t time = (uint32_t) abs(way) * 1000u / (speed ? speed : 1);
    return time ? time : 1;
}

static void sweep_motions(void) {
    for (mux_motion_t **at = &motions; *at;) {
        mux_motion_t *motion = *at;
        if (!motion->removed) {
            at = &motion->next;
            continue;
        }
        *at = motion->next;
        free(motion);
    }
    if (!motions) mux_timer_hold(motion_timer);
}

static void drop_motion(mux_motion_t *motion) {
    motion->removed = true;
    if (motion->ended) motion->ended(motion);
}

bool mux_motion_stop(void *target, const mux_motion_fn apply) {
    bool found = false;
    for (mux_motion_t *motion = motions; motion; motion = motion->next) {
        if (motion->removed || (target && motion->target != target) || (apply && motion->apply != apply)) continue;
        drop_motion(motion);
        found = true;
    }
    if (found && !walking_motions) sweep_motions();
    return found;
}

void motion_forget(const void *target) {
    if (motions) mux_motion_stop((void *) target, NULL);
}

void motion_forget_where(bool (*match)(const mux_motion_t *motion, const void *data), const void *data) {
    for (mux_motion_t *motion = motions; motion; motion = motion->next)
        if (!motion->removed && match(motion, data)) drop_motion(motion);
    if (motions && !walking_motions) sweep_motions();
}

mux_motion_t *mux_motion_find(void *target, const mux_motion_fn apply) {
    for (mux_motion_t *motion = motions; motion; motion = motion->next)
        if (!motion->removed && motion->target == target && (!apply || motion->apply == apply)) return motion;
    return NULL;
}

uint16_t mux_motion_count(void) {
    uint16_t count = 0;
    for (const mux_motion_t *motion = motions; motion; motion = motion->next)
        count = (uint16_t) (count + !motion->removed);
    return count;
}

mux_motion_t *mux_motion_start(const mux_motion_t *wanted) {
    mux_motion_t *motion = malloc(sizeof(*motion));
    if (!motion) return NULL;
    if (wanted->apply) mux_motion_stop(wanted->target, wanted->apply);
    if (!motions) mux_timer_release(motion_timer);

    *motion = *wanted;
    motion->next = motions;
    motion->value = INT32_MIN;
    motion->at = wanted->at - (int32_t) wanted->delay;
    motion->last_run = mux_clock();
    if (!motion->times) motion->times = 1;
    if (!motion->curve) motion->curve = mux_curve_even;
    motions = motion;

    if (motion->apply && motion->at >= 0) {
        motion->value = motion->curve(motion);
        motion->apply(motion->target, motion->value);
    }
    return motion;
}

static void motion_ended(mux_motion_t *motion) {
    if (!motion->returning && motion->times && motion->times != MUX_FOREVER) motion->times--;

    if (!motion->times && (motion->returning || !motion->back_time)) {
        motion->removed = true;
        if (motion->done) motion->done(motion);
        if (motion->ended) motion->ended(motion);
        return;
    }

    motion->at = -(int32_t) motion->again_delay;
    if (!motion->back_time) return;

    if (!motion->returning) motion->at = -(int32_t) motion->back_delay;
    motion->returning = !motion->returning;
    const int32_t start = motion->from;
    motion->from = motion->to;
    motion->to = start;
    const uint32_t time = motion->time;
    motion->time = motion->back_time;
    motion->back_time = time;
}

void motion_tick(void) {
    if (!motions || walking_motions) return;
    walking_motions = true;
    const uint32_t now = mux_clock();

    for (mux_motion_t *motion = motions; motion; motion = motion->next) {
        if (motion->removed) continue;
        const uint32_t passed = now - motion->last_run;
        if (!passed) continue;
        motion->last_run = now;
        const int32_t time = motion->at + (int32_t) passed;
        motion->at = motion->at < 0 && time > 0 && !motion->started ? 0 : time;
        if (motion->at < 0) continue;
        motion->started = true;
        motion->at = MUX_MIN(motion->at, (int32_t) motion->time);

        const int32_t value = motion->curve(motion);
        if (value != motion->value) {
            motion->value = value;
            if (motion->apply) motion->apply(motion->target, value);
        }
        if (!motion->removed && motion->at >= (int32_t) motion->time) motion_ended(motion);
    }

    walking_motions = false;
    sweep_motions();
}

static void run_motions(mux_timer_t *timer) {
    (void) timer;
    motion_tick();
}

void motion_init(void) {
    motion_timer = mux_timer_new(16, run_motions, NULL);
    mux_timer_hold(motion_timer);
}
