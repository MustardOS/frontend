#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include <mux/mux.h>
#include <mux/mux_sdl.h>
#include <common/platform/display.h>
#include <common/runtime/init.h>
#include <common/runtime/perf.h>
#include <common/ui/modal.h>
#include <common/platform/input.h>
#include <common/platform/video.h>
#include <common/storage/inotify.h>
#include <common/ui/font.h>
#include <common/ui/cache.h>
#include <common/runtime/log.h>
#include <common/ui/common.h>
#include <common/ui/footer.h>
#include <common/ui/nav.h>
#include <common/ui/notify.h>
#include <common/display/anim.h>
#include <common/ui/orientation.h>
#include <common/display/language.h>
#include <common/base/options.h>
#include <common/config/config.h>
#include <common/platform/device.h>
#include <common/platform/battery.h>
#include <common/platform/board.h>
#include <common/display/theme.h>
#include <common/display/theme_lab.h>
#include <common/display/svg.h>
#include <common/runtime/crash.h>
#include <common/display/image.h>
#include <common/ui/image.h>
#include <common/storage/fileio.h>
#include <common/runtime/exec.h>
#include <common/display/datetime.h>
#include <common/platform/sysinfo.h>

static mux_timer_t *mux_refresh_timer = NULL;

static void (*status_sysinfo_cb)(const mux_timer_t *) = NULL;

mux_timer_t *timer_ui_refresh;
mux_timer_t *timer_status;
mux_timer_t *timer_idle;

char mux_module[MAX_BUFFER_SIZE];
char mux_dim[15];
int msgbox_active;
mux_item_t *msgbox_element;
int progress_onscreen = -1;
int block_input;
int page_nav_blocked;
int last_idle = -1;
int current_brightness = 0;
int current_volume = 0;
int is_blank = 0;
int config_auth = 0;
int idle_state_exists = 0;
int notify_drop_exists = 0;
unsigned notify_drop_changes = 0;
int hdmi_refresh_exists = 0;
int theme_live_exists = 0;
int theme_live_reload = 0;
char theme_live_target[32];
int theme_request_exists = 0;
int theme_request_pending = 0;
int blank_exists = 0;
unsigned idle_state_changes = 0;
unsigned saver_type_changes = 0;
unsigned charging_changes = 0;
unsigned brightness_config_changes = 0;
unsigned volume_config_changes = 0;
int hdmi_mode = 0;
int g350_menu_pressed = 0;

static mux_timer_t **const timers[] = {
    &timer_ui_refresh,
    &timer_status,
    &timer_idle,
};

void inotify_init(void) {
    ino_proc = inotify_create();
    if (!ino_proc) return;

    inotify_track(ino_proc, "/run/muos", "idle_state", &idle_state_exists, &idle_state_changes);
    inotify_track(ino_proc, "/run/muos", "notify", &notify_drop_exists, &notify_drop_changes);
    inotify_track(ino_proc, "/run/muos", "hdmi_refresh", &hdmi_refresh_exists, 0);
    inotify_track(ino_proc, "/run/muos", "theme_live", &theme_live_exists, 0);
    inotify_track(ino_proc, "/run/muos", "theme_create", &theme_request_exists, 0);
    inotify_track(ino_proc, "/run/muos", "blank", &blank_exists, 0);

    static int saver_type_exists;
    inotify_track(ino_proc, "/opt/muos/config/settings/power", "saver_type", &saver_type_exists, &saver_type_changes);

    static int charging_exists;
    inotify_track(ino_proc, "/run/muos/battery", "charging", &charging_exists, &charging_changes);

    static int brightness_config_exists;
    inotify_track(
        ino_proc, CONF_CONFIG_PATH "settings/general", "brightness", &brightness_config_exists,
        &brightness_config_changes
    );

    static int volume_config_exists;
    inotify_track(
        ino_proc, CONF_CONFIG_PATH "settings/general", "volume", &volume_config_exists, &volume_config_changes
    );
}

