#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ucontext.h>
#include <unistd.h>
#include <common/runtime/crash.h>
#include <common/base/options.h>
#include <common/base/strutil.h>
#include <common/content/core/coredb.h>
#include <common/storage/fileio.h>
#include <common/ui/common.h>

#define CRASH_LOG    "/opt/muos/log/crash.log"
#define CRASH_MEMORY "MEMORY"

#define CRASH_RANGE_MAX   160
#define CRASH_STACK_WORDS 512

struct crash_range {
    uintptr_t start;
    uintptr_t end;
};

struct crash_point {
    uintptr_t code;
    uintptr_t caller;
    uintptr_t stack;
};

struct crash_report {
    char module[64];
    char signal[16];
    char address[32];
    char reason[32];
    char content[MAX_BUFFER_SIZE];
    char core[MAX_BUFFER_SIZE];
};

enum crash_place {
    crash_place_unknown = 0,
    crash_place_core,
    crash_place_graphics,
    crash_place_self,
    crash_place_card
};

static char crash_module_name[MAX_BUFFER_SIZE];
static char crash_content_name[MAX_BUFFER_SIZE];
static char crash_core_name[MAX_BUFFER_SIZE];

static struct crash_range crash_ranges[CRASH_RANGE_MAX];
static uintptr_t crash_stack[CRASH_STACK_WORDS];

static mux_dialogue crash_dlg;
static int crash_dlg_active = 0;

static mux_dialogue power_loss_dlg;
static int power_loss_dlg_active = 0;

static const char *crash_sig_name(const int sig) {
    switch (sig) {
        case SIGSEGV:
            return "SIGSEGV";
        case SIGABRT:
            return "SIGABRT";
        case SIGBUS:
            return "SIGBUS";
        case SIGFPE:
            return "SIGFPE";
        default:
            return "SIGUNKNOWN";
    }
}

static void write_hex_addr(const int fd, const uintptr_t val) {
    const size_t digits = sizeof(uintptr_t) * 2;
    char buf[2 + sizeof(uintptr_t) * 2];

    buf[0] = '0';
    buf[1] = 'x';

    for (size_t i = 0; i < digits; i++) {
        const char hex[] = "0123456789abcdef";
        buf[2 + i] = hex[val >> ((digits - 1 - i) * 4) & 0xf];
    }

    const ssize_t r = write(fd, buf, 2 + digits);
    (void) r;
}

static void write_text(const int fd, const char *text) {
    const ssize_t r = write(fd, text, strlen(text));
    (void) r;
}

static void write_field(const int fd, const char *name, const char *value) {
    write_text(fd, name);
    write_text(fd, " ");
    write_text(fd, value);
    write_text(fd, "\n");
}

static void write_field_addr(const int fd, const char *name, const uintptr_t value) {
    write_text(fd, name);
    write_text(fd, " ");
    write_hex_addr(fd, value);
    write_text(fd, "\n");
}

static struct crash_point crash_point_from(const void *ucontext) {
    struct crash_point point = {0};
    if (!ucontext) return point;

    const mcontext_t *machine = &((const ucontext_t *) ucontext)->uc_mcontext;
#if defined(__aarch64__)
    point.code = (uintptr_t) machine->pc;
    point.caller = (uintptr_t) machine->regs[30];
    point.stack = (uintptr_t) machine->sp;
#elif defined(__arm__)
    point.code = (uintptr_t) machine->arm_pc;
    point.caller = (uintptr_t) machine->arm_lr;
    point.stack = (uintptr_t) machine->arm_sp;
#elif defined(__mips__)
    point.code = (uintptr_t) machine->pc;
    point.caller = (uintptr_t) machine->gregs[31];
    point.stack = (uintptr_t) machine->gregs[29];
#elif defined(__x86_64__)
    point.code = (uintptr_t) machine->gregs[REG_RIP];
    point.stack = (uintptr_t) machine->gregs[REG_RSP];
#endif
    return point;
}

static int read_code_ranges(void) {
    const int maps = open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
    if (maps < 0) return 0;

    char chunk[4096];
    struct crash_range range = {0};
    int count = 0;
    int field = 0;
    int letter = 0;
    ssize_t got;

    while (count < CRASH_RANGE_MAX && (got = read(maps, chunk, sizeof(chunk))) > 0) {
        for (ssize_t i = 0; i < got && count < CRASH_RANGE_MAX; i++) {
            const char c = chunk[i];
            if (c == '\n') {
                range = (struct crash_range) {0};
                field = 0;
                letter = 0;
            } else if (field < 2) {
                uintptr_t *side = field ? &range.end : &range.start;
                if (c == '-' || c == ' ')
                    field++;
                else
                    *side = *side << 4 | (uintptr_t) (c <= '9' ? c - '0' : c - 'a' + 10);
            } else if (field == 2 && ++letter == 3) {
                if (c == 'x') crash_ranges[count++] = range;
                field = 3;
            }
        }
    }

    close(maps);
    return count;
}

