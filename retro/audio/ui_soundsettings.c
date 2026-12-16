#include <stdio.h>
#include <common/config/capability.h>
#include "../../module/muxshare.h"
#include "../core/muxretro.h"
#include "../settings/settings.h"
#include "../settings/pages.h"
#include "../settings/submenu.h"

enum {
    row_volume = 0,
    row_sample_rate,
    row_audio_latency,
    row_audio_period,
    row_audio_filter,
    row_audio_rate_control,
    row_speed_limiter,
    row_count
};

static const char *row_labels[row_count] = {
    lang.muxretro.settings_screen.volume,        lang.muxretro.settings_screen.sample_rate,
    lang.muxretro.settings_screen.audio_latency, lang.muxretro.settings_screen.audio_period,
    lang.muxretro.settings_screen.audio_filter,  lang.muxretro.settings_screen.audio_rate_control,
    lang.muxretro.settings_screen.speed_limiter
};

static const char *row_glyphs[row_count] = {"volume",      "samplerate",       "audiolatency", "audioperiod",
                                            "audiofilter", "audioratecontrol", "fpslimit"};

static const char *row_help[row_count] = {
    lang.muxretro.help.sound.volume,        lang.muxretro.help.sound.sample_rate,
    lang.muxretro.help.sound.audio_latency, lang.muxretro.help.sound.audio_period,
    lang.muxretro.help.sound.audio_filter,  lang.muxretro.help.sound.audio_rate_control,
    lang.muxretro.help.sound.speed_limiter
};

static void row_value_text(const int index, char *buf, const size_t buf_len) {
    switch (index) {
        case row_volume:
            snprintf(buf, buf_len, "%d%%", session_settings.volume);
            break;
        case row_sample_rate:
            snprintf(buf, buf_len, "%s", session_settings_sample_rate_name(session_settings.sample_rate));
            break;
        case row_audio_latency:
            snprintf(buf, buf_len, "%s", session_settings_audio_latency_name(session_settings.audio_latency_profile));
            break;
        case row_audio_period:
            snprintf(buf, buf_len, "%s", session_settings_audio_period_name(session_settings.audio_period_frames));
            break;
        case row_audio_filter:
            snprintf(buf, buf_len, "%s", session_settings_audio_filter_name(session_settings.audio_filter));
            break;
        case row_audio_rate_control:
            snprintf(buf, buf_len, "%s", session_settings_audio_rate_control_name(session_settings.audio_rate_control));
            break;
        case row_speed_limiter:
            snprintf(buf, buf_len, "%s", session_settings_speed_limiter_name(session_settings.speed_limiter));
            break;
        default:
            buf[0] = '\0';
            break;
    }
}

static void cycle_row(const int index, const int direction) {
    switch (index) {
        case row_volume:
            session_settings_cycle_volume(direction);
            break;
        case row_sample_rate:
            session_settings_cycle_sample_rate(direction);
            break;
        case row_audio_latency:
            session_settings_cycle_audio_latency(direction);
            break;
        case row_audio_period:
            session_settings_cycle_audio_period(direction);
            break;
        case row_audio_filter:
            session_settings_cycle_audio_filter(direction);
            break;
        case row_audio_rate_control:
            session_settings_cycle_audio_rate_control(direction);
            break;
        case row_speed_limiter:
            session_settings_cycle_speed_limiter(direction);
            break;
        default:
            break;
    }
}

static void closed(void) {
    settings_menu_reopen_sound();
}

static submenu self;

static int row_can_cycle(const int index) {
    return index != row_audio_filter || capable(cap_extra_processing);
}

static const submenu_def def = {
    .labels = row_labels,
    .glyphs = row_glyphs,
    .help = row_help,
    .row_count = row_count,
    .value_text = row_value_text,
    .cycle = cycle_row,
    .row_can_cycle = row_can_cycle,
    .closed = closed,
    .save_title = lang.muxretro.save.sound_title,
    .save_desc = lang.muxretro.save.sound_desc,
};

void sound_menu_init(void) {
    submenu_init(&self, &def);
}

void sound_menu_open(void) {
    submenu_open(&self);
}

int sound_menu_is_active(void) {
    return submenu_is_active(&self);
}

void sound_menu_tick(void) {
    submenu_tick(&self);
}

const submenu_def *sound_menu_definition(void) {
    return &def;
}
