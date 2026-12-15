#include <signal.h>
#include <sys/prctl.h>

#include "muxshare.h"
#include <common/platform/battery.h>
#include <common/platform/stickpoll.h>
#include <common/storage/inotify.h>
#include <common/config/capability.h>

#define DISPATCH_SLOTS 128
#define DISPATCH_MASK  (DISPATCH_SLOTS - 1)

static volatile sig_atomic_t quit_signal = 0;
static volatile sig_atomic_t shutting_down = 0;

static int first_boot = 1;
static int screen_clean = 1;
static int last_index = 0;
static int forced_flag = 0;
static int is_app = 0;
static int preserve_exit_frame = 0;

static char rom_name[PATH_MAX];
static char rom_dir[PATH_MAX];
static char rom_sys[PATH_MAX];

static char previous_module[MAX_BUFFER_SIZE];
static char splash_image_path[MAX_BUFFER_SIZE];

/*
 * Sometimes only executed functions (shutdown / reboot / install)
 * No behaviour change from what is understood...
 * Just better locality on small-ish CPUs
 * https://gcc.gnu.org/onlinedocs/gcc/Common-Function-Attributes.html#index-cold-function-attribute
 */
__attribute__((cold)) static void module_shutdown(void);

__attribute__((cold)) static void module_reboot(void);

__attribute__((cold)) static void module_install(void);

typedef struct {
    void (*func)(void *);
    void *arg;
    pthread_t thread;
    int started;
} param_loader;

typedef struct {
    const char *action;
    size_t index;
} dispatch_slot;

typedef struct {
    char *action;
    char *goback;
    char *module;

    int (*mux_main)(void);

    void (*mux_func)(void);
} module_entry;

static dispatch_slot dispatch_map[DISPATCH_SLOTS];
static int dispatch_map_ready = 0;

static void on_signal(const int sig) {
    quit_signal = sig ? sig : 1;
}

static int stop_requested(void) {
    return quit_signal != 0;
}

static void install_signal_handlers(void) {
    struct sigaction sa = {0};
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0; // Do NOT use SA_RESTART (we want blocking syscalls to unblock)

    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGQUIT, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    sigaction(SIGUSR1, &sa, NULL);
}

static void cleanup_screen(void) {
    if (preserve_exit_frame) return;
    if (screen_clean) return;
    screen_clean = 1;

    SAFE_DELETE(toast_timer, lv_timer_del);
    SAFE_DELETE(counter_timer, lv_timer_del);
    SAFE_DELETE(key_entry, lv_obj_del);
    SAFE_DELETE(num_entry, lv_obj_del);

    if (!ui_screen_container) return;

    timer_suspend_all();
    ui_screen_teardown();

    lv_disp_load_scr(ui_screen_temp);

    if (lv_obj_is_valid(ui_screen_container)) lv_obj_del(ui_screen_container);
    ui_screen_container = NULL;

    current_item_index = 0;
    first_open = 1;
    key_curr = 0;
    key_show = 0;
    msgbox_active = 0;
    ui_count_static = 0;
    grid_mode_enabled = 0;

    if (video_wallpaper_active()) {
        video_wallpaper_stop();
    }
    RESET_PATH(current_wall);
    RESET_PATH(box_image_previous_path);
    RESET_PATH(preview_image_previous_path);
}

static void cleanup_all(void) {
    timer_destroy_all();
    cleanup_screen();
    fade_reset();

    if (preserve_exit_frame) {
        display_mirror_to_fb();
    } else {
        display_blank_fb();
    }

    sdl_cleanup_exit();
}

static void quit_watchdog(lv_timer_t *timer __attribute__((unused))) {

    if (shutting_down) return;
    inotify_check(ino_proc);

    if (quit_signal) {
        LOG_DEBUG("muxfrontend", "Signal %d received, requesting safe quit...", (int) quit_signal);
        shutting_down = 1;
        safe_quit(0);

        cleanup_all();
        fflush(NULL);
        _exit(0);
    }
}