static void write_stack_code(const int fd, const uintptr_t stack) {
    const int count = read_code_ranges();
    const int memory = open("/proc/self/mem", O_RDONLY | O_CLOEXEC);
    if (memory < 0) return;

    const ssize_t got = pread(memory, crash_stack, sizeof(crash_stack), (off_t) stack);
    close(memory);

    for (size_t i = 0; got > 0 && i < (size_t) got / sizeof(uintptr_t); i++) {
        for (int r = 0; r < count; r++) {
            if (crash_stack[i] < crash_ranges[r].start || crash_stack[i] >= crash_ranges[r].end) continue;
            write_field_addr(fd, "stack", crash_stack[i]);
            break;
        }
    }
}

static void write_report(const int fd, const int sig, const siginfo_t *info) {
    write_field(fd, "module", crash_module_name);
    write_field(fd, "signal", crash_sig_name(sig));
    if (info) {
        write_field_addr(fd, "address", (uintptr_t) info->si_addr);
        write_field_addr(fd, "reason", (uintptr_t) info->si_code);
    }
    if (crash_content_name[0]) write_field(fd, "content", crash_content_name);
    if (crash_core_name[0]) write_field(fd, "core", crash_core_name);
}

void crash_out_of_memory(const int saved) {
    const int fd = open(MUOS_CRS_LOAD, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return;

    write_field(fd, "module", crash_module_name);
    write_field(fd, "signal", CRASH_MEMORY);
    write_field(fd, "reason", saved ? "saved" : "unsaved");
    if (crash_content_name[0]) write_field(fd, "content", crash_content_name);
    if (crash_core_name[0]) write_field(fd, "core", crash_core_name);
    close(fd);
}

static void write_crash_log(const int sig, const siginfo_t *info, const void *ucontext) {
    const int fd = open(CRASH_LOG, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return;

    const struct crash_point point = crash_point_from(ucontext);

    write_report(fd, sig, info);
    write_field_addr(fd, "code", point.code);
    write_field_addr(fd, "caller", point.caller);
    write_stack_code(fd, point.stack);
    write_text(fd, "\n");

    const int maps = open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
    if (maps >= 0) {
        char chunk[4096];
        ssize_t got;
        while ((got = read(maps, chunk, sizeof(chunk))) > 0)
            if (write(fd, chunk, (size_t) got) != got) break;
        close(maps);
    }
    close(fd);
}

static void crash_signal_handler(int sig, siginfo_t *info, void *ucontext) {
    int fd = open(MUOS_CRS_LOAD, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        write_report(fd, sig, info);
        close(fd);
    }

    fd = open(MUOS_ACT_LOAD, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        const ssize_t r = write(fd, "launcher", 8);
        (void) r;
        close(fd);
    }

    fd = open(SAFE_QUIT, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) close(fd);

    write_crash_log(sig, info, ucontext);

    _exit(1);
}

void crash_init(const char *module_name) {
    snprintf(crash_module_name, sizeof(crash_module_name), "%s", module_name);

    struct sigaction sa = {0};
    sa.sa_sigaction = crash_signal_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_SIGINFO;

    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGABRT, &sa, NULL);
    sigaction(SIGBUS, &sa, NULL);
    sigaction(SIGFPE, &sa, NULL);
}

static const char *path_base(const char *path) {
    const char *base = path ? strrchr(path, '/') : NULL;
    return base ? base + 1 : path ? path : "";
}

void crash_set_content(const char *content_path, const char *core_path) {
    snprintf(crash_content_name, sizeof(crash_content_name), "%s", path_base(content_path));
    snprintf(crash_core_name, sizeof(crash_core_name), "%s", path_base(core_path));

    str_nonew(crash_content_name);
    str_nonew(crash_core_name);
}

static void read_field(const char *text, const char *name, char *out, const size_t out_size) {
    const size_t name_len = strlen(name);
    out[0] = '\0';

    for (const char *line = text; line && *line; line = strchr(line, '\n'), line = line ? line + 1 : NULL) {
        if (strncmp(line, name, name_len) != 0 || line[name_len] != ' ') continue;

        const char *value = line + name_len + 1;
        snprintf(out, out_size, "%.*s", (int) strcspn(value, "\n"), value);
        return;
    }
}

static int find_mapping(const char *maps, const uintptr_t address, char *path, const size_t path_size) {
    for (const char *line = maps; line && *line; line = strchr(line, '\n'), line = line ? line + 1 : NULL) {
        unsigned long start = 0;
        unsigned long end = 0;
        int name_at = 0;

        if (sscanf(line, "%lx-%lx %*s %*s %*s %*s%n", &start, &end, &name_at) < 2 || !name_at) continue;
        if (address < start || address >= end) continue;

        const char *name = line + name_at;
        name += strspn(name, " ");
        snprintf(path, path_size, "%.*s", (int) strcspn(name, "\n"), name);
        return 1;
    }

    return 0;
}

static enum crash_place place_of_code(const char *maps, const uintptr_t address, const char *core) {
    static const char *const graphics[] = {"libmali",       "libMali",   "libEGL",      "libGLES",
                                           "libGLdispatch", "libOpenGL", "libGLX",      "libgbm",
                                           "libvulkan",     "libIMG",    "libusc",      "libsrv",
                                           "libpvr",        "libPVR",    "libglslcomp", "libgallium"};

    char path[MAX_BUFFER_SIZE];
    if (!find_mapping(maps, address, path, sizeof(path))) return crash_place_unknown;

    const char *base = path_base(path);
    if (!path[0] || str_startswith(path, "/memfd:") || strstr(path, " (deleted)"))
        return core[0] ? crash_place_core : crash_place_unknown;
    if (core[0] && strcmp(base, core) == 0) return crash_place_core;
    if (str_startswith(base, "mux") || str_startswith(base, "libmu")) return crash_place_self;

    for (size_t i = 0; i < sizeof(graphics) / sizeof(graphics[0]); i++)
        if (str_startswith(base, graphics[i])) return crash_place_graphics;

    return crash_place_unknown;
}

static int lost_file(const struct crash_report *report, const char *maps) {
    if (strcmp(report->signal, "SIGBUS") != 0 || strtoul(report->reason, NULL, 16) != BUS_ADRERR) return 0;

    char path[MAX_BUFFER_SIZE];
    return find_mapping(maps, (uintptr_t) strtoull(report->address, NULL, 16), path, sizeof(path)) && path[0] == '/'
           && !str_startswith(path, "/dev/") && !str_startswith(path, "/memfd:");
}

static enum crash_place place_of_crash(const struct crash_report *report) {
    char *log = read_all_char_from(CRASH_LOG);
    const int sent = strtoul(report->reason, NULL, 16) == SI_USER;
    const char *maps = log && !sent ? strstr(log, "\n\n") : NULL;
    enum crash_place place = crash_place_unknown;

    if (maps && lost_file(report, maps + 2)) {
        place = crash_place_card;
    } else if (maps) {
        for (const char *line = log; line < maps; line = strchr(line, '\n') + 1) {
            const int on_stack = str_startswith(line, "stack ");
            if (!on_stack && !str_startswith(line, "code ") && !str_startswith(line, "caller ")) continue;

            const uintptr_t address = (uintptr_t) strtoull(strchr(line, ' ') + 1, NULL, 16);
            const enum crash_place found = place_of_code(maps + 2, address, report->core);
            if (found == crash_place_unknown) continue;
            if (!on_stack) {
                place = found;
                break;
            }
            if (place == crash_place_unknown || found < place) place = found;
        }
    }

    free(log);
    return place;
}

static const char *program_name(const char *module) {
    if (strcmp(module, "muxretro") == 0) return "Pickles";
    if (strcmp(module, "muxmedia") == 0) return "Wasabi";
    if (strcmp(module, "muxreader") == 0) return "Chutney";
    if (strcmp(module, "muxterm") == 0) return "Terminal";
    if (strcmp(module, "retroarch") == 0) return "RetroArch";
    return "MustardOS";
}

static void describe_memory(
    const struct mux_lang *l, const struct crash_report *report, const char *program, char *out, const size_t out_size
) {
    const int saved = strcmp(report->reason, "saved") == 0;

    char what[MAX_BUFFER_SIZE * 2];
    if (strcmp(report->module, "external") == 0)
        snprintf(what, sizeof(what), "%s", l->generic.crash_external);
    else
        snprintf(what, sizeof(what), report->content[0] ? l->generic.crash_content : l->generic.crash_program, program);

    snprintf(
        out, out_size, "%s\n\n%s %s", what, l->generic.crash_memory,
        saved ? l->generic.crash_memory_saved : l->generic.crash_memory_lost
    );
}

static void describe_crash(const struct mux_lang *l, const char *text, char *out, const size_t out_size) {
    struct crash_report report;
    read_field(text, "module", report.module, sizeof(report.module));
    read_field(text, "signal", report.signal, sizeof(report.signal));
    read_field(text, "address", report.address, sizeof(report.address));
    read_field(text, "reason", report.reason, sizeof(report.reason));
    read_field(text, "content", report.content, sizeof(report.content));
    read_field(text, "core", report.core, sizeof(report.core));

    const char *program = program_name(report.module);

    if (strcmp(report.signal, CRASH_MEMORY) == 0) {
        describe_memory(l, &report, program, out, out_size);
        return;
    }

    const enum crash_place place = place_of_crash(&report);

    char what[MAX_BUFFER_SIZE * 2];
    snprintf(what, sizeof(what), report.content[0] ? l->generic.crash_content : l->generic.crash_program, program);

    struct coredb_core core;
    char why[MAX_BUFFER_SIZE * 2];
    switch (place) {
        case crash_place_core:
            if (!coredb_core_find_file(report.core, core_runtime_pickles, &core) || !core.name[0])
                snprintf(core.name, sizeof(core.name), "%.*s", (int) strcspn(report.core, "_."), report.core);
            snprintf(why, sizeof(why), l->generic.crash_core, core.name);
            break;
        case crash_place_graphics:
            snprintf(why, sizeof(why), "%s", l->generic.crash_graphics);
            break;
        case crash_place_card:
            snprintf(why, sizeof(why), "%s", l->generic.crash_card);
            break;
        case crash_place_self:
            snprintf(why, sizeof(why), l->generic.crash_self, program);
            break;
        default:
            snprintf(why, sizeof(why), "%s", l->generic.crash_unknown);
            break;
    }

    const char *address = report.address;
    if (str_startswith(address, "0x")) address += 2;
    address += strspn(address, "0");
    if (strcmp(report.signal, "SIGABRT") == 0)
        snprintf(
            out, out_size, "%s\n\n%s\n\n%s: %s %s", what, why, l->generic.crash_fault, report.module, report.signal
        );
    else
        snprintf(
            out, out_size, "%s\n\n%s\n\n%s: %s %s 0x%s", what, why, l->generic.crash_fault, report.module,
            report.signal, *address ? address : "0"
        );
}

static void show_alert(mux_dialogue *dlg) {
    mux_look_font(dlg->panel, mux_get_look_font(ui_screen, MUX_BODY), MUX_BODY);
    dialogue_show(dlg);
}

void crash_ui_check(struct theme_config *t, const struct mux_lang *l, mux_item_t *layer, int *msgbox_active) {
    if (!file_exist(MUOS_CRS_LOAD)) return;

    char *crashed = read_all_char_from(MUOS_CRS_LOAD);
    remove(MUOS_CRS_LOAD);

    if (crashed && *crashed) {
        increment_counter_file(CONF_CONFIG_PATH "count/crash");

        char description[MAX_BUFFER_SIZE * 4];
        describe_crash(l, crashed, description, sizeof(description));

        dialogue_init_message(
            &crash_dlg, t, layer, l->generic.crash_title, description, l->generic.crash_message, l->generic.understand
        );
        crash_dlg.min_width = 75;
        show_alert(&crash_dlg);

        *msgbox_active = 1;
        crash_dlg_active = 1;
    }

    free(crashed);
}

int crash_ui_showing(void) {
    return crash_dlg_active;
}

int crash_ui_dismiss(void) {
    if (crash_dlg_active) {
        crash_dlg_active = 0;
        dialogue_hide(&crash_dlg);
        return 1;
    }

    return 0;
}

void power_loss_ui_check(struct theme_config *t, const struct mux_lang *l, mux_item_t *layer, int *msgbox_active) {
    if (!file_exist(MUOS_PWR_LOSS)) return;
    remove(MUOS_PWR_LOSS);

    increment_counter_file(CONF_CONFIG_PATH "count/power_loss");

    dialogue_init_message(
        &power_loss_dlg, t, layer, l->generic.power_loss_title, NULL, l->generic.power_loss_message,
        l->generic.understand
    );
    show_alert(&power_loss_dlg);

    *msgbox_active = 1;
    power_loss_dlg_active = 1;
}

int power_loss_ui_showing(void) {
    return power_loss_dlg_active;
}

int power_loss_ui_dismiss(void) {
    if (power_loss_dlg_active) {
        power_loss_dlg_active = 0;
        dialogue_hide(&power_loss_dlg);
        return 1;
    }

    return 0;
}
