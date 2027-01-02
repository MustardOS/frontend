#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include <common/platform/board.h>
#include <common/platform/device.h>
#include <common/config/capability.h>
#include <common/storage/fileio.h>
#include <common/runtime/init.h>
#include <common/display/language.h>
#include <common/runtime/log.h>
#include <mini/mini.h>
#include <common/base/options.h>
#include <common/display/overlay.h>
#include <common/base/strutil.h>
#include "../video/colour.h"
#include "../core/core.h"
#include "../core/muxretro.h"
#include "../coredef/coredef.h"
#include "../coreinfo/coreinfo.h"
#include "../input/button_layout.h"
#include "../input/core_input_meta.h"
#include "../input/deck.h"
#include "../input/rumble.h"
#include "../macro/macro.h"
#include "../state/gamestate.h"
#include "../state/history.h"
#include "../state/optimised.h"
#include "../state/persistent.h"
#include "../ui/options.h"
#include "../video/overlay_bridge.h"
#include "../video/overlay_library.h"
#include "../core/paths.h"
#include "../core/perf.h"
#include "../core/clock.h"
#include "settings.h"
#include "safe_ini.h"

static const struct session_settings_t defaults = {
    .scaling_mode = video_scale_fit,
    .rotate = video_rotate_0,
    .mirrored = 0,
    .aspect_ratio = aspect_ratio_auto,
    .integer_scale = integer_scale_auto,
    .texture_filter = texture_filter_nearest,
    .rumble_enabled = 1,
    .volume = 100,
    .show_fps = 0,
    .show_playtime = 0,
    .idle_in_game = 1,
    .content_precache = content_precache_off,
    .startup_advance = 0,
    .border_colour = border_colour_black,
    .sample_rate = 0,
    .fps_limit = fps_limit_auto,
    .header_visibility = header_visibility_none,
    .ff_speed = ff_speed_4_x,
    .slowmo_speed = slowmo_speed_1_2_x,
    .speed_persistence = 1,
    .hotkey_direct_mask = 0,
    .hotkey_ff_enabled = hotkey_activation_press,
    .hotkey_ff_button = mux_input_r1,
    .hotkey_ff_audio_enabled = 0,
    .hotkey_ff_glyph_enabled = 1,
    .hotkey_slowmo_enabled = hotkey_activation_press,
    .hotkey_slowmo_button = mux_input_l1,
    .hotkey_slowmo_audio_enabled = 0,
    .hotkey_slowmo_glyph_enabled = 1,
    .hotkey_pause_enabled = 1,
    .hotkey_pause_button = mux_input_b,
    .hotkey_pause_glyph_enabled = 1,
    .hotkey_quicksave_enabled = 1,
    .hotkey_quicksave_button = mux_input_r2,
    .hotkey_quickload_enabled = 1,
    .hotkey_quickload_button = mux_input_l2,
    .hotkey_toggle_fps_enabled = 1,
    .hotkey_toggle_fps_button = mux_input_y,
    .hotkey_header_toggle_enabled = 1,
    .hotkey_header_toggle_button = mux_input_x,
    .hotkey_quit_enabled = 1,
    .hotkey_quit_button = mux_input_start,
    .hotkey_manual_enabled = 1,
    .hotkey_manual_button = mux_input_select,
    .auto_save = auto_save_idle_quit,
    .sram_flush_seconds = 60,
    .timeline_interval = 0,
    .timeline_count = 3,
    .timeline_reset = 1,
    .timeline_bar = timeline_bar_bottom,
    .history_depth = 5,
    .trash_count = 5,
    .save_backups = PERSISTENT_BACKUP_MAX,
    .state_thumbnail = state_thumbnail_medium,
    .colour_brightness = 0,
    .colour_contrast = 100,
    .colour_saturation = 100,
    .colour_hueshift = 0,
    .colour_gamma = 100,
    .colour_filter = 0,
    .colour_shader = 0,
    .vignette_shape = vignette_shape_off,
    .vignette_scaling = vignette_scale_frame,
    .vignette_width = 100,
    .vignette_height = 100,
    .vignette_offset_x = 0,
    .vignette_offset_y = 0,
    .vignette_softness = 50,
    .vignette_strength = 70,
    .vignette_colour = vignette_colour_black,
    .overlay_source = overlay_source_off,
    .overlay_pattern = 0,
    .overlay_image = 0,
    .overlay_opacity = 100,
    .overlay_offset_x = 0,
    .overlay_offset_y = 0,
    .overlay_stretch_x = 0,
    .overlay_stretch_y = 0,
    .overlay_zoom = 100,
    .overlay_crop_top = 0,
    .overlay_crop_bottom = 0,
    .overlay_crop_left = 0,
    .overlay_crop_right = 0,
    .overlay_centre_crop = 1,
    .viewport_offset_x = 0,
    .viewport_offset_y = 0,
    .viewport_stretch_x = 0,
    .viewport_stretch_y = 0,
    .viewport_zoom = 100,
    .viewport_crop_top = 0,
    .viewport_crop_bottom = 0,
    .viewport_crop_left = 0,
    .viewport_crop_right = 0,
    .viewport_centre_crop = 0,
    .frame_delay_ms = FRAME_DELAY_OFF,
    .stick_deadzone = 15,
    .stick_anti_deadzone = 0,
    .stick_sensitivity = 100,
    .stick_invert_y = 0,
    .audio_latency_profile = audio_latency_balanced,
    .audio_period_frames = 512,
    .audio_filter = audio_filter_none,
    .audio_rate_control = 50,
    .speed_limiter = 0,
    .game_renderer = game_renderer_hardware,
    .shimmer_fix = 0,
    .anti_flicker = 0,
    .run_ahead = 0,
    .gpu_hard_sync = 0,
    .content_clock = 0,
    .clock_year = 2000,
    .clock_month = 1,
    .clock_day = 1,
    .clock_hour = 12,
    .clock_minute = 0,
    .port_assignment = {port_assignment_remembered, port_assignment_auto, port_assignment_auto, port_assignment_auto},
    .port_device_key = {"builtin", "", "", ""},
    .port_device_id = {0, 0, 0, 0},
    .port_role = {port_role_player, port_role_player, port_role_player, port_role_player},
    .port_deck = {-1, -1, -1, -1},
};

// Physical control per source index
const int session_settings_source_types[PORT_SOURCE_COUNT] = {
    mux_input_a,          mux_input_b,       mux_input_x,       mux_input_y,         mux_input_l1,
    mux_input_r1,         mux_input_l2,      mux_input_r2,      mux_input_l3,        mux_input_r3,
    mux_input_select,     mux_input_start,   mux_input_dpad_up, mux_input_dpad_down, mux_input_dpad_left,
    mux_input_dpad_right, mux_input_ls_up,   mux_input_ls_down, mux_input_ls_left,   mux_input_ls_right,
    mux_input_rs_up,      mux_input_rs_down, mux_input_rs_left, mux_input_rs_right,
};

// Default core target per source index (-1 = unbound)
static const int default_source_target[PORT_SOURCE_COUNT] = {8, 0, 9, 1, 10, 11, 12, 13, 14, 15, 2,  3,
                                                             4, 5, 6, 7, -1, -1, -1, -1, -1, -1, -1, -1};

_Static_assert(COREDEF_SOURCE_COUNT == PORT_SOURCE_COUNT, "coredef control maps must cover every source");

// The map new settings start from. A core whose own button assignment suits something other than
// a handheld can supply its own, see coredef_source_target()
static const int *active_source_target = default_source_target;

static int board_source_target[PORT_SOURCE_COUNT];
static int board_layout_ready = 0;

static int port_names_board(const struct session_settings_t *settings, const int port) {
    return settings->port_assignment[port] == port_assignment_remembered
           && strcmp(settings->port_device_key[port], "builtin") == 0;
}

static int port_uses_board(const struct session_settings_t *settings, const int port) {
    if (!board_layout_ready) return 0;
    if (port_names_board(settings, port)) return 1;
    if (port != 0 || settings->port_assignment[port] != port_assignment_auto) return 0;

    for (int other = 1; other < MUX_INPUT_PORT_COUNT; other++)
        if (port_names_board(settings, other)) return 0;

    return 1;
}

static const int *port_default_map(const struct session_settings_t *settings, const int port) {
    return port_uses_board(settings, port) ? board_source_target : active_source_target;
}

static int port_default_device(const struct session_settings_t *settings, const int port) {
    const unsigned preferred = core_input_meta_preferred_device(port);
    if (preferred || !port_uses_board(settings, port)) return (int) preferred;
    return (int) core_input_meta_six_button_device(port);
}

static void note_port_maps(const int **maps) {
    for (int port = 0; port < MUX_INPUT_PORT_COUNT; port++)
        maps[port] = port_default_map(&session_settings, port);
}

static void follow_port_maps(const int *const *before) {
    for (int port = 0; port < MUX_INPUT_PORT_COUNT; port++) {
        const int *now = port_default_map(&session_settings, port);
        if (now == before[port]) continue;

        for (int source = 0; source < PORT_SOURCE_COUNT; source++) {
            int *target = &session_settings.port_source_target[port][source];
            if (session_settings.port_source_macro[port][source] < 0 && *target == before[port][source])
                *target = now[source];
        }
    }
}

static void apply_optimised_settings(struct session_settings_t *settings);

static int texture_filter_allowed(const int mode) {
    return capable(cap_extra_processing) || mode == texture_filter_nearest || mode == texture_filter_smooth;
}

static int border_allowed(const int mode) {
    return capable(cap_extra_processing) || mode != border_colour_atmosphere;
}

static void restrict_settings(struct session_settings_t *settings) {
    if (!capable(cap_colour_filter)) {
        settings->colour_filter = 0;
        settings->colour_brightness = 0;
        settings->colour_contrast = 100;
        settings->colour_saturation = 100;
        settings->colour_hueshift = 0;
        settings->colour_gamma = 100;
    }

    if (!capable(cap_shader)) {
        settings->colour_shader = 0;
        settings->shader_params_for[0] = '\0';
        settings->shader_param_count = 0;
    }

    if (!capable(cap_overlay)) settings->overlay_source = overlay_source_off;

    if (!capable(cap_extra_processing)) {
        if (!texture_filter_allowed(settings->texture_filter))
            settings->texture_filter = settings->texture_filter == texture_filter_sharp_bilinear
                                               || settings->texture_filter == texture_filter_scale2_x_smooth
                                           ? texture_filter_smooth
                                           : texture_filter_nearest;
        if (!border_allowed(settings->border_colour)) settings->border_colour = border_colour_black;
        settings->vignette_shape = vignette_shape_off;
        settings->anti_flicker = 0;
        settings->run_ahead = 0;
        settings->gpu_hard_sync = 0;
        settings->timeline_interval = 0;
        settings->audio_filter = audio_filter_none;
    }

    if (!capable(cap_onscreen)) {
        settings->show_fps = show_fps_off;
        settings->show_playtime = 0;
        settings->header_visibility = header_visibility_none;
        settings->hotkey_ff_glyph_enabled = 0;
        settings->hotkey_slowmo_glyph_enabled = 0;
        settings->hotkey_pause_glyph_enabled = 0;
        settings->hotkey_toggle_fps_enabled = 0;
        settings->hotkey_header_toggle_enabled = 0;
    }
}

static struct session_settings_t default_settings(void) {
    struct session_settings_t out = defaults;
    out.speed_limiter = device.board.speed_limiter;

    for (int port = 0; port < MUX_INPUT_PORT_COUNT; port++) {
        out.port_device_id[port] = port_default_device(&out, port);
        out.port_stick_forced[port] = 0;

        const int *map = port_default_map(&out, port);
        for (int source = 0; source < PORT_SOURCE_COUNT; source++) {
            out.port_source_target[port][source] = map[source];
            out.port_source_macro[port][source] = -1;
        }
    }

    apply_optimised_settings(&out);
    restrict_settings(&out);
    return out;
}

static const int default_button_map[16] = {
    mux_input_b,       mux_input_y,         mux_input_select,    mux_input_start,
    mux_input_dpad_up, mux_input_dpad_down, mux_input_dpad_left, mux_input_dpad_right,
    mux_input_a,       mux_input_x,         mux_input_l1,        mux_input_r1,
    mux_input_l2,      mux_input_r2,        mux_input_l3,        mux_input_r3,
};

#define COLOUR_BRIGHTNESS_MIN -100
#define COLOUR_BRIGHTNESS_MAX 100
#define COLOUR_CONTRAST_MIN   0
#define COLOUR_CONTRAST_MAX   200
#define COLOUR_SATURATION_MIN 0
#define COLOUR_SATURATION_MAX 200
#define COLOUR_HUESHIFT_MIN   -180
#define COLOUR_HUESHIFT_MAX   180
#define COLOUR_GAMMA_MIN      10
#define COLOUR_GAMMA_MAX      400
#define COLOUR_STEP           5

#define VIEWPORT_OFFSET_STEP   1
#define VIEWPORT_STRETCH_STEP  1
#define VIEWPORT_ZOOM_MIN      25
#define VIEWPORT_ZOOM_MAX      300
#define VIEWPORT_ZOOM_STEP     5
#define VIEWPORT_CROP_STEP     1
#define VIEWPORT_CROP_MAX      512
#define VIEWPORT_CROP_MIN_KEEP 16

#define OVERLAY_OFFSET_STEP  1
#define OVERLAY_STRETCH_STEP 1
#define OVERLAY_ZOOM_MIN     25
#define OVERLAY_ZOOM_MAX     300
#define OVERLAY_ZOOM_STEP    5
#define OVERLAY_CROP_STEP    1
#define OVERLAY_CROP_MAX     512

#define STICK_DEADZONE_MIN      0
#define STICK_DEADZONE_MAX      50
#define STICK_ANTI_DEADZONE_MIN 0
#define STICK_ANTI_DEADZONE_MAX 50
#define STICK_SENSITIVITY_MIN   50
#define STICK_SENSITIVITY_MAX   200
#define STICK_STEP              5

struct session_settings_t session_settings;
static struct session_settings_t baseline_settings;

static char core_ini_path[MAX_BUFFER_SIZE] = "";
static char content_ini_path[MAX_BUFFER_SIZE] = "";
static char directory_ini_path[MAX_BUFFER_SIZE] = "";
static char launch_marker_path[MAX_BUFFER_SIZE] = "";
static char last_good_path[MAX_BUFFER_SIZE] = "";
static int launch_recovered;
static char settings_core_name[MAX_BUFFER_SIZE] = "";
static char settings_content_name[MAX_BUFFER_SIZE] = "";
static char settings_content_stem[MAX_BUFFER_SIZE] = "";
static char active_user_profile_path[MAX_BUFFER_SIZE] = "";

// Defined with the user profile machinery below, needed by session_settings_play_profile().
static int user_profile_selection_active(void);
static int *hotkey_button_field_in(struct session_settings_t *settings, enum hotkey_binding binding);
static int *hotkey_button_field(enum hotkey_binding binding);
static void normalise_hotkey_buttons(void);

static const char *scale_names[video_scale_count] = {
    lang.muxretro.settings_screen.aspect_ratio, lang.muxretro.settings_screen.integer_mode,
    lang.muxretro.settings_screen.stretch,      lang.muxretro.settings_screen.full_height,
    lang.muxretro.settings_screen.full_width,   lang.muxretro.settings_screen.fit_screen
};

static const int rotate_degrees[video_rotate_count] = {0, 90, 180, 270};

static const char *aspect_ratio_names[aspect_ratio_count] = {
    lang.muxretro.settings_screen.auto_rate,   lang.muxretro.settings_screen.ratio_4_3,
    lang.muxretro.settings_screen.ratio_8_7,   lang.muxretro.settings_screen.ratio_16_9,
    lang.muxretro.settings_screen.ratio_16_10, lang.muxretro.settings_screen.pixel_perfect
};

static const char *filter_names[texture_filter_count] = {
    lang.muxretro.settings_screen.nearest,        lang.muxretro.settings_screen.smooth,
    lang.muxretro.settings_screen.scale2_x,       lang.muxretro.settings_screen.scale3_x,
    lang.muxretro.settings_screen.sharp_bilinear, lang.muxretro.settings_screen.scale2_x_smooth,
    lang.muxretro.settings_screen.super_eagle
};

static const char *game_renderer_names[game_renderer_count] = {
    lang.muxretro.settings_screen.game_renderer_hardware, lang.muxretro.settings_screen.game_renderer_software,
    lang.muxretro.settings_screen.game_renderer_opengl
};

static const char *audio_filter_names[audio_filter_count] = {
    lang.muxretro.settings_screen.audio_filter_none, lang.muxretro.settings_screen.audio_filter_low_pass,
    lang.muxretro.settings_screen.audio_filter_high_pass
};

static const char *border_names[border_colour_count] = {
    lang.muxretro.settings_screen.atmosphere, lang.muxretro.settings_screen.black,
    lang.muxretro.settings_screen.dark_grey, lang.muxretro.settings_screen.white
};

static const int sample_rate_choices[] = {0, 44100, 48000};
#define SAMPLE_RATE_CHOICE_COUNT ((int) (sizeof(sample_rate_choices) / sizeof(sample_rate_choices[0])))

#define STARTUP_ADVANCE_MAX  1800
#define STARTUP_ADVANCE_STEP 30

static const int audio_period_choices[] = {128, 256, 512, 1024, 2048};
#define AUDIO_PERIOD_CHOICE_COUNT ((int) (sizeof(audio_period_choices) / sizeof(audio_period_choices[0])))

static const int audio_rate_control_choices[] = {0, 25, 50, 100, 200};
#define AUDIO_RATE_CONTROL_CHOICE_COUNT                                                                                \
    ((int) (sizeof(audio_rate_control_choices) / sizeof(audio_rate_control_choices[0])))

static const int sram_flush_choices[] = {0, 5, 10, 15, 30, 60, 90, 120, 240, 300};
#define SRAM_FLUSH_CHOICE_COUNT ((int) (sizeof(sram_flush_choices) / sizeof(sram_flush_choices[0])))

static const int frame_delay_choices[] = {FRAME_DELAY_OFF, FRAME_DELAY_AUTO, 1, 2, 3, 4, 5, 6, 8, 10, 12, 14, 16};
#define FRAME_DELAY_CHOICE_COUNT ((int) (sizeof(frame_delay_choices) / sizeof(frame_delay_choices[0])))

static const int hotkey_button_choices[] = {mux_input_b,        mux_input_c,     mux_input_x,       mux_input_y,
                                            mux_input_z,        mux_input_l1,    mux_input_r1,      mux_input_l2,
                                            mux_input_r2,       mux_input_l3,    mux_input_r3,      mux_input_select,
                                            mux_input_start,    mux_input_ls_up, mux_input_ls_down, mux_input_ls_left,
                                            mux_input_ls_right, mux_input_rs_up, mux_input_rs_down, mux_input_rs_left,
                                            mux_input_rs_right};

static const int hotkey_button_values[] = {HOTKEY_UNBOUND,    mux_input_b,        mux_input_c,     mux_input_x,
                                           mux_input_y,       mux_input_z,        mux_input_l1,    mux_input_r1,
                                           mux_input_l2,      mux_input_r2,       mux_input_l3,    mux_input_r3,
                                           mux_input_select,  mux_input_start,    mux_input_ls_up, mux_input_ls_down,
                                           mux_input_ls_left, mux_input_ls_right, mux_input_rs_up, mux_input_rs_down,
                                           mux_input_rs_left, mux_input_rs_right};

enum setting_validation {
    setting_range,
    setting_choices,
    setting_colour_filter,
    setting_colour_shader,
    setting_overlay_image,
    setting_overlay_pattern,
    setting_viewport_x,
    setting_viewport_y
};

struct setting_descriptor {
    const char *key;
    size_t offset;
    enum setting_validation validation;
    int minimum;
    int maximum;
    const int *choices;
    size_t choice_count;
};