static int process_action(const char *action, const char *module) {
    if (!file_exist(action)) return 0;

    char *name = read_line_char_from(action, 1);
    char *dir = read_line_char_from(action, 2);
    char *sys = read_line_char_from(action, 3);

    if (!name || !dir || !sys) {
        free(name);
        free(dir);
        free(sys);
        remove(action);
        return 0;
    }

    snprintf(rom_name, sizeof(rom_name), "%s", name);
    snprintf(rom_dir, sizeof(rom_dir), "%s", dir);
    snprintf(rom_sys, sizeof(rom_sys), "%s", sys);

    free(name);
    free(dir);
    free(sys);

    forced_flag = read_line_int_from(action, 4);
    is_app = read_line_int_from(action, 5);

    remove(action);

    if (!is_app) {
        screen_clean = 0;
        load_mux(forced_flag ? "option" : module);
    }

    return 1;
}

void last_index_check(void) {
    last_index = 0;

    if (file_exist(ADD_MODE_WORK)) return;

    const char *index_path = NULL;

    if (file_exist(MUOS_CIX_LOAD)) {
        index_path = MUOS_CIX_LOAD;
    } else if (file_exist(MUOS_IDX_LOAD)) {
        index_path = MUOS_IDX_LOAD;
    }

    if (!index_path) return;

    char *raw = read_line_char_from(index_path, 1);
    last_index = safe_atoi(raw, 0);

    free(raw);
    remove(index_path);
}

static void set_previous_module(char *module) {
    snprintf(previous_module, sizeof(previous_module), "%s", module);
}

int set_splash_image_path(char *splash_image_name) {
    static const struct {
        int uses_dim;
        int uses_lang;
    } paths[] = {
        {1, 1},
        {1, 0},
        {0, 1},
        {0, 0},
    };

    const char *curr_lang = config.settings.general.language;

    for (size_t i = 0; i < A_SIZE(paths); ++i) {
        int written;

        if (paths[i].uses_dim && paths[i].uses_lang) {
            written = snprintf(
                splash_image_path, sizeof(splash_image_path), "%s/%simage/%s/%s.png", theme_base, mux_dim, curr_lang,
                splash_image_name
            );
        } else if (paths[i].uses_dim) {
            written = snprintf(
                splash_image_path, sizeof(splash_image_path), "%s/%simage/%s.png", theme_base, mux_dim,
                splash_image_name
            );
        } else if (paths[i].uses_lang) {
            written = snprintf(
                splash_image_path, sizeof(splash_image_path), "%s/image/%s/%s.png", theme_base, curr_lang,
                splash_image_name
            );
        } else {
            written = snprintf(
                splash_image_path, sizeof(splash_image_path), "%s/image/%s.png", theme_base, splash_image_name
            );
        }

        if (written < 0 || (size_t) written >= sizeof(splash_image_path)) continue;
        if (file_exist_nocase(splash_image_path, splash_image_path, sizeof(splash_image_path))) return 1;
    }

    return 0;
}

static void exec_mux(char *goback, char *module, int (*func_to_exec)(void)) {
    screen_clean = 0;

    LOG_DEBUG("muxfrontend", "GOBACK: %s | MODULE: %s", goback, module);

    load_mux(goback);
    func_to_exec();
    set_previous_module(module);
}

static void module_reset(void) {
    if (config.boot.factory_reset) safe_quit(0);
}

static void module_exit(char *module, const int apply_recolour) {
    if (set_splash_image_path(module)) {
        muxsplash_main(splash_image_path, apply_recolour);
        preserve_exit_frame = 1;
    }

    if (strcmp(module, "shutdown") == 0) {
        play_sound_wait(snd_shutdown);
    } else if (strcmp(module, "reboot") == 0) {
        play_sound_wait(snd_reboot);
    }

    load_mux(module);
    safe_quit(0);
}

static void module_shutdown(void) {
    module_exit("shutdown", 1);
}

static void module_reboot(void) {
    module_exit("reboot", 1);
}

static void module_install(void) {
    module_exit("install", 0);
}