void detach_parent_process(void) {
    const pid_t pid = fork();

    if (pid < 0) {
        LOG_ERROR(mux_module, "%s", lang.system.fail_fork);
        exit(EXIT_FAILURE);
    }

    if (pid > 0) exit(EXIT_SUCCESS);
    if (setsid() < 0) exit(EXIT_FAILURE);
}

void mux_set_refresh_timer(mux_timer_t *timer) {
    mux_refresh_timer = timer;
}

mux_timer_t *mux_get_refresh_timer(void) {
    return mux_refresh_timer;
}

static void mux_idle_poll(mux_timer_t *timer) {
    (void) timer;

    static unsigned last_idle_changes_seen = 0;
    if (ino_proc && idle_state_changes == last_idle_changes_seen) return;
    if (ino_proc) last_idle_changes_seen = idle_state_changes;

    const int idle = read_line_int_from(IDLE_STATE, 1);
    if (idle < 0 || idle == last_idle) return;

    // Screensaver is disabled so we'll just pause the frontend
    if (!config.settings.power.saver_type) {
        mux_timer_t *display_timer = mux_get_refresh_timer();

        if (idle) {
            mux_timer_set_every(display_timer, IDLE_FZ);
            mux_timer_hold(display_timer);
        } else {
            mux_timer_release(display_timer);
            mux_timer_set_every(display_timer, IDLE_MS);
            mux_timer_make_due(display_timer);
        }
    }

    last_idle = idle;
}

void refresh_screen(const mux_item_t *screen, const int flush) {
    const uint64_t task_start = fe_perf_begin();

    for (int i = 0, n = flush > 0 ? flush : 1; i < n; i++) {
        mux_repaint(screen);
        mux_draw_now();
        mux_run_timers();
    }

    fe_perf_end(fe_perf_stage_mux_task, task_start);
}

void safe_quit(const int exit_status) {
    write_text_to_file(SAFE_QUIT, "w", INT, exit_status);
}

void init_module(const char *module) {
    modal_reset();
    fe_perf_init();
    snprintf(mux_module, sizeof(mux_module), "%s", module_from_func(module));
    set_process_name(mux_module);

    if (strcmp(mux_module, "muxtester") == 0) {
        remove(INPUT_TEST_VOL_UP);
        remove(INPUT_TEST_VOL_DOWN);
        write_text_to_file(INPUT_TEST_ACTIVE, "w", CHAR, "");
    } else if (file_exist(INPUT_TEST_ACTIVE)) {
        remove(INPUT_TEST_ACTIVE);
        remove(INPUT_TEST_VOL_UP);
        remove(INPUT_TEST_VOL_DOWN);
    }

    load_lang(&lang);
    crash_init(mux_module);
    common_var_init();
}

void init_display(void) {
    hdmi_mode = file_exist(HDMI_MODE);
    LOG_INFO("video", "HDMI in use: %s", hdmi_mode ? "yes" : "no");

    if (hdmi_mode) {
        const int ext_w = read_line_int_from("/opt/muos/device/config/screen/external/width", 1);
        const int ext_h = read_line_int_from("/opt/muos/device/config/screen/external/height", 1);

        if (ext_w > 0 && ext_h > 0) {
            LOG_INFO("video", "Overriding MUX resolution for HDMI: %dx%d", ext_w, ext_h);
            device.mux.width = (int16_t) ext_w;
            device.mux.height = (int16_t) ext_h;

            // screen.width and screen.height are the physical output everywhere they are read:
            // the window SDL creates, the reference update_render_state() centres the destination
            // rect against, the wallpaper, the screensavers, the overlay resolution match and the
            // screen capture used for screenshots and achievements. Only the external resolution
            // was being applied, so on HDMI the destination rect came out centred on the panel
            // size and landed at a negative offset, which the hardware render path then turned
            // into a quad of the wrong size because it works the rect out against the real output.
            device.screen.width = (int16_t) ext_w;
            device.screen.height = (int16_t) ext_h;
        } else {
            LOG_WARN("video", "Failed to read HDMI external resolution, using default MUX size");
        }

        const char *ext_refresh_path = "/opt/muos/device/config/screen/external/refresh";
        device.screen.refresh = 0.0f;

        if (file_exist(ext_refresh_path)) {
            char *ext_refresh = read_line_char_from(ext_refresh_path, 1);
            const float rate = ext_refresh ? strtof(ext_refresh, NULL) : 0.0f;
            free(ext_refresh);

            if (rate >= 20.0f && rate <= 240.0f) {
                device.screen.refresh = rate;
                LOG_INFO("video", "HDMI output rate: %.2fHz", (double) rate);
            }
        }
    }

    mux_start();
    LOG_INFO("video", "Display library initialised");

    img_init();
    svg_init();
    LOG_INFO("video", "Image decoders registered");

    sdl_init();
    LOG_INFO("video", "SDL video initialised");

    mux_display_open(&(mux_display_t) {
        .renderer = display_get_renderer(),
        .width = device.mux.width,
        .height = device.mux.height,
        .antialias = theme.misc.antialiasing,
        .present = display_present,
    });

    mux_set_refresh_timer(mux_get_draw_timer());
}

