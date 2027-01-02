#include <stdlib.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <dirent.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <common/compat/sdl.h>
#include <common/platform/board.h>
#include <common/config/config.h>
#include <common/platform/device.h>
#include <common/platform/display.h>
#include <common/storage/fileio.h>
#include <common/runtime/crash.h>
#include <common/runtime/init.h>
#include <common/platform/input.h>
#include <common/storage/inotify.h>
#include <common/display/language.h>
#include <common/runtime/log.h>
#include <common/base/strutil.h>
#include <common/ui/common.h>
#include <common/ui/image.h>
#include <common/ui/nav.h>
#include "../ui/cheats.h"
#include "../cheevo/cheevo.h"
#include "../coreinfo/coreinfo.h"
#include "../state/memory_cheats.h"
#include "../state/content_hash.h"
#include "../state/gamestate.h"
#include "../macro/macro.h"
#include "../netplay/netplay.h"
#include "../link/link.h"
#include "subsystem.h"
#include "../state/manual.h"
#include "../state/optimised.h"
#include "../state/patch.h"
#include "../input/deck.h"
#include "../input/hotkeys.h"
#include "../input/kbm.h"
#include "remote.h"
#include "muxretro.h"
#include "../ui/options.h"
#include "../coredef/coredef.h"
#include "../ui/ui_loading.h"
#include "../state/bios_check.h"
#include "core.h"
#include "governor_boost.h"
#include "runahead.h"
#include "startup.h"
#include "../video/hw_render.h"
#include "../video/image_writer.h"
#include "../video/colour.h"
#include "../video/overlay_bridge.h"
#include "../video/overlay_library.h"
#include "paths.h"
#include "perf.h"
#include "power.h"
#include "power_protocol.h"
#include "../input/rumble.h"
#include "../settings/settings.h"
#include "../state/persistent.h"
#include "../state/history.h"

#include <common/platform/media.h>

#define RESUME_COOLDOWN_MS 1500
#define AUDIO_MAX_CATCHUP  3

#define DRAW_CATCHUP_UNDERRUNS 8
#define DRAW_CATCHUP_WINDOW_MS 2000
#define DRAW_CATCHUP_QUIET_MS  10000
#define UI_TASK_INTERVAL_MS    16

#define PPSSPP_AUDIO_LATENCY_FLOOR_MS 112

#define PERF_AUTODUMP_INTERVAL_MS 15000
#define SLOW_CORE_PACE_RATIO      0.98
#define PACE_CATCHUP_FRAMES       4.0
#define CHEEVO_STARTUP_WAIT_MS    5000
#define STARTUP_ADVANCE_LIMIT_MS  15000

static inotify_status *idle_ino = NULL;
static int mux_idle_state_exists = 0;
static unsigned mux_idle_state_changes = 0;
static unsigned last_seen_changes = 0;
static char state_dir[MAX_BUFFER_SIZE];
static char macro_dir[MAX_BUFFER_SIZE];
static int instance_lock_fd = -1;

static double target_fps = 60.0;
static double counter_ticks_to_ms = 0.0;
static int active_core_is_flycast = 0;
static int active_core_freezes_children = 0;
static int active_core_threaded_run = 0;
static int async_run_pending = 0;
static int children_frozen = 0;
static int children_lost_reported = 0;
static int children_seen = 0;
static uint32_t children_check_at = 0;
static int active_core_is_ppsspp = 0;

static double counter_elapsed_ms(const uint64_t start) {
    if (counter_ticks_to_ms == 0.0) counter_ticks_to_ms = 1000.0 / (double) SDL_GetPerformanceFrequency();
    return (double) (SDL_GetPerformanceCounter() - start) * counter_ticks_to_ms;
}

static int signal_child_processes(const int sig) {
    DIR *proc = opendir("/proc");
    if (!proc) return 0;

    int count = 0;
    const pid_t self = getpid();
    const struct dirent *entry;
    while ((entry = readdir(proc))) {
        char *end;
        const long pid = strtol(entry->d_name, &end, 10);
        if (*end || pid <= 0 || pid == self) continue;

        char path[64];
        snprintf(path, sizeof(path), "/proc/%ld/stat", pid);
        FILE *file = fopen(path, "r");
        if (!file) continue;

        char line[512];
        const int read_ok = fgets(line, sizeof(line), file) != NULL;
        fclose(file);
        if (!read_ok) continue;

        const char *close_paren = strrchr(line, ')');
        char state = 0;
        long parent = 0;
        if (!close_paren || sscanf(close_paren + 1, " %c %ld", &state, &parent) != 2) continue;
        if (parent != self || state == 'Z') continue;

        count++;
        if (sig) kill((pid_t) pid, sig);
    }

    closedir(proc);
    return count;
}

static void set_children_frozen(const int frozen) {
    if (!active_core_freezes_children || frozen == children_frozen) return;

    signal_child_processes(frozen ? SIGSTOP : SIGCONT);
    children_frozen = frozen;
    LOG_INFO(mux_module, "%s core child processes", frozen ? "Stopped" : "Resumed");
}

void core_freeze_child_processes(void) {
    set_children_frozen(1);
}

int core_child_process_lost(void) {
    return children_lost_reported;
}

static void ignore_broken_pipe(const int sig) {
    (void) sig;
}

static void check_child_processes(const uint32_t now, const uint32_t started) {
    if (!active_core_freezes_children) return;
    if (children_lost_reported) {
        if (!pause_menu_is_active()) pause_menu_toggle();
        return;
    }
    if (children_frozen || now < children_check_at) return;
    if (!children_seen && now - started < 10000) {
        children_check_at = now + 500;
        children_seen = signal_child_processes(0) > 0;
        return;
    }

    children_check_at = now + 500;
    if (signal_child_processes(0) > 0) {
        children_seen = 1;
        return;
    }

    children_lost_reported = 1;
    LOG_ERROR(mux_module, "Core child process has stopped");
    pause_menu_clear_toast();
    if (!pause_menu_is_active()) pause_menu_toggle();
    pause_menu_show_nav_hints();
    show_info_box(lang.muxretro.core_process_stopped, lang.muxretro.core_process_stopped_help, 0);
}

static int instance_lock_acquire(void) {
    const int fd = open(RETRO_INSTANCE_LOCK, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) {
        fprintf(stderr, "Could not open Pickles instance lock: %s\n", strerror(errno));
        return 0;
    }

    if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
        if (errno == EWOULDBLOCK || errno == EAGAIN)
            fprintf(stderr, "Pickles is already running; refusing to start another muxretro instance\n");
        else
            fprintf(stderr, "Could not acquire Pickles instance lock: %s\n", strerror(errno));
        close(fd);
        return 0;
    }

    if (ftruncate(fd, 0) != 0) {
        fprintf(stderr, "Could not update Pickles instance lock: %s\n", strerror(errno));
    } else if (dprintf(fd, "%ld\n", (long) getpid()) < 0) {
        fprintf(stderr, "Could not record the Pickles instance PID: %s\n", strerror(errno));
    }

    instance_lock_fd = fd;
    return 1;
}

static void instance_lock_release(void) {
    if (instance_lock_fd < 0) return;
    close(instance_lock_fd);
    instance_lock_fd = -1;
}

static void startup_advance(const int frames) {
    const uint32_t deadline = SDL_GetTicks() + STARTUP_ADVANCE_LIMIT_MS;
    int ran = 0;

    audio_bridge_set_muted(1);
    rumble_bridge_set_suppressed(1);
    hw_render_bridge_context_save();

    environment_set_fixed_frame_time(1);
    video_bridge_set_frame_skip(1);

    while (ran < frames && !MU_TICKS_PASSED(SDL_GetTicks(), deadline)) {
        if (environment_av_info_pending()) {
            hw_render_bridge_flush_core_commands();
            hw_render_bridge_context_restore();
            environment_apply_pending_av_info();
            hw_render_bridge_context_save();
        }

        input_bridge_begin_run();
        environment_notify_frame_time();
        current_core.retro_run();
        audio_bridge_discard_sample_fifo();
        ran++;
    }

    environment_set_fixed_frame_time(0);
    hw_render_bridge_flush_core_commands();
    hw_render_bridge_context_restore();
    audio_bridge_clear_queued();
    video_bridge_set_frame_skip(0);
    rumble_bridge_set_suppressed(0);
    audio_bridge_set_muted(0);

    LOG_INFO(mux_module, "Startup advanced %d of %d frames", ran, frames);
}

static double startup_elapsed_ms(const uint64_t start) {
    return counter_elapsed_ms(start);
}