static void module_credits(void) {
    load_mux("credits");
    safe_quit(0);
}

static void module_explore(void) {
    last_index_check();

    char explore_dir[PATH_MAX];
    char *explore_src = read_line_char_from(EXPLORE_DIR, 1);

    if (explore_src && *explore_src && dir_exist(explore_src)) {
        snprintf(explore_dir, sizeof(explore_dir), "%s", explore_src);
    } else {
        char *explore_pdi = NULL;
        if (file_exist(MUOS_PDI_LOAD)) explore_pdi = read_all_char_from(MUOS_PDI_LOAD);

        if (explore_pdi && *explore_pdi && dir_exist(explore_pdi)) {
            snprintf(explore_dir, sizeof(explore_dir), "%s", explore_pdi);
        } else {
            union_get_roms_root(explore_dir, sizeof(explore_dir));
        }

        free(explore_pdi);
    }

    free(explore_src);

    muxassign_main(1, rom_name, explore_dir, "none", 0);
    muxgov_main(1, rom_name, explore_dir, "none", 0);
    muxcontrol_main(1, rom_name, explore_dir, "none", 0);
    muxraopt_main(1, rom_name, explore_dir, "none", 0);

    load_mux("launcher");
    if (muxplore_main(last_index, explore_dir) == 1) safe_quit(0);
}

static void module_content_list(const int is_collection) {
    last_index_check();

    load_mux("launcher");

    if (is_collection) {
        const int add_mode = file_exist(ADD_MODE_WORK);
        if (add_mode) last_index = 0;

        char *collection_dir = read_line_char_from(COLLECTION_DIR, 1);
        const int result = muxcollect_main(add_mode, collection_dir, last_index);
        free(collection_dir);

        if (result == 1) safe_quit(0);
    } else {
        if (muxhistory_main(last_index) == 1) safe_quit(0);
    }
}

static void module_collection(void) {
    module_content_list(1);
}

static void module_history(void) {
    module_content_list(0);
}

static void module_search(void) {
    load_mux("option");

    char *explore_dir = read_line_char_from(EXPLORE_DIR, 1);
    muxsearch_main(explore_dir);
    free(explore_dir);

    if (file_exist(MUOS_RES_LOAD)) {
        char *file_path = read_line_char_from(MUOS_RES_LOAD, 1);
        char *ex_directory = strip_dir(file_path);

        char launch_folder[MAX_BUFFER_SIZE];
        if (content_launch_folder_name(file_path, launch_folder, sizeof(launch_folder))) {
            char *parent_directory = strip_dir(ex_directory);
            char item_name[MAX_BUFFER_SIZE * 2];
            snprintf(item_name, sizeof(item_name), "%s/%s", launch_folder, get_last_dir(file_path));

            write_text_to_file(EXPLORE_DIR, "w", CHAR, parent_directory);
            write_text_to_file(EXPLORE_NAME, "w", CHAR, item_name);

            free(parent_directory);
        } else {
            write_text_to_file(EXPLORE_DIR, "w", CHAR, ex_directory);
            write_text_to_file(EXPLORE_NAME, "w", CHAR, get_last_dir(file_path));
        }

        free(ex_directory);
        free(file_path);

        cleanup_screen();
        load_mux("explore");
    }
}

static void module_picker(void) {
    load_mux("custom");

    char *pik_type = read_line_char_from(MUOS_PIK_LOAD, 1);
    char *explore_dir = read_line_char_from(EXPLORE_DIR, 1);
    muxpicker_main(pik_type, explore_dir);
    free(pik_type);
    free(explore_dir);
}

static void module_theme(void) {
    load_mux("custom");

    char *explore_dir = read_line_char_from(EXPLORE_DIR, 1);
    muxtheme_main(explore_dir);
    free(explore_dir);
}

void module_run(const char *mux, void (*func_to_exec)(int, const char *, const char *, const char *, int)) {
    load_mux(mux);
    func_to_exec(0, rom_name, rom_dir, rom_sys, is_app);
}

