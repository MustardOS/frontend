#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <common/base/options.h>
#include <common/compat/sdl.h>
#include <common/runtime/init.h>
#include <common/runtime/log.h>
#include <common/storage/fileio.h>
#include "../state/core_state.h"
#include "../state/gamestate.h"
#include "memory_guard.h"
#include "muxretro.h"

#define MEMORY_POLL_MS        1000
#define MEMORY_LOW_POLL_MS    250
#define MEMORY_SAVE_GAP_MS    300000
#define MEMORY_CRITICAL_POLLS 3

static const char memory_saved_path[] = RUN_PATH "pickles_memory_saved";

static long save_kb = 0;
static long close_kb = 0;
static long state_kb = 0;
static long headroom_kb = 0;
static int state_measured = 0;
static int warned = 0;
static int saved = 0;
static int critical_polls = 0;
static int cma_in_vmstat = 1;
static uint32_t next_poll_ms = 0;
static uint32_t next_save_ms = 0;
static uint32_t saved_ms = 0;

static long read_figure(const char *text, const char *name) {
    const size_t length = strlen(name);
    for (const char *line = text; line && *line; line = strchr(line, '\n')) {
        if (*line == '\n') line++;
        if (strncmp(line, name, length) == 0) return strtol(line + length, NULL, 10);
    }
    return -1;
}

static int read_text(const char *path, char *text, const size_t size) {
    const int descriptor = open(path, O_RDONLY | O_CLOEXEC);
    if (descriptor < 0) return 0;

    size_t used = 0;
    while (used < size - 1) {
        const ssize_t got = read(descriptor, text + used, size - 1 - used);
        if (got <= 0) break;
        used += (size_t) got;
    }
    close(descriptor);
    text[used] = '\0';
    return used > 0;
}

static long read_reserved_kb(const char *meminfo, char *text, const size_t size) {
    const long reserved = read_figure(meminfo, "CmaFree:");
    if (reserved >= 0) return reserved;
    if (!cma_in_vmstat) return 0;

    const long pages = read_text("/proc/vmstat", text, size) ? read_figure(text, "nr_free_cma ") : -1;
    if (pages < 0) {
        cma_in_vmstat = 0;
        return 0;
    }
    return pages * (sysconf(_SC_PAGESIZE) / 1024);
}

static int read_headroom(long *available, long *headroom) {
    static char meminfo[8192];
    static char vmstat[8192];
    if (!read_text("/proc/meminfo", meminfo, sizeof(meminfo))) return 0;

    const long unused = read_figure(meminfo, "MemFree:");
    const long active = read_figure(meminfo, "Active(file):");
    const long inactive = read_figure(meminfo, "Inactive(file):");
    const long swap = read_figure(meminfo, "SwapFree:");
    if (unused < 0 || active < 0 || inactive < 0) return 0;

    *available = unused + active + inactive - read_reserved_kb(meminfo, vmstat, sizeof(vmstat));
    if (*available < 0) *available = 0;
    *headroom = *available + (swap > 0 ? swap / 2 : 0);
    return 1;
}

void memory_guard_init(void) {
    save_kb = cfg_file_read_int(CONF_CONFIG_PATH "system/memory_save", 24) * 1024L;
    close_kb = cfg_file_read_int(CONF_CONFIG_PATH "system/memory_close", 12) * 1024L;
    unlink(memory_saved_path);
}

static void forget_old_save(const uint32_t now) {
    if (!saved || now - saved_ms < MEMORY_SAVE_GAP_MS) return;
    saved = 0;
    unlink(memory_saved_path);
}

static void measure_state(void) {
    if (state_measured) return;
    state_measured = 1;
    if (state_saves_allowed()) state_kb = (long) (core_state_reported_size(0, "memory check") / 1024);
}

enum memory_stage memory_guard_poll(void) {
    const uint32_t now = SDL_GetTicks();
    if ((save_kb <= 0 && close_kb <= 0) || now < next_poll_ms || !gamestate_autosave_is_armed())
        return memory_stage_fine;
    next_poll_ms = now + MEMORY_POLL_MS;

    long available = 0;
    if (!read_headroom(&available, &headroom_kb)) return memory_stage_fine;
    if (available < save_kb * 4) measure_state();
    forget_old_save(now);
    if (headroom_kb < save_kb + state_kb) next_poll_ms = now + MEMORY_LOW_POLL_MS;

    critical_polls = headroom_kb < close_kb ? critical_polls + 1 : 0;
    if (critical_polls >= MEMORY_CRITICAL_POLLS) {
        LOG_WARN(
            mux_module, "Memory is nearly gone, %ld MB left and %ld MB with swap", available / 1024, headroom_kb / 1024
        );
        return memory_stage_critical;
    }

    const long wanted = save_kb + state_kb;
    const int running_out = headroom_kb < wanted;
    if (!running_out && available >= close_kb) {
        if (headroom_kb >= wanted * 2 && available >= save_kb) warned = 0;
        return memory_stage_fine;
    }
    if (now < next_save_ms || (warned && !running_out)) return memory_stage_fine;

    warned = 1;
    next_save_ms = now + MEMORY_SAVE_GAP_MS;
    LOG_WARN(mux_module, "Memory is low, %ld MB left and %ld MB with swap", available / 1024, headroom_kb / 1024);
    return memory_stage_low;
}

int memory_guard_state_fits(void) {
    return headroom_kb > state_kb;
}

void memory_guard_mark_saved(void) {
    saved = 1;
    saved_ms = SDL_GetTicks();
    const int descriptor = open(memory_saved_path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (descriptor >= 0) close(descriptor);
}

int memory_guard_saved(void) {
    return saved;
}