static void startup_log_stage(const char *stage, uint64_t *stage_start) {
    LOG_INFO(mux_module, "Startup: %s took %.2f ms", stage, startup_elapsed_ms(*stage_start));
    *stage_start = SDL_GetPerformanceCounter();
}

void core_set_target_fps(const double new_fps) {
    if (new_fps <= 0.0) return;
    target_fps = new_fps;
    video_bridge_apply_fps_limit();
}

double core_get_target_fps(void) {
    return target_fps;
}

#define CONTENT_READAHEAD_MB 8

static void precache_content(const char *content_path, const int budget_mb) {
    if (budget_mb <= 0) return;

    const int fd = open(content_path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return;

    struct stat st;
    off_t len = fstat(fd, &st) == 0 ? st.st_size : 0;

    const off_t budget = (off_t) budget_mb * 1024 * 1024;
    if (len > budget) len = budget;

    if (len > 0) {
        posix_fadvise(fd, 0, len, POSIX_FADV_WILLNEED);
        LOG_INFO(mux_module, "Content precache: hinted %lld MiB of '%s'", (long long) (len >> 20), content_path);
    }

    close(fd);
}

static void *readahead_content(void *path) {
    const int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        static char chunk[256 * 1024];
        size_t total = 0;
        ssize_t got;
        while (total < (size_t) CONTENT_READAHEAD_MB * 1024 * 1024 && (got = read(fd, chunk, sizeof(chunk))) > 0)
            total += (size_t) got;
        close(fd);
    }
    free(path);
    return NULL;
}

static void start_content_readahead(const char *content_path) {
    char *path = strdup(content_path);
    pthread_t thread;
    if (!path || pthread_create(&thread, NULL, readahead_content, path) != 0) {
        free(path);
        return;
    }
    pthread_detach(thread);
}

static int hard_sync_enabled(void) {
    return session_settings.gpu_hard_sync;
}

static int build_state_dir(const char *core_path_arg, const char *content_path) {
    const char *base = strrchr(content_path, '/');
    base = base ? base + 1 : content_path;

    char content_stem[MAX_BUFFER_SIZE];
    if (!str_copy_checked(content_stem, sizeof(content_stem), base)) return 0;
    char *dot = strrchr(content_stem, '.');
    if (dot) *dot = '\0';

    char save_prefix[MAX_BUFFER_SIZE];
    if (!core_content_save_prefix(core_path_arg, content_path, save_prefix, sizeof(save_prefix))) return 0;

    const char *parts[] = {RETRO_STA_PATH, save_prefix, content_stem};
    if (!path_join_checked(state_dir, sizeof(state_dir), parts, A_SIZE(parts))) return 0;
    create_directories(state_dir, 0);
    return 1;
}

static int build_macro_dir(const char *core_path_arg, const char *content_path) {
    const char *base = strrchr(content_path, '/');
    base = base ? base + 1 : content_path;

    char content_stem[MAX_BUFFER_SIZE];
    if (!str_copy_checked(content_stem, sizeof(content_stem), base)) return 0;
    char *dot = strrchr(content_stem, '.');
    if (dot) *dot = '\0';

    char save_prefix[MAX_BUFFER_SIZE];
    if (!core_content_save_prefix(core_path_arg, content_path, save_prefix, sizeof(save_prefix))) return 0;

    const char *parts[] = {RETRO_MAC_PATH, save_prefix, content_stem};
    if (!path_join_checked(macro_dir, sizeof(macro_dir), parts, A_SIZE(parts))) return 0;
    create_directories(macro_dir, 0);
    return 1;
}

static int idle_saver_suppressed(void) {
    if (netplay_is_active()) return 1;
    return !session_settings.idle_in_game && !pause_menu_is_active();
}

static void idle_inhibit_publish(void) {
    static int published = 0;

    const int inhibit = !session_settings.idle_in_game && !pause_menu_is_active();
    if (inhibit == published) return;

    published = inhibit;

    if (inhibit) {
        write_text_to_file(IDLE_GAME_INHIBIT, "w", INT, (int) getpid());
    } else {
        remove(IDLE_GAME_INHIBIT);
    }
}

static void idle_poll(void) {
    if (!config.settings.power.idle.display) return;

    if (!idle_ino) {
        idle_ino = inotify_create();
        if (idle_ino) {
            inotify_track(idle_ino, "/run/muos", "idle_state", &mux_idle_state_exists, &mux_idle_state_changes);
            last_seen_changes = mux_idle_state_changes;
        }
    }
    if (!idle_ino) return;

    static unsigned check_countdown = 0;
    if (check_countdown > 0) {
        check_countdown--;
        return;
    }
    check_countdown = 15;

    inotify_check(idle_ino);

    if (!session_settings.idle_in_game) {
        last_seen_changes = mux_idle_state_changes;
        return;
    }

    static int was_paused = 0;
    static uint32_t resume_cooldown_until = 0;
    const int is_paused = pause_menu_is_active();
    if (was_paused && !is_paused) resume_cooldown_until = SDL_GetTicks() + RESUME_COOLDOWN_MS;
    was_paused = is_paused;

    static unsigned last_logged_changes = (unsigned) -1;
    if (mux_idle_state_changes != last_logged_changes) {
        last_logged_changes = mux_idle_state_changes;
        LOG_DEBUG(
            mux_module, "idle_poll: changes=%u exists=%d last_seen=%u paused=%d cooldown_remaining=%d",
            mux_idle_state_changes, mux_idle_state_exists, last_seen_changes, is_paused,
            (int) (resume_cooldown_until - SDL_GetTicks())
        );
    }

    if (mux_idle_state_changes != last_seen_changes && !gamestate_autosave_is_armed()) {
        LOG_DEBUG(mux_module, "idle_poll: discarded startup idle transition before gameplay began");
        last_seen_changes = mux_idle_state_changes;
        return;
    }

    if (mux_idle_state_exists && mux_idle_state_changes != last_seen_changes && !is_paused
        && SDL_GetTicks() >= resume_cooldown_until) {
        LOG_DEBUG(mux_module, "idle_poll: triggering pause_menu_toggle + persistent-memory save");
        pause_menu_toggle();

        persistent_memory_save();
        if (state_saves_allowed() && session_settings_auto_save_on_idle()) gamestate_autosave_save();
    }
    last_seen_changes = mux_idle_state_changes;
}

static double core_run_ema_ms = 0.0;

static int draw_catchup_active = 0;
static int draw_catchup_hold = 0;
static uint32_t draw_catchup_since_ms = 0;
static uint32_t draw_catchup_events = 0;
static uint32_t draw_catchup_quiet_ms = DRAW_CATCHUP_QUIET_MS;

static void draw_catchup_stop(void) {
    if (draw_catchup_active) LOG_INFO(mux_module, "Drawing keeps up again, every frame is shown");
    draw_catchup_active = 0;
    audio_bridge_set_catchup_floor(0, 0);
}

static unsigned draw_catchup_frames(const uint32_t now_ms) {
    const int held = draw_catchup_hold;
    draw_catchup_hold = 0;

    const uint32_t events = audio_bridge_underrun_event_count();
    const double frame_ms = 1000.0 / (target_fps > 0.0 ? target_fps : 60.0);

    if (session_settings.fps_limit != fps_limit_auto || netplay_is_active() || link_is_engaged()
        || hw_render_bridge_active() || active_core_threaded_run || core_content_needs_pacing()
        || !audio_bridge_is_active() || audio_bridge_is_muted()) {
        draw_catchup_stop();
        draw_catchup_since_ms = now_ms;
        draw_catchup_events = events;
        return 0;
    }

    if (!draw_catchup_active) {
        if (core_run_ema_ms <= 0.0 || core_run_ema_ms >= frame_ms) return 0;
        if (events < draw_catchup_events || now_ms - draw_catchup_since_ms > DRAW_CATCHUP_WINDOW_MS) {
            draw_catchup_since_ms = now_ms;
            draw_catchup_events = events;
            return 0;
        }
        if (events - draw_catchup_events < DRAW_CATCHUP_UNDERRUNS) return 0;

        draw_catchup_active = 1;
        draw_catchup_since_ms = now_ms;
        audio_bridge_set_catchup_floor((uint32_t) (frame_ms * 3.0), (uint32_t) (frame_ms * 2.0));
        LOG_INFO(mux_module, "Drawing falls behind, skipping drawn frames to keep the game at full speed");
    }

    const double short_ms = (double) audio_bridge_low_water_ms() - (double) audio_bridge_queued_ms();
    if (short_ms <= 0.0) {
        if (now_ms - draw_catchup_since_ms > draw_catchup_quiet_ms) {
            draw_catchup_stop();
            draw_catchup_quiet_ms *= 2;
            draw_catchup_since_ms = now_ms;
            draw_catchup_events = events;
        }
        return 0;
    }

    draw_catchup_since_ms = now_ms;
    if (core_run_ema_ms >= frame_ms * 1.5) return 0;
    draw_catchup_hold = !held && short_ms > frame_ms * 0.5;
    return 1;
}