static void module_assign(void) {
    module_run("option", muxassign_main);
}

static void module_governor(void) {
    module_run("option", muxgov_main);
}

static void module_control(void) {
    module_run("option", muxcontrol_main);
}

static void module_retroarch(void) {
    module_run("option", muxraopt_main);
}

static void module_tag(void) {
    module_run("option", muxtag_main);
}

static void module_filter(void) {
    module_run("option", muxcolfilter_main);
}

static void module_overlay(void) {
    module_run("option", muxoverlay_main);
}

static void module_shader(void) {
    module_run("option", muxshader_main);
}

static void module_option(void) {
    module_run("explore", muxoption_main);
}

static void module_appcon(void) {
    module_run("app", muxappcon_main);
}

static void module_app(void) {
    int auth = 0; // no more fights about 's' vs 'z'...

    if (strcasecmp(passcode.code.launch, "000000") != 0) {
        load_mux("launcher");

        if (muxpass_main(pct_launch) == 1) {
            cleanup_screen();
            auth = 1;
        }
    } else {
        auth = 1;
    }

    if (auth) {
        exec_mux("launcher", "muxapp", muxapp_main);

        if (file_exist(MUOS_APP_LOAD)) {
            char *app = read_line_char_from(MUOS_APP_LOAD, 1);

            if (strcmp(app, "Archive Manager") == 0) {
                remove(MUOS_APP_LOAD);
                load_mux("archive");
            } else if (strcmp(app, "Mustard Terminal") == 0) {
                remove(MUOS_APP_LOAD);
                load_mux("terminal");
                safe_quit(0);
            } else if (strcmp(app, "Task Toolkit") == 0) {
                remove(MUOS_APP_LOAD);
                load_mux("task");
            } else {
                load_mux("app");
                safe_quit(0);
            }

            free(app);
        }
    }
}

static void module_task(void) {
    load_mux("app");

    char *explore_dir = read_line_char_from(EXPLORE_DIR, 1);
    muxtask_main(explore_dir);
    free(explore_dir);
}

static void module_config(void) {
    if (strcasecmp(passcode.code.setting, "000000") != 0 && !config_auth) {
        load_mux("launcher");

        if (muxpass_main(pct_config) == 1) {
            cleanup_screen();
            config_auth = 1;
            exec_mux("launcher", "muxconfig", muxconfig_main);
        }
    } else {
        exec_mux("launcher", "muxconfig", muxconfig_main);
    }
}

static void module_tweakadv(void) {
    exec_mux("config", "muxtweakadv", muxtweakadv_main);
}

static void module_danger(void) {
    exec_mux("config", "muxdanger", muxdanger_main);
}

static void module_device(void) {
    exec_mux("detail", "muxdevice", muxdevice_main);
}

static void module_rtc(void) {
    if (config.boot.factory_reset) {
        exec_mux("installer", "muxrtc", muxrtc_main);
    } else {
        exec_mux("tweakgen", "muxrtc", muxrtc_main);
    }
}

static void module_launcher(void) {
    config_auth = 0;
    exec_mux("launcher", "muxlaunch", muxlaunch_main);
}

static void module_start(void) {
    if (config.boot.factory_reset) {
        exec_mux("installer", "muxinstall", muxinstall_main);
    } else {
        module_launcher();
    }
}

static void module_refresh(void) {
    load_passcode(&passcode);

    if (!(refresh_kiosk | refresh_config | refresh_device)) return;

    if (refresh_kiosk) load_kiosk(&kiosk);
    if (refresh_config) {
        load_config(&config);
        content_layout_load(&config);
    }
    if (refresh_device) {
        load_device(&device);
        board_init(device.board.name);
    }

    refresh_kiosk = refresh_config = refresh_device = 0;
}

