#include <stdio.h>
#include <common/config/capability.h>
#include "../../module/muxshare.h"
#include "../core/muxretro.h"
#include "settings.h"
#include "pages.h"
#include "submenu.h"

enum { row_fps = 0, row_playtime, row_header_visibility, row_idle_in_game, row_count };

static const char *row_labels[row_count] = {
    lang.muxretro.settings_screen.show_fps, lang.muxretro.settings_screen.show_playtime,
    lang.muxretro.settings_screen.header_visibility, lang.muxretro.settings_screen.idle_in_game
};

static const char *row_glyphs[row_count] = {"fpscounter", "playtime", "header", "pause"};

static const char *row_help[row_count] = {
    lang.muxretro.help.hud.show_fps, lang.muxretro.help.hud.show_playtime, lang.muxretro.help.hud.header_visibility,
    lang.muxretro.help.hud.idle_in_game
};

static void row_value_text(const int index, char *buf, const size_t buf_len) {
    switch (index) {
        case row_fps:
            snprintf(buf, buf_len, "%s", session_settings_show_fps_name(session_settings.show_fps));
            break;
        case row_playtime:
            snprintf(buf, buf_len, "%s", session_settings.show_playtime ? lang.generic.enabled : lang.generic.disabled);
            break;
        case row_header_visibility:
            snprintf(buf, buf_len, "%s", session_settings_header_visibility_name(session_settings.header_visibility));
            break;
        case row_idle_in_game:
            snprintf(buf, buf_len, "%s", session_settings.idle_in_game ? lang.generic.enabled : lang.generic.disabled);
            break;
        default:
            buf[0] = '\0';
            break;
    }
}

static void cycle_row(const int index, const int direction) {
    switch (index) {
        case row_fps:
            session_settings_cycle_fps(direction);
            break;
        case row_playtime:
            session_settings_cycle_show_playtime(direction);
            break;
        case row_header_visibility:
            session_settings_cycle_header_visibility(direction);
            break;
        case row_idle_in_game:
            session_settings_cycle_idle_in_game(direction);
            break;
        default:
            break;
    }
}

static int row_can_cycle(const int index) {
    return index == row_idle_in_game || capable(cap_onscreen);
}

static void closed(void) {
    settings_menu_reopen_hud();
}

static submenu self;

static const submenu_def def = {
    .labels = row_labels,
    .glyphs = row_glyphs,
    .help = row_help,
    .row_count = row_count,
    .value_text = row_value_text,
    .cycle = cycle_row,
    .row_can_cycle = row_can_cycle,
    .closed = closed,
    .save_title = lang.muxretro.save.hud_title,
    .save_desc = lang.muxretro.save.hud_desc,
};

void hud_menu_init(void) {
    submenu_init(&self, &def);
}

void hud_menu_open(void) {
    submenu_open(&self);
}

int hud_menu_is_active(void) {
    return submenu_is_active(&self);
}

void hud_menu_tick(void) {
    submenu_tick(&self);
}

const submenu_def *hud_menu_definition(void) {
    return &def;
}