static unsigned run_core_batch(const unsigned frames) {
    hw_render_bridge_context_save();
    unsigned ran = 0;

    if (frames == 1) frame_pacer_maybe_wait();

    for (unsigned i = 0; i < frames; i++) {
        const int is_last = i + 1 == frames || environment_av_info_pending();

        video_bridge_set_frame_skip(!is_last);
        input_bridge_begin_run();
        audio_bridge_notify_buffer_status();

        const int network_active = netplay_is_active();
        const int network_frame = network_active && netplay_is_playing();
        if (network_frame && !netplay_before_frame()) break;
        environment_notify_frame_time();
        if (is_last && !network_active) {
            runahead_before_frame(frames == 1);
        } else {
            runahead_settle_cheevo();
        }

        memory_cheats_apply();

        const uint64_t run_start = SDL_GetPerformanceCounter();
        current_core.retro_run();
        const double run_ms = counter_elapsed_ms(run_start);
        ran++;

        environment_pump_audio_callback();

        if (cheevo_needs_frame() && !runahead_cheevo_deferred()) {
            const uint64_t cheevo_frame_start = perf_begin();
            cheevo_do_frame();
            perf_end(perf_stage_cheevo_frame, cheevo_frame_start);
        }

        if (network_frame) netplay_after_frame();

        core_run_ema_ms = core_run_ema_ms <= 0.0 ? run_ms : core_run_ema_ms * 0.9 + run_ms * 0.1;
        perf_record(perf_stage_core, run_ms);

        audio_bridge_flush_sample_fifo();

        if (is_last) break;
    }

    rumble_bridge_commit();
    hw_render_bridge_flush_core_commands();
    hw_render_bridge_context_restore();
    video_bridge_set_frame_skip(0);
    return ran;
}

static void core_async_finish(void) {
    if (!async_run_pending) return;

    const double run_ms = run_thread_wait();
    async_run_pending = 0;

    video_bridge_set_staging(0);
    audio_bridge_set_staging(0);

    environment_pump_audio_callback();

    if (cheevo_needs_frame() && !runahead_cheevo_deferred()) {
        const uint64_t cheevo_frame_start = perf_begin();
        cheevo_do_frame();
        perf_end(perf_stage_cheevo_frame, cheevo_frame_start);
    }

    core_run_ema_ms = core_run_ema_ms <= 0.0 ? run_ms : core_run_ema_ms * 0.9 + run_ms * 0.1;
    perf_record(perf_stage_core, run_ms);

    audio_bridge_flush_sample_fifo();
    rumble_bridge_commit();
}

static int core_async_eligible(const unsigned frames) {
    return active_core_threaded_run && frames == 1 && !netplay_is_active() && !link_is_engaged()
           && (!hw_render_bridge_active() || hw_render_bridge_threadable()) && !environment_av_info_pending()
           && !session_settings.run_ahead;
}

static void core_run_hw_worker(void) {
    hw_render_bridge_worker_begin();
    current_core.retro_run();
    hw_render_bridge_worker_end();
}

static void core_async_kick(void) {
    frame_pacer_maybe_wait();

    video_bridge_set_frame_skip(0);
    input_bridge_begin_run();
    audio_bridge_notify_buffer_status();
    environment_notify_frame_time();
    runahead_before_frame(1);
    memory_cheats_apply();

    video_bridge_set_staging(1);
    audio_bridge_set_staging(1);
    async_run_pending = 1;

    if (hw_render_bridge_active()) {
        hw_render_bridge_threaded_prepare();
        run_thread_kick(core_run_hw_worker);
        return;
    }

    run_thread_kick(current_core.retro_run);
}

static double core_panel_rate(void) {
    const double reported = display_panel_refresh_hz();
    return reported > 0.0 ? reported : (double) frame_pacer_get_refresh_hz();
}

static int ppsspp_adaptive_frameskip_active(void);

int core_adapts_half_rate(void) {
    return active_core_is_flycast || ppsspp_adaptive_frameskip_active();
}

double core_pace_divisor(void) {
    return core_adapts_half_rate() ? audio_bridge_core_pace_divisor() : 1.0;
}

static int ppsspp_adaptive_frameskip_active(void) {
    if (!active_core_is_ppsspp) return 0;

    const char *auto_frameskip = options_get_value("ppsspp_auto_frameskip");
    const char *frameskip = options_get_value("ppsspp_frameskip");
    return auto_frameskip && strcmp(auto_frameskip, "enabled") == 0 && frameskip && strcmp(frameskip, "disabled") != 0
           && strcmp(frameskip, "0") != 0;
}

static double core_detected_pace_rate(void) {
    const double locked = audio_bridge_locked_content_fps();
    if (!ppsspp_adaptive_frameskip_active() || target_fps <= 0.0) return locked;

    const double recovery_floor = target_fps / 2.0;
    return locked > 0.0 && locked < recovery_floor ? recovery_floor : locked;
}

static double core_declared_pace_rate(void) {
    const double divisor = core_pace_divisor();
    if (target_fps <= 0.0 || divisor <= 1.0) return target_fps;

    return target_fps > 40.0 ? target_fps / divisor : target_fps;
}

static int core_declared_rate_needs_pacing(void) {
    const double panel = core_panel_rate();
    const double pace_rate = core_declared_pace_rate();
    return pace_rate > 0.0 && panel > 0.0 && pace_rate < panel * SLOW_CORE_PACE_RATIO;
}

int core_content_needs_pacing(void) {
    if (session_settings.fps_limit != fps_limit_auto || link_is_engaged()) return 0;
    if (audio_bridge_core_paced()) return 0;
    if (core_declared_rate_needs_pacing()) return 1;
    if (environment_frame_time_callback_active()) return 0;

    const double locked = audio_bridge_locked_content_fps();
    const double panel = core_panel_rate();
    return locked > 0.0 && locked < panel * SLOW_CORE_PACE_RATIO;
}

double core_auto_pace_target_ms(void) {
    if (!core_content_needs_pacing()) return 0.0;
    if (core_declared_rate_needs_pacing()) return 1000.0 / core_declared_pace_rate();

    const double locked = core_detected_pace_rate();
    const double pace_fps = locked > 0.0 ? locked : target_fps;
    return pace_fps > 0.0 ? 1000.0 / pace_fps : 0.0;
}

static double core_nominal_emulation_fps(void) {
    if (core_declared_rate_needs_pacing()) {
        const double divisor = core_pace_divisor();
        const double pace_rate = core_declared_pace_rate();
        return divisor > 1.0 ? pace_rate * divisor : target_fps;
    }

    const double locked = core_detected_pace_rate();
    if (core_content_needs_pacing() && locked > 0.0) {
        const double distance_25 = locked > 25.0 ? locked - 25.0 : 25.0 - locked;
        const double distance_50 = locked > 50.0 ? locked - 50.0 : 50.0 - locked;
        if (distance_25 < 1.0 || distance_50 < 1.0) return 50.0;
    }

    return target_fps > 0.0 ? target_fps : 60.0;
}

static double core_reported_emulation_fps(const double core_run_hz) {
    const double divisor = core_pace_divisor();
    if (divisor > 1.0) return core_run_hz * divisor;
    if (core_declared_rate_needs_pacing()) return core_run_hz;
    if (!core_content_needs_pacing()) return core_run_hz;

    const double locked = core_detected_pace_rate();
    if (locked <= 0.0) return core_run_hz;

    return core_run_hz * core_nominal_emulation_fps() / locked;
}

#define PRESENT_HOLD_LIMIT  30
#define STILL_SETTLE_FRAMES 8

static int present_held;
static int present_clean;
static int present_rested;
static unsigned still_frames;
static double still_deadline;
static unsigned present_hold_count;

static int hold_allowed(const double speed_multiplier) {
    return speed_multiplier > 0.9999 && speed_multiplier < 1.0001 && session_settings.fps_limit != fps_limit_none
           && !netplay_is_active() && !link_is_engaged();
}

static int present_can_hold(const double speed_multiplier) {
    return hold_allowed(speed_multiplier) && present_hold_count < PRESENT_HOLD_LIMIT;
}