static const module_entry modules[] = {
    // these modules have specific functions and are not
    // straight forward module launching
    {"reset", NULL, NULL, NULL, module_reset},
    {"reboot", NULL, NULL, NULL, module_reboot},
    {"shutdown", NULL, NULL, NULL, module_shutdown},
    {"assign", NULL, NULL, NULL, module_assign},
    {"governor", NULL, NULL, NULL, module_governor},
    {"control", NULL, NULL, NULL, module_control},
    {"retroarch", NULL, NULL, NULL, module_retroarch},
    {"tag", NULL, NULL, NULL, module_tag},
    {"filter", NULL, NULL, NULL, module_filter},
    {"shader", NULL, NULL, NULL, module_shader},
    {"overlay", NULL, NULL, NULL, module_overlay},
    {"explore", NULL, NULL, NULL, module_explore},
    {"collection", NULL, NULL, NULL, module_collection},
    {"history", NULL, NULL, NULL, module_history},
    {"search", NULL, NULL, NULL, module_search},
    {"picker", NULL, NULL, NULL, module_picker},
    {"theme", NULL, NULL, NULL, module_theme},
    {"option", NULL, NULL, NULL, module_option},
    {"appcon", NULL, NULL, NULL, module_appcon},
    {"app", NULL, NULL, NULL, module_app},
    {"task", NULL, NULL, NULL, module_task},
    {"config", NULL, NULL, NULL, module_config},
    {"tweakadv", NULL, NULL, NULL, module_tweakadv},
    {"danger", NULL, NULL, NULL, module_danger},
    {"device", NULL, NULL, NULL, module_device},
    {"rtc", NULL, NULL, NULL, module_rtc},
    {"credits", NULL, NULL, NULL, module_credits},

    // the following modules can be loaded directly
    // without any other functionality
    {"launcher", "launcher", "muxlaunch", muxlaunch_main, NULL},
    {"arc", "launcher", "muxarc", muxarc_main, NULL},
    {"info", "launcher", "muxinfo", muxinfo_main, NULL},
    {"archive", "app", "muxarchive", muxarchive_main, NULL},
    {"tweakgen", "config", "muxtweakgen", muxtweakgen_main, NULL},
    {"distemp", "tweakgen", "muxdistemp", muxdistemp_main, NULL},
    {"connect", "config", "muxconnect", muxconnect_main, NULL},
    {"profile", "config", "muxprofile", muxprofile_main, NULL},
    {"custom", "config", "muxcustom", muxcustom_main, NULL},
    {"logo", "custom", "muxlogo", muxlogo_main, NULL},
    {"colour", "adjust", "muxcolour", muxcolour_main, NULL},
    {"adjust", "custom", "muxadjust", muxadjust_main, NULL},
    {"adjustscreen", "adjust", "muxadjustscreen", muxadjustscreen_main, NULL},
    {"adjustfolder", "explore", "muxadjustscreen", muxadjustscreen_main, NULL},
    {"menuadjust", "adjust", "muxmenuadjust", muxmenuadjust_main, NULL},
    {"layout", "menuadjust", "muxlaunch", muxlaunch_layout_main, NULL},
    {"language", "tweakgen", "muxlanguage", muxlanguage_main, NULL},
    {"soundfont", "tweakgen", "muxsoundfont", muxsoundfont_main, NULL},
    {"net_profile", "connect", "muxnetwork", muxnetwork_main, NULL},
    {"network", "net_profile", "muxnetprofile", muxnetprofile_main, NULL},
    {"netadv", "connect", "muxnetadv", muxnetadv_main, NULL},
    {"net_proxy", "connect", "muxnetproxy", muxnetproxy_main, NULL},
    {"link", "connect", "muxlink", muxlink_main, NULL},
    {"webserv", "connect", "muxwebserv", muxwebserv_main, NULL},
    {"webcode", "connect", "muxwebcode", muxwebcode_main, NULL},
    {"btall", "connect", "muxbtall", muxbtall_main, NULL},
    {"btcon", "btall", "muxbtcon", muxbtcon_main, NULL},
    {"btdev", "btall", "muxbtdev", muxbtdev_main, NULL},
    {"hdmi", "tweakgen", "muxhdmi", muxhdmi_main, NULL},
    {"rgb", "tweakgen", "muxrgb", muxrgb_main, NULL},
    {"rgbzone", "rgb", "muxrgbzone", muxrgbzone_main, NULL},
    {"remap", "tweakgen", "muxremap", muxremap_main, NULL},
    {"passcfg", "tweakgen", "muxpasscfg", muxpasscfg_main, NULL},
    {"storage", "config", "muxstorage", muxstorage_main, NULL},
    {"backup", "config", "muxbackup", muxbackup_main, NULL},
    {"power", "config", "muxpower", muxpower_main, NULL},
    {"saver", "power", "muxsaver", muxsaver_main, NULL},
    {"sort", "custom", "muxsort", muxsort_main, NULL},
    {"order", "explore", "muxorder", muxorder_main, NULL},
    {"kiosk", "launcher", "muxkiosk", muxkiosk_main, NULL},
    {"net_scan", "net_profile", "muxnetscan", muxnetscan_main, NULL},
    {"portal", "net_profile", "muxportal", muxportal_main, NULL},
    {"timezone", "rtc", "muxtimezone", muxtimezone_main, NULL},
    {"screenshot", "info", "muxshot", muxshot_main, NULL},
    {"space", "info", "muxspace", muxspace_main, NULL},
    {"activity", "info", "muxactivity", muxactivity_main, NULL},
    {"themedwn", "picker", "muxthemedown", muxthemedown_main, NULL},
    {"themefilter", "themedwn", "muxthemefilter", muxthemefilter_main, NULL},
    {"tester", "info", "muxtester", muxtester_main, NULL},
    {"detail", "info", "muxdetail", muxdetail_main, NULL},
    {"third", "info", "muxthird", muxthird_main, NULL},
    {"text", "info", "muxtext", muxtext_main, NULL},

    // these are custom entries specifically for the first time installer
    {"installer", "installer", "muxinstall", muxinstall_main, NULL},
    {"install", NULL, NULL, NULL, module_install},

    // this is required because it is the end of the table!
    {NULL, NULL, NULL, NULL, NULL}
};