void init_input(mux_input_options *opts, const int def_combo) {
    if (!opts) return;

    board_init(device.board.name);

    opts->max_idle_ms = IDLE_MS;
    opts->nav = get_sticknav_mask(config.settings.advanced.stick_nav);
    opts->remap_to_dpad = 1;

    if (def_combo) {
        const mux_input_type bright_mods[] = {mux_input_menu, mux_input_switch};

        for (size_t i = 0; i < sizeof(bright_mods) / sizeof(bright_mods[0]); i++) {
            append_combo(
                opts, (mux_input_combo) {.type_mask = BIT(bright_mods[i]) | BIT(mux_input_vol_up),
                                         .press_handler = ui_common_handle_bright_up,
                                         .hold_handler = ui_common_handle_bright_up}
            );

            append_combo(
                opts, (mux_input_combo) {.type_mask = BIT(bright_mods[i]) | BIT(mux_input_vol_down),
                                         .press_handler = ui_common_handle_bright_down,
                                         .hold_handler = ui_common_handle_bright_down}
            );
        }

        append_combo(
            opts, (mux_input_combo) {.type_mask = BIT(mux_input_vol_up),
                                     .press_handler = ui_common_handle_volume_up,
                                     .hold_handler = ui_common_handle_volume_up}
        );

        append_combo(
            opts, (mux_input_combo) {.type_mask = BIT(mux_input_vol_down),
                                     .press_handler = ui_common_handle_volume_down,
                                     .hold_handler = ui_common_handle_volume_down}
        );
    }

    if (opts->idle_handler == NULL) opts->idle_handler = ui_common_handle_idle;
}

static mux_timer_t *timer_ensure(mux_timer_t **timer, const mux_timer_fn cb, const uint32_t period) {
    if (*timer == NULL) {
        *timer = mux_timer_new(period, cb, NULL);
        return *timer;
    }

    if ((*timer)->call != cb) mux_timer_set_call(*timer, cb);
    if ((*timer)->every != period) mux_timer_set_every(*timer, period);

    mux_timer_release(*timer);

    return *timer;
}

static void timer_suspend(mux_timer_t **timer) {
    if (*timer) mux_timer_hold(*timer);
}

static void timer_resume(mux_timer_t **timer) {
    if (*timer) mux_timer_release(*timer);
}

static void timer_destroy(mux_timer_t **timer) {
    if (*timer) {
        mux_timer_stop(*timer);
        *timer = NULL;
    }
}

void timer_action(const int action) {
    for (size_t i = 0; i < A_SIZE(timers); ++i) {
        mux_timer_t **t = timers[i];
        if (!t || !*t) continue;

        switch (action) {
            case 0:
                timer_suspend(t);
                break;
            case 1:
                timer_resume(t);
                break;
            case 2:
                timer_destroy(t);
                break;
            default:
                LOG_WARN(mux_module, "Timer issue warning - No suspend, resume, or destroy!");
        }
    }
}

