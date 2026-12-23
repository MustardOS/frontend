#include <stdlib.h>
#include <common/runtime/init.h>
#include <common/display/language.h>
#include <common/runtime/log.h>
#include "../input/hotkeys.h"
#include "../input/rumble.h"
#include "../cheevo/cheevo.h"
#include "../coreinfo/coreinfo.h"
#include "../settings/settings.h"
#include "../state/core_state.h"
#include "../video/hw_render.h"
#include "core.h"
#include "muxretro.h"
#include "runahead.h"
#include "perf.h"

static struct core_state_buffer anchor;
static size_t anchor_size = 0;
static int anchor_valid = 0;
static uint64_t anchor_sig = 0;

static int failed = 0;
static int failure_announced = 0;

// Set while the last frame could still be replayed with newer input
static int cheevo_pending = 0;

void runahead_settle_cheevo(void) {
    if (!cheevo_pending) return;
    cheevo_pending = 0;

    if (cheevo_needs_frame()) cheevo_do_frame();
}

int runahead_cheevo_deferred(void) {
    return cheevo_pending;
}

static void runahead_fail(const char *reason) {
    failed = 1;
    anchor_valid = 0;
    LOG_WARN(mux_module, "Run-ahead disabled for this session: %s", reason);

    if (!failure_announced) {
        failure_announced = 1;
        pause_menu_show_toast(lang.muxretro.settings_screen.run_ahead_failed);
    }
}

#define SERIALIZE_SIZE_REFRESH_FRAMES 120

static uint32_t size_refresh_countdown = 0;

static int ensure_anchor_buf(void) {
    if (anchor_valid && anchor_size > 0 && size_refresh_countdown > 0) {
        size_refresh_countdown--;
        return 1;
    }

    core_state_set_context(RETRO_SAVESTATE_CONTEXT_RUNAHEAD_SAME_INSTANCE);
    const size_t size = core_state_reported_size(0, "run-ahead size");
    core_state_set_context(RETRO_SAVESTATE_CONTEXT_NORMAL);
    if (size == 0) return 0;

    anchor_size = size;
    size_refresh_countdown = SERIALIZE_SIZE_REFRESH_FRAMES;

    if (size + size / 8 > anchor.capacity) {
        const size_t want = size + size / 8 + (64 << 10);
        uint8_t *grown = realloc(anchor.data, want);
        if (!grown) return 0;
        anchor.data = grown;
        anchor.capacity = want;
    }

    return 1;
}

void runahead_before_frame(const int allow_replay) {
    if (!state_saves_allowed()) {
        runahead_settle_cheevo();
        runahead_invalidate();
        return;
    }

    if (!session_settings.run_ahead || failed) {
        runahead_settle_cheevo();
        return;
    }

    if (!coreinfo_feature_enabled(coreinfo_feature_run_ahead) || hw_render_bridge_active()
        || (current_core.serialization_quirks & RETRO_SERIALIZATION_QUIRK_INCOMPLETE) || !current_core.retro_serialize
        || !current_core.retro_unserialize || !current_core.retro_serialize_size) {
        runahead_settle_cheevo();
        return;
    }

    if (hotkeys_is_fast_forward_active() || hotkeys_is_slow_motion_active()) {
        runahead_settle_cheevo();
        anchor_valid = 0;
        return;
    }

    if (!ensure_anchor_buf()) {
        runahead_settle_cheevo();
        runahead_fail("core reports no usable serialize size");
        return;
    }

    const uint64_t sig = input_bridge_snapshot_signature();

    if (allow_replay && anchor_valid && sig != anchor_sig) {
        const uint64_t restore_start = perf_begin();
        core_state_set_context(RETRO_SAVESTATE_CONTEXT_RUNAHEAD_SAME_INSTANCE);
        const int restored = core_state_restore(anchor.data, anchor.size, 0, "run-ahead restore") == 0;
        core_state_set_context(RETRO_SAVESTATE_CONTEXT_NORMAL);
        if (restored) {
            perf_end(perf_stage_runahead_restore, restore_start);
            rumble_bridge_set_suppressed(1);
            audio_bridge_set_muted(1);
            video_bridge_set_frame_skip(1);

            const uint64_t replay_start = perf_begin();
            current_core.retro_run();
            perf_end(perf_stage_runahead_replay, replay_start);

            video_bridge_set_frame_skip(0);
            audio_bridge_discard_sample_fifo();
            audio_bridge_set_muted(0);
            rumble_bridge_set_suppressed(0);
        } else {
            perf_end(perf_stage_runahead_restore, restore_start);
            // The core may be anywhere now, so that frame cannot be judged
            cheevo_pending = 0;
            runahead_fail("retro_unserialize failed");
            return;
        }
    }

    // Achievements see the previous frame only now it is final, which a replay just made it
    runahead_settle_cheevo();

    const uint64_t capture_start = perf_begin();
    core_state_set_context(RETRO_SAVESTATE_CONTEXT_RUNAHEAD_SAME_INSTANCE);
    const int captured = core_state_capture(&anchor, anchor_size, 0, 0, "run-ahead capture") == 0;
    core_state_set_context(RETRO_SAVESTATE_CONTEXT_NORMAL);
    if (!captured) {
        perf_end(perf_stage_runahead_capture, capture_start);
        size_refresh_countdown = 0;
        runahead_fail("retro_serialize failed");
        return;
    }
    perf_end(perf_stage_runahead_capture, capture_start);

    anchor_size = anchor.size;
    anchor_valid = 1;
    anchor_sig = sig;
    cheevo_pending = 1;
}

void runahead_invalidate(void) {
    // The core state just changed under the pending frame, so it is no longer worth judging
    cheevo_pending = 0;
    anchor_valid = 0;
    size_refresh_countdown = 0;
}

void runahead_shutdown(void) {
    cheevo_pending = 0;
    core_state_buffer_release(&anchor);
    anchor_size = 0;
    anchor_valid = 0;
    failed = 0;
    failure_announced = 0;
}

size_t runahead_state_size(void) {
    return anchor_size;
}

int runahead_session_failed(void) {
    return failed;
}