static void dispatch_map_build(void) {
    memset(dispatch_map, 0, sizeof(dispatch_map));

    for (size_t i = 0; modules[i].action; ++i) {
        uint32_t slot = fnv_hash_str(modules[i].action) & DISPATCH_MASK;
        while (dispatch_map[slot].action) {
            slot++;
            slot &= DISPATCH_MASK;
        }

        dispatch_map[slot].action = modules[i].action;
        dispatch_map[slot].index = i;
    }

    dispatch_map_ready = 1;
}

static const struct {
    const char *action;
    enum capability cap;
} module_capabilities[] = {
    {"theme", cap_theme},         {"themedwn", cap_theme},  {"themefilter", cap_theme}, {"retroarch", cap_retroarch},
    {"net_profile", cap_network}, {"network", cap_network}, {"netadv", cap_network},    {"net_proxy", cap_network},
    {"net_scan", cap_network},    {"portal", cap_network},  {"link", cap_network},      {"webserv", cap_network},
    {"webcode", cap_network},     {"device", cap_device},   {"btall", cap_bluetooth},   {"btcon", cap_bluetooth},
    {"btdev", cap_bluetooth},     {"hdmi", cap_hdmi},
};

static int module_capable(const char *action) {
    for (size_t i = 0; i < A_SIZE(module_capabilities); ++i) {
        if (strcmp(action, module_capabilities[i].action) == 0) return capable(module_capabilities[i].cap);
    }
    return 1;
}

static char last_action[64];