static void (*ui_refresh_cb)(mux_timer_t *) = NULL;

static int64_t clock_ns(const clockid_t clock) {
    struct timespec now;
    clock_gettime(clock, &now);
    return (int64_t) now.tv_sec * 1000000000LL + now.tv_nsec;
}

int system_woke(int64_t *suspended_ns) {
    const int64_t gap = clock_ns(CLOCK_BOOTTIME) - clock_ns(CLOCK_MONOTONIC);
    if (*suspended_ns < 0) {
        *suspended_ns = gap;
        return 0;
    }

    const int woke = gap - *suspended_ns > 500000000LL;
    *suspended_ns = gap;
    return woke;
}

void redraw_after_wake(void) {
    mux_repaint(mux_get_screen());
    mux_repaint(mux_get_overlay());
    mux_repaint(mux_get_top_overlay());
}

static void refresh_pace(const uint32_t period) {
    if (timer_ui_refresh && timer_ui_refresh->every != period) mux_timer_set_every(timer_ui_refresh, period);

    mux_timer_t *display_timer = mux_get_refresh_timer();
    if (display_timer && !display_timer->held && display_timer->every != period)
        mux_timer_set_every(display_timer, period);
}

void mux_refresh_wake(void) {
    video_wallpaper_freeze(0);
    if (!timer_ui_refresh || timer_ui_refresh->every == TIMER_REFRESH) return;

    refresh_pace(TIMER_REFRESH);
    mux_timer_make_due(timer_ui_refresh);
}

static void ui_refresh_tick(mux_timer_t *timer) {
    const uint32_t quiet = mux_input_quiet_ms();
    video_wallpaper_freeze(quiet > WALLPAPER_FREEZE_MS);

    const int slow = quiet > INPUT_QUIET_MS && !mux_motion_count() && !anim_is_active() && !video_playing();
    refresh_pace(slow ? TIMER_REFRESH_QUIET : TIMER_REFRESH);

    static int64_t suspended_ns = -1;
    if (system_woke(&suspended_ns)) {
        LOG_INFO(mux_module, "Woke from sleep, redrawing the screen");
        redraw_after_wake();
    }

    image_async_tick();
    notify_tick();
    orientation_tick();
    display_process_screenshot_request();

    if (ui_refresh_cb) ui_refresh_cb(timer);
    focus_scroll_tick();
}

#define NETWORK_CONNECTING RUN_PATH "network_connecting"
#define BLUETOOTH_STATE    RUN_PATH "bluetooth_state"
#define GLYPH_BLINK_MS     600

typedef struct {
    mux_item_t *glyph;
    int blinking;
} glyph_blink;

static glyph_blink network_blink = {0};
static glyph_blink bluetooth_blink = {0};

static void glyph_blink_cb(void *object, const int32_t value) {
    mux_look_alpha(object, (mux_alpha_t) value, MUX_BODY);
}

static int
set_glyph_blink(glyph_blink *blink, mux_item_t *glyph, const int active, const uint32_t colour, const int16_t alpha) {
    if (!glyph || !mux_exists(glyph)) return 0;

    if (blink->glyph != glyph) {
        blink->glyph = glyph;
        blink->blinking = 0;
    }

    if (blink->blinking && !mux_motion_find(glyph, glyph_blink_cb)) blink->blinking = 0;

    if (active) {
        mux_look_image_tint(glyph, mux_hex(colour), MUX_BODY);
        mux_look_image_tint_alpha(glyph, (mux_alpha_t) alpha, MUX_BODY);
    }

    if (blink->blinking == active) return 0;

    blink->blinking = active;
    mux_motion_stop(glyph, glyph_blink_cb);

    if (!active) {
        mux_look_alpha(glyph, MUX_ALPHA_FULL, MUX_BODY);
        return 1;
    }

    mux_motion_start(&(mux_motion_t) {.target = glyph,
                                      .apply = glyph_blink_cb,
                                      .from = MUX_ALPHA_FULL,
                                      .to = MUX_ALPHA(20),
                                      .time = GLYPH_BLINK_MS,
                                      .back_time = GLYPH_BLINK_MS,
                                      .times = MUX_FOREVER});
    return 0;
}

