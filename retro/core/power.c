#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <common/runtime/crash.h>
#include <common/runtime/init.h>
#include <common/runtime/log.h>
#include "../netplay/netplay.h"
#include "../state/gamestate.h"
#include "../state/persistent.h"
#include "../video/image_writer.h"
#include "memory_guard.h"
#include "muxretro.h"
#include "power.h"
#include "power_protocol.h"

static int power_save_prepared = 0;
static int menu_opened_for_sleep = 0;
static unsigned input_serial_at_sleep = 0;
static int64_t suspended_ns = -1;
static int memory_save_pending = 0;
static const char power_save_ready_path[] = "/run/muos/muxretro_save_ready";

void power_session_init(void) {
    if (power_protocol_init() != 0) LOG_WARN(mux_module, "Could not initialise power lifecycle signals");
    unlink(power_save_ready_path);
    memory_guard_init();
}

static void acknowledge_power_save(void) {
    const int descriptor = open(power_save_ready_path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (descriptor < 0) {
        LOG_WARN(mux_module, "Could not acknowledge power save: %s", strerror(errno));
        return;
    }

    char value[32];
    const int length = snprintf(value, sizeof(value), "%ld\n", (long) getpid());
    if (length <= 0 || write(descriptor, value, (size_t) length) != length)
        LOG_WARN(mux_module, "Could not complete power-save acknowledgement");
    close(descriptor);
}

static void prepare_power_save(const char *reason) {
    LOG_INFO(mux_module, "Preparing content for %s", reason);

    const int save_states_allowed = state_saves_allowed();
    if (netplay_is_active()) netplay_disconnect();

    int state_saved = 1;
    if (save_states_allowed) {
        if (!gamestate_autosave_is_armed()) {
            LOG_INFO(mux_module, "Preserving the previous autosave because gameplay has not begun");
        } else {
            if (!pause_menu_is_active()) gamestate_capture_pending(1);
            if (gamestate_autosave_save() == 0 && state_flush() == 0) {
                LOG_SUCCESS(mux_module, "Auto save completed before %s", reason);
            } else {
                LOG_WARN(mux_module, "Auto save could not be completed before %s", reason);
                state_saved = 0;
            }
            gamestate_publish_flush();
        }
    }

    persistent_memory_save();
    if (persistent_memory_flush() != 0) {
        LOG_WARN(mux_module, "Persistent memory could not be flushed before %s", reason);
        state_saved = 0;
    }
    power_save_prepared = state_saved;
}

static void save_while_memory_is_low(void) {
    persistent_memory_save();
    if (!state_saves_allowed() || !memory_guard_state_fits()) return;

    if (!pause_menu_is_active()) gamestate_capture_pending(1);
    memory_save_pending = gamestate_autosave_save() == 0;
}

static void finish_memory_save(void) {
    int result = 0;
    if (!memory_save_pending || !state_write_poll(&result)) return;

    memory_save_pending = 0;
    if (result == 0) memory_guard_mark_saved();
}

static void close_for_memory(void) {
    if (!memory_guard_saved() || memory_guard_state_fits()) {
        const int states_allowed = state_saves_allowed();
        prepare_power_save("low memory");
        if (power_save_prepared && states_allowed) memory_guard_mark_saved();
    } else {
        persistent_memory_save();
        persistent_memory_flush();
    }
    crash_out_of_memory(memory_guard_saved());
}

int power_session_poll(void) {
    power_protocol_events events = {0};
    power_protocol_take(&events);

    if (events.sleep) {

        prepare_power_save("suspend");
        if (!pause_menu_is_active()) {
            pause_menu_toggle();
            menu_opened_for_sleep = 1;
            input_serial_at_sleep = pause_menu_input_serial();
        }
        image_writer_flush();
        acknowledge_power_save();
    }

    if (events.wake) {
        LOG_INFO(mux_module, "Received resume signal (SIGUSR2)");
        power_save_prepared = 0;
        unlink(power_save_ready_path);

        audio_bridge_apply_sample_rate();
        if (menu_opened_for_sleep && pause_menu_at_top_level() && pause_menu_input_serial() == input_serial_at_sleep)
            pause_menu_toggle();
        if (pause_menu_is_active()) audio_bridge_set_paused(1);
        menu_opened_for_sleep = 0;
        redraw_after_wake();
    }

    if (system_woke(&suspended_ns)) {
        LOG_INFO(mux_module, "Woke from sleep, redrawing the screen");
        redraw_after_wake();
    }

    finish_memory_save();
    const enum memory_stage memory = memory_guard_poll();
    if (memory == memory_stage_low) save_while_memory_is_low();

    if (events.exit_signal) {
        LOG_INFO(mux_module, "Received exit signal %d", events.exit_signal);
        if (!power_save_prepared) prepare_power_save("shutdown");
        return 1;
    }

    if (memory == memory_stage_critical) {
        close_for_memory();
        return 1;
    }

    return 0;
}