static int module_dispatch(void) {
    if (!file_exist(MUOS_ACT_LOAD)) return 0;

    char *action = read_line_char_from(MUOS_ACT_LOAD, 1);
    if (!action) return 0;

    remove(MUOS_ACT_LOAD);

    if (!module_capable(action)) {
        free(action);
        return 0;
    }

    if (!dispatch_map_ready) dispatch_map_build();
    uint32_t slot = fnv_hash_str(action) & DISPATCH_MASK;

    while (dispatch_map[slot].action) {
        if (strcmp(action, dispatch_map[slot].action) == 0) {
            const size_t i = dispatch_map[slot].index;
            screen_clean = 0;
            snprintf(last_action, sizeof(last_action), "%s", action);
            free(action);

            const int tester = modules[i].module && strcmp(modules[i].module, "muxtester") == 0;
            stick_poll_set(device.board.has_stick && (config.settings.advanced.stick_nav || tester));

            if (modules[i].mux_func) {
                modules[i].mux_func();
            } else {
                exec_mux(modules[i].goback, modules[i].module, modules[i].mux_main);
            }

            return 1;
        }

        slot++;
        slot &= DISPATCH_MASK;
    }

    free(action);
    return 0;
}

static void reset_alert(void) {
    if (config.boot.factory_reset) return;

    int show_alert = 0;
    if (!file_exist(DONE_RESET) && read_line_int_from(USED_RESET, 1)) show_alert = 1;

    write_text_to_file(USED_RESET, "w", INT, 1);
    write_text_to_file(DONE_RESET, "w", INT, 1);

    if (show_alert) {
        write_text_to_file(MUOS_PWR_LOSS, "w", CHAR, "");
    }
}

static int audio_settled = 0;

static void *init_audio(void *unused __attribute__((unused))) {
    const useconds_t backoff[] = {10000, 25000, 50000, 100000, 200000, 400000, 800000};
    const size_t tries = sizeof(backoff) / sizeof(backoff[0]);

    const int ready_wait = config.settings.advanced.audio_ready ? 500 : 100;
    for (int i = 0; i < ready_wait && !stop_requested(); ++i) {
        if (read_line_int_from(CONF_DEVICE_PATH "audio/ready", 1) == 1) break;
        usleep(20000);
    }

    for (size_t i = 0; i < tries; ++i) {
        if (init_audio_backend()) {
            init_fe_snd(&fe_snd, config.settings.general.sound, 0);
            init_fe_bgm(&fe_bgm, config.settings.general.bgm, 0);

            if (!file_exist(CHIME_DONE) && config.settings.general.chime
                && strcasecmp(passcode.code.boot, "000000") == 0)
                play_sound(snd_startup);

            write_text_to_file(CHIME_DONE, "w", CHAR, "");
            break;
        }

        usleep(backoff[i]);
    }

    __atomic_store_n(&audio_settled, 1, __ATOMIC_RELEASE);
    return NULL;
}

static void wait_for_audio(void) {
    for (int i = 0; i < 1200 && !__atomic_load_n(&audio_settled, __ATOMIC_ACQUIRE) && !stop_requested(); ++i)
        usleep(10000);
}

static void start_detached(void *(*func)(void *) ) {
    pthread_t thread;
    pthread_attr_t attr;
    int started = 0;

    if (pthread_attr_init(&attr) == 0) {
        if (pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED) == 0)
            started = pthread_create(&thread, &attr, func, NULL) == 0;
        pthread_attr_destroy(&attr);
    }

    if (!started) func(NULL);
}

static void *load_params(void *arg) {
    param_loader *p_load = arg;
    p_load->func(p_load->arg);
    return NULL;
}

static void load_device_param(void *arg) {
    load_device(arg);
}

static void load_config_param(void *arg) {
    load_config(arg);
    content_layout_load(arg);
}

static void load_kiosk_param(void *arg) {
    load_kiosk(arg);
}

static void load_passcode_param(void *arg) {
    load_passcode(arg);
}

static void parallel_load(param_loader *loaders) {
    size_t count = 0;
    while (loaders[count].func)
        count++;

    if (!count) return;

    for (size_t i = 0; i < count; ++i) {
        loaders[i].started = pthread_create(&loaders[i].thread, NULL, load_params, &loaders[i]) == 0;
        if (!loaders[i].started) loaders[i].func(loaders[i].arg);
    }
    for (size_t i = 0; i < count; ++i)
        if (loaders[i].started) pthread_join(loaders[i].thread, NULL);
}