static int bluetooth_starting(void) {
    char *state = read_line_char_from(BLUETOOTH_STATE, 1);
    const int starting = state && strcmp(state, "starting") == 0;
    free(state);
    return starting;
}

static void connecting_tick(void) {
    if (device.board.has_network && config.visual.network
        && set_glyph_blink(
            &network_blink, ui_sta_network, file_exist(NETWORK_CONNECTING), theme.status.network.active,
            theme.status.network.active_alpha
        ))
        update_network_status(ui_sta_network, &theme, 0);

    if (device.board.has_bluetooth && config.visual.bluetooth
        && set_glyph_blink(
            &bluetooth_blink, ui_sta_bluetooth, bluetooth_starting(), theme.status.bluetooth.active,
            theme.status.bluetooth.active_alpha
        ))
        update_bluetooth_status(ui_sta_bluetooth, &theme);
}

static void status_tick(mux_timer_t *timer) {
    static unsigned ticks = 0;
    ticks++;

    status_task(timer);
    if (status_sysinfo_cb && ticks % 2u == 1) status_sysinfo_cb(timer);

    footer_check_scroll();
    connecting_tick();

    if (ticks % 4u == 0 && device.board.has_network && config.visual.network) network_task(timer);
    if (ticks % 4u == 2 && device.board.has_bluetooth && config.visual.bluetooth) bluetooth_task(timer);

    if (config.visual.clock) datetime_task(timer);
    if (ticks % 8u == 7 && config.visual.battery != 3 && battery_is_available()) battery_capacity_task(timer);
}

uint32_t screen_switch_start = 0;

void init_timer(void (*ui_refresh_task)(mux_timer_t *), void (*update_system_info)(const mux_timer_t *)) {
    status_sysinfo_cb = update_system_info;
    ui_refresh_cb = ui_refresh_task;

    timer_ensure(&timer_ui_refresh, ui_refresh_tick, TIMER_REFRESH);
    timer_ensure(&timer_status, status_tick, TIMER_STATUS);
    timer_ensure(&timer_idle, mux_idle_poll, TIMER_IDLE);

    crash_ui_check(&theme, &lang, mux_get_overlay(), &msgbox_active);
    power_loss_ui_check(&theme, &lang, mux_get_overlay(), &msgbox_active);

    mux_draw_now();

    if (screen_switch_start) {
        LOG_DEBUG(mux_module, "Screen ready in %u ms", mux_clock() - screen_switch_start);
        screen_switch_start = 0;
    }
}

void timer_suspend_all(void) {
    timer_action(0);
}

void timer_resume_all(void) {
    timer_action(1);
}

void timer_destroy_all(void) {
    timer_action(2);
}

static char last_theme_name[MAX_BUFFER_SIZE] = "";
static int init_fonts_first_call = 1;

void apply_list_shadows(void) {
    const int new_shadow = config.visual.render_shadows;
    mux_set_text_shadow(
        new_shadow, mux_hex(theme.list_default.shadow_colour), (mux_alpha_t) theme.list_default.shadow_alpha,
        theme.list_default.shadow_x_offset, theme.list_default.shadow_y_offset, mux_hex(theme.list_focus.shadow_colour),
        (mux_alpha_t) theme.list_focus.shadow_alpha, theme.list_focus.shadow_x_offset, theme.list_focus.shadow_y_offset
    );
    mux_set_image_shadow(
        new_shadow, mux_hex(theme.list_default.shadow_colour), (mux_alpha_t) theme.list_default.shadow_alpha,
        theme.list_default.shadow_x_offset, theme.list_default.shadow_y_offset, mux_hex(theme.list_focus.shadow_colour),
        (mux_alpha_t) theme.list_focus.shadow_alpha, theme.list_focus.shadow_x_offset, theme.list_focus.shadow_y_offset
    );
}