static int still_ready(void) {
    return still_frames > STILL_SETTLE_FRAMES;
}

static int still_pace(const uint64_t frame_start, const double speed_multiplier) {
    if (!still_ready() || !hold_allowed(speed_multiplier) || session_settings.fps_limit != fps_limit_auto
        || !frame_pacer_vsync_effective() || core_content_needs_pacing()) {
        still_deadline = 0.0;
        return 0;
    }

    const double period_ms = 1000.0 / core_panel_rate();
    const double period = period_ms / counter_ticks_to_ms;
    const double now = (double) SDL_GetPerformanceCounter();
    if (still_deadline <= 0.0) still_deadline = (double) frame_start;

    still_deadline += period;
    if (still_deadline < now) still_deadline = now;
    if ((double) audio_bridge_queued_ms() > (double) audio_bridge_target_ms() + period_ms * 0.5)
        still_deadline += period;

    const uint64_t sleep_start = perf_begin();
    frame_pacer_rest_until((uint64_t) still_deadline);
    perf_end(perf_stage_pace_sleep, sleep_start);
    return 1;
}

static void pace_core_output(const uint64_t frame_start, const unsigned frames, const double speed_multiplier) {
    static double fps_limit_deadline = 0.0;
    static double fps_limit_target_ms = 0.0;

    const double budget_ms = target_fps > 0.0 ? 1000.0 / target_fps : 1000.0 / 60.0;
    const double spent_ms = counter_elapsed_ms(frame_start);

    const double slack_ms = budget_ms - spent_ms;
    const int faster = speed_multiplier > 1.0001;
    const int slower = speed_multiplier < 0.9999;
    const int core_managed_network = netplay_is_active() && netplay_core_managed();
    const int externally_paced_network = netplay_is_active() && !core_managed_network;

    const int auto_cadence =
        !faster && !slower
        && (core_managed_network || (session_settings.fps_limit == fps_limit_auto && !externally_paced_network));
    const int free_running = !faster && !slower && session_settings.fps_limit == fps_limit_none && !netplay_is_active();

    const int auto_deadline_paced =
        core_managed_network || (auto_cadence && (core_content_needs_pacing() || !frame_pacer_vsync_effective()));

    const uint64_t audio_wait_start = perf_begin();
    audio_bridge_drc_tick();
    perf_record(perf_stage_audio_queue, audio_bridge_queued_ms());
    if (auto_cadence || free_running || faster)
        audio_bridge_recover_cadence();
    else
        audio_bridge_wait_for_headroom(slack_ms > 0.0 ? (uint32_t) slack_ms : 0);
    perf_end(perf_stage_audio_wait, audio_wait_start);

    if (still_pace(frame_start, speed_multiplier)) {
        fps_limit_deadline = 0.0;
        fps_limit_target_ms = 0.0;
        return;
    }

    if (faster) {
        fps_limit_deadline = 0.0;
        fps_limit_target_ms = 0.0;
        return;
    }

    const double audio_target_ms = !slower ? core_auto_pace_target_ms() : 0.0;

    if (session_settings.fps_limit != fps_limit_50 && !slower && !auto_deadline_paced) {
        fps_limit_deadline = 0.0;
        fps_limit_target_ms = 0.0;
        return;
    }

    double target_ms = core_managed_network                         ? 1000.0 / target_fps
                       : session_settings.fps_limit == fps_limit_50 ? 20.0
                       : audio_target_ms > 0.0                      ? audio_target_ms
                                                                    : 1000.0 / target_fps;
    if (slower) target_ms /= speed_multiplier;

    const uint64_t now_counter = SDL_GetPerformanceCounter();

    // Every frame the core advanced costs a frame period, so a batch of N owes N of them...
    const double batch = frames > 0 ? (double) frames : 1.0;

    const double target_ticks = target_ms / counter_ticks_to_ms;
    const double batch_ticks = target_ticks * batch;
    const double target_change =
        target_ms > fps_limit_target_ms ? target_ms - fps_limit_target_ms : fps_limit_target_ms - target_ms;
    if (fps_limit_deadline <= 0.0 || fps_limit_deadline < (double) now_counter - target_ticks * PACE_CATCHUP_FRAMES
        || target_change > 0.01)
        fps_limit_deadline = (double) frame_start;
    fps_limit_target_ms = target_ms;

    fps_limit_deadline += batch_ticks;
    if (fps_limit_deadline > (double) now_counter) {
        const uint64_t sleep_start = perf_begin();
        frame_pacer_wait_until((uint64_t) fps_limit_deadline);
        perf_end(perf_stage_pace_sleep, sleep_start);
    }
}

void core_prime_audio(void) {
    if (!audio_bridge_is_active() || active_core_freezes_children || !audio_bridge_drc_output_frames()) return;
    runahead_settle_cheevo();
    runahead_invalidate();

    const unsigned max_frames = AUDIO_MAX_CATCHUP * 8;

    video_bridge_set_frame_skip(1);

    unsigned primed = 0;
    hw_render_bridge_context_save();
    while (primed < max_frames && audio_bridge_queued_ms() < audio_bridge_prefill_target_ms()) {
        const uint64_t before = audio_bridge_drc_output_frames();
        input_bridge_begin_run();
        audio_bridge_notify_buffer_status();
        current_core.retro_run();

        // These are real gameplay frames, so achievements have to see them too
        if (cheevo_needs_frame()) cheevo_do_frame();

        audio_bridge_flush_sample_fifo();
        primed++;
        if (audio_bridge_drc_output_frames() == before) break;
    }
    rumble_bridge_commit();
    hw_render_bridge_context_restore();

    video_bridge_set_frame_skip(0);
    audio_bridge_note_core_frames(primed);
}

static int stop_startup(const int core_opened) {
    if (core_opened) core_unload();
    loading_message_hide();
    audio_bridge_close();
    mux_input_close();
    sdl_cleanup();
    return EXIT_FAILURE;
}

static int abort_startup(const int core_opened) {
    governor_boost_end();
    return stop_startup(core_opened);
}

static int refuse_startup(const int core_opened, const char *path, const char *message) {
    governor_boost_end();
    const char *name = path ? strrchr(path, '/') : NULL;
    loading_prompt_close(lang.muxplore.error.general, name ? name + 1 : path ? path : "", message, lang.generic.close);
    return stop_startup(core_opened);
}

static int bios_allows_start(const char *core_path) {
    char missing[MAX_BUFFER_SIZE];
    const int listed = bios_check_missing(core_path, missing, sizeof(missing));
    if (listed <= 0) return 1;

    if (bios_check_ignored(core_path)) {
        LOG_INFO(mux_module, "BIOS files needed by %s were not found, starting anyway as ignored", core_path);
        return 1;
    }

    LOG_WARN(mux_module, "BIOS files needed by %s were not found", core_path);

    char description[MAX_BUFFER_SIZE * 4];
    snprintf(
        description, sizeof(description), "%s\n\n%s\n\n%s",
        listed > 1 ? lang.muxretro.bios_missing_any : lang.muxretro.bios_missing, missing, lang.muxretro.bios_ignore
    );

    if (!loading_prompt_confirm(lang.muxretro.bios_title, description)) return 0;

    bios_check_ignore(core_path);
    LOG_INFO(mux_module, "BIOS prompt ignored for %s, it will not be shown again", core_path);
    return 1;
}

static void media_notice_tick(const uint32_t now) {
    static uint32_t deadline;
    if (!config.settings.general.track_notice) return;
    if (deadline && !MU_TICKS_PASSED(now, deadline)) return;
    deadline = now + 1000;

    char track[512];
    if (!media_track_changed(track, sizeof(track))) return;
    char message[MAX_BUFFER_SIZE];
    snprintf(message, sizeof(message), "%s: %s", lang.muxmedia.now_playing, track);
    pause_menu_show_toast_timed(message, 3000);
}