int main(void) {
    install_signal_handlers();
    display_set_stop_requested_query(stop_requested);

    // If parent (frontend.sh) dies, ask the kernel nicely to send us a SIGTERM hopefully
    prctl(PR_SET_PDEATHSIG, SIGTERM);

    // Close the stupid race where the parent already died before the prctl call or we get a segfault...
    if (getppid() == 1) raise(SIGTERM);

    param_loader loaders[] = {
        {load_device_param, &device, 0, 0},
        {load_config_param, &config, 0, 0},
        {load_kiosk_param, &kiosk, 0, 0},
        {load_passcode_param, &passcode, 0, 0},
        {NULL, NULL, 0, 0},
    };

    parallel_load(loaders);
    board_init(device.board.name);

    LOG_SUCCESS("hello", "Welcome to the %s - %s (%s)", MUX_CALLER, get_version(0), get_build());

    // For future reference we need to initialise the theme before we do the display
    // as we call upon the theme variables for specific settings within display init
    init_theme(0, 0);
    init_display();

    inotify_init();
    battery_init();

    lv_timer_create(quit_watchdog, 250, NULL);

    reset_alert();

    start_detached(init_audio);
    if (config.settings.advanced.audio_ready) display_set_first_present_gate(wait_for_audio);

    if (strcasecmp(passcode.code.boot, "000000") != 0 && !file_exist(MUX_BOOT_AUTH)) {
        int result = 0;

        while (result != 1) {
            screen_clean = 0;
            result = muxpass_main(pct_boot);

            if (result == 2) {
                cleanup_screen();
                module_shutdown();
            }
        }

        cleanup_screen();
        write_text_to_file(MUX_BOOT_AUTH, "w", CHAR, "");
    }

    if (file_exist(SAFE_QUIT)) remove(SAFE_QUIT);

    while (1) {
        if (file_exist(SAFE_QUIT)) {
            LOG_DEBUG("muxfrontend", "Safe Quit Detected... exiting!");
            break;
        }

        if (refresh_resolution) {
            LOG_DEBUG("muxfrontend", "Resolution or Theme Refreshed... exiting!");

            shutting_down = 1;
            safe_quit(0);

            break;
        }

        if (first_boot) {
            first_boot = 0;
            display_set_composite_suppressed(1);
            lv_task_handler();
            display_set_composite_suppressed(0);
        }

        // Process application option loader
        process_action(MUOS_APL_LOAD, "");

        // Process content association and governor actions
        process_action(MUOS_ASS_LOAD, "assign");
        process_action(MUOS_GOV_LOAD, "governor");

        screen_switch_start = lv_tick_get();
        module_refresh();

        last_action[0] = '\0';
        if (!module_dispatch()) module_start();

        cleanup_screen();

        if (theme_request_pending) {
            theme_request_pending = 0;
            theme_request_exists = 0;
            theme_create_request();
            theme_live_reload = !refresh_resolution;
            if (refresh_resolution && last_action[0]) write_text_to_file(MUOS_ACT_LOAD, "w", CHAR, last_action);
        }

        if (theme_live_reload) {
            static const char *const targets[] = {"launcher", "explore", "collection", "history"};
            const char *action = last_action;
            for (size_t i = 0; i < A_SIZE(targets); i++) {
                if (strcmp(theme_live_target, targets[i]) == 0) action = targets[i];
            }

            if (strcmp(action, last_action) != 0 && strcmp(action, "launcher") != 0) {
                write_text_to_file(MUOS_PDI_LOAD, "w", CHAR, action);
            }

            set_nav_volume(read_line_int_from(CONF_CONFIG_PATH "settings/general/soundvol", 1));
            set_bgm_volume(read_line_int_from(CONF_CONFIG_PATH "settings/general/bgmvol", 1));

            theme_live_reload = 0;
            theme_live_target[0] = '\0';
            refresh_config = 1;
            if (action[0]) write_text_to_file(MUOS_ACT_LOAD, "w", CHAR, action);
        }
    }
    cleanup_all();
    fflush(NULL);
    _exit(0);
}