#define SETTING_RANGE(FIELD, MINIMUM, MAXIMUM)                                                                         \
    {#FIELD, offsetof(struct session_settings_t, FIELD), setting_range, MINIMUM, MAXIMUM, NULL, 0}
#define SETTING_CHOICES(FIELD, CHOICES)                                                                                \
    {#FIELD,  offsetof(struct session_settings_t, FIELD), setting_choices, 0, 0,                                       \
     CHOICES, sizeof(CHOICES) / sizeof((CHOICES)[0])}
#define SETTING_SPECIAL(FIELD, VALIDATION)                                                                             \
    {#FIELD, offsetof(struct session_settings_t, FIELD), VALIDATION, 0, 0, NULL, 0}

static const struct setting_descriptor setting_descriptors[] = {
    SETTING_RANGE(scaling_mode, 0, video_scale_count - 1),
    SETTING_RANGE(rotate, 0, video_rotate_count - 1),
    SETTING_RANGE(mirrored, 0, 1),
    SETTING_RANGE(aspect_ratio, 0, aspect_ratio_count - 1),
    {"scale_multiplier", offsetof(struct session_settings_t, integer_scale), setting_range, 0, integer_scale_count - 1,
     NULL, 0},
    SETTING_RANGE(texture_filter, 0, texture_filter_count - 1),
    SETTING_RANGE(rumble_enabled, 0, 1),
    SETTING_RANGE(volume, 0, SESSION_VOLUME_MAX),
    SETTING_RANGE(show_fps, 0, show_fps_count - 1),
    SETTING_RANGE(show_playtime, 0, 1),
    SETTING_RANGE(idle_in_game, 0, 1),
    SETTING_RANGE(content_precache, 0, content_precache_count - 1),
    SETTING_RANGE(startup_advance, 0, STARTUP_ADVANCE_MAX),
    SETTING_RANGE(border_colour, 0, border_colour_count - 1),
    SETTING_CHOICES(sample_rate, sample_rate_choices),
    SETTING_RANGE(fps_limit, 0, fps_limit_count - 1),
    SETTING_RANGE(header_visibility, 0, header_visibility_count - 1),
    SETTING_RANGE(ff_speed, 0, ff_speed_count - 1),
    SETTING_RANGE(slowmo_speed, 0, slowmo_speed_count - 1),
    SETTING_RANGE(speed_persistence, 0, 1),
    SETTING_RANGE(hotkey_direct_mask, 0, (1 << hotkey_binding_count) - 1),
    SETTING_RANGE(hotkey_ff_enabled, 0, hotkey_activation_count - 1),
    SETTING_CHOICES(hotkey_ff_button, hotkey_button_values),
    SETTING_RANGE(hotkey_ff_audio_enabled, 0, 1),
    SETTING_RANGE(hotkey_ff_glyph_enabled, 0, 1),
    SETTING_RANGE(hotkey_slowmo_enabled, 0, hotkey_activation_count - 1),
    SETTING_CHOICES(hotkey_slowmo_button, hotkey_button_values),
    SETTING_RANGE(hotkey_slowmo_audio_enabled, 0, 1),
    SETTING_RANGE(hotkey_slowmo_glyph_enabled, 0, 1),
    SETTING_RANGE(hotkey_pause_enabled, 0, 1),
    SETTING_CHOICES(hotkey_pause_button, hotkey_button_values),
    SETTING_RANGE(hotkey_pause_glyph_enabled, 0, 1),
    SETTING_RANGE(hotkey_quicksave_enabled, 0, 1),
    SETTING_CHOICES(hotkey_quicksave_button, hotkey_button_values),
    SETTING_RANGE(hotkey_quickload_enabled, 0, 1),
    SETTING_CHOICES(hotkey_quickload_button, hotkey_button_values),
    SETTING_RANGE(hotkey_toggle_fps_enabled, 0, 1),
    SETTING_CHOICES(hotkey_toggle_fps_button, hotkey_button_values),
    SETTING_RANGE(hotkey_header_toggle_enabled, 0, 1),
    SETTING_CHOICES(hotkey_header_toggle_button, hotkey_button_values),
    SETTING_RANGE(hotkey_quit_enabled, 0, 1),
    SETTING_CHOICES(hotkey_quit_button, hotkey_button_values),
    SETTING_RANGE(hotkey_manual_enabled, 0, 1),
    SETTING_CHOICES(hotkey_manual_button, hotkey_button_values),
    SETTING_RANGE(auto_save, 0, auto_save_count - 1),
    SETTING_CHOICES(sram_flush_seconds, sram_flush_choices),
    SETTING_RANGE(timeline_interval, 0, 8),
    SETTING_RANGE(timeline_count, 2, 10),
    SETTING_RANGE(timeline_reset, 0, 1),
    SETTING_RANGE(timeline_bar, 0, timeline_bar_count - 1),
    SETTING_RANGE(history_depth, 0, HISTORY_DEPTH_MAX),
    SETTING_RANGE(trash_count, 0, GAMESTATE_TRASH_MAX),
    SETTING_RANGE(save_backups, 0, PERSISTENT_BACKUP_MAX),
    SETTING_RANGE(state_thumbnail, 0, state_thumbnail_count - 1),
    SETTING_RANGE(colour_brightness, COLOUR_BRIGHTNESS_MIN, COLOUR_BRIGHTNESS_MAX),
    SETTING_RANGE(colour_contrast, COLOUR_CONTRAST_MIN, COLOUR_CONTRAST_MAX),
    SETTING_RANGE(colour_saturation, COLOUR_SATURATION_MIN, COLOUR_SATURATION_MAX),
    SETTING_RANGE(colour_hueshift, COLOUR_HUESHIFT_MIN, COLOUR_HUESHIFT_MAX),
    SETTING_RANGE(colour_gamma, COLOUR_GAMMA_MIN, COLOUR_GAMMA_MAX),
    SETTING_SPECIAL(colour_filter, setting_colour_filter),
    SETTING_SPECIAL(colour_shader, setting_colour_shader),
    SETTING_RANGE(vignette_shape, 0, vignette_shape_count - 1),
    SETTING_RANGE(vignette_scaling, 0, vignette_scale_count - 1),
    SETTING_RANGE(vignette_width, VIGNETTE_SIZE_MIN, VIGNETTE_SIZE_MAX),
    SETTING_RANGE(vignette_height, VIGNETTE_SIZE_MIN, VIGNETTE_SIZE_MAX),
    SETTING_RANGE(vignette_offset_x, VIGNETTE_OFFSET_MIN, VIGNETTE_OFFSET_MAX),
    SETTING_RANGE(vignette_offset_y, VIGNETTE_OFFSET_MIN, VIGNETTE_OFFSET_MAX),
    SETTING_RANGE(vignette_softness, 0, 100),
    SETTING_RANGE(vignette_strength, 0, 100),
    SETTING_RANGE(vignette_colour, 0, vignette_colour_count - 1),
    SETTING_RANGE(overlay_source, 0, overlay_source_count - 1),
    SETTING_SPECIAL(overlay_pattern, setting_overlay_pattern),
    SETTING_SPECIAL(overlay_image, setting_overlay_image),
    SETTING_RANGE(overlay_opacity, 0, 100),
    SETTING_SPECIAL(overlay_offset_x, setting_viewport_x),
    SETTING_SPECIAL(overlay_offset_y, setting_viewport_y),
    SETTING_SPECIAL(overlay_stretch_x, setting_viewport_x),
    SETTING_SPECIAL(overlay_stretch_y, setting_viewport_y),
    SETTING_RANGE(overlay_zoom, OVERLAY_ZOOM_MIN, OVERLAY_ZOOM_MAX),
    SETTING_RANGE(overlay_crop_top, 0, OVERLAY_CROP_MAX),
    SETTING_RANGE(overlay_crop_bottom, 0, OVERLAY_CROP_MAX),
    SETTING_RANGE(overlay_crop_left, 0, OVERLAY_CROP_MAX),
    SETTING_RANGE(overlay_crop_right, 0, OVERLAY_CROP_MAX),
    SETTING_RANGE(overlay_centre_crop, 0, 1),
    SETTING_SPECIAL(viewport_offset_x, setting_viewport_x),
    SETTING_SPECIAL(viewport_offset_y, setting_viewport_y),
    SETTING_SPECIAL(viewport_stretch_x, setting_viewport_x),
    SETTING_SPECIAL(viewport_stretch_y, setting_viewport_y),
    SETTING_RANGE(viewport_zoom, VIEWPORT_ZOOM_MIN, VIEWPORT_ZOOM_MAX),
    SETTING_RANGE(viewport_crop_top, 0, VIEWPORT_CROP_MAX),
    SETTING_RANGE(viewport_crop_bottom, 0, VIEWPORT_CROP_MAX),
    SETTING_RANGE(viewport_crop_left, 0, VIEWPORT_CROP_MAX),
    SETTING_RANGE(viewport_crop_right, 0, VIEWPORT_CROP_MAX),
    SETTING_RANGE(viewport_centre_crop, 0, 1),
    SETTING_CHOICES(frame_delay_ms, frame_delay_choices),
    SETTING_RANGE(stick_deadzone, STICK_DEADZONE_MIN, STICK_DEADZONE_MAX),
    SETTING_RANGE(stick_anti_deadzone, STICK_ANTI_DEADZONE_MIN, STICK_ANTI_DEADZONE_MAX),
    SETTING_RANGE(stick_sensitivity, STICK_SENSITIVITY_MIN, STICK_SENSITIVITY_MAX),
    SETTING_RANGE(stick_invert_y, 0, 1),
    SETTING_RANGE(audio_latency_profile, 0, audio_latency_count - 1),
    SETTING_CHOICES(audio_period_frames, audio_period_choices),
    SETTING_RANGE(audio_filter, 0, audio_filter_count - 1),
    SETTING_CHOICES(audio_rate_control, audio_rate_control_choices),
    SETTING_RANGE(speed_limiter, 0, 1),
    SETTING_RANGE(game_renderer, 0, game_renderer_count - 1),
    SETTING_RANGE(shimmer_fix, 0, 1),
    SETTING_RANGE(anti_flicker, 0, 1),
    SETTING_RANGE(run_ahead, 0, 1),
    SETTING_RANGE(gpu_hard_sync, 0, 1),
    SETTING_RANGE(content_clock, 0, 1),
    SETTING_RANGE(clock_year, 1980, 2099),
    SETTING_RANGE(clock_month, 1, 12),
    SETTING_RANGE(clock_day, 1, 31),
    SETTING_RANGE(clock_hour, 0, 23),
    SETTING_RANGE(clock_minute, 0, 59),
};

#undef SETTING_SPECIAL
#undef SETTING_CHOICES
#undef SETTING_RANGE

static const char *fps_limit_names[fps_limit_count] = {
    lang.muxretro.settings_screen.fps_auto, lang.muxretro.settings_screen.fps_50, lang.muxretro.settings_screen.fps_none
};

static const char *audio_latency_names[audio_latency_count] = {
    lang.muxretro.settings_screen.audio_latency_low, lang.muxretro.settings_screen.audio_latency_balanced,
    lang.muxretro.settings_screen.audio_latency_compat
};

struct play_profile_settings {
    int texture_filter;
    int shimmer_fix;
    int anti_flicker;
    int frame_delay_ms;
    int run_ahead;
    int gpu_hard_sync;
    int audio_latency_profile;
    int audio_period_frames;
    int audio_rate_control;
};

static const struct play_profile_settings play_profiles[play_profile_count] = {
    {texture_filter_nearest, 0, 0, FRAME_DELAY_AUTO, 0, 0, audio_latency_compat, 1024, 100},
    {texture_filter_nearest, 0, 0, FRAME_DELAY_OFF, 0, 0, audio_latency_balanced, 512, 50},
    {texture_filter_sharp_bilinear, 1, 1, FRAME_DELAY_OFF, 0, 0, audio_latency_balanced, 256, 50}
};

static struct session_settings_t play_profile_resolve(const enum play_profile profile) {
    struct session_settings_t resolved = default_settings();
    const struct play_profile_settings *values = &play_profiles[profile];

    resolved.texture_filter = values->texture_filter;
    resolved.shimmer_fix = values->shimmer_fix;
    resolved.anti_flicker = values->anti_flicker;
    resolved.frame_delay_ms = values->frame_delay_ms;
    resolved.run_ahead = values->run_ahead;
    resolved.gpu_hard_sync = values->gpu_hard_sync;
    resolved.audio_latency_profile = values->audio_latency_profile;
    resolved.audio_period_frames = values->audio_period_frames;
    resolved.audio_rate_control = values->audio_rate_control;
    return resolved;
}

static int play_profile_values_match(const enum play_profile profile) {
    const struct session_settings_t expected = play_profile_resolve(profile);
    return memcmp(&session_settings, &expected, sizeof(session_settings)) == 0;
}

enum play_profile session_settings_play_profile(void) {
    if (user_profile_selection_active()) return play_profile_unmatched;
    if (!options_profile_baseline_matches()) return play_profile_unmatched;

    for (int profile = 0; profile < play_profile_count; profile++)
        if (play_profile_values_match((enum play_profile) profile)) return (enum play_profile) profile;

    return play_profile_unmatched;
}

void session_settings_apply_play_profile(const enum play_profile profile) {
    if (profile < 0 || profile >= play_profile_count) return;

    struct session_settings_t next = play_profile_resolve(profile);
    session_settings_discard_to(&next);
    options_profile_apply(NULL, NULL);
    active_user_profile_path[0] = '\0';
}

static const char *show_fps_names[show_fps_count] = {
    lang.generic.disabled, lang.muxretro.settings_screen.show_fps_simple,
    lang.muxretro.settings_screen.show_fps_detailed
};

static const char *header_visibility_names[header_visibility_count] = {
    lang.muxretro.settings_screen.header_none, lang.muxretro.settings_screen.header_clock,
    lang.muxretro.settings_screen.header_battery, lang.muxretro.settings_screen.header_both
};

static const char *timeline_bar_names[timeline_bar_count] = {
    lang.generic.disabled,
    lang.muxretro.settings_screen.timeline_bar_bottom,
    lang.muxretro.settings_screen.timeline_bar_top,
    lang.muxretro.settings_screen.timeline_bar_left,
    lang.muxretro.settings_screen.timeline_bar_right,
    lang.muxretro.settings_screen.timeline_bar_bottom_reversed,
    lang.muxretro.settings_screen.timeline_bar_top_reversed,
    lang.muxretro.settings_screen.timeline_bar_left_reversed,
    lang.muxretro.settings_screen.timeline_bar_right_reversed,
};

static const char *auto_save_names[auto_save_count] = {
    lang.generic.disabled, lang.muxretro.settings_screen.auto_save_idle, lang.muxretro.settings_screen.auto_save_quit,
    lang.muxretro.settings_screen.auto_save_idle_quit
};

static const int content_precache_mb[content_precache_count] = {0, 64, 128, 256};

static const double ff_speed_values[ff_speed_count] = {2.0, 3.0, 4.0, 8.0};

static const double slowmo_speed_values[slowmo_speed_count] = {0.5, 0.25, 0.125};

static const char *overlay_source_names[overlay_source_count] = {
    lang.generic.disabled, lang.muxretro.settings_screen.overlay_pattern_mode,
    lang.muxretro.settings_screen.overlay_catalogue_mode, lang.muxretro.settings_screen.overlay_downloaded_mode
};

static const char *overlay_pattern_names[] = {
    lang.muxretro.overlay_screen.checkerboard_1, lang.muxretro.overlay_screen.checkerboard_4,
    lang.muxretro.overlay_screen.diagonal_1,     lang.muxretro.overlay_screen.diagonal_2,
    lang.muxretro.overlay_screen.diagonal_4,     lang.muxretro.overlay_screen.lattice_1,
    lang.muxretro.overlay_screen.lattice_4,      lang.muxretro.overlay_screen.horizontal_1,
    lang.muxretro.overlay_screen.horizontal_2,   lang.muxretro.overlay_screen.horizontal_4,
    lang.muxretro.overlay_screen.vertical_1,     lang.muxretro.overlay_screen.vertical_2,
    lang.muxretro.overlay_screen.vertical_4,
};
#define OVERLAY_PATTERN_NAME_COUNT ((int) (sizeof(overlay_pattern_names) / sizeof(overlay_pattern_names[0])))

const char *session_settings_scale_name(const int mode) {
    if (mode < 0 || mode >= video_scale_count) return scale_names[video_scale_aspect];
    return scale_names[mode];
}

const char *session_settings_rotate_name(const int mode) {
    static char buf[8];
    const int clamped = mode < 0 || mode >= video_rotate_count ? video_rotate_0 : mode;
    snprintf(buf, sizeof(buf), "%d\xC2\xB0", rotate_degrees[clamped]);
    return buf;
}

const char *session_settings_aspect_ratio_name(const int mode) {
    if (mode < 0 || mode >= aspect_ratio_count) return aspect_ratio_names[aspect_ratio_auto];
    return aspect_ratio_names[mode];
}

const char *session_settings_integer_scale_name(const int mode) {
    if (mode <= integer_scale_auto || mode >= integer_scale_count) return lang.muxretro.settings_screen.auto_rate;

    static char buf[16];
    snprintf(buf, sizeof(buf), "%dx", mode);
    return buf;
}

double session_settings_integer_scale_value(const int mode) {
    if (mode <= integer_scale_auto || mode >= integer_scale_count) return 0.0;
    return mode;
}

const char *session_settings_filter_name(const int mode) {
    if (mode < 0 || mode >= texture_filter_count) return filter_names[texture_filter_nearest];
    return filter_names[mode];
}

const char *session_settings_audio_filter_name(const int mode) {
    if (mode < 0 || mode >= audio_filter_count) return audio_filter_names[audio_filter_none];
    return audio_filter_names[mode];
}

const char *session_settings_border_name(const int mode) {
    if (mode < 0 || mode >= border_colour_count) return border_names[border_colour_atmosphere];
    return border_names[mode];
}

const char *session_settings_sample_rate_name(const int rate) {
    static char buf[64];

    if (rate <= 0) {
        int freq = 0, channels = 0;
        audio_bridge_get_info(&freq, &channels);

        if (freq > 0) {
            snprintf(buf, sizeof(buf), "%s (%d Hz)", lang.muxretro.settings_screen.auto_rate, freq);
            return buf;
        }

        return lang.muxretro.settings_screen.auto_rate;
    }

    snprintf(buf, sizeof(buf), "%d Hz", rate);
    return buf;
}

const char *session_settings_fps_limit_name(const int mode) {
    if (mode < 0 || mode >= fps_limit_count) return fps_limit_names[fps_limit_auto];
    return fps_limit_names[mode];
}

const char *session_settings_show_fps_name(const int mode) {
    if (mode < 0 || mode >= show_fps_count) return show_fps_names[show_fps_off];
    return show_fps_names[mode];
}

const char *session_settings_content_precache_name(const int mode) {
    static char buf[16];
    if (mode <= content_precache_off || mode >= content_precache_count) return lang.generic.disabled;

    snprintf(buf, sizeof(buf), "%d MB", content_precache_mb[mode]);
    return buf;
}

const char *session_settings_startup_advance_name(const int frames) {
    static char buf[MAX_BUFFER_SIZE];
    if (frames <= 0) return lang.generic.disabled;

    snprintf(buf, sizeof(buf), lang.muxretro.settings_screen.startup_advance_frames, frames);
    return buf;
}

int session_settings_content_precache_mb(const int mode) {
    if (mode <= content_precache_off || mode >= content_precache_count) return 0;
    return content_precache_mb[mode];
}

const char *session_settings_header_visibility_name(const int mode) {
    if (mode < 0 || mode >= header_visibility_count) return header_visibility_names[header_visibility_none];
    return header_visibility_names[mode];
}

const char *session_settings_ff_speed_name(const int mode) {
    static char buf[8];
    const int clamped = mode < 0 || mode >= ff_speed_count ? ff_speed_4_x : mode;
    snprintf(buf, sizeof(buf), "%.0fx", ff_speed_values[clamped]);
    return buf;
}

const char *session_settings_slowmo_speed_name(const int mode) {
    static char buf[16];
    const int clamped = mode < 0 || mode >= slowmo_speed_count ? slowmo_speed_1_2_x : mode;
    snprintf(buf, sizeof(buf), "1/%.0fx", 1.0 / slowmo_speed_values[clamped]);
    return buf;
}

double session_settings_ff_speed_value(const int mode) {
    if (mode < 0 || mode >= ff_speed_count) return ff_speed_values[ff_speed_4_x];
    return ff_speed_values[mode];
}

double session_settings_slowmo_speed_value(const int mode) {
    if (mode < 0 || mode >= slowmo_speed_count) return slowmo_speed_values[slowmo_speed_1_2_x];
    return slowmo_speed_values[mode];
}

const char *session_settings_sram_flush_name(const int seconds) {
    if (seconds <= 0) return lang.generic.disabled;

    static char buf[16];
    snprintf(buf, sizeof(buf), "%ds", seconds);
    return buf;
}

// Keep the original persisted values for 5-60 minutes intact. The shorter
// choices live at the end of the stored range, while this order keeps the UI
// natural: Disabled, 1m, 2m, 5m ... 60m.
static const int timeline_interval_minutes[9] = {0, 5, 10, 15, 30, 45, 60, 1, 2};
static const int timeline_interval_order[9] = {0, 7, 8, 1, 2, 3, 4, 5, 6};

const char *session_settings_timeline_interval_name(const int mode) {
    if (mode <= 0 || mode >= (int) A_SIZE(timeline_interval_minutes)) return lang.generic.disabled;

    static char buf[16];
    snprintf(buf, sizeof(buf), "%dm", timeline_interval_minutes[mode]);
    return buf;
}

int session_settings_timeline_interval_ms(void) {
    const int mode = session_settings.timeline_interval;
    if (mode <= 0 || mode >= (int) A_SIZE(timeline_interval_minutes)) return 0;
    return timeline_interval_minutes[mode] * 60 * 1000;
}

void session_settings_cycle_timeline_interval(const int direction) {
    int position = 0;
    while (position < (int) A_SIZE(timeline_interval_order)
           && timeline_interval_order[position] != session_settings.timeline_interval)
        position++;
    if (position >= (int) A_SIZE(timeline_interval_order)) position = 0;

    position = (position + (direction < 0 ? -1 : 1) + (int) A_SIZE(timeline_interval_order))
               % (int) A_SIZE(timeline_interval_order);
    session_settings.timeline_interval = timeline_interval_order[position];
}

void session_settings_cycle_timeline_count(const int direction) {
    int next = session_settings.timeline_count + (direction > 0 ? 1 : -1);
    if (next < 2) next = 10;
    if (next > 10) next = 2;
    session_settings.timeline_count = next;
}

void session_settings_cycle_timeline_reset(const int direction) {
    (void) direction;
    session_settings.timeline_reset = !session_settings.timeline_reset;
}

void session_settings_cycle_timeline_bar(const int direction) {
    session_settings.timeline_bar =
        (session_settings.timeline_bar + direction + timeline_bar_count) % timeline_bar_count;
}

const char *session_settings_timeline_bar_name(const int mode) {
    if (mode < 0 || mode >= timeline_bar_count) return timeline_bar_names[timeline_bar_off];
    return timeline_bar_names[mode];
}

const char *session_settings_state_thumbnail_name(const int value) {
    switch (value) {
        case state_thumbnail_small:
            return lang.muxretro.settings_screen.thumbnail_small;
        case state_thumbnail_large:
            return lang.muxretro.settings_screen.thumbnail_large;
        default:
            return lang.muxretro.settings_screen.thumbnail_medium;
    }
}

int session_settings_state_thumbnail_width(void) {
    switch (session_settings.state_thumbnail) {
        case state_thumbnail_small:
            return device.mux.width / 4;
        case state_thumbnail_large:
            return device.mux.width / 2;
        default:
            return device.mux.width / 3;
    }
}

void session_settings_cycle_state_thumbnail(const int direction) {
    session_settings.state_thumbnail =
        (session_settings.state_thumbnail + direction + state_thumbnail_count) % state_thumbnail_count;
}

const char *session_settings_trash_count_name(const int value) {
    if (value <= 0) return lang.generic.disabled;

    static char buf[16];
    snprintf(buf, sizeof(buf), "%d", value);
    return buf;
}

void session_settings_cycle_trash_count(const int direction) {
    int next = session_settings.trash_count + (direction > 0 ? 1 : -1);
    if (next < 0) next = GAMESTATE_TRASH_MAX;
    if (next > GAMESTATE_TRASH_MAX) next = 0;
    session_settings.trash_count = next;
}

const char *session_settings_save_backups_name(const int value) {
    if (value <= 0) return lang.generic.disabled;

    static char buf[16];
    snprintf(buf, sizeof(buf), "%d", value);
    return buf;
}

void session_settings_cycle_save_backups(const int direction) {
    int next = session_settings.save_backups + (direction > 0 ? 1 : -1);
    if (next < 0) next = PERSISTENT_BACKUP_MAX;
    if (next > PERSISTENT_BACKUP_MAX) next = 0;
    session_settings.save_backups = next;
}

void session_settings_cycle_history_depth(const int direction) {
    int next = session_settings.history_depth + (direction > 0 ? 1 : -1);
    if (next < 0) next = HISTORY_DEPTH_MAX;
    if (next > HISTORY_DEPTH_MAX) next = 0;
    session_settings.history_depth = next;
}

const char *session_settings_auto_save_name(const int mode) {
    if (mode < 0 || mode >= auto_save_count) return auto_save_names[auto_save_off];
    return auto_save_names[mode];
}

int session_settings_auto_save_on_idle(void) {
    return session_settings.auto_save == auto_save_idle || session_settings.auto_save == auto_save_idle_quit;
}

int session_settings_auto_save_on_quit(void) {
    return session_settings.auto_save == auto_save_quit || session_settings.auto_save == auto_save_idle_quit;
}

const char *session_settings_colour_brightness_name(const int value) {
    static char buf[16];
    snprintf(buf, sizeof(buf), "%+d%%", value);
    return buf;
}

const char *session_settings_colour_contrast_name(const int value) {
    static char buf[16];
    snprintf(buf, sizeof(buf), "%d%%", value);
    return buf;
}

const char *session_settings_colour_saturation_name(const int value) {
    static char buf[16];
    snprintf(buf, sizeof(buf), "%d%%", value);
    return buf;
}

const char *session_settings_colour_hueshift_name(const int value) {
    static char buf[16];
    snprintf(buf, sizeof(buf), "%+d\xC2\xB0", value);
    return buf;
}

const char *session_settings_colour_gamma_name(const int value) {
    static char buf[16];
    snprintf(buf, sizeof(buf), "%d%%", value);
    return buf;
}

const char *session_settings_colour_filter_name(const int index) {
    return colour_filter_preset_label(index);
}

const char *session_settings_colour_shader_name(const int index) {
    return colour_shader_label(index);
}

const char *session_settings_overlay_source_name(const int mode) {
    if (mode < 0 || mode >= overlay_source_count) return overlay_source_names[overlay_source_off];
    return overlay_source_names[mode];
}

const char *session_settings_overlay_image_name(const int index) {
    const char *label = overlay_library_label(index);
    return label && *label ? label : lang.generic.none;
}

const char *session_settings_overlay_pattern_name(const int index) {
    if (index >= 0 && index < OVERLAY_PATTERN_NAME_COUNT) return overlay_pattern_names[index];
    return overlay_pattern_name(index);
}

const char *session_settings_overlay_opacity_name(const int value) {
    static char buf[16];
    snprintf(buf, sizeof(buf), "%d%%", value);
    return buf;
}

const char *session_settings_viewport_offset_x_name(const int value) {
    static char buf[16];
    snprintf(buf, sizeof(buf), "%+dpx", value);
    return buf;
}

const char *session_settings_viewport_offset_y_name(const int value) {
    static char buf[16];
    snprintf(buf, sizeof(buf), "%+dpx", value);
    return buf;
}

const char *session_settings_viewport_stretch_name(const int value) {
    static char buf[16];
    snprintf(buf, sizeof(buf), "%+dpx", value);
    return buf;
}

const char *session_settings_viewport_zoom_name(const int value) {
    static char buf[16];
    snprintf(buf, sizeof(buf), "%d%%", value);
    return buf;
}

const char *session_settings_viewport_crop_name(const int value) {
    static char buf[16];
    snprintf(buf, sizeof(buf), "%dpx", value);
    return buf;
}

const char *session_settings_frame_delay_name(const int value) {
    if (value == FRAME_DELAY_AUTO) return lang.muxretro.settings_screen.auto_rate;
    if (value <= FRAME_DELAY_OFF) return lang.generic.disabled;

    static char buf[16];
    snprintf(buf, sizeof(buf), "%dms", value);
    return buf;
}

const char *session_settings_stick_deadzone_name(const int value) {
    static char buf[16];
    snprintf(buf, sizeof(buf), "%d%%", value);
    return buf;
}

const char *session_settings_stick_anti_deadzone_name(const int value) {
    static char buf[16];
    snprintf(buf, sizeof(buf), "%d%%", value);
    return buf;
}

const char *session_settings_stick_sensitivity_name(const int value) {
    static char buf[16];
    snprintf(buf, sizeof(buf), "%d%%", value);
    return buf;
}

const char *session_settings_audio_latency_name(const int mode) {
    if (mode < 0 || mode >= audio_latency_count) return audio_latency_names[audio_latency_balanced];
    return audio_latency_names[mode];
}

const char *session_settings_audio_period_name(const int frames) {
    static char buf[16];
    snprintf(buf, sizeof(buf), "%d", frames);
    return buf;
}

const char *session_settings_game_renderer_name(const int mode) {
    if (mode < 0 || mode >= game_renderer_count) return game_renderer_names[game_renderer_hardware];
    return game_renderer_names[mode];
}

const char *session_settings_speed_limiter_name(const int enabled) {
    return enabled ? lang.generic.enabled : lang.generic.disabled;
}

const char *session_settings_audio_rate_control_name(const int hundredths) {
    if (hundredths <= 0) return lang.muxretro.settings_screen.audio_rate_control_off;

    static char buf[16];
    snprintf(buf, sizeof(buf), "%d.%02d%%", hundredths / 100, hundredths % 100);
    return buf;
}

static int setting_value_valid(const struct setting_descriptor *descriptor, const long long value) {
    switch (descriptor->validation) {
        case setting_range:
            return value >= descriptor->minimum && value <= descriptor->maximum;
        case setting_choices:
            for (size_t i = 0; i < descriptor->choice_count; i++) {
                if (value == descriptor->choices[i]) return 1;
            }
            return 0;
        case setting_colour_filter:
            return value >= 0 && value < colour_filter_preset_count();
        case setting_colour_shader:
            return value >= 0 && value < colour_shader_count();
        case setting_overlay_pattern:
            return value >= 0 && value < overlay_pattern_count();
        case setting_overlay_image:
            return value >= 0 && (value < overlay_library_count() || value == 0);
        case setting_viewport_x:
            return value >= -(device.mux.width / 2) && value <= device.mux.width / 2;
        case setting_viewport_y:
            return value >= -(device.mux.height / 2) && value <= device.mux.height / 2;
    }

    return 0;
}

static int *setting_field(struct session_settings_t *settings, const struct setting_descriptor *descriptor) {
    return (int *) ((unsigned char *) settings + descriptor->offset);
}

static const char *optimised_setting_keys[] = {
    "rotate",
    "fps_limit",
    "frame_delay_ms",
    "run_ahead",
    "gpu_hard_sync",
    "game_renderer",
    "audio_latency_profile",
    "audio_period_frames",
    "audio_rate_control",
    "sample_rate",
    "content_precache",
};

static void apply_optimised_settings(struct session_settings_t *settings) {
    if (!optimised_active()) return;

    for (size_t k = 0; k < A_SIZE(optimised_setting_keys); k++) {
        int value = 0;
        if (!optimised_setting(optimised_setting_keys[k], &value)) continue;

        for (size_t i = 0; i < A_SIZE(setting_descriptors); i++) {
            const struct setting_descriptor *descriptor = &setting_descriptors[i];
            if (strcmp(descriptor->key, optimised_setting_keys[k]) != 0) continue;

            const int valid = setting_value_valid(descriptor, value);
            if (valid) {
                *setting_field(settings, descriptor) = value;
            } else {
                LOG_WARN(mux_module, "Ignoring invalid optimised setting '%s'", descriptor->key);
            }
            optimised_setting_result(descriptor->key, valid);
            break;
        }
    }
}

static const int *
setting_field_const(const struct session_settings_t *settings, const struct setting_descriptor *descriptor) {
    return (const int *) ((const unsigned char *) settings + descriptor->offset);
}

enum {
    setting_descriptor_count = sizeof(setting_descriptors) / sizeof(setting_descriptors[0]),
    user_profile_scan_limit = 64,
    settings_file_limit = 64 * 1024
};

typedef struct {
    char path[MAX_BUFFER_SIZE];
    char name[MAX_BUFFER_SIZE];
    char description[SESSION_USER_PROFILE_DESCRIPTION_MAX];
    struct session_settings_t values;
    unsigned char present[setting_descriptor_count];
    int option_indices[OPTIONS_MAX];
    unsigned char option_present[OPTIONS_MAX];
    int input_present;
    int field_count;
} user_profile;

static user_profile user_profiles[SESSION_USER_PROFILE_LIMIT];
static int user_profile_count;

static int apply_loaded_int(
    mini_t *ini, const char *key, const long long minimum, const long long maximum, const int fallback, int *target,
    const char *source
) {
    long long value = 0;
    const enum safe_ini_value_status status = safe_ini_get_int(ini, "settings", key, &value);
    if (status == safe_ini_value_missing) return 0;

    if (status == safe_ini_value_valid && value >= minimum && value <= maximum) {
        *target = (int) value;
    } else {
        *target = fallback;
        LOG_WARN(mux_module, "Defaulting invalid setting '%s' in %s", key, source ? source : "settings");
    }
    return 1;
}

static int setting_string_valid(const char *value, const size_t capacity) {
    if (!value || strlen(value) >= capacity) return 0;
    for (const unsigned char *cursor = (const unsigned char *) value; *cursor; cursor++)
        if (*cursor < 0x20 || *cursor == 0x7f) return 0;
    return 1;
}

static int apply_input_settings_to(
    mini_t *ini, struct session_settings_t *settings, const struct session_settings_t *fallback, const char *source
) {
    int applied = 0;

    for (int i = 0; i < MUX_INPUT_PORT_COUNT; i++) {
        char key[32];

        snprintf(key, sizeof(key), "port%d_assignment", i);
        applied += apply_loaded_int(
            ini, key, port_assignment_auto, port_assignment_remembered, fallback->port_assignment[i],
            &settings->port_assignment[i], source
        );

        snprintf(key, sizeof(key), "port%d_device_key", i);
        if (mini_value_exists(ini, "settings", key) == MINI_OK) {
            const char *device_key = mini_get_string(ini, "settings", key, "");
            if (setting_string_valid(device_key, sizeof(settings->port_device_key[i]))) {
                snprintf(settings->port_device_key[i], sizeof(settings->port_device_key[i]), "%s", device_key);
            } else {
                snprintf(
                    settings->port_device_key[i], sizeof(settings->port_device_key[i]), "%s",
                    fallback->port_device_key[i]
                );
                LOG_WARN(mux_module, "Defaulting invalid setting '%s' in %s", key, source ? source : "settings");
            }
            applied++;
        }

        snprintf(key, sizeof(key), "port%d_device_id", i);
        applied +=
            apply_loaded_int(ini, key, 0, INT_MAX, fallback->port_device_id[i], &settings->port_device_id[i], source);

        snprintf(key, sizeof(key), "port%d_role", i);
        applied += apply_loaded_int(
            ini, key, port_role_player, port_role_ketchup, fallback->port_role[i], &settings->port_role[i], source
        );

        snprintf(key, sizeof(key), "port%d_deck", i);
        applied +=
            apply_loaded_int(ini, key, -1, DECK_MAX - 1, fallback->port_deck[i], &settings->port_deck[i], source);

        snprintf(key, sizeof(key), "port%d_stick_forced", i);
        applied +=
            apply_loaded_int(ini, key, 0, 2, fallback->port_stick_forced[i], &settings->port_stick_forced[i], source);

        for (int binding = 0; binding < PORT_SOURCE_COUNT; binding++) {
            snprintf(key, sizeof(key), "port%d_src_%d", i, binding);
            applied += apply_loaded_int(
                ini, key, -1, PORT_TARGET_COUNT - 1, fallback->port_source_target[i][binding],
                &settings->port_source_target[i][binding], source
            );

            snprintf(key, sizeof(key), "port%d_srcms_%d", i, binding);
            applied += apply_loaded_int(
                ini, key, 0, 65535, fallback->port_source_turbo[i][binding], &settings->port_source_turbo[i][binding],
                source
            );

            snprintf(key, sizeof(key), "port%d_macro_%d", i, binding);
            applied += apply_loaded_int(
                ini, key, -1, MACRO_MAX - 1, fallback->port_source_macro[i][binding],
                &settings->port_source_macro[i][binding], source
            );
        }
    }

    return applied;
}

static int user_profile_file_compare(const void *left, const void *right) {
    return strcasecmp(left, right);
}

static int user_profile_file_name(const char *name) {
    const size_t length = strlen(name);
    return length > 4 && strcasecmp(name + length - 4, ".ini") == 0;
}

static int user_profile_name_valid(const char *name) {
    if (!name || !*name) return 0;

    for (const unsigned char *cursor = (const unsigned char *) name; *cursor; cursor++)
        if (*cursor < 0x20 || *cursor == 0x7f) return 0;

    return 1;
}

static void user_profile_description_decode(char *output, const size_t output_size, const char *input) {
    if (!output || output_size == 0) return;

    size_t written = 0;
    while (input && *input && written + 1 < output_size) {
        if (input[0] == '\\' && input[1] == 'n') {
            output[written++] = '\n';
            input += 2;
        } else if (input[0] == '\\' && input[1] == '\\') {
            output[written++] = '\\';
            input += 2;
        } else {
            output[written++] = *input++;
        }
    }
    output[written] = '\0';
}

static int user_profile_target_matches(const char *wanted, const char *first, const char *second) {
    if (!wanted || !*wanted) return 1;
    return (first && strcasecmp(wanted, first) == 0) || (second && strcasecmp(wanted, second) == 0);
}

#define SHADER_PARAMS_GROUP "shader_params"
#define SHADER_PARAMS_KEY   "shader_key"

static int apply_named_settings_to(mini_t *ini, struct session_settings_t *settings);

static void reset_visuals(struct session_settings_t *settings) {
    const struct session_settings_t fallback = default_settings();
    settings->vignette_shape = fallback.vignette_shape;
    settings->colour_filter = fallback.colour_filter;
    settings->colour_shader = fallback.colour_shader;
    memset(settings->shader_params_for, 0, sizeof(settings->shader_params_for));
    memset(settings->shader_params, 0, sizeof(settings->shader_params));
    settings->shader_param_count = 0;
    settings->overlay_source = fallback.overlay_source;
    settings->overlay_image = fallback.overlay_image;
}

static void copy_named_settings(struct session_settings_t *target, const struct session_settings_t *source) {
    target->colour_filter = source->colour_filter;
    target->colour_shader = source->colour_shader;
    target->overlay_image = source->overlay_image;
    memcpy(target->shader_params_for, source->shader_params_for, sizeof(target->shader_params_for));
    memcpy(target->shader_params, source->shader_params, sizeof(target->shader_params));
    target->shader_param_count = source->shader_param_count;
}

static void user_profile_fill_targets(mini_t *ini, struct session_settings_t *values) {
    for (int port = 0; port < MUX_INPUT_PORT_COUNT; port++) {
        const int *map = port_default_map(values, port);

        for (int source = 0; source < PORT_SOURCE_COUNT; source++) {
            char key[32];
            snprintf(key, sizeof(key), "port%d_src_%d", port, source);
            if (mini_value_exists(ini, "settings", key) != MINI_OK)
                values->port_source_target[port][source] = map[source];
        }
    }
}

static int user_profile_load(const char *path, const char *file_name, user_profile *profile) {
    mini_t *ini = safe_ini_load(path, settings_file_limit);
    if (!ini) return 0;

    long long parsed_version = 1;
    const enum safe_ini_value_status version_status = safe_ini_get_int(ini, "profile", "version", &parsed_version);
    const char *wanted_core = mini_get_string(ini, "profile", "core", "");
    const char *wanted_content = mini_get_string(ini, "profile", "content", "");
    if (version_status == safe_ini_value_invalid || (version_status == safe_ini_value_valid && parsed_version != 1)
        || !user_profile_target_matches(wanted_core, settings_core_name, NULL)
        || !user_profile_target_matches(wanted_content, settings_content_name, settings_content_stem)) {
        mini_free(ini);
        return 0;
    }

    memset(profile, 0, sizeof(*profile));
    profile->values = baseline_settings;
    reset_visuals(&profile->values);
    const struct session_settings_t fallback = default_settings();
    snprintf(profile->path, sizeof(profile->path), "%s", path);

    const char *display_name = mini_get_string(ini, "profile", "name", "");
    if (display_name && *display_name) {
        snprintf(profile->name, sizeof(profile->name), "%s", display_name);
    } else {
        snprintf(profile->name, sizeof(profile->name), "%s", file_name);
        char *extension = strrchr(profile->name, '.');
        if (extension) *extension = '\0';
    }

    const char *description = mini_get_string(ini, "profile", "description", "");
    if (description && *description)
        user_profile_description_decode(profile->description, sizeof(profile->description), description);

    if (!user_profile_name_valid(profile->name)) {
        mini_free(ini);
        return 0;
    }

    for (int i = 0; i < setting_descriptor_count; i++) {
        const struct setting_descriptor *descriptor = &setting_descriptors[i];
        if (mini_value_exists(ini, "settings", descriptor->key) != MINI_OK) continue;

        long long value = 0;
        const enum safe_ini_value_status status = safe_ini_get_int(ini, "settings", descriptor->key, &value);
        if (status == safe_ini_value_valid && setting_value_valid(descriptor, value)) {
            *setting_field(&profile->values, descriptor) = (int) value;
        } else {
            *setting_field(&profile->values, descriptor) = *setting_field_const(&fallback, descriptor);
            LOG_WARN(mux_module, "Defaulting invalid user profile value '%s' in %s", descriptor->key, file_name);
        }
        profile->present[i] = 1;
        profile->field_count++;
    }

    const int input_fields = apply_input_settings_to(ini, &profile->values, &fallback, file_name);
    profile->input_present = input_fields > 0;
    if (profile->input_present && mux_input_board_has(mux_input_c)) user_profile_fill_targets(ini, &profile->values);
    profile->field_count += input_fields;
    profile->field_count += apply_named_settings_to(ini, &profile->values);

    for (int option = 0; option < options_count; option++) {
        const struct core_option_entry *entry = &options_list[option];
        if (mini_value_exists(ini, "options", entry->key) != MINI_OK) continue;

        const char *value = mini_get_string(ini, "options", entry->key, "");
        const int value_index = options_profile_value_index(option, value);
        if (value_index < 0) {
            LOG_WARN(mux_module, "Ignoring invalid core option '%s' in %s", entry->key, file_name);
            continue;
        }

        profile->option_indices[option] = value_index;
        profile->option_present[option] = 1;
        profile->field_count++;
    }

    mini_free(ini);
    return profile->field_count > 0 && profile->name[0];
}

int session_settings_refresh_user_profiles(void) {
    user_profile_count = 0;

    struct stat directory_status;
    if (lstat(RETRO_PRO_PATH, &directory_status) != 0 || !S_ISDIR(directory_status.st_mode)) return 0;

    DIR *directory = opendir(RETRO_PRO_PATH);
    if (!directory) return 0;

    char file_names[user_profile_scan_limit][NAME_MAX + 1];
    int file_count = 0;
    struct dirent *entry;
    while (file_count < user_profile_scan_limit && ((entry = readdir(directory)))) {
        if (!user_profile_file_name(entry->d_name)) continue;

        char path[MAX_BUFFER_SIZE];
        if (!str_format_checked(path, sizeof(path), "%s/%s", RETRO_PRO_PATH, entry->d_name)) continue;

        struct stat file_status;
        if (lstat(path, &file_status) != 0 || !S_ISREG(file_status.st_mode) || file_status.st_size <= 0
            || file_status.st_size > settings_file_limit)
            continue;

        snprintf(file_names[file_count], sizeof(file_names[file_count]), "%s", entry->d_name);
        file_count++;
    }
    closedir(directory);

    qsort(file_names, (size_t) file_count, sizeof(file_names[0]), user_profile_file_compare);

    for (int i = 0; i < file_count && user_profile_count < SESSION_USER_PROFILE_LIMIT; i++) {
        char path[MAX_BUFFER_SIZE];
        if (!str_format_checked(path, sizeof(path), "%s/%s", RETRO_PRO_PATH, file_names[i])) continue;
        if (user_profile_load(path, file_names[i], &user_profiles[user_profile_count])) user_profile_count++;
    }

    return user_profile_count;
}

int session_settings_user_profile_count(void) {
    return user_profile_count;
}

const char *session_settings_user_profile_name(const int index) {
    return index >= 0 && index < user_profile_count ? user_profiles[index].name : "";
}

const char *session_settings_user_profile_description(const int index) {
    return index >= 0 && index < user_profile_count ? user_profiles[index].description : "";
}

int session_settings_user_profile_apply(const int index) {
    if (index < 0 || index >= user_profile_count) return 0;

    const user_profile *profile = &user_profiles[index];
    struct session_settings_t next = baseline_settings;
    reset_visuals(&next);
    for (int i = 0; i < setting_descriptor_count; i++) {
        if (!profile->present[i]) continue;
        const struct setting_descriptor *descriptor = &setting_descriptors[i];
        *setting_field(&next, descriptor) = *setting_field_const(&profile->values, descriptor);
    }
    copy_named_settings(&next, &profile->values);

    if (profile->input_present) {
        memcpy(next.port_assignment, profile->values.port_assignment, sizeof(next.port_assignment));
        memcpy(next.port_device_key, profile->values.port_device_key, sizeof(next.port_device_key));
        memcpy(next.port_device_id, profile->values.port_device_id, sizeof(next.port_device_id));
        memcpy(next.port_role, profile->values.port_role, sizeof(next.port_role));
        memcpy(next.port_deck, profile->values.port_deck, sizeof(next.port_deck));
        memcpy(next.port_stick_forced, profile->values.port_stick_forced, sizeof(next.port_stick_forced));
        memcpy(next.port_source_target, profile->values.port_source_target, sizeof(next.port_source_target));
        memcpy(next.port_source_turbo, profile->values.port_source_turbo, sizeof(next.port_source_turbo));
        memcpy(next.port_source_macro, profile->values.port_source_macro, sizeof(next.port_source_macro));
    }

    if (!coreinfo_feature_enabled(coreinfo_feature_run_ahead)) next.run_ahead = 0;
    session_settings_discard_to(&next);
    normalise_hotkey_buttons();
    options_profile_apply(profile->option_indices, profile->option_present);
    snprintf(active_user_profile_path, sizeof(active_user_profile_path), "%s", profile->path);
    return profile->field_count;
}

static int user_profile_values_match(const user_profile *profile) {
    struct session_settings_t expected = profile->values;
    if (!coreinfo_feature_enabled(coreinfo_feature_run_ahead)) expected.run_ahead = 0;

    return memcmp(&session_settings, &expected, sizeof(session_settings)) == 0
           && options_profile_resolved_matches(profile->option_indices, profile->option_present);
}

static int user_profile_selection_active(void) {
    if (!active_user_profile_path[0]) return 0;

    for (int index = 0; index < user_profile_count; index++)
        if (strcmp(user_profiles[index].path, active_user_profile_path) == 0)
            return user_profile_values_match(&user_profiles[index]);

    return 0;
}

int session_settings_user_profile_current(void) {
    if (session_settings_play_profile() != play_profile_unmatched) {
        active_user_profile_path[0] = '\0';
        return -1;
    }

    for (int index = 0; index < user_profile_count; index++) {
        const user_profile *profile = &user_profiles[index];
        if (active_user_profile_path[0] && strcmp(profile->path, active_user_profile_path) == 0
            && user_profile_values_match(profile))
            return index;
    }

    for (int index = 0; index < user_profile_count; index++) {
        const user_profile *profile = &user_profiles[index];
        if (!user_profile_values_match(profile)) continue;

        snprintf(active_user_profile_path, sizeof(active_user_profile_path), "%s", profile->path);
        return index;
    }

    active_user_profile_path[0] = '\0';
    return -1;
}

static void user_profile_file_stem(const char *name, char *stem, const size_t length) {
    size_t output = 0;
    int separator = 0;

    for (const unsigned char *cursor = (const unsigned char *) name; *cursor && output + 1 < length; cursor++) {
        const unsigned char value = *cursor;
        if ((value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z') || (value >= '0' && value <= '9')) {
            if (separator && output > 0 && output + 1 < length) stem[output++] = '-';
            stem[output++] = (char) value;
            separator = 0;
        } else if (value == ' ' || value == '-' || value == '_') {
            separator = output > 0;
        }
    }

    if (output == 0) {
        snprintf(stem, length, "%s", "profile");
        return;
    }

    stem[output] = '\0';

    char safe[64];
    str_safe_filename(stem, safe, sizeof(safe) < length ? sizeof(safe) : length, "profile");
    snprintf(stem, length, "%s", safe);
}

static int user_profile_write(FILE *file, const char *name, const enum user_profile_scope scope) {
    if (fprintf(file, "[profile]\nversion=1\nname=%s\n", name) < 0) return 0;

    if ((scope == user_profile_scope_content || scope == user_profile_scope_core)
        && fprintf(file, "core=%s\n", settings_core_name) < 0)
        return 0;
    if (scope == user_profile_scope_content && fprintf(file, "content=%s\n", settings_content_name) < 0) return 0;
    if (fputs("\n[settings]\n", file) < 0) return 0;

    for (int i = 0; i < setting_descriptor_count; i++) {
        const struct setting_descriptor *descriptor = &setting_descriptors[i];
        if (fprintf(file, "%s=%d\n", descriptor->key, *setting_field_const(&session_settings, descriptor)) < 0)
            return 0;
    }

    for (int port = 0; port < MUX_INPUT_PORT_COUNT; port++) {
        if (fprintf(file, "port%d_assignment=%d\n", port, session_settings.port_assignment[port]) < 0
            || fprintf(file, "port%d_device_key=%s\n", port, session_settings.port_device_key[port]) < 0
            || fprintf(file, "port%d_device_id=%d\n", port, session_settings.port_device_id[port]) < 0
            || fprintf(file, "port%d_role=%d\n", port, session_settings.port_role[port]) < 0
            || fprintf(file, "port%d_deck=%d\n", port, session_settings.port_deck[port]) < 0
            || fprintf(file, "port%d_stick_forced=%d\n", port, session_settings.port_stick_forced[port]) < 0)
            return 0;

        const int *map = mux_input_board_has(mux_input_c) ? port_default_map(&session_settings, port) : NULL;
        for (int source = 0; source < PORT_SOURCE_COUNT; source++) {
            const int target = session_settings.port_source_target[port][source];
            if ((!map || target != map[source]) && fprintf(file, "port%d_src_%d=%d\n", port, source, target) < 0)
                return 0;

            if (fprintf(file, "port%d_srcms_%d=%d\n", port, source, session_settings.port_source_turbo[port][source])
                    < 0
                || fprintf(file, "port%d_macro_%d=%d\n", port, source, session_settings.port_source_macro[port][source])
                       < 0)
                return 0;
        }
    }

    if (fprintf(file, "colour_filter_name=%s\n", colour_filter_preset_key(session_settings.colour_filter)) < 0
        || fprintf(file, "colour_shader_name=%s\n", colour_shader_key(session_settings.colour_shader)) < 0
        || fprintf(file, "overlay_image_name=%s\n", overlay_library_key(session_settings.overlay_image)) < 0)
        return 0;

    if (session_settings.shader_params_for[0]) {
        if (fprintf(file, "\n[%s]\n%s=%s\n", SHADER_PARAMS_GROUP, SHADER_PARAMS_KEY, session_settings.shader_params_for)
            < 0)
            return 0;
        for (int i = 0; i < session_settings.shader_param_count && i < SESSION_SHADER_PARAM_MAX; i++) {
            if (fprintf(
                    file, "%s=%g\n", session_settings.shader_params[i].name,
                    (double) session_settings.shader_params[i].value
                )
                < 0)
                return 0;
        }
    }

    if (options_count > 0 && fputs("\n[options]\n", file) < 0) return 0;
    for (int option = 0; option < options_count; option++) {
        const struct core_option_entry *entry = &options_list[option];
        if (entry->value_count <= 0 || entry->current_index < 0 || entry->current_index >= entry->value_count) continue;
        if (fprintf(file, "%s=%s\n", entry->key, entry->values[entry->current_index]) < 0) return 0;
    }

    return 1;
}

int session_settings_user_profile_create(const char *name, const enum user_profile_scope scope) {
    if (!user_profile_name_valid(name) || strlen(name) >= SESSION_USER_PROFILE_NAME_MAX || scope < 0
        || scope >= user_profile_scope_count || user_profile_count >= SESSION_USER_PROFILE_LIMIT)
        return -1;
    if ((scope == user_profile_scope_content && !user_profile_name_valid(settings_content_name))
        || (scope != user_profile_scope_all && !user_profile_name_valid(settings_core_name)))
        return -1;

    create_directories(RETRO_PRO_PATH, 0);
    const int directory = open(RETRO_PRO_PATH, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (directory < 0) {
        LOG_ERROR(mux_module, "Unable to open the user profile directory: %s", strerror(errno));
        return -1;
    }

    char temporary[NAME_MAX + 1];
    int descriptor = -1;
    for (int attempt = 0; attempt < 16 && descriptor < 0; attempt++) {
        if (snprintf(temporary, sizeof(temporary), ".profile-%ld-%d.tmp", (long) getpid(), attempt)
            >= (int) sizeof(temporary))
            break;
        descriptor = openat(directory, temporary, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (descriptor < 0 && errno != EEXIST) break;
    }

    if (descriptor < 0) {
        close(directory);
        return -1;
    }

    FILE *file = fdopen(descriptor, "w");
    int okay = file != NULL;
    if (okay) okay = user_profile_write(file, name, scope) && fflush(file) == 0 && fsync(descriptor) == 0;
    if (file) {
        if (fclose(file) != 0) okay = 0;
    } else {
        close(descriptor);
    }

    char stem[49];
    char final_name[NAME_MAX + 1];
    user_profile_file_stem(name, stem, sizeof(stem));

    int published = 0;
    if (okay) {
        for (int suffix = 0; suffix < 1000; suffix++) {
            const int written = suffix == 0 ? snprintf(final_name, sizeof(final_name), "%s.ini", stem)
                                            : snprintf(final_name, sizeof(final_name), "%s-%d.ini", stem, suffix + 1);
            if (written < 0 || written >= (int) sizeof(final_name)) break;
            struct stat existing;
            if (fstatat(directory, final_name, &existing, AT_SYMLINK_NOFOLLOW) == 0) continue;
            if (errno != ENOENT) break;

            if (linkat(directory, temporary, directory, final_name, 0) == 0) {
                published = 1;
                break;
            }
            if (errno == EEXIST) continue;

            if ((errno == EPERM || errno == ENOSYS || errno == EOPNOTSUPP || errno == EMLINK)
                && renameat(directory, temporary, directory, final_name) == 0)
                published = 1;

            break;
        }
    }

    unlinkat(directory, temporary, 0);
    if (published) fsync(directory);
    close(directory);
    if (!published) return -1;

    char final_path[MAX_BUFFER_SIZE];
    if (!str_format_checked(final_path, sizeof(final_path), "%s/%s", RETRO_PRO_PATH, final_name)) return -1;
    snprintf(active_user_profile_path, sizeof(active_user_profile_path), "%s", final_path);

    session_settings_refresh_user_profiles();
    for (int index = 0; index < user_profile_count; index++)
        if (strcmp(user_profiles[index].path, final_path) == 0) return index;

    return -1;
}

int session_settings_user_profile_delete(const int index) {
    if (index < 0 || index >= user_profile_count) return 0;

    const char *separator = strrchr(user_profiles[index].path, '/');
    if (!separator || !separator[1] || strchr(separator + 1, '/')) return 0;

    const int directory = open(RETRO_PRO_PATH, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (directory < 0) return 0;

    struct stat status;
    const int okay = fstatat(directory, separator + 1, &status, AT_SYMLINK_NOFOLLOW) == 0 && S_ISREG(status.st_mode)
                     && unlinkat(directory, separator + 1, 0) == 0;
    if (okay) fsync(directory);
    close(directory);

    if (!okay) return 0;
    if (strcmp(active_user_profile_path, user_profiles[index].path) == 0) active_user_profile_path[0] = '\0';
    session_settings_refresh_user_profiles();
    return 1;
}

static void apply_scalar_settings_to(
    mini_t *ini, struct session_settings_t *settings, const struct session_settings_t *fallback,
    const int default_missing, const char *source
) {
    for (size_t i = 0; i < sizeof(setting_descriptors) / sizeof(setting_descriptors[0]); i++) {
        const struct setting_descriptor *descriptor = &setting_descriptors[i];
        long long value = 0;
        const enum safe_ini_value_status status = safe_ini_get_int(ini, "settings", descriptor->key, &value);
        if (status == safe_ini_value_missing) {
            if (default_missing) *setting_field(settings, descriptor) = *setting_field_const(fallback, descriptor);
        } else if (status == safe_ini_value_valid && setting_value_valid(descriptor, value)) {
            *setting_field(settings, descriptor) = (int) value;
        } else {
            *setting_field(settings, descriptor) = *setting_field_const(fallback, descriptor);
            LOG_WARN(mux_module, "Defaulting invalid setting '%s' in %s", descriptor->key, source);
        }
    }
}

static int shader_params_differ(const struct session_settings_t *a, const struct session_settings_t *b) {
    return strcmp(a->shader_params_for, b->shader_params_for) != 0 || a->shader_param_count != b->shader_param_count
           || memcmp(a->shader_params, b->shader_params, sizeof(a->shader_params)) != 0;
}

static void apply_shader_params_to(mini_t *ini, struct session_settings_t *settings) {
    const mini_group_t *group = ini->head;
    while (group && (!group->id || strcmp(group->id, SHADER_PARAMS_GROUP) != 0))
        group = group->next;
    if (!group) return;

    char shader[SESSION_SHADER_KEY_MAX] = "";
    int count = 0;
    struct session_shader_param params[SESSION_SHADER_PARAM_MAX];
    memset(params, 0, sizeof(params));

    for (const mini_value_t *value = group->head; value; value = value->next) {
        if (!value->id || !value->val) continue;

        if (strcmp(value->id, SHADER_PARAMS_KEY) == 0) {
            snprintf(shader, sizeof(shader), "%s", value->val);
            continue;
        }

        if (count >= SESSION_SHADER_PARAM_MAX || strlen(value->id) >= SESSION_SHADER_PARAM_NAME) continue;

        char *end = NULL;
        const float parsed = strtof(value->val, &end);
        if (end == value->val) continue;

        snprintf(params[count].name, sizeof(params[count].name), "%s", value->id);
        params[count].value = parsed;
        count++;
    }

    if (!shader[0]) return;

    memset(settings->shader_params_for, 0, sizeof(settings->shader_params_for));
    snprintf(settings->shader_params_for, sizeof(settings->shader_params_for), "%s", shader);
    settings->shader_param_count = count;
    memcpy(settings->shader_params, params, sizeof(params));
}

static void write_shader_params(mini_t *ini, const struct session_settings_t *settings) {
    if (!settings->shader_params_for[0]) return;

    mini_set_string(ini, SHADER_PARAMS_GROUP, SHADER_PARAMS_KEY, settings->shader_params_for);
    for (int i = 0; i < settings->shader_param_count && i < SESSION_SHADER_PARAM_MAX; i++) {
        char value[32];
        snprintf(value, sizeof(value), "%g", (double) settings->shader_params[i].value);
        mini_set_string(ini, SHADER_PARAMS_GROUP, settings->shader_params[i].name, value);
    }
}

static int apply_named_settings_to(mini_t *ini, struct session_settings_t *settings) {
    int applied = 0;

    if (mini_value_exists(ini, "settings", "colour_filter_name") == MINI_OK) {
        const char *key = mini_get_string(ini, "settings", "colour_filter_name", "");
        const int index = colour_filter_preset_index(key);
        settings->colour_filter = index >= 0 ? index : defaults.colour_filter;
        applied++;
    }
    if (mini_value_exists(ini, "settings", "colour_shader_name") == MINI_OK) {
        const char *key = mini_get_string(ini, "settings", "colour_shader_name", "");
        const int index = colour_shader_index(key);
        settings->colour_shader = index >= 0 ? index : defaults.colour_shader;
        applied++;
    }
    if (mini_value_exists(ini, "settings", "overlay_image_name") == MINI_OK) {
        const char *key = mini_get_string(ini, "settings", "overlay_image_name", "");
        const int index = overlay_library_index(key);
        settings->overlay_image = index >= 0 ? index : defaults.overlay_image;
        applied++;
    }

    apply_shader_params_to(ini, settings);
    return applied;
}

static void apply_ini_to(const char *path, struct session_settings_t *settings) {
    mini_t *ini = safe_ini_load(path, settings_file_limit);
    if (!ini) return;

    const struct session_settings_t fallback = default_settings();
    apply_scalar_settings_to(ini, settings, &fallback, 0, path);
    apply_input_settings_to(ini, settings, &fallback, path);
    apply_named_settings_to(ini, settings);
    restrict_settings(settings);

    mini_free(ini);
}

static void apply_ini(const char *path) {
    apply_ini_to(path, &session_settings);
}

static void normalise_hotkey_buttons(void) {
    unsigned used[2] = {0, 0};
    struct session_settings_t fallback = defaults;

    for (int binding = 0; binding < hotkey_binding_count; binding++) {
        int *field = hotkey_button_field((enum hotkey_binding) binding);
        if (!field || *field == HOTKEY_UNBOUND) continue;
        const int group = session_settings_hotkey_direct((enum hotkey_binding) binding);

        int choice = 0;
        while (choice < (int) A_SIZE(hotkey_button_choices) && hotkey_button_choices[choice] != *field)
            choice++;
        if (choice < (int) A_SIZE(hotkey_button_choices) && !(used[group] & BIT(choice))) {
            used[group] |= BIT(choice);
            continue;
        }

        const int *default_field = hotkey_button_field_in(&fallback, (enum hotkey_binding) binding);
        const int wanted_default = default_field ? *default_field : mux_input_count;
        int replacement = 0;
        while (replacement < (int) A_SIZE(hotkey_button_choices)
               && (hotkey_button_choices[replacement] != wanted_default || (used[group] & BIT(replacement))))
            replacement++;
        if (replacement >= (int) A_SIZE(hotkey_button_choices)) {
            replacement = 0;
            while (replacement < (int) A_SIZE(hotkey_button_choices) && (used[group] & BIT(replacement)))
                replacement++;
        }
        if (replacement >= (int) A_SIZE(hotkey_button_choices)) continue;

        LOG_WARN(mux_module, "Defaulting duplicate hotkey binding %d", binding);
        *field = hotkey_button_choices[replacement];
        used[group] |= BIT(replacement);
    }
}

static struct session_settings_t tier_base(const int with_core, const int with_directory) {
    struct session_settings_t base = default_settings();
    if (with_core) apply_ini_to(core_ini_path, &base);
    if (with_directory) apply_ini_to(directory_ini_path, &base);

    return base;
}

static int
write_ini_delta(const char *path, const struct session_settings_t *values, const struct session_settings_t *base) {
    if (memcmp(values, base, sizeof(*values)) == 0) {
        if (unlink(path) == 0 || errno == ENOENT) return 1;
        LOG_ERROR(mux_module, "Could not remove redundant settings '%s': %s", path, strerror(errno));
        return 0;
    }

    mini_t *ini = mini_create(path);
    if (!ini) {
        LOG_ERROR(mux_module, "Could not create settings document: %s", path);
        return 0;
    }

    for (size_t i = 0; i < sizeof(setting_descriptors) / sizeof(setting_descriptors[0]); i++) {
        const struct setting_descriptor *descriptor = &setting_descriptors[i];
        const int value = *setting_field_const(values, descriptor);
        if (value != *setting_field_const(base, descriptor)) mini_set_int(ini, "settings", descriptor->key, value);
    }

    if (values->colour_filter != base->colour_filter)
        mini_set_string(ini, "settings", "colour_filter_name", colour_filter_preset_key(values->colour_filter));
    if (values->colour_shader != base->colour_shader)
        mini_set_string(ini, "settings", "colour_shader_name", colour_shader_key(values->colour_shader));
    if (values->overlay_image != base->overlay_image)
        mini_set_string(ini, "settings", "overlay_image_name", overlay_library_key(values->overlay_image));
    if (shader_params_differ(values, base)) write_shader_params(ini, values);

    for (int i = 0; i < MUX_INPUT_PORT_COUNT; i++) {
        char key[32];

        if (values->port_assignment[i] != base->port_assignment[i]) {
            snprintf(key, sizeof(key), "port%d_assignment", i);
            mini_set_int(ini, "settings", key, values->port_assignment[i]);
        }

        if (strcmp(values->port_device_key[i], base->port_device_key[i]) != 0) {
            snprintf(key, sizeof(key), "port%d_device_key", i);
            mini_set_string(ini, "settings", key, values->port_device_key[i]);
        }

        if (values->port_device_id[i] != base->port_device_id[i]) {
            snprintf(key, sizeof(key), "port%d_device_id", i);
            mini_set_int(ini, "settings", key, values->port_device_id[i]);
        }

        if (values->port_role[i] != base->port_role[i]) {
            snprintf(key, sizeof(key), "port%d_role", i);
            mini_set_int(ini, "settings", key, values->port_role[i]);
        }

        if (values->port_deck[i] != base->port_deck[i]) {
            snprintf(key, sizeof(key), "port%d_deck", i);
            mini_set_int(ini, "settings", key, values->port_deck[i]);
        }

        if (values->port_stick_forced[i] != base->port_stick_forced[i]) {
            snprintf(key, sizeof(key), "port%d_stick_forced", i);
            mini_set_int(ini, "settings", key, values->port_stick_forced[i]);
        }

        for (int s = 0; s < PORT_SOURCE_COUNT; s++) {
            if (values->port_source_target[i][s] != base->port_source_target[i][s]) {
                snprintf(key, sizeof(key), "port%d_src_%d", i, s);
                mini_set_int(ini, "settings", key, values->port_source_target[i][s]);
            }

            if (values->port_source_turbo[i][s] != base->port_source_turbo[i][s]) {
                snprintf(key, sizeof(key), "port%d_srcms_%d", i, s);
                mini_set_int(ini, "settings", key, values->port_source_turbo[i][s]);
            }

            if (values->port_source_macro[i][s] != base->port_source_macro[i][s]) {
                snprintf(key, sizeof(key), "port%d_macro_%d", i, s);
                mini_set_int(ini, "settings", key, values->port_source_macro[i][s]);
            }
        }
    }

    const int saved = mini_save(ini, 0) == MINI_OK;
    mini_free(ini);
    if (!saved) LOG_ERROR(mux_module, "Could not safely write settings: %s", path);
    return saved;
}

static void apply_session_changes(struct session_settings_t *layer) {
    const struct session_settings_t *now = &session_settings;
    const struct session_settings_t *was = &baseline_settings;

    for (size_t i = 0; i < sizeof(setting_descriptors) / sizeof(setting_descriptors[0]); i++) {
        const struct setting_descriptor *descriptor = &setting_descriptors[i];
        const int value = *setting_field_const(now, descriptor);
        if (value != *setting_field_const(was, descriptor)) *setting_field(layer, descriptor) = value;
    }

    if (now->colour_filter != was->colour_filter) layer->colour_filter = now->colour_filter;
    if (now->colour_shader != was->colour_shader) layer->colour_shader = now->colour_shader;
    if (now->overlay_image != was->overlay_image) layer->overlay_image = now->overlay_image;
    if (shader_params_differ(now, was)) {
        memcpy(layer->shader_params_for, now->shader_params_for, sizeof(layer->shader_params_for));
        memcpy(layer->shader_params, now->shader_params, sizeof(layer->shader_params));
        layer->shader_param_count = now->shader_param_count;
    }

    for (int i = 0; i < MUX_INPUT_PORT_COUNT; i++) {
        if (now->port_assignment[i] != was->port_assignment[i]) layer->port_assignment[i] = now->port_assignment[i];
        if (strcmp(now->port_device_key[i], was->port_device_key[i]) != 0)
            memcpy(layer->port_device_key[i], now->port_device_key[i], sizeof(layer->port_device_key[i]));
        if (now->port_device_id[i] != was->port_device_id[i]) layer->port_device_id[i] = now->port_device_id[i];
        if (now->port_role[i] != was->port_role[i]) layer->port_role[i] = now->port_role[i];
        if (now->port_deck[i] != was->port_deck[i]) layer->port_deck[i] = now->port_deck[i];
        if (now->port_stick_forced[i] != was->port_stick_forced[i])
            layer->port_stick_forced[i] = now->port_stick_forced[i];

        for (int s = 0; s < PORT_SOURCE_COUNT; s++) {
            if (now->port_source_target[i][s] != was->port_source_target[i][s])
                layer->port_source_target[i][s] = now->port_source_target[i][s];
            if (now->port_source_turbo[i][s] != was->port_source_turbo[i][s])
                layer->port_source_turbo[i][s] = now->port_source_turbo[i][s];
            if (now->port_source_macro[i][s] != was->port_source_macro[i][s])
                layer->port_source_macro[i][s] = now->port_source_macro[i][s];
        }
    }
}

void session_settings_init(const char *core_path_arg, const char *content_path) {
    colour_init();

    char core_name[MAX_BUFFER_SIZE];
    const int core_named = core_get_name(core_path_arg, core_name, sizeof(core_name));

    // The starting control map belongs to the core, so it has to be chosen before the defaults
    // are taken rather than corrected afterwards
    const int *core_map = core_named ? coredef_source_target(core_name) : NULL;
    active_source_target = core_map ? core_map : default_source_target;

    session_settings = default_settings();
    active_user_profile_path[0] = '\0';
    settings_core_name[0] = '\0';
    settings_content_name[0] = '\0';
    settings_content_stem[0] = '\0';

    if (!core_named
        || !str_format_checked(core_ini_path, sizeof(core_ini_path), "%s/core/%s.ini", RETRO_SET_PATH, core_name)) {
        LOG_ERROR(mux_module, "Settings core path is too long");
        baseline_settings = session_settings;
        return;
    }
    snprintf(settings_core_name, sizeof(settings_core_name), "%s", core_name);
    create_directories(core_ini_path, 1);

    char rel_dir[MAX_BUFFER_SIZE];
    if (!core_content_rel_dir(content_path, rel_dir, sizeof(rel_dir))) {
        LOG_ERROR(mux_module, "Settings directory path is too long");
        baseline_settings = session_settings;
        return;
    }

    const char *content_base = strrchr(content_path, '/');
    content_base = content_base ? content_base + 1 : content_path;
    snprintf(settings_content_name, sizeof(settings_content_name), "%s", content_base);

    char content_stem[MAX_BUFFER_SIZE];
    if (!str_copy_checked(content_stem, sizeof(content_stem), content_base)) {
        LOG_ERROR(mux_module, "Settings content name is too long");
        baseline_settings = session_settings;
        return;
    }
    char *content_dot = strrchr(content_stem, '.');
    if (content_dot) *content_dot = '\0';
    snprintf(settings_content_stem, sizeof(settings_content_stem), "%s", content_stem);

    if (*rel_dir) {
        if (!str_format_checked(
                content_ini_path, sizeof(content_ini_path), "%s/content/%s/%s.ini", RETRO_SET_PATH, rel_dir,
                content_stem
            )
            || !str_format_checked(
                directory_ini_path, sizeof(directory_ini_path), "%s/directory/%s/directory.ini", RETRO_SET_PATH, rel_dir
            )) {
            LOG_ERROR(mux_module, "Settings hierarchy path is too long");
            baseline_settings = session_settings;
            return;
        }
    } else {
        if (!str_format_checked(
                content_ini_path, sizeof(content_ini_path), "%s/content/%s.ini", RETRO_SET_PATH, content_stem
            )
            || !str_format_checked(
                directory_ini_path, sizeof(directory_ini_path), "%s/directory/directory.ini", RETRO_SET_PATH
            )) {
            LOG_ERROR(mux_module, "Settings hierarchy path is too long");
            baseline_settings = session_settings;
            return;
        }
    }
    create_directories(content_ini_path, 1);
    create_directories(directory_ini_path, 1);

    apply_ini(core_ini_path);
    apply_ini(directory_ini_path);
    apply_ini(content_ini_path);
    normalise_hotkey_buttons();

    session_settings_apply_fps_mode();

    baseline_settings = session_settings;
}

void session_settings_apply_button_layout(void) {
    board_layout_ready = button_layout_build(active_source_target, board_source_target);
    if (!board_layout_ready) return;

    struct session_settings_t saved = tier_base(1, 1);
    apply_ini_to(content_ini_path, &saved);

    memcpy(session_settings.port_source_target, saved.port_source_target, sizeof(session_settings.port_source_target));
    memcpy(
        baseline_settings.port_source_target, saved.port_source_target, sizeof(baseline_settings.port_source_target)
    );
    memcpy(session_settings.port_device_id, saved.port_device_id, sizeof(session_settings.port_device_id));
    memcpy(baseline_settings.port_device_id, saved.port_device_id, sizeof(baseline_settings.port_device_id));
    input_bridge_apply_controller_ports();
}

static int write_settings_snapshot(const char *path, const struct session_settings_t *settings) {
    mini_t *ini = mini_create(path);
    if (!ini) return 0;

    mini_set_int(ini, "snapshot", "version", 1);
    for (size_t i = 0; i < sizeof(setting_descriptors) / sizeof(setting_descriptors[0]); i++) {
        const struct setting_descriptor *descriptor = &setting_descriptors[i];
        mini_set_int(ini, "settings", descriptor->key, *setting_field_const(settings, descriptor));
    }

    const int saved = mini_save(ini, 0) == MINI_OK;
    mini_free(ini);
    return saved;
}

static int read_settings_snapshot(const char *path, struct session_settings_t *settings) {
    mini_t *ini = safe_ini_load(path, settings_file_limit);
    if (!ini) return 0;

    long long version = 0;
    const int valid = safe_ini_get_int(ini, "snapshot", "version", &version) == safe_ini_value_valid && version == 1;
    if (valid) {
        const struct session_settings_t fallback = default_settings();
        apply_scalar_settings_to(ini, settings, &fallback, 1, path);
        restrict_settings(settings);
    }
    mini_free(ini);
    return valid;
}

static int write_launch_marker(const int vulkan) {
    mini_t *ini = mini_create(launch_marker_path);
    if (!ini) return 0;
    mini_set_int(ini, "launch", "version", 1);
    mini_set_int(ini, "launch", "vulkan", vulkan);
    const int saved = mini_save(ini, 0) == MINI_OK;
    mini_free(ini);
    return saved;
}

static int launch_marker_used_vulkan(void) {
    mini_t *ini = mini_load(launch_marker_path);
    if (!ini) return 0;
    const int used = mini_get_int(ini, "launch", "vulkan", 0) == 1;
    mini_free(ini);
    return used;
}

void session_settings_launch_begin(void) {
    launch_recovered = 0;
    launch_marker_path[0] = '\0';
    last_good_path[0] = '\0';

    if (!content_ini_path[0]
        || !str_format_checked(launch_marker_path, sizeof(launch_marker_path), "%s.launching", content_ini_path)
        || !str_format_checked(last_good_path, sizeof(last_good_path), "%s.known_good", content_ini_path))
        return;

    if (access(launch_marker_path, F_OK) == 0) {
        struct session_settings_t recovered = session_settings;
        if (read_settings_snapshot(last_good_path, &recovered)) {
            session_settings = recovered;
            session_settings_save_content();
            launch_recovered = 1;
            LOG_WARN(mux_module, "Recovered the last working settings after an incomplete launch");
        }
        if (launch_marker_used_vulkan() && session_settings.game_renderer == game_renderer_hardware) {
            session_settings.game_renderer = game_renderer_opengl;
            session_settings_save_content();
            launch_recovered = 1;
            LOG_WARN(mux_module, "Vulkan did not reach gameplay last time, so this content now uses OpenGL");
        }
    }

    if (!write_launch_marker(0)) LOG_WARN(mux_module, "Could not arm settings launch recovery");
}

void session_settings_launch_vulkan(void) {
    if (launch_marker_path[0] && access(launch_marker_path, F_OK) == 0) write_launch_marker(1);
}

void session_settings_launch_ready(void) {
    if (!launch_marker_path[0] || !last_good_path[0]) return;

    if (!write_settings_snapshot(last_good_path, &session_settings))
        LOG_WARN(mux_module, "Could not update the last working settings");

    if (unlink(launch_marker_path) != 0 && errno != ENOENT)
        LOG_WARN(mux_module, "Could not clear settings launch recovery");
}

int session_settings_launch_recovered(void) {
    return launch_recovered;
}

void session_settings_cycle_scaling(const int direction) {
    session_settings.scaling_mode = (session_settings.scaling_mode + direction + video_scale_count) % video_scale_count;

    video_bridge_apply_scaling();
}

void session_settings_cycle_rotate(const int direction) {
    session_settings.rotate = (session_settings.rotate + direction + video_rotate_count) % video_rotate_count;
    video_bridge_apply_scaling();
}

void session_settings_cycle_mirrored(const int direction) {
    (void) direction;
    session_settings.mirrored = !session_settings.mirrored;
}

void session_settings_cycle_aspect_ratio(const int direction) {
    session_settings.aspect_ratio =
        (session_settings.aspect_ratio + direction + aspect_ratio_count) % aspect_ratio_count;
    video_bridge_apply_scaling();
}

void session_settings_cycle_integer_scale(const int direction) {
    session_settings.integer_scale =
        (session_settings.integer_scale + direction + integer_scale_count) % integer_scale_count;

    video_bridge_apply_scaling();
}

void session_settings_cycle_filter(const int direction) {
    do {
        session_settings.texture_filter =
            (session_settings.texture_filter + direction + texture_filter_count) % texture_filter_count;
    } while (!texture_filter_allowed(session_settings.texture_filter));
    video_bridge_apply_filter();
}

void session_settings_cycle_audio_filter(const int direction) {
    session_settings.audio_filter =
        (session_settings.audio_filter + direction + audio_filter_count) % audio_filter_count;
    LOG_INFO(
        mux_module, "Audio Filter changed to %s", session_settings_audio_filter_name(session_settings.audio_filter)
    );
    audio_bridge_apply_filter();
}

void session_settings_cycle_rumble(const int direction) {
    (void) direction;
    session_settings.rumble_enabled = !session_settings.rumble_enabled;
    rumble_bridge_refresh();
}

void session_settings_cycle_volume(const int direction) {
    session_settings.volume += direction * 10;
    if (session_settings.volume < 0) session_settings.volume = 0;
    if (session_settings.volume > SESSION_VOLUME_MAX) session_settings.volume = SESSION_VOLUME_MAX;
}

void session_settings_apply_fps_mode(void) {
    pause_menu_set_fps_visible(session_settings.show_fps != show_fps_off);
    perf_set_hud_active(session_settings.show_fps == show_fps_detailed);
    pause_menu_set_fps_text("");
}

void session_settings_cycle_fps(const int direction) {
    const int step = direction ? direction : 1;
    session_settings.show_fps = (session_settings.show_fps + step + show_fps_count) % show_fps_count;
    session_settings_apply_fps_mode();
}

void session_settings_cycle_show_playtime(const int direction) {
    (void) direction;
    session_settings.show_playtime = !session_settings.show_playtime;
}

void session_settings_cycle_idle_in_game(const int direction) {
    (void) direction;
    session_settings.idle_in_game = !session_settings.idle_in_game;
}

void session_settings_cycle_content_precache(const int direction) {
    session_settings.content_precache =
        (session_settings.content_precache + direction + content_precache_count) % content_precache_count;
}

void session_settings_cycle_startup_advance(const int direction) {
    const int steps = STARTUP_ADVANCE_MAX / STARTUP_ADVANCE_STEP + 1;
    const int step = (session_settings.startup_advance / STARTUP_ADVANCE_STEP + direction + steps) % steps;
    session_settings.startup_advance = step * STARTUP_ADVANCE_STEP;
}

void session_settings_cycle_border(const int direction) {
    do {
        session_settings.border_colour =
            (session_settings.border_colour + direction + border_colour_count) % border_colour_count;
    } while (!border_allowed(session_settings.border_colour));
}

void session_settings_cycle_sample_rate(const int direction) {
    int idx = 0;
    for (int i = 0; i < SAMPLE_RATE_CHOICE_COUNT; i++) {
        if (sample_rate_choices[i] == session_settings.sample_rate) {
            idx = i;
            break;
        }
    }

    idx = (idx + direction + SAMPLE_RATE_CHOICE_COUNT) % SAMPLE_RATE_CHOICE_COUNT;
    session_settings.sample_rate = sample_rate_choices[idx];

    LOG_INFO(mux_module, "Sample Rate changed to %s", session_settings_sample_rate_name(session_settings.sample_rate));
    audio_bridge_apply_sample_rate();
}

void session_settings_cycle_audio_period(const int direction) {
    int idx = 0;
    for (int i = 0; i < AUDIO_PERIOD_CHOICE_COUNT; i++) {
        if (audio_period_choices[i] == session_settings.audio_period_frames) {
            idx = i;
            break;
        }
    }

    idx = (idx + direction + AUDIO_PERIOD_CHOICE_COUNT) % AUDIO_PERIOD_CHOICE_COUNT;
    session_settings.audio_period_frames = audio_period_choices[idx];
    audio_bridge_reset_period_floor();

    LOG_INFO(mux_module, "Audio Period changed to %d frames", session_settings.audio_period_frames);
    audio_bridge_apply_sample_rate();
}

void session_settings_cycle_speed_limiter(const int direction) {
    (void) direction;
    session_settings.speed_limiter = !session_settings.speed_limiter;
    LOG_INFO(
        mux_module, "Speed Limiter changed to %s", session_settings_speed_limiter_name(session_settings.speed_limiter)
    );
}

void session_settings_cycle_audio_rate_control(const int direction) {
    int idx = 0;
    for (int i = 0; i < AUDIO_RATE_CONTROL_CHOICE_COUNT; i++) {
        if (audio_rate_control_choices[i] == session_settings.audio_rate_control) {
            idx = i;
            break;
        }
    }

    idx = (idx + direction + AUDIO_RATE_CONTROL_CHOICE_COUNT) % AUDIO_RATE_CONTROL_CHOICE_COUNT;
    session_settings.audio_rate_control = audio_rate_control_choices[idx];

    LOG_INFO(
        mux_module, "Audio Rate Control changed to %s",
        session_settings_audio_rate_control_name(session_settings.audio_rate_control)
    );
}

void session_settings_cycle_game_renderer(const int direction) {
    session_settings.game_renderer =
        (session_settings.game_renderer + direction + game_renderer_count) % game_renderer_count;

    LOG_INFO(
        mux_module, "Game Renderer changed to %s", session_settings_game_renderer_name(session_settings.game_renderer)
    );
}

void session_settings_cycle_fps_limit(const int direction) {
    session_settings.fps_limit = (session_settings.fps_limit + direction + fps_limit_count) % fps_limit_count;
    LOG_INFO(mux_module, "FPS Limit changed to %s", session_settings_fps_limit_name(session_settings.fps_limit));
    video_bridge_apply_fps_limit();
}

void session_settings_cycle_header_visibility(const int direction) {
    session_settings.header_visibility =
        (session_settings.header_visibility + direction + header_visibility_count) % header_visibility_count;
}

void session_settings_cycle_ff_speed(const int direction) {
    session_settings.ff_speed = (session_settings.ff_speed + direction + ff_speed_count) % ff_speed_count;
}

void session_settings_cycle_slowmo_speed(const int direction) {
    session_settings.slowmo_speed =
        (session_settings.slowmo_speed + direction + slowmo_speed_count) % slowmo_speed_count;
}

void session_settings_cycle_speed_persistence(const int direction) {
    (void) direction;
    session_settings.speed_persistence = !session_settings.speed_persistence;
}

const char *session_settings_hotkey_mode_name(const int mode) {
    switch (mode) {
        case hotkey_activation_press:
            return lang.generic.press;
        case hotkey_activation_hold:
            return lang.generic.hold;
        default:
            return lang.generic.disabled;
    }
}

static int *hotkey_button_field_in(struct session_settings_t *settings, const enum hotkey_binding binding) {
    if (!settings) return NULL;

    switch (binding) {
        case hotkey_binding_fast_forward:
            return &settings->hotkey_ff_button;
        case hotkey_binding_slow_motion:
            return &settings->hotkey_slowmo_button;
        case hotkey_binding_pause:
            return &settings->hotkey_pause_button;
        case hotkey_binding_quicksave:
            return &settings->hotkey_quicksave_button;
        case hotkey_binding_quickload:
            return &settings->hotkey_quickload_button;
        case hotkey_binding_toggle_fps:
            return &settings->hotkey_toggle_fps_button;
        case hotkey_binding_toggle_header:
            return &settings->hotkey_header_toggle_button;
        case hotkey_binding_quit:
            return &settings->hotkey_quit_button;
        case hotkey_binding_manual:
            return &settings->hotkey_manual_button;
        default:
            return NULL;
    }
}

static int *hotkey_button_field(const enum hotkey_binding binding) {
    return hotkey_button_field_in(&session_settings, binding);
}

int session_settings_hotkey_button(const enum hotkey_binding binding) {
    const int *field = hotkey_button_field(binding);
    return field ? *field : mux_input_count;
}

int session_settings_hotkey_direct(const enum hotkey_binding binding) {
    if (binding < 0 || binding >= hotkey_binding_count) return 0;
    return (session_settings.hotkey_direct_mask & BIT(binding)) != 0;
}

const char *session_settings_hotkey_button_name(const enum hotkey_binding binding) {
    const int button = session_settings_hotkey_button(binding);
    if (button == HOTKEY_UNBOUND) return lang.muxretro.settings_screen.unbound;
    return mux_input_label((mux_input_type) button);
}

void session_settings_hotkey_combo_name(const enum hotkey_binding binding, char *buf, const size_t len) {
    if (!buf || !len) return;
    if (session_settings_hotkey_button(binding) == HOTKEY_UNBOUND) {
        snprintf(buf, len, "%s", lang.muxretro.settings_screen.unbound);
        return;
    }
    if (session_settings_hotkey_direct(binding)) {
        snprintf(
            buf, len, "%s %s", lang.muxretro.information_screen.direct, session_settings_hotkey_button_name(binding)
        );
    } else {
        snprintf(buf, len, "M+%s", session_settings_hotkey_button_name(binding));
    }
}

static int hotkey_button_available(const int button) {
    if (button == mux_input_c || button == mux_input_z) return mux_input_board_has((mux_input_type) button);
    if (button == mux_input_l3 || (button >= mux_input_ls_up && button <= mux_input_ls_right))
        return device.board.has_stick >= 1;
    if (button == mux_input_r3 || (button >= mux_input_rs_up && button <= mux_input_rs_right))
        return device.board.has_stick >= 2;
    return 1;
}

int session_settings_hotkey_choice_count(void) {
    int count = 0;
    for (size_t index = 0; index < A_SIZE(hotkey_button_choices); index++)
        if (hotkey_button_available(hotkey_button_choices[index])) count++;
    return count;
}

int session_settings_hotkey_choice(const int index) {
    int seen = 0;
    for (size_t choice = 0; choice < A_SIZE(hotkey_button_choices); choice++) {
        if (!hotkey_button_available(hotkey_button_choices[choice])) continue;
        if (seen++ == index) return hotkey_button_choices[choice];
    }
    return HOTKEY_UNBOUND;
}

int session_settings_set_hotkey_button(const enum hotkey_binding binding, const int button) {
    int *field = hotkey_button_field(binding);
    if (!field) return -1;

    int displaced = -1;
    if (button != HOTKEY_UNBOUND) {
        for (int other = 0; other < hotkey_binding_count; other++) {
            if (other == binding) continue;
            int *other_field = hotkey_button_field((enum hotkey_binding) other);
            if (other_field && *other_field == button
                && session_settings_hotkey_direct((enum hotkey_binding) other)
                       == session_settings_hotkey_direct(binding)) {
                *other_field = HOTKEY_UNBOUND;
                displaced = other;
                break;
            }
        }
    }

    *field = button;
    return displaced;
}

int session_settings_set_hotkey_direct(const enum hotkey_binding binding, const int direct) {
    if (binding < 0 || binding >= hotkey_binding_count) return -1;

    if (direct)
        session_settings.hotkey_direct_mask |= BIT(binding);
    else
        session_settings.hotkey_direct_mask &= ~BIT(binding);

    const int button = session_settings_hotkey_button(binding);
    if (button == HOTKEY_UNBOUND) return -1;

    for (int other = 0; other < hotkey_binding_count; other++) {
        if (other == binding || session_settings_hotkey_direct((enum hotkey_binding) other) != (direct != 0)) continue;
        int *other_field = hotkey_button_field((enum hotkey_binding) other);
        if (other_field && *other_field == button) {
            *other_field = HOTKEY_UNBOUND;
            return other;
        }
    }
    return -1;
}

void session_settings_reset_hotkey_buttons(void) {
    session_settings.hotkey_direct_mask = defaults.hotkey_direct_mask;
    session_settings.hotkey_ff_button = defaults.hotkey_ff_button;
    session_settings.hotkey_slowmo_button = defaults.hotkey_slowmo_button;
    session_settings.hotkey_pause_button = defaults.hotkey_pause_button;
    session_settings.hotkey_quicksave_button = defaults.hotkey_quicksave_button;
    session_settings.hotkey_quickload_button = defaults.hotkey_quickload_button;
    session_settings.hotkey_toggle_fps_button = defaults.hotkey_toggle_fps_button;
    session_settings.hotkey_header_toggle_button = defaults.hotkey_header_toggle_button;
    session_settings.hotkey_quit_button = defaults.hotkey_quit_button;
    session_settings.hotkey_manual_button = defaults.hotkey_manual_button;
}

void session_settings_cycle_hotkey_ff_enabled(const int direction) {
    session_settings.hotkey_ff_enabled =
        (session_settings.hotkey_ff_enabled + (direction < 0 ? -1 : 1) + hotkey_activation_count)
        % hotkey_activation_count;
}

void session_settings_cycle_hotkey_ff_audio_enabled(const int direction) {
    (void) direction;
    session_settings.hotkey_ff_audio_enabled = !session_settings.hotkey_ff_audio_enabled;
}

void session_settings_cycle_hotkey_ff_glyph_enabled(const int direction) {
    (void) direction;
    session_settings.hotkey_ff_glyph_enabled = !session_settings.hotkey_ff_glyph_enabled;
}

void session_settings_cycle_hotkey_slowmo_enabled(const int direction) {
    session_settings.hotkey_slowmo_enabled =
        (session_settings.hotkey_slowmo_enabled + (direction < 0 ? -1 : 1) + hotkey_activation_count)
        % hotkey_activation_count;
}

void session_settings_cycle_hotkey_slowmo_audio_enabled(const int direction) {
    (void) direction;
    session_settings.hotkey_slowmo_audio_enabled = !session_settings.hotkey_slowmo_audio_enabled;
}

void session_settings_cycle_hotkey_slowmo_glyph_enabled(const int direction) {
    (void) direction;
    session_settings.hotkey_slowmo_glyph_enabled = !session_settings.hotkey_slowmo_glyph_enabled;
}

void session_settings_cycle_hotkey_pause_enabled(const int direction) {
    (void) direction;
    session_settings.hotkey_pause_enabled = !session_settings.hotkey_pause_enabled;
}

void session_settings_cycle_hotkey_pause_glyph_enabled(const int direction) {
    (void) direction;
    session_settings.hotkey_pause_glyph_enabled = !session_settings.hotkey_pause_glyph_enabled;
}

void session_settings_cycle_hotkey_quicksave_enabled(const int direction) {
    (void) direction;
    session_settings.hotkey_quicksave_enabled = !session_settings.hotkey_quicksave_enabled;
}

void session_settings_cycle_hotkey_quickload_enabled(const int direction) {
    (void) direction;
    session_settings.hotkey_quickload_enabled = !session_settings.hotkey_quickload_enabled;
}

void session_settings_cycle_hotkey_toggle_fps_enabled(const int direction) {
    (void) direction;
    session_settings.hotkey_toggle_fps_enabled = !session_settings.hotkey_toggle_fps_enabled;
}

void session_settings_cycle_hotkey_header_toggle_enabled(const int direction) {
    (void) direction;
    session_settings.hotkey_header_toggle_enabled = !session_settings.hotkey_header_toggle_enabled;
}

void session_settings_cycle_hotkey_quit_enabled(const int direction) {
    (void) direction;
    session_settings.hotkey_quit_enabled = !session_settings.hotkey_quit_enabled;
}

void session_settings_cycle_hotkey_manual_enabled(const int direction) {
    (void) direction;
    session_settings.hotkey_manual_enabled = !session_settings.hotkey_manual_enabled;
}

void session_settings_cycle_auto_save(const int direction) {
    session_settings.auto_save = (session_settings.auto_save + direction + auto_save_count) % auto_save_count;
}

void session_settings_cycle_sram_flush(const int direction) {
    int idx = 0;
    for (int i = 0; i < SRAM_FLUSH_CHOICE_COUNT; i++) {
        if (sram_flush_choices[i] == session_settings.sram_flush_seconds) {
            idx = i;
            break;
        }
    }

    idx = (idx + direction + SRAM_FLUSH_CHOICE_COUNT) % SRAM_FLUSH_CHOICE_COUNT;
    session_settings.sram_flush_seconds = sram_flush_choices[idx];
}

void session_settings_cycle_colour_brightness(const int direction) {
    session_settings.colour_brightness += direction * COLOUR_STEP;
    if (session_settings.colour_brightness < COLOUR_BRIGHTNESS_MIN)
        session_settings.colour_brightness = COLOUR_BRIGHTNESS_MIN;
    if (session_settings.colour_brightness > COLOUR_BRIGHTNESS_MAX)
        session_settings.colour_brightness = COLOUR_BRIGHTNESS_MAX;
    colour_refresh();
}

void session_settings_cycle_colour_contrast(const int direction) {
    session_settings.colour_contrast += direction * COLOUR_STEP;
    if (session_settings.colour_contrast < COLOUR_CONTRAST_MIN) session_settings.colour_contrast = COLOUR_CONTRAST_MIN;
    if (session_settings.colour_contrast > COLOUR_CONTRAST_MAX) session_settings.colour_contrast = COLOUR_CONTRAST_MAX;
    colour_refresh();
}

void session_settings_cycle_colour_saturation(const int direction) {
    session_settings.colour_saturation += direction * COLOUR_STEP;
    if (session_settings.colour_saturation < COLOUR_SATURATION_MIN)
        session_settings.colour_saturation = COLOUR_SATURATION_MIN;
    if (session_settings.colour_saturation > COLOUR_SATURATION_MAX)
        session_settings.colour_saturation = COLOUR_SATURATION_MAX;
    colour_refresh();
}

void session_settings_cycle_colour_hueshift(const int direction) {
    session_settings.colour_hueshift += direction * COLOUR_STEP;
    if (session_settings.colour_hueshift < COLOUR_HUESHIFT_MIN) session_settings.colour_hueshift = COLOUR_HUESHIFT_MAX;
    if (session_settings.colour_hueshift > COLOUR_HUESHIFT_MAX) session_settings.colour_hueshift = COLOUR_HUESHIFT_MIN;
    colour_refresh();
}

void session_settings_cycle_colour_gamma(const int direction) {
    session_settings.colour_gamma += direction * COLOUR_STEP;
    if (session_settings.colour_gamma < COLOUR_GAMMA_MIN) session_settings.colour_gamma = COLOUR_GAMMA_MIN;
    if (session_settings.colour_gamma > COLOUR_GAMMA_MAX) session_settings.colour_gamma = COLOUR_GAMMA_MAX;
    colour_refresh();
}

void session_settings_cycle_colour_filter(const int direction) {
    const int count = colour_filter_preset_count();
    session_settings.colour_filter = (session_settings.colour_filter + direction + count) % count;
    colour_refresh();
}

void session_settings_set_colour_filter(const int index) {
    if (index < 0 || index >= colour_filter_preset_count()) return;
    session_settings.colour_filter = index;
    colour_refresh();
}

void session_settings_set_colour_shader(const int index) {
    if (index < 0 || index >= colour_shader_count()) return;
    if (index != session_settings.colour_shader) {
        memset(session_settings.shader_params_for, 0, sizeof(session_settings.shader_params_for));
        memset(session_settings.shader_params, 0, sizeof(session_settings.shader_params));
        session_settings.shader_param_count = 0;
    }
    session_settings.colour_shader = index;
}

void session_settings_reload_colour_presets(void) {
    char active_filter[64];
    char active_shader[64];
    char baseline_filter[64];
    char baseline_shader[64];
    snprintf(active_filter, sizeof(active_filter), "%s", colour_filter_preset_key(session_settings.colour_filter));
    snprintf(active_shader, sizeof(active_shader), "%s", colour_shader_key(session_settings.colour_shader));
    snprintf(baseline_filter, sizeof(baseline_filter), "%s", colour_filter_preset_key(baseline_settings.colour_filter));
    snprintf(baseline_shader, sizeof(baseline_shader), "%s", colour_shader_key(baseline_settings.colour_shader));

    colour_init();

    int index = colour_filter_preset_index(active_filter);
    session_settings.colour_filter = index >= 0 ? index : defaults.colour_filter;
    index = colour_shader_index(active_shader);
    session_settings.colour_shader = index >= 0 ? index : defaults.colour_shader;
    index = colour_filter_preset_index(baseline_filter);
    baseline_settings.colour_filter = index >= 0 ? index : defaults.colour_filter;
    index = colour_shader_index(baseline_shader);
    baseline_settings.colour_shader = index >= 0 ? index : defaults.colour_shader;
    colour_refresh();
}

void session_settings_cycle_overlay_source(const int direction) {
    session_settings.overlay_source =
        (session_settings.overlay_source + direction + overlay_source_count) % overlay_source_count;
    overlay_bridge_apply();
}

static void step_clamped(int *value, const int direction, const int step, const int low, const int high) {
    *value += direction * step;
    if (*value < low) *value = low;
    if (*value > high) *value = high;
}

void session_settings_cycle_overlay_pattern(const int direction) {
    const int count = overlay_pattern_count();
    session_settings.overlay_pattern = (session_settings.overlay_pattern + direction + count) % count;
    overlay_bridge_apply();
}

void session_settings_set_overlay_image(const int index) {
    if (index < 0 || index >= overlay_library_count()) return;

    session_settings.overlay_image = index;
    overlay_bridge_apply();
}

void session_settings_cycle_overlay_offset_x(const int direction) {
    const int max = device.mux.width / 2;
    step_clamped(&session_settings.overlay_offset_x, direction, OVERLAY_OFFSET_STEP, -max, max);
    overlay_bridge_apply();
}

void session_settings_cycle_overlay_offset_y(const int direction) {
    const int max = device.mux.height / 2;
    step_clamped(&session_settings.overlay_offset_y, direction, OVERLAY_OFFSET_STEP, -max, max);
    overlay_bridge_apply();
}

void session_settings_cycle_overlay_stretch_x(const int direction) {
    const int max = device.mux.width / 2;
    step_clamped(&session_settings.overlay_stretch_x, direction, OVERLAY_STRETCH_STEP, -max, max);
    overlay_bridge_apply();
}

void session_settings_cycle_overlay_stretch_y(const int direction) {
    const int max = device.mux.height / 2;
    step_clamped(&session_settings.overlay_stretch_y, direction, OVERLAY_STRETCH_STEP, -max, max);
    overlay_bridge_apply();
}

void session_settings_cycle_overlay_zoom(const int direction) {
    step_clamped(&session_settings.overlay_zoom, direction, OVERLAY_ZOOM_STEP, OVERLAY_ZOOM_MIN, OVERLAY_ZOOM_MAX);
    overlay_bridge_apply();
}

void session_settings_cycle_overlay_crop_top(const int direction) {
    step_clamped(&session_settings.overlay_crop_top, direction, OVERLAY_CROP_STEP, 0, OVERLAY_CROP_MAX);
    overlay_bridge_apply();
}

void session_settings_cycle_overlay_crop_bottom(const int direction) {
    step_clamped(&session_settings.overlay_crop_bottom, direction, OVERLAY_CROP_STEP, 0, OVERLAY_CROP_MAX);
    overlay_bridge_apply();
}

void session_settings_cycle_overlay_crop_left(const int direction) {
    step_clamped(&session_settings.overlay_crop_left, direction, OVERLAY_CROP_STEP, 0, OVERLAY_CROP_MAX);
    overlay_bridge_apply();
}

void session_settings_cycle_overlay_crop_right(const int direction) {
    step_clamped(&session_settings.overlay_crop_right, direction, OVERLAY_CROP_STEP, 0, OVERLAY_CROP_MAX);
    overlay_bridge_apply();
}

void session_settings_cycle_overlay_centre_crop(const int direction) {
    (void) direction;
    session_settings.overlay_centre_crop = !session_settings.overlay_centre_crop;
    overlay_bridge_apply();
}

void session_settings_clear_vignette(void) {
    session_settings.vignette_shape = vignette_shape_off;
}

void session_settings_clear_overlay(void) {
    session_settings.overlay_source = overlay_source_off;
    overlay_bridge_apply();
}

void session_settings_reset_overlay(void) {
    session_settings.overlay_offset_x = 0;
    session_settings.overlay_offset_y = 0;
    session_settings.overlay_stretch_x = 0;
    session_settings.overlay_stretch_y = 0;
    session_settings.overlay_zoom = 100;
    session_settings.overlay_crop_top = 0;
    session_settings.overlay_crop_bottom = 0;
    session_settings.overlay_crop_left = 0;
    session_settings.overlay_crop_right = 0;
    session_settings.overlay_centre_crop = 1;
    overlay_bridge_apply();
}

const char *session_settings_vignette_shape_name(const int value) {
    switch (value) {
        case vignette_shape_round:
            return lang.muxretro.vignette_screen.shape_round;
        case vignette_shape_square:
            return lang.muxretro.vignette_screen.shape_square;
        case vignette_shape_squircle:
            return lang.muxretro.vignette_screen.shape_squircle;
        case vignette_shape_flower:
            return lang.muxretro.vignette_screen.shape_flower;
        case vignette_shape_triangle:
            return lang.muxretro.vignette_screen.shape_triangle;
        default:
            return lang.generic.disabled;
    }
}

const char *session_settings_vignette_scaling_name(const int value) {
    return value == vignette_scale_aspect ? lang.muxretro.vignette_screen.scaling_aspect
                                          : lang.muxretro.vignette_screen.scaling_frame;
}

const char *session_settings_vignette_colour_name(const int value) {
    return value == vignette_colour_white ? lang.muxretro.vignette_screen.colour_white
                                          : lang.muxretro.vignette_screen.colour_black;
}

const char *session_settings_vignette_size_name(const int value) {
    static char buf[16];
    snprintf(buf, sizeof(buf), "%d%%", value);
    return buf;
}

const char *session_settings_vignette_offset_name(const int value) {
    static char buf[16];
    snprintf(buf, sizeof(buf), "%+d%%", value);
    return buf;
}

const char *session_settings_vignette_percent_name(const int value) {
    static char buf[16];
    snprintf(buf, sizeof(buf), "%d%%", value);
    return buf;
}

int session_settings_vignette_active(void) {
    return session_settings.vignette_shape != vignette_shape_off && session_settings.vignette_strength > 0;
}

void session_settings_cycle_vignette_shape(const int direction) {
    int current = session_settings.vignette_shape;
    if (current >= vignette_shape_cycle_count) current = vignette_shape_round;

    session_settings.vignette_shape = (current + direction + vignette_shape_cycle_count) % vignette_shape_cycle_count;
}

void session_settings_cycle_vignette_scaling(const int direction) {
    session_settings.vignette_scaling =
        (session_settings.vignette_scaling + direction + vignette_scale_count) % vignette_scale_count;
}

void session_settings_cycle_vignette_width(const int direction) {
    step_clamped(&session_settings.vignette_width, direction, 5, VIGNETTE_SIZE_MIN, VIGNETTE_SIZE_MAX);
}

void session_settings_cycle_vignette_height(const int direction) {
    step_clamped(&session_settings.vignette_height, direction, 5, VIGNETTE_SIZE_MIN, VIGNETTE_SIZE_MAX);
}

void session_settings_cycle_vignette_offset_x(const int direction) {
    step_clamped(&session_settings.vignette_offset_x, direction, 1, VIGNETTE_OFFSET_MIN, VIGNETTE_OFFSET_MAX);
}

void session_settings_cycle_vignette_offset_y(const int direction) {
    step_clamped(&session_settings.vignette_offset_y, direction, 1, VIGNETTE_OFFSET_MIN, VIGNETTE_OFFSET_MAX);
}

void session_settings_cycle_vignette_softness(const int direction) {
    step_clamped(&session_settings.vignette_softness, direction, 5, 0, 100);
}

void session_settings_cycle_vignette_strength(const int direction) {
    step_clamped(&session_settings.vignette_strength, direction, 5, 0, 100);
}

void session_settings_cycle_vignette_colour(const int direction) {
    (void) direction;
    session_settings.vignette_colour =
        session_settings.vignette_colour == vignette_colour_white ? vignette_colour_black : vignette_colour_white;
}

void session_settings_cycle_overlay_opacity(const int direction) {
    session_settings.overlay_opacity += direction * 5;
    if (session_settings.overlay_opacity < 0) session_settings.overlay_opacity = 0;
    if (session_settings.overlay_opacity > 100) session_settings.overlay_opacity = 100;
    overlay_bridge_apply();
}

void session_settings_cycle_viewport_offset_x(const int direction) {
    const int max = device.mux.width / 2;
    session_settings.viewport_offset_x += direction * VIEWPORT_OFFSET_STEP;
    if (session_settings.viewport_offset_x < -max) session_settings.viewport_offset_x = -max;
    if (session_settings.viewport_offset_x > max) session_settings.viewport_offset_x = max;
    video_bridge_apply_scaling();
}

void session_settings_cycle_viewport_offset_y(const int direction) {
    const int max = device.mux.height / 2;
    session_settings.viewport_offset_y += direction * VIEWPORT_OFFSET_STEP;
    if (session_settings.viewport_offset_y < -max) session_settings.viewport_offset_y = -max;
    if (session_settings.viewport_offset_y > max) session_settings.viewport_offset_y = max;
    video_bridge_apply_scaling();
}

void session_settings_cycle_viewport_stretch_x(const int direction) {
    const int max = device.mux.width / 2;
    session_settings.viewport_stretch_x += direction * VIEWPORT_STRETCH_STEP;
    if (session_settings.viewport_stretch_x < -max) session_settings.viewport_stretch_x = -max;
    if (session_settings.viewport_stretch_x > max) session_settings.viewport_stretch_x = max;
    video_bridge_apply_scaling();
}

void session_settings_cycle_viewport_stretch_y(const int direction) {
    const int max = device.mux.height / 2;
    session_settings.viewport_stretch_y += direction * VIEWPORT_STRETCH_STEP;
    if (session_settings.viewport_stretch_y < -max) session_settings.viewport_stretch_y = -max;
    if (session_settings.viewport_stretch_y > max) session_settings.viewport_stretch_y = max;
    video_bridge_apply_scaling();
}

void session_settings_cycle_viewport_zoom(const int direction) {
    session_settings.viewport_zoom += direction * VIEWPORT_ZOOM_STEP;
    if (session_settings.viewport_zoom < VIEWPORT_ZOOM_MIN) session_settings.viewport_zoom = VIEWPORT_ZOOM_MIN;
    if (session_settings.viewport_zoom > VIEWPORT_ZOOM_MAX) session_settings.viewport_zoom = VIEWPORT_ZOOM_MAX;
    video_bridge_apply_scaling();
}

static int viewport_crop_limit(const int frame_dim, const int opposite) {
    int max = VIEWPORT_CROP_MAX;
    if (frame_dim > 0 && frame_dim - opposite - VIEWPORT_CROP_MIN_KEEP < max)
        max = frame_dim - opposite - VIEWPORT_CROP_MIN_KEEP;
    if (max < 0) max = 0;
    return max;
}

static void cycle_viewport_crop(int *value, const int direction, const int frame_dim, const int opposite) {
    const int max = viewport_crop_limit(frame_dim, opposite);
    *value += direction * VIEWPORT_CROP_STEP;
    if (*value < 0) *value = 0;
    if (*value > max) *value = max;
    video_bridge_apply_scaling();
}

void session_settings_cycle_viewport_crop_top(const int direction) {
    int frame_w, frame_h;
    video_bridge_get_frame_size(&frame_w, &frame_h);
    cycle_viewport_crop(&session_settings.viewport_crop_top, direction, frame_h, session_settings.viewport_crop_bottom);
}

void session_settings_cycle_viewport_crop_bottom(const int direction) {
    int frame_w, frame_h;
    video_bridge_get_frame_size(&frame_w, &frame_h);
    cycle_viewport_crop(&session_settings.viewport_crop_bottom, direction, frame_h, session_settings.viewport_crop_top);
}

void session_settings_cycle_viewport_crop_left(const int direction) {
    int frame_w, frame_h;
    video_bridge_get_frame_size(&frame_w, &frame_h);
    cycle_viewport_crop(&session_settings.viewport_crop_left, direction, frame_w, session_settings.viewport_crop_right);
}

void session_settings_cycle_viewport_crop_right(const int direction) {
    int frame_w, frame_h;
    video_bridge_get_frame_size(&frame_w, &frame_h);
    cycle_viewport_crop(&session_settings.viewport_crop_right, direction, frame_w, session_settings.viewport_crop_left);
}

void session_settings_cycle_viewport_centre_crop(const int direction) {
    (void) direction;
    session_settings.viewport_centre_crop = !session_settings.viewport_centre_crop;
    video_bridge_apply_scaling();
}

void session_settings_cycle_frame_delay(const int direction) {
    int idx = 0;
    for (int i = 0; i < FRAME_DELAY_CHOICE_COUNT; i++) {
        if (frame_delay_choices[i] == session_settings.frame_delay_ms) {
            idx = i;
            break;
        }
    }

    idx = (idx + direction + FRAME_DELAY_CHOICE_COUNT) % FRAME_DELAY_CHOICE_COUNT;
    session_settings.frame_delay_ms = frame_delay_choices[idx];
}

void session_settings_cycle_stick_deadzone(const int direction) {
    session_settings.stick_deadzone += direction * STICK_STEP;
    if (session_settings.stick_deadzone < STICK_DEADZONE_MIN) session_settings.stick_deadzone = STICK_DEADZONE_MIN;
    if (session_settings.stick_deadzone > STICK_DEADZONE_MAX) session_settings.stick_deadzone = STICK_DEADZONE_MAX;
}

void session_settings_cycle_stick_anti_deadzone(const int direction) {
    session_settings.stick_anti_deadzone += direction * STICK_STEP;
    if (session_settings.stick_anti_deadzone < STICK_ANTI_DEADZONE_MIN)
        session_settings.stick_anti_deadzone = STICK_ANTI_DEADZONE_MIN;
    if (session_settings.stick_anti_deadzone > STICK_ANTI_DEADZONE_MAX)
        session_settings.stick_anti_deadzone = STICK_ANTI_DEADZONE_MAX;
}

void session_settings_cycle_stick_sensitivity(const int direction) {
    session_settings.stick_sensitivity += direction * STICK_STEP;
    if (session_settings.stick_sensitivity < STICK_SENSITIVITY_MIN)
        session_settings.stick_sensitivity = STICK_SENSITIVITY_MIN;
    if (session_settings.stick_sensitivity > STICK_SENSITIVITY_MAX)
        session_settings.stick_sensitivity = STICK_SENSITIVITY_MAX;
}

void session_settings_cycle_stick_invert_y(const int direction) {
    (void) direction;
    session_settings.stick_invert_y = !session_settings.stick_invert_y;
}

void session_settings_cycle_audio_latency(const int direction) {
    session_settings.audio_latency_profile =
        (session_settings.audio_latency_profile + direction + audio_latency_count) % audio_latency_count;
}

void session_settings_cycle_shimmer_fix(const int direction) {
    (void) direction;
    session_settings.shimmer_fix = !session_settings.shimmer_fix;
    video_bridge_apply_scaling();
}

void session_settings_cycle_anti_flicker(const int direction) {
    (void) direction;
    session_settings.anti_flicker = !session_settings.anti_flicker;
    video_bridge_apply_anti_flicker();
}

void session_settings_cycle_run_ahead(const int direction) {
    (void) direction;
    session_settings.run_ahead = !session_settings.run_ahead;
}

void session_settings_cycle_gpu_hard_sync(const int direction) {
    (void) direction;
    session_settings.gpu_hard_sync = !session_settings.gpu_hard_sync;
}

void session_settings_cycle_content_clock(const int direction) {
    (void) direction;
    session_settings.content_clock = !session_settings.content_clock;
    content_clock_apply();
}

void session_settings_cycle_clock_field(int *field, const int minimum, const int maximum, const int direction) {
    const int span = maximum - minimum + 1;
    *field = minimum + ((*field - minimum + (direction < 0 ? -1 : 1)) % span + span) % span;
    content_clock_apply();
}

static int port_claimed_elsewhere(const char *stable_key, const int for_port) {
    for (int p = 0; p < MUX_INPUT_PORT_COUNT; p++) {
        if (p == for_port) continue;
        if (session_settings.port_assignment[p] != port_assignment_remembered) continue;
        if (strcmp(session_settings.port_device_key[p], stable_key) == 0) return 1;
    }
    return 0;
}

#define PORT_CHOICE_KETCHUP (-1)

static int port_choice_count(int *modes, char keys[][64], const int max_choices, const int for_port) {
    int count = 0;

    modes[count] = port_assignment_auto;
    keys[count][0] = '\0';
    count++;

    for (int s = 0; s < mux_input_source_count() && count < max_choices - 2; s++) {
        mux_input_source_info info;
        if (!mux_input_source_get(s, &info) || !info.connected) continue;
        if (port_claimed_elsewhere(info.stable_key, for_port)) continue;

        modes[count] = port_assignment_remembered;
        snprintf(keys[count], 64, "%s", info.stable_key);
        count++;
    }

    // Port one is the primary player and can never be handed over to another controller!
    if (for_port > 0) {
        modes[count] = PORT_CHOICE_KETCHUP;
        keys[count][0] = '\0';
        count++;
    }

    modes[count] = port_assignment_none;
    keys[count][0] = '\0';
    count++;

    return count;
}

void session_settings_cycle_port_controller(const int port, const int direction) {
    if (port < 0 || port >= MUX_INPUT_PORT_COUNT) return;

    int modes[3 + MUX_INPUT_PORT_COUNT];
    char keys[3 + MUX_INPUT_PORT_COUNT][64];
    const int count = port_choice_count(modes, keys, 3 + MUX_INPUT_PORT_COUNT, port);

    int current = 0;
    const int is_deck = session_settings_port_is_deck(port);

    for (int i = 0; i < count; i++) {
        if (is_deck) {
            if (modes[i] == PORT_CHOICE_KETCHUP) {
                current = i;
                break;
            }
            continue;
        }

        if (modes[i] != session_settings.port_assignment[port]) continue;
        if (modes[i] != port_assignment_remembered || strcmp(keys[i], session_settings.port_device_key[port]) == 0) {
            current = i;
            break;
        }
    }

    int next = current + (direction > 0 ? 1 : -1);
    if (next < 0) next = count - 1;
    if (next >= count) next = 0;

    // Becoming a deck keeps whichever controller the port had already been given
    if (modes[next] == PORT_CHOICE_KETCHUP) {
        session_settings_set_port_role(port, port_role_ketchup);
        return;
    }

    const int *before[MUX_INPUT_PORT_COUNT];
    note_port_maps(before);

    session_settings_set_port_role(port, port_role_player);
    session_settings.port_assignment[port] = modes[next];
    snprintf(session_settings.port_device_key[port], sizeof(session_settings.port_device_key[port]), "%s", keys[next]);
    follow_port_maps(before);
}

void session_settings_port_summary(const int port, char *buf, const size_t len) {
    if (port < 0 || port >= MUX_INPUT_PORT_COUNT) {
        if (len) buf[0] = '\0';
        return;
    }

    if (session_settings_port_is_deck(port)) {
        const int source = session_settings_resolve_port_source(port);
        const char *device = lang.generic.not_connected;
        mux_input_source_info info;

        if (source >= 0 && mux_input_source_get(source, &info))
            device = info.is_builtin ? lang.muxretro.settings_screen.built_in_controls : info.name;

        snprintf(buf, len, "%s (%s)", device, lang.muxretro.settings_screen.port_role_ketchup_short);
        return;
    }

    const int fell_back = session_settings_resolve_port_source(port) == 0;

    switch (session_settings.port_assignment[port]) {
        case port_assignment_none:
            snprintf(
                buf, len, "%s",
                fell_back ? lang.muxretro.settings_screen.built_in_controls : lang.muxretro.settings_screen.port_none
            );
            return;

        case port_assignment_remembered:
            for (int s = 0; s < mux_input_source_count(); s++) {
                mux_input_source_info info;
                if (!mux_input_source_get(s, &info)) continue;
                if (strcmp(info.stable_key, session_settings.port_device_key[port]) != 0) continue;
                if (!info.connected) break;

                snprintf(buf, len, "%s", info.is_builtin ? lang.muxretro.settings_screen.built_in_controls : info.name);
                return;
            }

            snprintf(
                buf, len, "%s", fell_back ? lang.muxretro.settings_screen.built_in_controls : lang.generic.not_connected
            );
            return;

        default:
            snprintf(buf, len, "%s", lang.muxretro.settings_screen.port_auto);
    }
}

#define PORT_DEVICE_CHOICE_MAX 17

void session_settings_cycle_port_device(const int port, const int direction) {
    if (port < 0 || port >= MUX_INPUT_PORT_COUNT) return;

    unsigned ids[PORT_DEVICE_CHOICE_MAX];
    int count = 0;

    ids[count++] = 0; // "Default (Joypad)"

    const int type_count = core_input_meta_port_type_count(port);
    for (int i = 0; i < type_count && count < PORT_DEVICE_CHOICE_MAX; i++) {
        unsigned id;
        if (!core_input_meta_port_type_get(port, i, NULL, 0, &id)) continue;

        const unsigned masked = id & RETRO_DEVICE_MASK;
        if (masked != RETRO_DEVICE_JOYPAD && masked != RETRO_DEVICE_ANALOG) continue;

        ids[count++] = id;
    }

    int current = 0;
    for (int i = 0; i < count; i++) {
        if (ids[i] == (unsigned) session_settings.port_device_id[port]) {
            current = i;
            break;
        }
    }

    int next = current + (direction > 0 ? 1 : -1);
    if (next < 0) next = count - 1;
    if (next >= count) next = 0;

    session_settings.port_device_id[port] = (int) ids[next];
    input_bridge_apply_controller_ports();
}

void session_settings_port_device_summary(const int port, char *buf, const size_t len) {
    if (port < 0 || port >= MUX_INPUT_PORT_COUNT) {
        if (len) buf[0] = '\0';
        return;
    }

    const int id = session_settings.port_device_id[port];
    if (id == 0) {
        snprintf(buf, len, "%s", lang.muxretro.settings_screen.core_device_default);
        return;
    }

    const int type_count = core_input_meta_port_type_count(port);
    for (int i = 0; i < type_count; i++) {
        char desc[64];
        unsigned type_id;
        if (!core_input_meta_port_type_get(port, i, desc, sizeof(desc), &type_id)) continue;
        if ((int) type_id == id) {
            snprintf(buf, len, "%s", desc);
            return;
        }
    }

    snprintf(buf, len, "#%d", id);
}

static const char *port_label(const int port) {
    switch (port) {
        case 0:
            return lang.muxretro.settings_screen.port_1;
        case 1:
            return lang.muxretro.settings_screen.port_2;
        case 2:
            return lang.muxretro.settings_screen.port_3;
        default:
            return lang.muxretro.settings_screen.port_4;
    }
}

int session_settings_default_source_target(const int source) {
    if (source < 0 || source >= PORT_SOURCE_COUNT) return -1;
    return active_source_target[source];
}

int session_settings_port_default_target(const int port, const int source) {
    if (port < 0 || port >= MUX_INPUT_PORT_COUNT || source < 0 || source >= PORT_SOURCE_COUNT) return -1;
    if (session_settings_port_deck_position(port) >= 0) return active_source_target[source];
    return port_default_map(&session_settings, port)[source];
}

int session_settings_port_is_deck(const int port) {
    if (port <= 0 || port >= MUX_INPUT_PORT_COUNT) return 0;
    return session_settings.port_role[port] == port_role_ketchup;
}

int session_settings_port_deck_position(const int port) {
    if (!session_settings_port_is_deck(port)) return -1;
    if (session_settings.port_deck[port] < 0) return -1;

    return decks_position_from_index(session_settings.port_deck[port]);
}

int session_settings_port_ketchup_route(const int port) {
    const int position = session_settings_port_deck_position(port);
    if (position < 0) return -1;

    const int route = deck_list[position].route;
    if (route < 0 || route >= MUX_INPUT_PORT_COUNT || route == port) return -1;
    if (session_settings_port_is_deck(route)) return -1;

    return route;
}

int session_settings_port_deck_priority(const int port) {
    const int position = session_settings_port_deck_position(port);
    return position < 0 ? 0 : deck_list[position].priority;
}

static int deck_worn_elsewhere(const int deck_index, const int for_port) {
    for (int port = 1; port < MUX_INPUT_PORT_COUNT; port++) {
        if (port == for_port) continue;
        if (session_settings_port_deck_position(port) < 0) continue;
        if (session_settings.port_deck[port] == deck_index) return 1;
    }

    return 0;
}

void session_settings_set_port_role(const int port, const int role) {
    if (port <= 0 || port >= MUX_INPUT_PORT_COUNT) return;

    if (role != port_role_ketchup) {
        session_settings.port_role[port] = port_role_player;
        session_settings.port_deck[port] = -1;
        return;
    }

    session_settings.port_role[port] = port_role_ketchup;

    if (session_settings.port_assignment[port] == port_assignment_none) {
        session_settings.port_assignment[port] = port_assignment_auto;
        session_settings.port_device_key[port][0] = '\0';
    }

    for (int other = 1; other < MUX_INPUT_PORT_COUNT; other++) {
        if (other == port) continue;

        const int other_position = session_settings_port_deck_position(other);
        if (other_position >= 0 && deck_list[other_position].route == port)
            session_settings_set_port_role(other, port_role_player);
    }

    if (session_settings_port_deck_position(port) >= 0) return;

    for (int i = 0; i < deck_count; i++) {
        if (deck_worn_elsewhere(deck_list[i].index, port)) continue;

        session_settings.port_deck[port] = deck_list[i].index;
        return;
    }
}

static void deck_touched(const int port) {
    decks_mark_dirty(session_settings_port_deck_position(port));
}

static void deck_sync_macro(const int port, const int source) {
    const int position = session_settings_port_deck_position(port);
    if (position < 0) return;

    decks_set_macro_name(position, source, session_settings_source_macro(port)[source]);
}

int *session_settings_source_target(const int port) {
    const int position = session_settings_port_deck_position(port);
    return position < 0 ? session_settings.port_source_target[port] : deck_list[position].source_target;
}

int *session_settings_source_turbo(const int port) {
    const int position = session_settings_port_deck_position(port);
    return position < 0 ? session_settings.port_source_turbo[port] : deck_list[position].source_turbo;
}

int *session_settings_source_macro(const int port) {
    const int position = session_settings_port_deck_position(port);
    return position < 0 ? session_settings.port_source_macro[port] : deck_list[position].source_macro;
}

void session_settings_set_port_deck(const int port, const int deck_index) {
    if (port <= 0 || port >= MUX_INPUT_PORT_COUNT) return;

    session_settings.port_deck[port] = deck_index;
    if (deck_index < 0) return;

    for (int other = 1; other < MUX_INPUT_PORT_COUNT; other++) {
        if (other == port) continue;

        if (session_settings.port_deck[other] == deck_index) {
            session_settings.port_deck[other] = -1;
            continue;
        }

        const int other_position = session_settings_port_deck_position(other);
        if (other_position >= 0 && deck_list[other_position].route == port) session_settings.port_deck[other] = -1;
    }
}

void session_settings_cycle_port_deck(const int port, const int direction) {
    if (!session_settings_port_is_deck(port) || deck_count <= 0) return;

    const int current = session_settings_port_deck_position(port);
    const int choice_count = deck_count + 1;

    int choice = (current < 0 ? 0 : current + 1) + (direction > 0 ? 1 : -1);
    if (choice < 0) choice = choice_count - 1;
    if (choice >= choice_count) choice = 0;

    session_settings_set_port_deck(port, choice == 0 ? -1 : deck_list[choice - 1].index);
}

void session_settings_clear_deck_references(const int deck_index) {
    if (deck_index < 0) return;

    for (int port = 0; port < MUX_INPUT_PORT_COUNT; port++) {
        if (session_settings.port_deck[port] == deck_index) session_settings.port_deck[port] = -1;
    }
}

void session_settings_port_deck_summary(const int port, char *buf, const size_t len) {
    if (port < 0 || port >= MUX_INPUT_PORT_COUNT) {
        if (len) buf[0] = '\0';
        return;
    }

    const int position = session_settings_port_deck_position(port);
    if (position < 0) {
        snprintf(buf, len, "%s", lang.muxretro.settings_screen.port_none);
        return;
    }

    snprintf(buf, len, "%s", deck_list[position].name);
}

void session_settings_cycle_port_deck_route(const int port, const int direction) {
    const int position = session_settings_port_deck_position(port);
    if (position < 0) return;

    int routes[MUX_INPUT_PORT_COUNT];
    int count = 0;

    for (int target = 0; target < MUX_INPUT_PORT_COUNT; target++) {
        if (target == port) continue;
        if (session_settings_port_is_deck(target)) continue;
        routes[count++] = target;
    }

    if (count <= 0) return;

    int current = 0;
    for (int i = 0; i < count; i++) {
        if (routes[i] == deck_list[position].route) {
            current = i;
            break;
        }
    }

    int next = current + (direction > 0 ? 1 : -1);
    if (next < 0) next = count - 1;
    if (next >= count) next = 0;

    deck_list[position].route = routes[next];
    decks_mark_dirty(position);
}

void session_settings_port_deck_route_summary(const int port, char *buf, const size_t len) {
    const int position = session_settings_port_deck_position(port);
    if (position < 0) {
        snprintf(buf, len, "%s", lang.muxretro.settings_screen.port_none);
        return;
    }

    snprintf(buf, len, "%s", port_label(deck_list[position].route));
}

void session_settings_cycle_port_deck_priority(const int port, const int direction) {
    (void) direction;

    const int position = session_settings_port_deck_position(port);
    if (position < 0) return;

    deck_list[position].priority = !deck_list[position].priority;
    decks_mark_dirty(position);
}

void session_settings_port_deck_priority_summary(const int port, char *buf, const size_t len) {
    const int position = session_settings_port_deck_position(port);
    if (position < 0) {
        snprintf(buf, len, "%s", lang.muxretro.settings_screen.port_none);
        return;
    }

    snprintf(buf, len, "%s", deck_list[position].priority ? lang.generic.enabled : lang.generic.disabled);
}

void session_settings_resolve_port_sources(int *resolved) {
    if (!resolved) return;

    int claimed[MUX_INPUT_PORT_COUNT] = {0}; // indexed by mux_input_source index, not port index!

    for (int p = 0; p < MUX_INPUT_PORT_COUNT; p++) {
        resolved[p] = -1;
        if (session_settings.port_assignment[p] != port_assignment_remembered) continue;

        for (int s = 0; s < mux_input_source_count(); s++) {
            mux_input_source_info info;
            if (!mux_input_source_get(s, &info) || !info.connected || claimed[s]) continue;

            if (strcmp(info.stable_key, session_settings.port_device_key[p]) == 0) {
                resolved[p] = s;
                claimed[s] = 1;
                break;
            }
        }
    }

    if (!claimed[0] && resolved[0] < 0 && session_settings.port_assignment[0] != port_assignment_none) {
        mux_input_source_info builtin;
        if (mux_input_source_get(0, &builtin) && builtin.connected) {
            resolved[0] = 0;
            claimed[0] = 1;
        }
    }

    for (int p = 0; p < MUX_INPUT_PORT_COUNT; p++) {
        if (resolved[p] >= 0 || session_settings.port_assignment[p] != port_assignment_auto) continue;

        for (int s = 0; s < mux_input_source_count(); s++) {
            mux_input_source_info info;
            if (!mux_input_source_get(s, &info) || !info.connected || claimed[s]) continue;

            resolved[p] = s;
            claimed[s] = 1;
            break;
        }
    }
}

int session_settings_resolve_port_source(const int port) {
    if (port < 0 || port >= MUX_INPUT_PORT_COUNT) return -1;

    int resolved[MUX_INPUT_PORT_COUNT];
    session_settings_resolve_port_sources(resolved);

    return resolved[port];
}

static const int target_display_order[PORT_TARGET_COUNT] = {8, 0, 9, 1, 10, 11, 12, 13, 14, 15, 2,  3,
                                                            4, 5, 6, 7, 16, 17, 18, 19, 20, 21, 22, 23};

int session_settings_target_at_position(const int position) {
    if (position < 0 || position >= PORT_TARGET_COUNT) return -1;
    return target_display_order[position];
}

int session_settings_target_position(const int target_id) {
    for (int i = 0; i < PORT_TARGET_COUNT; i++) {
        if (target_display_order[i] == target_id) return i;
    }

    return -1;
}

static const char *stick_target_labels[PORT_TARGET_COUNT - PORT_DIGITAL_COUNT] = {
    lang.muxretro.settings_screen.stick_ls_up,   lang.muxretro.settings_screen.stick_ls_down,
    lang.muxretro.settings_screen.stick_ls_left, lang.muxretro.settings_screen.stick_ls_right,
    lang.muxretro.settings_screen.stick_rs_up,   lang.muxretro.settings_screen.stick_rs_down,
    lang.muxretro.settings_screen.stick_rs_left, lang.muxretro.settings_screen.stick_rs_right,
};

const char *session_settings_target_label(const int target_id) {
    if (target_id < 0 || target_id >= PORT_TARGET_COUNT) return lang.muxretro.settings_screen.unbound;
    if (target_id >= PORT_DIGITAL_COUNT) return stick_target_labels[target_id - PORT_DIGITAL_COUNT];

    return mux_input_label((mux_input_type) default_button_map[target_id]);
}

static void strip_axis_suffix(char *text) {
    const size_t len = strlen(text);
    if (len < 3) return;

    const char axis = text[len - 1];
    const char gap = text[len - 2];
    if ((axis == 'X' || axis == 'Y' || axis == 'x' || axis == 'y') && (gap == ' ' || gap == '-' || gap == '_'))
        text[len - 2] = '\0';
}

const char *session_settings_core_target_label(const int port, const int target_id) {
    static char labels[PORT_TARGET_COUNT][MAX_BUFFER_SIZE];

    if (port < 0 || target_id < 0 || target_id >= PORT_TARGET_COUNT) return NULL;

    if (target_id < PORT_DIGITAL_COUNT) {
        const char *described = core_input_meta_label((unsigned) port, RETRO_DEVICE_JOYPAD, 0, (unsigned) target_id);
        if (!described) return NULL;

        snprintf(labels[target_id], sizeof(labels[target_id]), "%s", described);
        return labels[target_id];
    }

    int stick = 0;
    int axis_x = 0;
    int axis_y = 0;
    session_settings_target_stick(target_id, &stick, &axis_x, &axis_y);

    const char *described = core_input_meta_label(
        (unsigned) port, RETRO_DEVICE_ANALOG, (unsigned) stick,
        axis_x ? RETRO_DEVICE_ID_ANALOG_X : RETRO_DEVICE_ID_ANALOG_Y
    );
    if (!described) return NULL;

    char base[MAX_BUFFER_SIZE];
    snprintf(base, sizeof(base), "%s", described);
    strip_axis_suffix(base);

    const char *direction = axis_y < 0   ? lang.generic.up
                            : axis_y > 0 ? lang.generic.down
                            : axis_x < 0 ? lang.generic.left
                                         : lang.generic.right;

    snprintf(labels[target_id], sizeof(labels[target_id]), "%s %s", base, direction);
    return labels[target_id];
}

int session_settings_mux_type_for_target(const int target_id) {
    if (target_id < 0 || target_id >= PORT_DIGITAL_COUNT) return -1;
    return default_button_map[target_id];
}

int session_settings_target_stick(const int target_id, int *stick, int *axis_x, int *axis_y) {
    if (target_id < PORT_DIGITAL_COUNT || target_id >= PORT_TARGET_COUNT) return 0;

    const int offset = target_id - PORT_DIGITAL_COUNT;
    *stick = offset / 4;
    *axis_x = 0;
    *axis_y = 0;

    switch (offset % 4) {
        case 0:
            *axis_y = -PORT_STICK_FULL;
            break;
        case 1:
            *axis_y = PORT_STICK_FULL;
            break;
        case 2:
            *axis_x = -PORT_STICK_FULL;
            break;
        default:
            *axis_x = PORT_STICK_FULL;
            break;
    }

    return 1;
}

void session_settings_source_value(const int port, const int source, char *buf, const size_t len) {
    if (port < 0 || port >= MUX_INPUT_PORT_COUNT || source < 0 || source >= PORT_SOURCE_COUNT || len == 0) {
        if (len) buf[0] = '\0';
        return;
    }

    const int macro_index = session_settings_source_macro(port)[source];
    if (macro_index >= 0) {
        snprintf(buf, len, "%s: %s", lang.muxretro.settings_screen.macro_label, macros_get_name_by_index(macro_index));
        return;
    }

    const int target = session_settings_source_target(port)[source];
    const int rate = session_settings_source_turbo(port)[source];

    if (target >= 0 && rate > 0) {
        snprintf(buf, len, "%s (%s)", session_settings_target_label(target), session_settings_turbo_rate_name(rate));
    } else {
        snprintf(buf, len, "%s", session_settings_target_label(target));
    }
}

int session_settings_target_for_button(const int port, const int pressed_type) {
    for (int i = 0; i < PORT_DIGITAL_COUNT; i++) {
        if (session_settings_source_types[i] == pressed_type) return session_settings_port_default_target(port, i);
    }

    for (int i = PORT_DIGITAL_COUNT; i < PORT_SOURCE_COUNT; i++) {
        if (session_settings_source_types[i] == pressed_type) return i;
    }

    return -1;
}

int session_settings_source_for_input(const int pressed_type) {
    for (int s = 0; s < PORT_SOURCE_COUNT; s++) {
        if (session_settings_source_types[s] == pressed_type) return s;
    }

    return -1;
}

void session_settings_unbind_source(const int port, const int source) {
    if (port < 0 || port >= MUX_INPUT_PORT_COUNT || source < 0 || source >= PORT_SOURCE_COUNT) return;
    session_settings_source_target(port)[source] = -1;
    session_settings_source_turbo(port)[source] = 0;
    session_settings_source_macro(port)[source] = -1;
    deck_sync_macro(port, source);
    deck_touched(port);
}

int session_settings_set_source_target(const int port, const int source, const int target) {
    if (port < 0 || port >= MUX_INPUT_PORT_COUNT || source < 0 || source >= PORT_SOURCE_COUNT) return 0;
    if (target >= PORT_TARGET_COUNT) return 0;

    if (target < 0) {
        session_settings_unbind_source(port, source);
        return 1;
    }

    session_settings_source_target(port)[source] = target;
    session_settings_source_macro(port)[source] = -1;
    deck_sync_macro(port, source);
    deck_touched(port);

    return 1;
}

static const int stick_dpad_source[2][4] = {{16, 17, 18, 19}, {20, 21, 22, 23}};
static const int stick_dpad_target[4] = {4, 5, 6, 7};

enum { stick_dpad_off = 0, stick_dpad_left, stick_dpad_right, stick_dpad_left_forced, stick_dpad_right_forced };

static int stick_dpad_bound(const int port, const int stick) {
    for (int i = 0; i < 4; i++)
        if (session_settings_source_target(port)[stick_dpad_source[stick][i]] != stick_dpad_target[i]) return 0;

    return 1;
}

static void stick_dpad_clear(const int port, const int stick) {
    for (int i = 0; i < 4; i++)
        if (session_settings_source_target(port)[stick_dpad_source[stick][i]] == stick_dpad_target[i])
            session_settings_unbind_source(port, stick_dpad_source[stick][i]);
}

static int stick_dpad_mode(const int port) {
    if (port < 0 || port >= MUX_INPUT_PORT_COUNT) return stick_dpad_off;

    for (int stick = 0; stick < 2; stick++) {
        if (!stick_dpad_bound(port, stick)) continue;
        return stick + 1 + (session_settings.port_stick_forced[port] == stick + 1 ? 2 : 0);
    }

    return stick_dpad_off;
}

void session_settings_cycle_stick_dpad(const int port, const int direction) {
    if (port < 0 || port >= MUX_INPUT_PORT_COUNT) return;

    int mode = stick_dpad_mode(port) + (direction > 0 ? 1 : -1);
    if (mode < stick_dpad_off) mode = stick_dpad_right_forced;
    if (mode > stick_dpad_right_forced) mode = stick_dpad_off;

    stick_dpad_clear(port, 0);
    stick_dpad_clear(port, 1);
    session_settings.port_stick_forced[port] = 0;

    if (mode == stick_dpad_off) return;

    const int stick = (mode - 1) % 2;
    for (int i = 0; i < 4; i++)
        session_settings_set_source_target(port, stick_dpad_source[stick][i], stick_dpad_target[i]);

    if (mode > stick_dpad_right) session_settings.port_stick_forced[port] = stick + 1;
}

void session_settings_stick_dpad_summary(const int port, char *buf, const size_t len) {
    if (!buf || !len) return;

    const char *name;
    switch (stick_dpad_mode(port)) {
        case stick_dpad_left:
            name = lang.muxretro.settings_screen.stick_dpad_left;
            break;
        case stick_dpad_right:
            name = lang.muxretro.settings_screen.stick_dpad_right;
            break;
        case stick_dpad_left_forced:
            name = lang.muxretro.settings_screen.stick_dpad_left_forced;
            break;
        case stick_dpad_right_forced:
            name = lang.muxretro.settings_screen.stick_dpad_right_forced;
            break;
        default:
            name = lang.generic.disabled;
            break;
    }

    snprintf(buf, len, "%s", name);
}

int session_settings_stick_forced(const int port, const int index) {
    if (port < 0 || port >= MUX_INPUT_PORT_COUNT || index < 0 || index > 1) return 0;

    return session_settings.port_stick_forced[port] == index + 1;
}

int session_settings_set_source_by_button(const int port, const int source, const int pressed_type) {
    const int target = session_settings_target_for_button(port, pressed_type);
    if (target < 0) return 0;

    return session_settings_set_source_target(port, source, target);
}

static const int turbo_ms_table[] = {48, 96, 192, 384, 768, 1536, 3072, 6144};
#define TURBO_MS_TABLE_COUNT ((int) (sizeof(turbo_ms_table) / sizeof(turbo_ms_table[0])))

static const int turbo_frames_table[] = {
    PORT_TURBO_FRAMES_RATE(1, 1), PORT_TURBO_FRAMES_RATE(1, 2), PORT_TURBO_FRAMES_RATE(2, 1),
    PORT_TURBO_FRAMES_RATE(2, 2), PORT_TURBO_FRAMES_RATE(2, 3), PORT_TURBO_FRAMES_RATE(3, 3),
    PORT_TURBO_FRAMES_RATE(4, 4), PORT_TURBO_FRAMES_RATE(8, 8),
};
#define TURBO_FRAMES_TABLE_COUNT ((int) (sizeof(turbo_frames_table) / sizeof(turbo_frames_table[0])))

static int turbo_style_frames = 0;

int session_settings_turbo_is_frames(const int rate) {
    return rate > 0 && (rate & PORT_TURBO_FRAMES) && PORT_TURBO_FRAMES_ON(rate) > 0 && PORT_TURBO_FRAMES_OFF(rate) > 0;
}

void session_settings_cycle_source_turbo(const int port, const int source, const int direction) {
    if (port < 0 || port >= MUX_INPUT_PORT_COUNT || source < 0 || source >= PORT_SOURCE_COUNT) return;

    const int current = session_settings_source_turbo(port)[source];
    const int frames =
        current > 0 && current != PORT_TURBO_LATCH ? session_settings_turbo_is_frames(current) : turbo_style_frames;
    const int *table = frames ? turbo_frames_table : turbo_ms_table;
    const int count = frames ? TURBO_FRAMES_TABLE_COUNT : TURBO_MS_TABLE_COUNT;

    int idx = current == PORT_TURBO_LATCH ? count : -1;
    for (int i = 0; i < count; i++) {
        if (table[i] == current) {
            idx = i;
            break;
        }
    }

    idx += direction > 0 ? 1 : -1;
    if (idx < -1) idx = count;
    if (idx > count) idx = -1;

    session_settings_source_turbo(port)[source] = idx < 0 ? 0 : idx == count ? PORT_TURBO_LATCH : table[idx];
    deck_touched(port);
}

void session_settings_set_source_turbo(const int port, const int source, const int rate) {
    if (port < 0 || port >= MUX_INPUT_PORT_COUNT || source < 0 || source >= PORT_SOURCE_COUNT) return;
    if (session_settings_source_turbo(port)[source] == rate) return;

    session_settings_source_turbo(port)[source] = rate < 0 ? 0 : rate;
    deck_touched(port);
}

static int turbo_frames_from_ms(const int ms, const double fps) {
    int period = (int) (fps > 0.0 ? (double) ms / 1000.0 * fps + 0.5 : 6);
    if (period < 2) period = 2;

    int on = period / 2;
    int off = period - on;
    if (on > 0x7f) on = 0x7f;
    if (off > 0xff) off = 0xff;

    return PORT_TURBO_FRAMES_RATE(on, off);
}

static int turbo_ms_from_frames(const int rate, const double fps) {
    const int period = PORT_TURBO_FRAMES_ON(rate) + PORT_TURBO_FRAMES_OFF(rate);
    const double ms = (double) period * 1000.0 / (fps > 0.0 ? fps : 60.0);

    int best = turbo_ms_table[0];
    double best_gap = ms > best ? ms - best : best - ms;

    for (int i = 1; i < TURBO_MS_TABLE_COUNT; i++) {
        const double gap = ms > turbo_ms_table[i] ? ms - turbo_ms_table[i] : turbo_ms_table[i] - ms;
        if (gap < best_gap) {
            best = turbo_ms_table[i];
            best_gap = gap;
        }
    }

    return best;
}

int session_settings_switch_source_turbo_style(const int port, const int source) {
    if (port < 0 || port >= MUX_INPUT_PORT_COUNT || source < 0 || source >= PORT_SOURCE_COUNT)
        return turbo_style_frames;

    int *turbo = session_settings_source_turbo(port);
    const int current = turbo[source];

    if (current <= 0 || current == PORT_TURBO_LATCH) {
        turbo_style_frames = !turbo_style_frames;
        return turbo_style_frames;
    }

    const double fps = core_get_target_fps();

    if (session_settings_turbo_is_frames(current)) {
        turbo[source] = turbo_ms_from_frames(current, fps);
        turbo_style_frames = 0;
    } else {
        turbo[source] = turbo_frames_from_ms(current, fps);
        turbo_style_frames = 1;
    }

    deck_touched(port);
    return turbo_style_frames;
}

void session_settings_reset_source(const int port, const int source) {
    if (port < 0 || port >= MUX_INPUT_PORT_COUNT || source < 0 || source >= PORT_SOURCE_COUNT) return;
    session_settings_source_target(port)[source] = session_settings_port_default_target(port, source);
    session_settings_source_turbo(port)[source] = 0;
    session_settings_source_macro(port)[source] = -1;
    deck_sync_macro(port, source);
    deck_touched(port);
}

void session_settings_assign_source_macro(const int port, const int source, const int macro_index) {
    if (port < 0 || port >= MUX_INPUT_PORT_COUNT || source < 0 || source >= PORT_SOURCE_COUNT) return;

    if (macro_index >= 0) {
        for (int s = 0; s < PORT_SOURCE_COUNT; s++) {
            if (s != source && session_settings_source_macro(port)[s] == macro_index)
                session_settings_reset_source(port, s);
        }
    }

    session_settings_source_macro(port)[source] = macro_index;
    session_settings_source_target(port)[source] = -1;
    session_settings_source_turbo(port)[source] = 0;
    deck_sync_macro(port, source);
    deck_touched(port);
}

void session_settings_clear_macro_references(const int macro_index) {
    if (macro_index < 0) return;

    for (int i = 0; i < MUX_INPUT_PORT_COUNT; i++) {
        for (int s = 0; s < PORT_SOURCE_COUNT; s++) {
            if (session_settings.port_source_macro[i][s] == macro_index) session_settings.port_source_macro[i][s] = -1;
        }
    }

    decks_clear_macro_references(macro_index);
}

static void reset_button_map(const int port) {
    for (int s = 0; s < PORT_SOURCE_COUNT; s++) {
        session_settings_source_target(port)[s] = session_settings_port_default_target(port, s);
        session_settings_source_turbo(port)[s] = 0;
        session_settings_source_macro(port)[s] = -1;
        deck_sync_macro(port, s);
    }

    deck_touched(port);
}

const char *session_settings_turbo_rate_name(const int rate) {
    static char buf[32];

    if (rate <= 0) return lang.muxretro.settings_screen.turbo_off;
    if (rate == PORT_TURBO_LATCH) return lang.muxretro.settings_screen.turbo_latch;

    if (session_settings_turbo_is_frames(rate)) {
        const int on = PORT_TURBO_FRAMES_ON(rate);
        const int off = PORT_TURBO_FRAMES_OFF(rate);
        const double fps = core_get_target_fps();

        char hz[16];
        snprintf(hz, sizeof(hz), "%.1f", (fps > 0.0 ? fps : 60.0) / (double) (on + off));

        const size_t hz_len = strlen(hz);
        if (hz_len > 2 && strcmp(hz + hz_len - 2, ".0") == 0) hz[hz_len - 2] = '\0';

        snprintf(buf, sizeof(buf), "%d/%d %s Hz", on, off, hz);
        return buf;
    }

    if (rate & PORT_TURBO_FRAMES) return lang.muxretro.settings_screen.turbo_off;

    if (rate >= 1000 && rate % 1000 == 0) {
        snprintf(buf, sizeof(buf), "%ds", rate / 1000);
    } else {
        snprintf(buf, sizeof(buf), "%dms", rate);
    }

    return buf;
}

void session_settings_reset_input_port(const int port) {
    if (port < 0 || port >= MUX_INPUT_PORT_COUNT) return;

    const int *before[MUX_INPUT_PORT_COUNT];
    note_port_maps(before);

    if (port == 0) {
        session_settings.port_assignment[port] = port_assignment_remembered;
        snprintf(session_settings.port_device_key[port], sizeof(session_settings.port_device_key[port]), "builtin");
    } else {
        session_settings.port_assignment[port] = port_assignment_auto;
        session_settings.port_device_key[port][0] = '\0';
    }

    session_settings.port_device_id[port] = port_default_device(&session_settings, port);
    session_settings.port_role[port] = port_role_player;
    session_settings.port_deck[port] = -1;
    follow_port_maps(before);
    reset_button_map(port);
}

void session_settings_auto_assign_controllers(void) {
    for (int i = 0; i < MUX_INPUT_PORT_COUNT; i++)
        session_settings_reset_input_port(i);
}

void session_settings_reset_input(void) {
    session_settings_auto_assign_controllers();

    session_settings.rumble_enabled = defaults.rumble_enabled;
    session_settings.stick_deadzone = defaults.stick_deadzone;
    session_settings.stick_anti_deadzone = defaults.stick_anti_deadzone;
    session_settings.stick_sensitivity = defaults.stick_sensitivity;
    session_settings.stick_invert_y = defaults.stick_invert_y;

    input_bridge_apply_controller_ports();
}

void session_settings_reset_viewport(void) {
    session_settings.viewport_offset_x = 0;
    session_settings.viewport_offset_y = 0;
    session_settings.viewport_stretch_x = 0;
    session_settings.viewport_stretch_y = 0;
    session_settings.viewport_zoom = 100;
    session_settings.viewport_crop_top = 0;
    session_settings.viewport_crop_bottom = 0;
    session_settings.viewport_crop_left = 0;
    session_settings.viewport_crop_right = 0;
    session_settings.viewport_centre_crop = 0;
    video_bridge_apply_scaling();
}

int session_settings_is_dirty(void) {
    return memcmp(&session_settings, &baseline_settings, sizeof(session_settings)) != 0;
}

void session_settings_apply_save_choice(const int choice) {
    switch (choice) {
        case 0:
            session_settings_save_content();
            break;
        case 1:
            session_settings_save_core();
            break;
        case 2:
            session_settings_save_directory();
            break;
        default:
            session_settings_discard();
            break;
    }
}

void session_settings_discard_to(const struct session_settings_t *snapshot) {
    session_settings = *snapshot;
    restrict_settings(&session_settings);
    active_user_profile_path[0] = '\0';
    video_bridge_apply_scaling();
    video_bridge_apply_filter();
    video_bridge_apply_anti_flicker();
    session_settings_apply_fps_mode();
    audio_bridge_reset_period_floor();
    audio_bridge_apply_sample_rate();
    audio_bridge_apply_filter();
    video_bridge_apply_fps_limit();
    colour_refresh();
    colour_shader_params_resync();
    overlay_bridge_apply();
    rumble_bridge_refresh();
    input_bridge_apply_controller_ports();
}

void session_settings_discard(void) {
    session_settings_discard_to(&baseline_settings);
}

void session_settings_save_content(void) {
    const struct session_settings_t base = tier_base(1, 1);
    if (write_ini_delta(content_ini_path, &session_settings, &base)) baseline_settings = session_settings;
}

void session_settings_save_core(void) {
    const struct session_settings_t base = tier_base(0, 0);
    struct session_settings_t layer = tier_base(1, 0);
    apply_session_changes(&layer);
    if (write_ini_delta(core_ini_path, &layer, &base)) baseline_settings = session_settings;
}

static int delete_saved_settings_file(const char *path) {
    if (!path || !*path) return 1;
    if (unlink(path) == 0 || errno == ENOENT) return 1;

    LOG_ERROR(mux_module, "Could not delete saved settings '%s': %s", path, strerror(errno));
    return 0;
}

static int delete_settings_sidecar(const char *path, const char *suffix) {
    if (!path || !*path || !suffix) return 1;

    char sidecar[MAX_BUFFER_SIZE];
    if (!str_format_checked(sidecar, sizeof(sidecar), "%s%s", path, suffix)) {
        LOG_ERROR(mux_module, "Settings reset sidecar path is too long");
        return 0;
    }
    return delete_saved_settings_file(sidecar);
}

int session_settings_delete_saved_overrides(void) {
    int ok = 1;

    if (!delete_saved_settings_file(content_ini_path)) ok = 0;
    if (!delete_saved_settings_file(directory_ini_path)) ok = 0;
    if (!delete_saved_settings_file(core_ini_path)) ok = 0;

    // Prevent launch recovery from restoring the settings that were just reset...
    if (!delete_settings_sidecar(content_ini_path, ".launching")) ok = 0;
    if (!delete_settings_sidecar(content_ini_path, ".known_good")) ok = 0;

    launch_marker_path[0] = '\0';
    last_good_path[0] = '\0';

    return ok;
}

void session_settings_save_directory(void) {
    const struct session_settings_t base = tier_base(1, 0);
    struct session_settings_t layer = tier_base(1, 1);
    apply_session_changes(&layer);
    if (write_ini_delta(directory_ini_path, &layer, &base)) baseline_settings = session_settings;
}