int main(const int argc, char *argv[]) {
    if (argc == 2 && strcmp(argv[1], "--help") == 0) {
        startup_options_print_usage(stdout, argv[0]);
        return EXIT_SUCCESS;
    }
    if (argc == 2 && strcmp(argv[1], "--version") == 0) {
        printf("muxretro interface 1\n");
        return EXIT_SUCCESS;
    }
    startup_options startup;
    if (!startup_options_parse(argc, argv, &startup)) {
        if (startup.unknown_option) fprintf(stderr, "Unknown option: %s\n", startup.unknown_option);
        startup_options_print_usage(stderr, argv[0]);
        return EXIT_FAILURE;
    }

    if (!instance_lock_acquire()) return EXIT_FAILURE;

    struct sigaction broken_pipe = {.sa_handler = ignore_broken_pipe};
    sigemptyset(&broken_pipe.sa_mask);
    sigaction(SIGPIPE, &broken_pipe, NULL);

    const char *core_path_arg = startup.core_path;
    const char *content_path = startup.content_path;
    if (content_path && *content_path) start_content_readahead(content_path);
    const char *startup_message = startup.restarting ? lang.muxretro.content_restarting : lang.muxretro.content_loading;
    const uint64_t startup_start = SDL_GetPerformanceCounter();
    uint64_t startup_stage = startup_start;

    power_session_init();

    load_device(&device);
    load_config(&config);
    int show_startup_messages = config.visual.pickles_startup_messages;

    init_module("muxretro");
    crash_set_content(content_path, core_path_arg);
    LOG_DEBUG(mux_module, "init_module done");

    init_theme(1, 0);
    LOG_DEBUG(mux_module, "init_theme done");

    init_display();
    LOG_DEBUG(mux_module, "init_display done, renderer=%p", (void *) display_get_renderer());

    int power_on_pending = 0;
    if (file_exist(MUOS_SPL_LOAD)) {
        show_startup_messages = 0;
        power_on_pending = !startup.restarting;
    }

    board_init(device.board.name);
    mux_input_open();
    kbm_init();
    audio_bridge_warm_up();
    LOG_DEBUG(mux_module, "board_init/mux_input_open done");

    create_directories(RETRO_SRM_PATH "/", 1);
    create_directories(RETRO_PRO_PATH "/", 1);

    create_directories(COLOUR_FILTER_USER_DIR, 1);
    create_directories(COLOUR_SHADER_USER_DIR, 1);
    char overlay_dir[PATH_MAX];
    if (overlay_library_dir(overlay_dir, sizeof(overlay_dir))) create_directories(overlay_dir, 1);
    options_init_paths(core_path_arg, content_path);

    char optimised_core[MAX_BUFFER_SIZE];
    if (core_get_name(core_path_arg, optimised_core, sizeof(optimised_core)))
        optimised_init(optimised_core, content_path);

    governor_boost_begin("content startup");
    loading_startup_progress(startup_message, show_startup_messages);

    if (!startup.restarting && !bios_allows_start(core_path_arg)) {
        LOG_INFO(mux_module, "Launch stopped because the core has no BIOS");
        governor_boost_end();
        loading_message_hide();
        audio_bridge_close();
        mux_input_close();
        sdl_cleanup();
        return EXIT_SUCCESS;
    }
    loading_startup_progress(startup_message, show_startup_messages);

    if (core_open(core_path_arg) != 0) {
        LOG_ERROR(mux_module, "Failed to open core: %s", core_path_arg);
        return refuse_startup(0, core_path_arg, lang.muxretro.core_refused);
    }
    LOG_DEBUG(mux_module, "core_open done");
    startup_log_stage("frontend and core initialisation", &startup_stage);

    state_saves_init(core_path_arg);
    patch_manual_init(core_path_arg, content_path);
    perf_init();
    session_settings_init(core_path_arg, content_path);
    session_settings_launch_begin();
    audio_bridge_open_early();
    input_bridge_apply_analogue_ports_before_load();
    if (!coreinfo_feature_enabled(coreinfo_feature_run_ahead)) session_settings.run_ahead = 0;

    if (!build_state_dir(core_path_arg, content_path)) {
        LOG_ERROR(mux_module, "Save-state path is too long");
        return abort_startup(1);
    }
    if (!gamestate_init(state_dir)) {
        LOG_ERROR(mux_module, "Save-state path exceeds the supported length");
        return abort_startup(1);
    }

    char resume_path[512] = "";
    int load_blocked = 0;
    const int startup_netplay = startup.netplay_host || startup.netplay_address[0];
    int has_resume = !startup.fresh && !startup_netplay && state_saves_supported()
                     && gamestate_find_most_recent(resume_path, sizeof(resume_path), &load_blocked) == 0;
    loading_startup_progress(has_resume ? lang.muxretro.content_resuming : startup_message, show_startup_messages);

    const int precache_mb = session_settings_content_precache_mb(session_settings.content_precache);
    if (precache_mb > CONTENT_READAHEAD_MB) precache_content(content_path, precache_mb);

    if (startup.subsystem_ident[0]) {
        const char *slots[SUBSYSTEM_ROM_MAX];
        const int index = subsystem_find(startup.subsystem_ident);
        const int wanted = index >= 0 ? subsystem_list[index].rom_count : 0;

        for (int i = 0; i < wanted && i < SUBSYSTEM_ROM_MAX; i++)
            slots[i] = content_path;

        if (startup.single_screen) link_single_screen_set(1);
        link_set_mode(link_mode_local);

        if (wanted <= 0 || !subsystem_select(startup.subsystem_ident, slots, wanted))
            LOG_ERROR(
                mux_module, "Core has no '%s' subsystem, loading the single file instead", startup.subsystem_ident
            );
    }

    if (core_load_content(content_path) != 0) {
        LOG_ERROR(mux_module, "Failed to load content: %s", content_path);
        return refuse_startup(1, content_path, lang.muxretro.content_refused);
    }
    options_dirty = false;
    input_bridge_reapply_controller_ports();
    session_settings_apply_button_layout();
    LOG_DEBUG(mux_module, "core_load_content done");
    startup_log_stage("content load", &startup_stage);

    advisory_init(content_path);
    pause_menu_playtime_reset();

    if (device.board.has_network) cheevo_init(core_resolved_content_path);

    persistent_memory_init(core_path_arg, content_path);
    cheats_init(core_path_arg, content_path, core_resolved_content_path);
    manual_init(core_path_arg, content_path);
    overlay_bridge_init(core_path_arg, content_path);

    if (!build_macro_dir(core_path_arg, content_path)) {
        LOG_ERROR(mux_module, "Macro path is too long");
        return abort_startup(1);
    }
    macros_init(macro_dir);
    decks_init(RETRO_DEK_PATH);

    content_hash_request(content_path, core_resolved_content_path);

    options_capture_baseline();
    LOG_DEBUG(mux_module, "options_capture_baseline done, options_count=%d", options_count);

    if (device.board.has_network && coreinfo_feature_enabled(coreinfo_feature_netplay)
        && netplay_init(core_path_arg, content_path) != 0)
        LOG_WARN(mux_module, "Network Play secure transport could not be initialised");
    link_direct_init();

    display_set_hard_sync_query(hard_sync_enabled);
    display_set_idle_saver_suppressed_query(idle_saver_suppressed);
    display_set_stop_requested_query(power_protocol_pending);

    struct retro_system_av_info av_info = {0};
    hw_render_bridge_enter_core_call();
    current_core.retro_get_system_av_info(&av_info);
    core_cache_disc_count(mux_retro_disk_get_num_images());
    hw_render_bridge_exit_core_call();
    core_cache_system_av_info(&av_info);
    video_bridge_set_core_aspect(av_info.geometry.aspect_ratio);

    if (hw_render_bridge_active()) {
        hw_render_bridge_configure(av_info.geometry.max_width, av_info.geometry.max_height);
        LOG_DEBUG(mux_module, "hw_render_bridge_configure done");
    }

    core_set_target_fps(av_info.timing.fps > 0 ? av_info.timing.fps : 60.0);

    char loaded_core_name[64];
    const int core_name_available = core_get_name(core_path_arg, loaded_core_name, sizeof(loaded_core_name));
    active_core_is_flycast = core_name_available && strcmp(loaded_core_name, "flycast") == 0;
    audio_bridge_set_core_paced(core_name_available && coredef_sound_paced(loaded_core_name));
    active_core_is_ppsspp = core_name_available && strcmp(loaded_core_name, "ppsspp") == 0;
    active_core_freezes_children = core_name_available && coredef_freeze_children(loaded_core_name);
    active_core_threaded_run = core_name_available && coredef_threaded_run(loaded_core_name)
                               && (!hw_render_bridge_active() || hw_render_bridge_threadable()) && run_thread_start();
    if (active_core_threaded_run) LOG_INFO(mux_module, "Core runs on its own thread, overlapped with presenting");

    audio_bridge_set_latency_floor(active_core_is_ppsspp ? PPSSPP_AUDIO_LATENCY_FLOOR_MS : 0);
    audio_bridge_open(av_info.timing.sample_rate > 0 ? av_info.timing.sample_rate : 48000.0);
    LOG_DEBUG(mux_module, "audio_bridge_open done");

    video_bridge_init();
    LOG_DEBUG(mux_module, "video_bridge_init done");
    startup_log_stage("bridges and renderer setup", &startup_stage);

    int cheevo_connecting_background = 0;
    if (cheevo_is_starting()) {
        loading_startup_progress(lang.muxretro.cheevo.connecting, show_startup_messages);
        const uint32_t cheevo_deadline = SDL_GetTicks() + CHEEVO_STARTUP_WAIT_MS;
        while (cheevo_is_starting() && !MU_TICKS_PASSED(SDL_GetTicks(), cheevo_deadline)) {
            cheevo_tick();
            mux_run_timers();
            mux_draw_now();
            SDL_Delay(10);
        }
        if (cheevo_is_starting()) {
            cheevo_connecting_background = 1;
            LOG_INFO(mux_module, "RetroAchievements connection is continuing in the background");
        }
        loading_startup_progress(has_resume ? lang.muxretro.content_resuming : startup_message, show_startup_messages);
    }

    overlay_bridge_apply();
    mux_input_poll();
    input_bridge_suppress_held();

    int state_preserved = 0;
    if (state_saves_allowed()) state_preserved = gamestate_protect_mismatched_autosave();

    resume_path[0] = '\0';
    load_blocked = 0;
    has_resume = !startup.fresh && !startup_netplay && state_saves_allowed()
                 && gamestate_find_most_recent(resume_path, sizeof(resume_path), &load_blocked) == 0;

    int resume_disc_failed = 0;
    if (has_resume) {
        loading_startup_progress(lang.muxretro.content_resuming, show_startup_messages);
        const int warmup_frames = state_saves_warmup_frames();
        video_bridge_set_frame_skip(1);
        audio_bridge_set_muted(1);
        rumble_bridge_set_suppressed(1);

        if (warmup_frames > 0) {
            hw_render_bridge_context_save();
            for (int i = 0; i < warmup_frames; i++) {
                input_bridge_begin_run();
                current_core.retro_run();
            }
            hw_render_bridge_flush_core_commands();
            hw_render_bridge_context_restore();
        }
        audio_bridge_clear_queued();

        video_bridge_set_frame_skip(0);
        audio_bridge_set_muted(0);
        rumble_bridge_set_suppressed(0);

        startup_log_stage("save-state warm-up", &startup_stage);

        const int resume_result = gamestate_load_most_recent(&load_blocked, show_startup_messages);
        loading_startup_progress(lang.muxretro.content_resuming, show_startup_messages);
        if (resume_result == 0) {
            LOG_INFO(mux_module, "Auto-loaded most recent save state (after %d warm-up frames)", warmup_frames);
        } else if (resume_result == GAMESTATE_LOAD_DISC_FAIL)
            resume_disc_failed = 1;
        startup_log_stage("save-state restore", &startup_stage);
    } else {
        startup_log_stage("resume selection (no compatible state)", &startup_stage);
        if (!startup_netplay && !startup.subsystem_ident[0] && session_settings.startup_advance > 0) {
            startup_advance(session_settings.startup_advance);
            startup_log_stage("content startup advance", &startup_stage);
        }
    }

    pause_menu_init();
    colour_prepare(!hw_render_bridge_active() && session_settings.texture_filter == texture_filter_nearest);
    loading_message_hide();

    if (resume_disc_failed) pause_menu_show_toast(lang.muxretro.gamestate.disc_restore_failed);

    if (show_startup_messages && cheevo_connecting_background)
        pause_menu_show_toast_timed(lang.muxretro.cheevo.connecting_background, tst_wait_s);

    if (device.board.has_network && coreinfo_feature_enabled(coreinfo_feature_netplay)) {
        if (startup.netplay_invalid) {
            pause_menu_show_toast(lang.muxretro.netplay.startup_invalid);
        } else if (startup.netplay_host) {
            if (netplay_host(startup.netplay_port) != 0)
                pause_menu_show_toast(lang.muxretro.netplay.hosting_start_failed);
        } else if (startup.netplay_address[0]) {
            if (netplay_join(startup.netplay_address, startup.netplay_port) != 0)
                pause_menu_show_toast(lang.muxretro.netplay.startup_join_failed);
        }
    }
    LOG_DEBUG(
        mux_module, "pause_menu_init done: ui_screen=%p ui_pnl_header=%p ui_pnl_content=%p ui_pnl_footer=%p",
        (void *) ui_screen, (void *) ui_pnl_header, (void *) ui_pnl_content, (void *) ui_pnl_footer
    );

    if (core_active_patch_count > 0) {
        char patch_toast[64];
        snprintf(
            patch_toast, sizeof(patch_toast), lang.muxretro.information_screen.loaded_patches_toast,
            core_active_patch_count
        );
        pause_menu_show_toast(patch_toast);
    }

    if (state_preserved || load_blocked)
        pause_menu_show_toast_timed(lang.muxretro.gamestate.mismatch_notice, tst_wait_l * 3);

    const cheevo_status startup_cheevo_status = cheevo_get_status();
    if (show_startup_messages && !cheevo_connecting_background && startup_cheevo_status == cheevo_status_active) {
        cheevo_info startup_cheevo_info;
        cheevo_get_info(&startup_cheevo_info);
        if (startup_cheevo_info.notifications) pause_menu_show_toast_timed(lang.muxretro.cheevo.active, tst_wait_s);
    }

    session_settings_launch_ready();
    if (session_settings_launch_recovered()) {
        pause_menu_show_toast_timed(lang.muxretro.settings_screen.launch_recovered, tst_wait_s);
    } else if (show_startup_messages && optimised_status() == optimised_state_applied) {
        pause_menu_show_toast_timed(lang.muxretro.settings_screen.optimised_applied, tst_wait_s);
    }

    governor_boost_gameplay_start();
    governor_boost_end();

    LOG_SUCCESS(mux_module, "Running content at %.2f fps / %.0f Hz audio", target_fps, av_info.timing.sample_rate);
    LOG_INFO(mux_module, "Startup: ready in %.2f ms total", startup_elapsed_ms(startup_start));

    int quit = 0;
    const uint32_t content_started_at = SDL_GetTicks();
    int peeking = 0;
    int prev_paused = 0;
    uint64_t previous_audio_frames = 0;
    int peer_wait_visible = 0;
    int peer_wait_kind = 0;
    uint32_t peer_wait_redraw_at = 0;
    int netplay_governor_active = 0;

    uint32_t fps_frame_count = 0;
    uint32_t fps_last_update = SDL_GetTicks();

    uint32_t sram_flush_deadline = SDL_GetTicks() + (uint32_t) session_settings.sram_flush_seconds * 1000;
    uint32_t status_deadline = SDL_GetTicks() + TIMER_STATUS;

    uint32_t timeline_deadline = 0;
    uint32_t ui_task_deadline = 0;
    uint32_t perf_autodump_deadline = SDL_GetTicks() + PERF_AUTODUMP_INTERVAL_MS;
    int timeline_armed_ms = 0;

    pickles_remote_open();

    while (!quit) {
        int core_ran = 0;
        unsigned core_frames = 0;
        double speed_multiplier = 1.0;

        const uint64_t frame_start = SDL_GetPerformanceCounter();
        core_async_finish();
        const uint32_t loop_now = SDL_GetTicks();
        const uint64_t services_start = perf_begin();
        check_child_processes(loop_now, content_started_at);

        mux_input_poll();
        rumble_bridge_tick(loop_now);
        const uint64_t link_start = perf_begin();
        link_tick(loop_now, pause_menu_is_active());
        perf_end(perf_stage_service_link, link_start);
        if (cheevo_needs_tick()) {
            const uint64_t cheevo_tick_start = perf_begin();
            cheevo_tick();
            perf_end(perf_stage_cheevo_tick, cheevo_tick_start);
        }
        int netplay_active = netplay_is_active();
        if (netplay_active) {
            const uint64_t netplay_tick_start = perf_begin();
            netplay_tick();
            perf_end(perf_stage_netplay_tick, netplay_tick_start);
            netplay_active = netplay_is_active();
        }
        if (netplay_active != netplay_governor_active) {
            if (netplay_active)
                governor_boost_begin("Network Play session");
            else
                governor_boost_end();
            netplay_governor_active = netplay_active;
        }
        const uint64_t idle_start = perf_begin();
        idle_poll();
        idle_inhibit_publish();
        perf_end(perf_stage_service_idle, idle_start);
        perf_end(perf_stage_services, services_start);

        const uint64_t maintenance_start = perf_begin();
        const uint64_t power_start = perf_begin();
        const int power_requested = power_session_poll();
        perf_end(perf_stage_service_power, power_start);
        if (power_requested) {
            perf_end(perf_stage_maintenance, maintenance_start);
            quit = 1;
            continue;
        }
        const uint64_t saver_start = perf_begin();
        display_check_idle_saver();
        perf_end(perf_stage_service_saver, saver_start);
        const uint64_t controls_start = perf_begin();
        hotkeys_volume_bright_task();
        perf_end(perf_stage_service_controls, controls_start);
        const uint64_t gamestate_start = perf_begin();
        gamestate_publish_task();
        perf_end(perf_stage_service_gamestate, gamestate_start);
        if (persistent_memory_failure_unreported()) pause_menu_show_toast(lang.generic.save_fail);

        if (loop_now >= status_deadline) {
            const uint64_t status_start = perf_begin();
            status_task(NULL);
            pause_menu_update_header();
            perf_end(perf_stage_service_status, status_start);
            status_deadline = loop_now + TIMER_STATUS;
        }

        if (session_settings.sram_flush_seconds > 0 && loop_now >= sram_flush_deadline) {
            const uint64_t persistent_start = perf_begin();
            persistent_memory_save();
            perf_end(perf_stage_service_persistent, persistent_start);
            sram_flush_deadline = loop_now + (uint32_t) session_settings.sram_flush_seconds * 1000;
        }

        const int paused = pause_menu_is_active();
        pickles_remote_task(paused);
        const int network_menu_paused = netplay_menu_paused();
        const int game_link_paused = link_menu_paused();
        const int show_netplay_wait = netplay_menu_pause_requested() && !paused;
        const int show_game_link_wait = link_peer_menu_open() && !paused;
        const int show_peer_wait = show_netplay_wait || show_game_link_wait;
        const int peer_wait_kind_now = show_netplay_wait ? 1 : show_game_link_wait ? 2 : 0;

        if (show_peer_wait) {
            if (!peer_wait_visible || peer_wait_kind_now != peer_wait_kind
                || MU_TICKS_PASSED(loop_now, peer_wait_redraw_at)) {
                loading_message_show(
                    show_netplay_wait ? lang.muxretro.netplay.pause_menu_open : lang.muxretro.link.pause_menu_open
                );
                peer_wait_redraw_at = loop_now + 100;
            }
        } else if (peer_wait_visible) {
            loading_message_hide();
            peer_wait_redraw_at = 0;
        }
        peer_wait_visible = show_peer_wait;
        peer_wait_kind = peer_wait_kind_now;

        const int content_paused =
            network_menu_paused || game_link_paused || (paused && !netplay_is_playing() && !link_is_engaged());
        const int hotkey_paused = hotkeys_is_content_paused();

        if (!netplay_active && (content_paused || hotkey_paused)) governor_boost_gameplay_idle();
        set_children_frozen(content_paused || hotkey_paused);
        if (prev_paused && !content_paused) {
            core_prime_audio();
            video_bridge_reset_temporal();
        }

        prev_paused = content_paused;
        audio_bridge_set_paused(content_paused);

        const int timeline_ms = session_settings_timeline_interval_ms();
        if (timeline_ms != timeline_armed_ms) {
            timeline_armed_ms = timeline_ms;
            timeline_deadline = timeline_ms > 0 ? loop_now + (uint32_t) timeline_ms : 0;
        }

        const int timeline_interrupted = paused || hotkey_paused;
        const int timeline_allowed = timeline_ms > 0 && state_saves_allowed();

        if (timeline_ms > 0) {
            if (!timeline_allowed || (session_settings.timeline_reset && timeline_interrupted)) {
                timeline_deadline = loop_now + (uint32_t) timeline_ms;
            } else if (MU_TICKS_PASSED(loop_now, timeline_deadline)) {
                if (!timeline_interrupted) {
                    gamestate_timeline_save();
                } else {
                    LOG_DEBUG(mux_module, "Timeline save skipped while play was interrupted");
                }
                timeline_deadline = loop_now + (uint32_t) timeline_ms;
            }
        }

        int timeline_progress = 0;
        if (timeline_allowed && timeline_deadline && !MU_TICKS_PASSED(loop_now, timeline_deadline)) {
            const uint32_t remaining = timeline_deadline - loop_now;
            const uint32_t elapsed = remaining < (uint32_t) timeline_ms ? (uint32_t) timeline_ms - remaining : 0;
            timeline_progress = (int) ((uint64_t) elapsed * 1000U / (uint32_t) timeline_ms);
        }
        pause_menu_set_timeline_progress(
            session_settings.timeline_bar && timeline_allowed && !timeline_interrupted, timeline_progress
        );
        perf_end(perf_stage_maintenance, maintenance_start);

        int run_gameplay = 0;
        int hold_present = 0;
        uint64_t control_start = perf_begin();
        if (paused) {
            if (!netplay_is_playing()) cheevo_idle();
            const int peek = pause_menu_peek_allowed() && mux_input_pressed(mux_input_menu);
            if (peek != peeking) {
                peeking = peek;
                display_set_ui_hidden(peek);

                if (!peek) {
                    pause_menu_sync_input_mask();
                    mux_repaint(ui_screen);
                }
            }

            if (!peek) {
                if (pause_menu_tick()) quit = 1;
            }
            if (hotkeys_is_quit_requested()) {
                if (!video_bridge_power_off() && config.visual.blackfade) fade_out_screen_forced();
                quit = 1;
            }

            if (!quit && ((netplay_is_playing() && !network_menu_paused) || (link_is_engaged() && !game_link_paused)))
                run_gameplay = 1;
            else {
                perf_end(perf_stage_control, control_start);
                control_start = 0;
                SDL_Delay(10);
            }
        } else if (peeking) {
            peeking = 0;
            display_set_ui_hidden(0);
            mux_repaint(ui_screen);
        } else if (hotkeys_task()) {
            LOG_DEBUG(mux_module, "main: menu released without a hotkey combo, toggling pause");
            pause_menu_toggle();
        } else if (hotkeys_is_manual_requested()) {
            pause_menu_toggle();
            manual_menu_open();
        } else if (hotkeys_is_quit_requested()) {
            audio_bridge_set_paused(1);
            if (!video_bridge_power_off() && config.visual.blackfade) fade_out_screen_forced();
            quit = 1;
        } else if (netplay_blocks_core()) {
            perf_end(perf_stage_control, control_start);
            control_start = 0;
            SDL_Delay(5);
        } else if (network_menu_paused || game_link_paused) {
            perf_end(perf_stage_control, control_start);
            control_start = 0;
            SDL_Delay(10);
        } else if (hotkeys_is_content_paused()) {
            if (!netplay_is_playing()) cheevo_idle();
            perf_end(perf_stage_control, control_start);
            control_start = 0;
            SDL_Delay(10);
        } else {
            run_gameplay = 1;
        }
        perf_end(perf_stage_control, control_start);

        if (quit) {
            perf_frame_complete(0);
            break;
        }

        if (run_gameplay) {
            audio_bridge_apply_pending_min_latency();
            environment_apply_pending_av_info();

            static double ff_frame_credit = 0.0;
            speed_multiplier = !netplay_active ? hotkeys_speed_multiplier() : 1.0;
            audio_bridge_set_speed_multiplier(speed_multiplier);

            const int ff_active = speed_multiplier > 1.0001;
            const int slowmo_active = speed_multiplier < 0.9999;

            const uint64_t audio_frames = audio_bridge_drc_output_frames();
            const int audio_advanced = audio_frames > previous_audio_frames;
            previous_audio_frames = audio_frames;

            unsigned frames = 1;
            if (ff_active) {
                ff_frame_credit += speed_multiplier - 1.0;
                const unsigned extra = (unsigned) ff_frame_credit;
                frames += extra;
                ff_frame_credit -= (double) extra;
            } else if (audio_advanced && !netplay_active && audio_bridge_is_prefilling()
                       && session_settings.fps_limit != fps_limit_50 && !slowmo_active
                       && audio_bridge_queued_ms() < audio_bridge_low_water_ms()) {
                ff_frame_credit = 0.0;
                unsigned extra = AUDIO_MAX_CATCHUP;

                if (hw_render_bridge_active()) {
                    extra = 0;
                } else if (core_run_ema_ms > 0.0) {
                    const double headroom = 1000.0 / target_fps / core_run_ema_ms - 1.0;
                    if (headroom <= 0.0) {
                        extra = 0;
                    } else if (headroom < (double) AUDIO_MAX_CATCHUP) {
                        extra = (unsigned) headroom;
                    }
                }

                frames = 1 + extra;
            } else {
                ff_frame_credit = 0.0;
                if (audio_advanced && !slowmo_active && !audio_bridge_is_prefilling())
                    frames += draw_catchup_frames(loop_now);
            }
            hold_present = draw_catchup_hold && frames > 1;

            unsigned ran_frames;
            if (core_async_eligible(frames)) {
                core_async_kick();
                ran_frames = 1;
            } else {
                ran_frames = run_core_batch(frames);
            }
            audio_bridge_note_core_frames(ran_frames);
            core_ran = ran_frames > 0;
            core_frames = ran_frames;

            if (core_ran) {
                gamestate_autosave_arm();
                perf_note_batch(ran_frames);
                perf_record(perf_stage_frame_delay, frame_pacer_get_delay_ms());

                if (!netplay_active && !slowmo_active) {
                    const double frame_budget_ms = session_settings.fps_limit == fps_limit_50
                                                       ? 20.0
                                                       : 1000.0 / (target_fps > 0.0 ? target_fps : 60.0);
                    governor_boost_gameplay_pressure(core_run_ema_ms, frame_budget_ms);
                }
            }

            fps_frame_count += ran_frames;
            const uint32_t now_ticks = SDL_GetTicks();
            const uint32_t fps_elapsed = now_ticks - fps_last_update;
            if (fps_elapsed >= 1000) {
                const double vfps = (double) fps_frame_count * 1000.0 / (double) fps_elapsed;
                const double effective_fps = core_reported_emulation_fps(vfps);
                perf_note_rates(vfps, effective_fps);
                pickles_remote_set_fps(effective_fps);

                if (session_settings.show_fps) {
                    char fps_text[256];
                    if (session_settings.show_fps == show_fps_detailed) {
                        perf_format_hud(fps_text, sizeof(fps_text), effective_fps);
                    } else {
                        snprintf(fps_text, sizeof(fps_text), "%.2f", effective_fps);
                    }
                    pause_menu_set_fps_text(fps_text);
                }

                if (!netplay_active) {
                    if (slowmo_active) {
                        governor_boost_gameplay_idle();
                    } else {
                        const double governor_target =
                            session_settings.fps_limit == fps_limit_50 ? 50.0 : core_nominal_emulation_fps();
                        governor_boost_gameplay_update(effective_fps, governor_target, ff_active);
                    }
                }

                pause_menu_update_header();
                fps_frame_count = 0;
                fps_last_update = now_ticks;
            }
        }

        const uint64_t ui_tick_start = perf_begin();
        environment_present_pending_message();
        pause_menu_service_tick(loop_now);
        advisory_tick(loop_now);
        media_notice_tick(loop_now);

        const int paused_now = pause_menu_is_active();
        const int ui_visible = paused_now || peer_wait_visible;

        if (ui_visible) {
            image_async_tick();
            if (!peeking) display_set_ui_hidden(0);
        } else {
            const int hud_active = pause_menu_gameplay_hud_active();
            display_set_ui_hidden(!hud_active);
        }
        perf_end(perf_stage_ui_logic, ui_tick_start);

        const uint64_t video_start = core_ran ? perf_begin() : 0;
        video_bridge_commit_staged();
        audio_bridge_commit_staged();
        video_bridge_flush_frame();
        if (power_on_pending && core_ran && video_bridge_power_on() >= 0) power_on_pending = 0;
        perf_end(perf_stage_video, video_start);
        if (ui_visible && MU_TICKS_PASSED(loop_now, ui_task_deadline)) {
            const uint64_t ui_task_start = perf_begin();
            focus_scroll_tick();
            mux_run_timers();
            perf_end(perf_stage_ui_task, ui_task_start);
            ui_task_deadline = loop_now + UI_TASK_INTERVAL_MS;
        } else if (!ui_visible) {
            ui_task_deadline = loop_now;
        }

        const int static_frame = core_ran && video_bridge_take_static_frame();
        const int still = static_frame && !ui_visible && present_clean && display_frame_static();
        if (core_ran) still_frames = still ? still_frames + 1 : 0;
        present_held = still && still_ready() && present_can_hold(speed_multiplier);
        present_hold_count = present_held ? present_hold_count + 1 : 0;
        if (present_held) present_rested = 1;

        if (!present_held && !(hold_present && !ui_visible)) {
            const uint64_t present_start = core_ran ? perf_begin() : 0;
            if (display_ui_is_hidden()) {
                if (!video_bridge_scanout_present()) display_composite_frame();
            } else {
                const uint64_t present_before_refresh = display_present_serial();
                mux_draw_now();
                if (core_ran && display_present_serial() == present_before_refresh) display_composite_frame();
            }
            perf_end(perf_stage_present, present_start);
            present_clean = display_ui_is_hidden();
            if (core_ran) perf_note_present();

            if (core_ran) frame_pacer_after_present();

            static uint64_t last_present_counter = 0;
            const uint64_t present_counter = SDL_GetPerformanceCounter();
            if (core_ran && last_present_counter && !present_rested && !ui_visible && speed_multiplier > 0.9999
                && speed_multiplier < 1.0001 && !netplay_is_active() && target_fps > 0.0)
                governor_boost_gameplay_cadence(
                    (double) (present_counter - last_present_counter) * 1000.0 / (double) SDL_GetPerformanceFrequency(),
                    1000.0 / target_fps
                );
            last_present_counter = core_ran ? present_counter : 0;
            present_rested = 0;
        }
        if (cheevo_needs_present_tick()) cheevo_present_tick();

        if (perf_capture_is_automatic() && loop_now >= perf_autodump_deadline) {
            perf_export_trace(RETRO_SHARE_PATH "performance.csv");
            perf_autodump_deadline = loop_now + PERF_AUTODUMP_INTERVAL_MS;
        }

        if (core_ran) pace_core_output(frame_start, core_frames, speed_multiplier);
        perf_frame_complete(core_ran);
    }

    core_async_finish();
    run_thread_stop();

    if (perf_is_capture_active()) {
        if (perf_export_trace(RETRO_SHARE_PATH "performance.csv") == 0)
            LOG_INFO(mux_module, "Performance capture written to " RETRO_SHARE_PATH "performance.csv");
    }

    video_bridge_scanout_leave();
    display_mirror_to_fb();
    display_set_composite_suppressed(1);

    if (peer_wait_visible) loading_message_hide();
    if (netplay_governor_active) governor_boost_end();

    advisory_shutdown();
    pause_menu_shutdown();
    netplay_shutdown();
    gamestate_publish_flush();
    history_shutdown();
    state_shutdown();
    cheevo_shutdown();
    set_children_frozen(0);
    image_writer_shutdown();
    gamestate_shutdown();
    pickles_remote_close();
    governor_boost_shutdown();
    runahead_shutdown();
    overlay_bridge_shutdown();
    audio_bridge_close();
    rumble_bridge_shutdown();

    persistent_memory_save();
    persistent_memory_shutdown();

    core_prepare_content_unload();
    hw_render_bridge_prepare_core_unload();
    core_unload_content();
    video_bridge_shutdown();
    core_unload();

    if (dir_exist(RETRO_EXT_PATH)) remove_directory_recursive(RETRO_EXT_PATH);

    mux_input_close();
    if (core_restart_requested) {
        sdl_cleanup();
    } else {
        sdl_cleanup_exit();
    }

    remove(IDLE_GAME_INHIBIT);

    if (core_restart_requested) {
        char subsystem_arg[80] = "";
        if (link_local_pending()) snprintf(subsystem_arg, sizeof(subsystem_arg), "--subsystem=%s", link_local_ident());

        char fresh_arg[] = "--fresh";
        char restart_arg[] = "--restart";
        char single_arg[] = "--single-screen";

        char *restart_argv[8];
        int arg_count = 0;

        restart_argv[arg_count++] = argv[0];
        restart_argv[arg_count++] = core_file_path;
        restart_argv[arg_count++] = core_content_path;
        restart_argv[arg_count++] = fresh_arg;
        restart_argv[arg_count++] = restart_arg;

        if (subsystem_arg[0]) restart_argv[arg_count++] = subsystem_arg;
        if (link_single_screen_setting()) restart_argv[arg_count++] = single_arg;

        restart_argv[arg_count] = NULL;
        execvp(restart_argv[0], restart_argv);
        LOG_ERROR(mux_module, "Failed to re-exec for restart (%s), exiting instead", strerror(errno));
    }

    instance_lock_release();
    if (pause_menu_content_switch_requested()) return CONTENT_SWITCH_EXIT_STATUS;
    return EXIT_SUCCESS;
}
