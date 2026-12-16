#include <stdio.h>
#include <common/config/capability.h>
#include "../../module/muxshare.h"
#include "../core/muxretro.h"
#include "../settings/settings.h"
#include "../settings/pages.h"
#include "../settings/submenu.h"
#include "hw_render.h"
#include "colour.h"

enum {
    row_vignette = 0,
    row_filter,
    row_shader,
    row_brightness,
    row_contrast,
    row_saturation,
    row_hue_shift,
    row_gamma,
    row_count
};

static const char *row_labels[row_count] = {
    lang.muxretro.display_screen.vignette,  lang.muxretro.display_screen.filter,
    lang.muxretro.display_screen.shaders,   lang.muxretro.display_screen.brightness,
    lang.muxretro.display_screen.contrast,  lang.muxretro.display_screen.saturation,
    lang.muxretro.display_screen.hue_shift, lang.muxretro.display_screen.gamma
};

static const char *row_glyphs[row_count] = {"border",   "filter",     "shader", "brightness",
                                            "contrast", "saturation", "hue",    "gamma"};

static const char *row_help[row_count] = {lang.muxretro.help.display.vignette,  lang.muxretro.help.display.filter,
                                          lang.muxretro.help.display.shader,    lang.muxretro.help.display.brightness,
                                          lang.muxretro.help.display.contrast,  lang.muxretro.help.display.saturation,
                                          lang.muxretro.help.display.hue_shift, lang.muxretro.help.display.gamma};

static void row_value_text(const int index, char *buf, const size_t buf_len) {
    switch (index) {
        case row_filter:
            snprintf(buf, buf_len, "%s", session_settings_colour_filter_name(session_settings.colour_filter));
            break;
        case row_shader:
            snprintf(buf, buf_len, "%s", session_settings_colour_shader_name(session_settings.colour_shader));
            break;
        case row_brightness:
            snprintf(buf, buf_len, "%s", session_settings_colour_brightness_name(session_settings.colour_brightness));
            break;
        case row_contrast:
            snprintf(buf, buf_len, "%s", session_settings_colour_contrast_name(session_settings.colour_contrast));
            break;
        case row_saturation:
            snprintf(buf, buf_len, "%s", session_settings_colour_saturation_name(session_settings.colour_saturation));
            break;
        case row_hue_shift:
            snprintf(buf, buf_len, "%s", session_settings_colour_hueshift_name(session_settings.colour_hueshift));
            break;
        case row_gamma:
            snprintf(buf, buf_len, "%s", session_settings_colour_gamma_name(session_settings.colour_gamma));
            break;
        default:
            buf[0] = '\0';
            break;
    }
}

static void cycle_row(const int index, const int direction) {
    switch (index) {
        case row_brightness:
            session_settings_cycle_colour_brightness(direction);
            break;
        case row_contrast:
            session_settings_cycle_colour_contrast(direction);
            break;
        case row_saturation:
            session_settings_cycle_colour_saturation(direction);
            break;
        case row_hue_shift:
            session_settings_cycle_colour_hueshift(direction);
            break;
        case row_gamma:
            session_settings_cycle_colour_gamma(direction);
            break;
        default:
            break;
    }
}

static int row_allowed(const int index) {
    switch (index) {
        case row_vignette:
            return capable(cap_extra_processing);
        case row_shader:
            return capable(cap_shader);
        default:
            return capable(cap_colour_filter);
    }
}

static int row_is_action(const int index) {
    return row_allowed(index) && (index == row_filter || index == row_shader || index == row_vignette);
}

static int row_can_cycle(const int index) {
    return row_allowed(index) && index != row_filter && index != row_shader && index != row_vignette;
}

static void row_action(const int index) {
    if (index == row_filter) {
        colfilter_menu_open();
    } else if (index == row_shader) {
        shader_menu_open();
    } else if (index == row_vignette) {
        vignette_menu_open();
    }
}

static const char *y_label(const int index) {
    if (index != row_shader || colour_shader_param_count() <= 0) return NULL;
    return lang.muxretro.shader_screen.adjust;
}

static void y_action(const int index) {
    if (index == row_shader && colour_shader_param_count() > 0) shader_adjust_menu_open_direct();
}

static const char *extra_label(const int index) {
    const int set = index == row_vignette ? session_settings.vignette_shape != vignette_shape_off
                    : index == row_filter ? session_settings.colour_filter != 0
                    : index == row_shader ? session_settings.colour_shader != 0
                                          : 0;
    return set ? lang.generic.none : NULL;
}

static void extra_action(const int index) {
    if (index == row_vignette)
        session_settings_clear_vignette();
    else if (index == row_filter)
        session_settings_set_colour_filter(0);
    else if (index == row_shader)
        session_settings_set_colour_shader(0);
}

static int extra_refreshes(const int index) {
    (void) index;
    return 1;
}

static int child_tick(void) {
    if (shader_adjust_menu_is_active()) {
        shader_adjust_menu_tick();
        return 1;
    }

    if (colfilter_menu_is_active()) {
        colfilter_menu_tick();
        return 1;
    }

    if (shader_menu_is_active()) {
        shader_menu_tick();
        return 1;
    }

    if (vignette_menu_is_active()) {
        vignette_menu_tick();
        return 1;
    }

    return 0;
}

static void closed(void) {
    settings_menu_reopen_visuals();
}

static submenu self;

static submenu_def def = {
    .labels = row_labels,
    .glyphs = row_glyphs,
    .help = row_help,
    .row_count = row_count,
    .value_text = row_value_text,
    .cycle = cycle_row,
    .row_can_cycle = row_can_cycle,
    .row_is_action = row_is_action,
    .action = row_action,
    .extra_label = extra_label,
    .extra_action = extra_action,
    .extra_refreshes = extra_refreshes,
    .y_label = y_label,
    .y_action = y_action,
    .child_tick = child_tick,
    .closed = closed,
    .save_title = lang.muxretro.save.display_title,
    .save_desc = lang.muxretro.save.display_desc,
};

static void configure_rows(void) {
    const int effects_enabled = !hw_render_bridge_active() || config.settings.advanced.hw_render_effects;
    const int any_allowed = capable(cap_colour_filter) || capable(cap_shader) || capable(cap_extra_processing);
    def.row_count = effects_enabled && any_allowed ? row_count : 0;
}

void display_menu_init(void) {
    configure_rows();
    submenu_init(&self, &def);

    colfilter_menu_init();
    shader_menu_init();
    vignette_menu_init();
}

void display_menu_open(void) {
    configure_rows();
    submenu_open(&self);
}

int display_menu_is_active(void) {
    return submenu_is_active(&self);
}

void display_menu_tick(void) {
    submenu_tick(&self);
}

void display_menu_reopen_filter(void) {
    settings_menu_reopen_visuals_at(row_filter);
}

void display_menu_reopen_shader(void) {
    settings_menu_reopen_visuals_at(row_shader);
}

void display_menu_reopen_vignette(void) {
    settings_menu_reopen_visuals_at(row_vignette);
}

const submenu_def *visuals_menu_definition(void) {
    configure_rows();
    return &def;
}