static void init_fonts_ex(const int allow_clear) {
    if (strcmp(last_theme_name, config.theme.active) != 0) {
        snprintf(last_theme_name, sizeof(last_theme_name), "%s", config.theme.active);
        if (!init_fonts_first_call) {
            if (theme_has_font()) {
                config.settings.advanced.font = 1;
            } else if (config.settings.advanced.font == 1) {
                config.settings.advanced.font = 2;
            }
        }
        init_fonts_first_call = 0;
    }

    static int prev_shadow = -1;
    const int new_shadow = config.visual.render_shadows;
    apply_list_shadows();

    const int font_context = font_context_changed();
    if (font_context && allow_clear) font_cache_clear();

    load_font_text(ui_screen);

    load_font_section(FONT_PANEL_DIR, ui_pnl_content);
    load_font_section(FONT_HEADER_DIR, ui_pnl_header);
    load_font_section(FONT_FOOTER_DIR, ui_pnl_footer);

    if (prev_shadow != new_shadow) mux_repaint(ui_screen);
    prev_shadow = new_shadow;
}

void init_fonts(void) {
    init_fonts_ex(1);
}

void init_fonts_preview(void) {
    init_fonts_ex(0);
}

void init_theme(const int panel_init, const int long_mode) {
    theme_base = get_theme_base();
    load_theme(&theme, &config, &device);
    theme_export_colours();
    lab_export_screens();

    if (asset_cache_context_changed()) asset_cache_clear();

    if (panel_init) {
        init_panel_style(&theme);
        init_item_style(&theme);
        init_glyph_style(&theme);
    }

    if (long_mode && theme.list_default.label_long_mode != MUX_FIT_WRAP) init_item_animation();
}

void status_task(const mux_timer_t *timer) {
    (void) timer;

    if (progress_onscreen > 0) {
        --progress_onscreen;
        return;
    }

    mux_item_t *panels[] = {ui_pnl_progress_brightness, ui_pnl_progress_volume};

    for (size_t i = 0; i < A_SIZE(panels); ++i) {
        mux_item_t *item = panels[i];
        if (item && mux_exists(item)) {
            if (!mux_is_hidden(item)) {
                ui_common_progress_fade_out(item);
            }
        }
    }

    if (!msgbox_active) progress_onscreen = -1;
}

void status_poll(void) {
    if (config.visual.clock) datetime_task(NULL);
    if (config.visual.battery != 3 && battery_is_available()) battery_capacity_task(NULL);
}

void battery_task(void) {
    static unsigned last_charging_changes = 0;

    if (!ino_proc || charging_changes == last_charging_changes) return;
    last_charging_changes = charging_changes;

    if (config.visual.battery != 3 && battery_is_available()) battery_capacity_task(NULL);
}

void bluetooth_task(const mux_timer_t *timer) {
    (void) timer;

    static int last_ui_connected = -1;

    if (!ui_sta_bluetooth || !mux_exists(ui_sta_bluetooth)) return;

    const int connected = device.board.has_bluetooth && is_bluetooth_connected();
    if (connected == last_ui_connected) return;

    last_ui_connected = connected;
    update_bluetooth_status(ui_sta_bluetooth, &theme);
}

void network_task(const mux_timer_t *timer) {
    (void) timer;

    static int last_ui_connected = -1;
    static int last_signal_band = -2;

    if (!ui_sta_network || !mux_exists(ui_sta_network)) return;
    if (strcasecmp(mux_module, "muxnetwork") == 0) return;

    network_snapshot snapshot;
    get_network_snapshot(&snapshot, network_snapshot_signal);
    const int connected = device.board.has_network && snapshot.connected;
    const int signal = connected ? snapshot.signal_percent : -1;
    const int signal_band = signal < 0 ? -1 : signal < 20 ? 0 : signal < 45 ? 1 : signal < 70 ? 2 : signal < 90 ? 3 : 4;
    if (connected == last_ui_connected && signal_band == last_signal_band) return;

    last_ui_connected = connected;
    last_signal_band = signal_band;
    update_network_status(ui_sta_network, &theme, 0);
}
