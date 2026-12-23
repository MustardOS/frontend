#include <math.h>
#include <common/config/capability.h>
#include <stdlib.h>
#include <common/platform/audio.h>
#include <common/platform/battery.h>
#include <common/config/config.h>
#include <common/content/switcher.h>
#include <common/display/datetime.h>
#include <common/platform/display.h>
#include <common/runtime/init.h>
#include <common/platform/input.h>
#include <common/runtime/log.h>
#include <common/base/options.h>
#include <common/display/theme.h>
#include <common/ui/common.h>
#include <common/ui/dialogue.h>
#include <common/ui/transition.h>
#include <common/ui/font.h>
#include <common/ui/glyph.h>
#include "../../module/muxshare.h"
#include "../state/gamestate.h"
#include "../state/patch.h"
#include "../cheevo/cheevo.h"
#include "../cheevo/ui_cheevo.h"
#include "../netplay/netplay.h"
#include "../netplay/ui_netplay.h"
#include "../link/link.h"
#include "../link/ui_link.h"
#include "../input/hotkeys.h"
#include "../core/muxretro.h"
#include "../core/core.h"
#include "../core/perf.h"
#include "../coreinfo/coreinfo.h"
#include "../input/nav_repeat.h"
#include "../input/rumble.h"
#include "../settings/settings.h"
#include "../video/colour.h"
#include "../video/image_writer.h"
#include "../video/overlay_bridge.h"
#include "cheats.h"
#include "ui_loading.h"

#define TOAST_DURATION_MS 2048
#define HEADER_FADE_MS    256
#define MENU_TAP_MS       400
#define PAUSE_ROW_MAX     20

#define TOAST_EFFECT_IN_MS   420
#define TOAST_EFFECT_OUT_MS  240
#define TOAST_EFFECT_GLOW_MS 1200
#define TOAST_EFFECT_COLOUR  0xFFC73C

static uint32_t toast_expire_tick = 0;
static int toast_active = 0;
static uint32_t toast_effect_start = 0;
static uint32_t toast_effect_deadline = 0;
static int toast_effect_active = 0;

static uint32_t header_fade_start_tick = 0;
static int header_fading = 0;
static int header_fade_played = 0;

static int active = 0;

static uint64_t prev_nav_mask = 0;
static lv_obj_t *dim_overlay = NULL;
static lv_obj_t *ui_lbl_fps = NULL;
static lv_obj_t *ui_lbl_gb_slot = NULL;
static lv_obj_t *ui_img_gb_slot_glyph = NULL;
static lv_obj_t *ui_img_fps_glyph = NULL;
static lv_obj_t *ui_lbl_speed_mode = NULL;
static lv_obj_t *ui_lbl_playtime = NULL;
static lv_obj_t *ui_img_playtime_glyph = NULL;
static lv_obj_t *ui_lbl_break = NULL;
static lv_obj_t *ui_bar_timeline = NULL;
static lv_obj_t *ui_timeline_fill = NULL;
static int timeline_progress_shown = -1;
static int timeline_bar_layout = -1;
static uint32_t playtime_started = 0;
static uint32_t playtime_shown = UINT32_MAX;
static lv_obj_t *ui_img_speed_glyph = NULL;
static lv_obj_t *ui_img_toast_glyph = NULL;

static int has_disc_control = 0;
static int row_resume;
static int row_game_state;
static int row_netplay;
static int row_game_link;
static int row_cheevo;
static int row_disc_control;
static int row_cheats;
static int row_patches;
static int row_content_switch;
static int row_settings;
static int row_information;
static int row_restart;
static int row_quit;
static int row_count;
static int *remembered_row = NULL;
static mux_dialogue destructive_dlg;
static int content_switch_active;
static int content_switch_requested;
static content_switch_list content_switch_items;

typedef enum { destructive_none = 0, destructive_restart, destructive_quit } destructive_action;
static destructive_action pending_destructive_action = destructive_none;

static void compute_row_indices(void) {
    has_disc_control = mux_retro_disk_get_num_images() > 1;

    if (core_child_process_lost()) {
        row_resume = row_game_state = row_netplay = row_cheevo = row_game_link = -1;
        row_disc_control = row_cheats = row_patches = row_content_switch = row_settings = -1;
        row_information = 0;
        row_restart = 1;
        row_quit = 2;
        row_count = 3;
        return;
    }

    int i = 0;
    row_resume = i++;
    row_game_state = state_saves_allowed() ? i++ : -1;
    row_netplay =
        device.board.has_network && coreinfo_feature_enabled(coreinfo_feature_netplay) && state_saves_supported() ? i++
                                                                                                                  : -1;
    row_cheevo = device.board.has_network && cheevo_is_configured() && cheevo_has_game_entries() ? i++ : -1;
    row_game_link = link_is_supported() && !netplay_is_active() ? i++ : -1;
    row_disc_control = has_disc_control && !netplay_is_active() ? i++ : -1;
    row_cheats = cheats_supported() && !netplay_is_active() ? i++ : -1;
    row_patches = patch_manual_count > 0 && !netplay_is_active() ? i++ : -1;
    row_content_switch = !netplay_is_active() && !link_is_engaged() ? i++ : -1;
    row_settings = i++;
    row_information = i++;
    row_restart = i++;
    row_quit = i++;
    row_count = i;
}

static int perform_restart(void) {
    loading_message_show(lang.muxretro.content_restarting);
    core_restart_requested = 1;
    return 1;
}

static int perform_quit(void) {
    if (!video_bridge_power_off() && config.visual.blackfade) fade_out_screen_forced();
    return 1;
}

static void request_destructive_action(const destructive_action action) {
    pending_destructive_action = action;
    dialogue_set_description(
        &destructive_dlg,
        action == destructive_restart ? lang.muxretro.help.pause.restart : lang.muxretro.help.pause.quit
    );
    dialogue_open(&destructive_dlg, &theme);
}

static nav_repeat_t rpt_up = {0};
static nav_repeat_t rpt_down = {0};

static uint32_t menu_press_tick = 0;
static int menu_was_down = 0;
static int menu_armed = 0;
static int menu_tap_pending = 0;
static int menu_prev_active = 0;

static uint64_t current_nav_mask(void) {
    const int confirm = mux_input_pressed(mux_input_a);
    const int back = mux_input_pressed(mux_input_b);

    return (nav_dir_bits() & (BIT(0) | BIT(1))) | (confirm ? BIT(2) : 0) | (back ? BIT(3) : 0) | nav_mask_page();
}

void pause_menu_sync_input_mask(void) {
    prev_nav_mask = current_nav_mask();
}

static void pause_menu_menu_key_tick(const uint32_t now) {
    menu_tap_pending = 0;

    const int down = mux_input_pressed(mux_input_menu);

    if (active != menu_prev_active) {
        menu_prev_active = active;
        menu_was_down = down;
        menu_armed = 0;
    }

    if (!active) {
        menu_was_down = down;
        return;
    }

    if (down && !menu_was_down) {
        menu_press_tick = now;
        menu_armed = 1;
    } else if (!down && menu_was_down) {
        if (menu_armed && now - menu_press_tick < MENU_TAP_MS) menu_tap_pending = 1;
        menu_armed = 0;
    }

    menu_was_down = down;
}

int pause_menu_take_menu_tap(void) {
    const int tap = menu_tap_pending;
    menu_tap_pending = 0;

    return tap;
}

int pause_menu_help_input(const int scroll_up, const int scroll_down, const int dismiss) {
    if (!msgbox_active) return 0;

    if (scroll_up) {
        scroll_help_content(1, 0);
    } else if (scroll_down) {
        scroll_help_content(-1, 0);
    } else if (dismiss) {
        handle_msgbox_dismiss();
    }

    return 1;
}

int pause_menu_peek_allowed(void) {
    const int held = menu_armed && SDL_GetTicks() - menu_press_tick >= MENU_TAP_MS;

    return active && held && (settings_menu_is_active() || manual_menu_is_active());
}

static void create_dim_overlay(void) {
    dim_overlay = lv_obj_create(ui_screen);
    lv_obj_remove_style_all(dim_overlay);
    lv_obj_set_size(dim_overlay, device.mux.width, device.mux.height);
    lv_obj_center(dim_overlay);
    lv_obj_clear_flag(dim_overlay, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(dim_overlay, 0, MU_OBJ_MAIN_DEFAULT);
    lv_obj_set_style_border_width(dim_overlay, 0, MU_OBJ_MAIN_DEFAULT);
    lv_obj_set_style_bg_color(dim_overlay, lv_color_hex(0x000000), MU_OBJ_MAIN_DEFAULT);
    lv_obj_set_style_bg_opa(dim_overlay, 200, MU_OBJ_MAIN_DEFAULT);

    lv_obj_move_background(dim_overlay);
}

static void set_corner_glyph(lv_obj_t *img, const char *glyph_name) {
    char embed[MAX_BUFFER_SIZE];
    if (get_glyph_path("muxretro", glyph_name, embed, sizeof(embed))) {
        set_footer_glyph_image(img, embed);

        lv_obj_set_style_img_opa(img, (lv_opa_t) theme.list_default.glyph_alpha, MU_OBJ_MAIN_DEFAULT);
        lv_obj_set_style_img_recolor(img, lv_color_hex(theme.list_default.glyph_recolour), MU_OBJ_MAIN_DEFAULT);
        lv_obj_set_style_img_recolor_opa(img, (lv_opa_t) theme.list_default.glyph_recolour_alpha, MU_OBJ_MAIN_DEFAULT);

        lv_obj_clear_flag(img, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(img, LV_OBJ_FLAG_HIDDEN);
    }
}

static lv_obj_t *
create_corner_indicator(const lv_align_t align, const lv_coord_t x_ofs, const lv_coord_t y_ofs, lv_obj_t **out_glyph) {
    lv_obj_t *panel = lv_obj_create(ui_screen);
    lv_obj_set_size(panel, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(panel, lv_color_hex(0x000000), MU_OBJ_MAIN_DEFAULT);
    lv_obj_set_style_bg_opa(panel, 140, MU_OBJ_MAIN_DEFAULT);
    lv_obj_set_style_pad_all(panel, 4, MU_OBJ_MAIN_DEFAULT);
    lv_obj_set_style_pad_column(panel, 4, MU_OBJ_MAIN_DEFAULT);
    lv_obj_set_style_radius(panel, 4, MU_OBJ_MAIN_DEFAULT);
    lv_obj_clear_flag(panel, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(panel, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_align(panel, align, x_ofs, y_ofs);

    lv_obj_move_foreground(panel);

    *out_glyph = lv_img_create(panel);

    return panel;
}

static void reflow_bottom_right(void);

static void create_gb_slot_label(void) {
    lv_obj_t *panel = create_corner_indicator(LV_ALIGN_BOTTOM_RIGHT, -4, -4, &ui_img_gb_slot_glyph);
    set_corner_glyph(ui_img_gb_slot_glyph, "controller");
    load_font_section(FONT_FOOTER_DIR, panel);

    ui_lbl_gb_slot = lv_label_create(panel);
    lv_obj_set_style_text_color(ui_lbl_gb_slot, lv_color_hex(theme.footer.text), MU_OBJ_MAIN_DEFAULT);
    lv_obj_set_style_text_opa(ui_lbl_gb_slot, theme.footer.text_alpha, MU_OBJ_MAIN_DEFAULT);
    lv_label_set_text(ui_lbl_gb_slot, "");

    lv_obj_add_flag(panel, LV_OBJ_FLAG_HIDDEN);
}

void pause_menu_refresh_gb_slot(void) {
    if (!ui_lbl_gb_slot) return;

    lv_obj_t *panel = lv_obj_get_parent(ui_lbl_gb_slot);

    if (!link_single_screen() || active) {
        lv_obj_add_flag(panel, LV_OBJ_FLAG_HIDDEN);
        return;
    }

    char slot_text[16];
    snprintf(slot_text, sizeof(slot_text), lang.muxretro.link.slot_label, link_get_focus() + 1);
    lv_label_set_text(ui_lbl_gb_slot, slot_text);

    lv_obj_clear_flag(panel, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(panel);
    reflow_bottom_right();
}

static void create_fps_label(void) {
    lv_obj_t *ui_pnl_fps = create_corner_indicator(LV_ALIGN_BOTTOM_LEFT, 4, -4, &ui_img_fps_glyph);
    set_corner_glyph(ui_img_fps_glyph, "fps");
    load_font_section(FONT_FOOTER_DIR, ui_pnl_fps);

    ui_lbl_fps = lv_label_create(ui_pnl_fps);
    lv_obj_set_style_text_color(ui_lbl_fps, lv_color_hex(theme.footer.text), MU_OBJ_MAIN_DEFAULT);
    lv_obj_set_style_text_opa(ui_lbl_fps, theme.footer.text_alpha, MU_OBJ_MAIN_DEFAULT);
    lv_label_set_text(ui_lbl_fps, "");

    if (!session_settings.show_fps) lv_obj_add_flag(lv_obj_get_parent(ui_lbl_fps), LV_OBJ_FLAG_HIDDEN);
}

void pause_menu_set_fps_visible(const int visible) {
    if (!ui_lbl_fps) return;
    lv_obj_t *panel = lv_obj_get_parent(ui_lbl_fps);
    if (visible && !active) {
        lv_obj_clear_flag(panel, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(panel, LV_OBJ_FLAG_HIDDEN);
    }
}

void pause_menu_set_fps_text(const char *text) {
    if (!ui_lbl_fps) return;
    lv_label_set_text(ui_lbl_fps, text);
}

static lv_coord_t stack_panel(lv_obj_t *label, const lv_coord_t offset) {
    if (!label) return offset;

    lv_obj_t *panel = lv_obj_get_parent(label);
    if (lv_obj_has_flag(panel, LV_OBJ_FLAG_HIDDEN)) return offset;

    lv_obj_align(panel, LV_ALIGN_BOTTOM_RIGHT, -4, offset);
    lv_obj_update_layout(panel);

    return offset - lv_obj_get_height(panel) - 4;
}

static void reflow_bottom_right(void) {
    lv_coord_t offset = -4;

    offset = stack_panel(ui_lbl_gb_slot, offset);
    offset = stack_panel(ui_lbl_playtime, offset);
    offset = stack_panel(ui_lbl_break, offset);

    if (ui_lbl_speed_mode) lv_obj_align(lv_obj_get_parent(ui_lbl_speed_mode), LV_ALIGN_BOTTOM_RIGHT, -4, offset);
}

static void format_playtime(const uint32_t seconds, char *buf, const size_t buf_len) {
    const uint32_t days = seconds / 86400;
    const uint32_t hours = seconds / 3600 % 24;
    const uint32_t minutes = seconds / 60 % 60;

    if (days > 0) {
        snprintf(buf, buf_len, "%ud %02u:%02u:%02u", days, hours, minutes, seconds % 60);
    } else if (seconds >= 3600) {
        snprintf(buf, buf_len, "%02u:%02u:%02u", hours, minutes, seconds % 60);
    } else {
        snprintf(buf, buf_len, "%02u:%02u", minutes, seconds % 60);
    }
}

static const char break_notice_hex[] = "506c656173652074616b65206120627265616b21";

static int hex_nibble(const char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;

    return -1;
}

static void decode_hex(const char *hex, char *out, const size_t out_len) {
    size_t written = 0;

    while (hex[0] && hex[1] && written + 1 < out_len) {
        const int high = hex_nibble(hex[0]);
        const int low = hex_nibble(hex[1]);
        if (high < 0 || low < 0) break;

        out[written++] = (char) (high << 4 | low);
        hex += 2;
    }

    out[written] = '\0';
}

static void create_break_label(void) {
    lv_obj_t *glyph = NULL;
    lv_obj_t *panel = create_corner_indicator(LV_ALIGN_BOTTOM_RIGHT, -4, -4, &glyph);
    lv_obj_add_flag(glyph, LV_OBJ_FLAG_HIDDEN);

    ui_lbl_break = lv_label_create(panel);
    lv_obj_set_style_text_font(ui_lbl_break, LV_FONT_DEFAULT, MU_OBJ_MAIN_DEFAULT);
    lv_obj_set_style_text_color(ui_lbl_break, lv_color_hex(theme.footer.text), MU_OBJ_MAIN_DEFAULT);
    lv_obj_set_style_text_opa(ui_lbl_break, theme.footer.text_alpha, MU_OBJ_MAIN_DEFAULT);
    char notice[32];
    decode_hex(break_notice_hex, notice, sizeof(notice));
    lv_label_set_text(ui_lbl_break, notice);

    lv_obj_add_flag(panel, LV_OBJ_FLAG_HIDDEN);
}

static void create_playtime_label(void) {
    lv_obj_t *ui_pnl_playtime = create_corner_indicator(LV_ALIGN_BOTTOM_RIGHT, -4, -4, &ui_img_playtime_glyph);
    set_corner_glyph(ui_img_playtime_glyph, "playtime");
    load_font_section(FONT_FOOTER_DIR, ui_pnl_playtime);

    ui_lbl_playtime = lv_label_create(ui_pnl_playtime);
    lv_obj_set_style_text_color(ui_lbl_playtime, lv_color_hex(theme.footer.text), MU_OBJ_MAIN_DEFAULT);
    lv_obj_set_style_text_opa(ui_lbl_playtime, theme.footer.text_alpha, MU_OBJ_MAIN_DEFAULT);
    lv_label_set_text(ui_lbl_playtime, "00:00:00");

    if (!session_settings.show_playtime) lv_obj_add_flag(ui_pnl_playtime, LV_OBJ_FLAG_HIDDEN);
}

void pause_menu_playtime_reset(void) {
    playtime_started = SDL_GetTicks();
    playtime_shown = UINT32_MAX;

    const char *offset = getenv("MUX_RETRO_PLAYTIME_OFFSET");
    if (!offset || !*offset) return;

    const long seconds = strtol(offset, NULL, 10);
    if (seconds <= 0 || seconds > 4000000) return;

    playtime_started -= (uint32_t) seconds * 1000U;
    LOG_WARN(mux_module, "playtime: MUX_RETRO_PLAYTIME_OFFSET is set, starting the counter at %ld seconds", seconds);
}

static void pause_menu_playtime_tick(void) {
    if (!ui_lbl_playtime) return;

    lv_obj_t *panel = lv_obj_get_parent(ui_lbl_playtime);
    lv_obj_t *notice = ui_lbl_break ? lv_obj_get_parent(ui_lbl_break) : NULL;

    const int want_visible = session_settings.show_playtime && !active;
    const int is_visible = !lv_obj_has_flag(panel, LV_OBJ_FLAG_HIDDEN);

    if (want_visible != is_visible) {
        if (want_visible) {
            lv_obj_clear_flag(panel, LV_OBJ_FLAG_HIDDEN);
            playtime_shown = UINT32_MAX;
        } else {
            lv_obj_add_flag(panel, LV_OBJ_FLAG_HIDDEN);
            if (notice) lv_obj_add_flag(notice, LV_OBJ_FLAG_HIDDEN);
        }

        reflow_bottom_right();
    }

    if (!want_visible) return;

    const uint32_t elapsed = (SDL_GetTicks() - playtime_started) / 1000;
    if (elapsed == playtime_shown) return;
    playtime_shown = elapsed;

    char buf[24];
    format_playtime(elapsed, buf, sizeof(buf));
    lv_label_set_text(ui_lbl_playtime, buf);

    if (!notice) return;

    const int earned = elapsed >= 86400;
    const int shown = !lv_obj_has_flag(notice, LV_OBJ_FLAG_HIDDEN);
    if (earned == shown) return;

    if (earned) {
        lv_obj_clear_flag(notice, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(notice, LV_OBJ_FLAG_HIDDEN);
    }

    reflow_bottom_right();
}

static void create_speed_mode_label(void) {
    lv_obj_t *ui_pnl_speed_mode = create_corner_indicator(LV_ALIGN_BOTTOM_RIGHT, -4, -4, &ui_img_speed_glyph);
    load_font_section(FONT_FOOTER_DIR, ui_pnl_speed_mode);

    ui_lbl_speed_mode = lv_label_create(ui_pnl_speed_mode);
    lv_obj_set_style_text_color(ui_lbl_speed_mode, lv_color_hex(theme.footer.text), MU_OBJ_MAIN_DEFAULT);
    lv_obj_set_style_text_opa(ui_lbl_speed_mode, theme.footer.text_alpha, MU_OBJ_MAIN_DEFAULT);
    lv_label_set_text(ui_lbl_speed_mode, "");

    lv_obj_add_flag(ui_pnl_speed_mode, LV_OBJ_FLAG_HIDDEN);
}

static int timeline_bar_reversed(const int mode) {
    return mode >= timeline_bar_bottom_reversed;
}

static int timeline_bar_vertical(const int mode) {
    return mode == timeline_bar_left || mode == timeline_bar_right || mode == timeline_bar_left_reversed
           || mode == timeline_bar_right_reversed;
}

static void create_timeline_bar(void) {
    ui_bar_timeline = lv_obj_create(ui_screen);
    lv_obj_remove_style_all(ui_bar_timeline);
    lv_obj_clear_flag(ui_bar_timeline, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(ui_bar_timeline, lv_color_hex(theme.bar.progress_main_background), MU_OBJ_MAIN_DEFAULT);
    lv_obj_set_style_bg_opa(
        ui_bar_timeline, (lv_opa_t) (theme.bar.progress_main_background_alpha / 2), MU_OBJ_MAIN_DEFAULT
    );

    ui_timeline_fill = lv_obj_create(ui_bar_timeline);
    lv_obj_remove_style_all(ui_timeline_fill);
    lv_obj_clear_flag(ui_timeline_fill, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(
        ui_timeline_fill, lv_color_hex(theme.bar.progress_active_background), MU_OBJ_MAIN_DEFAULT
    );
    lv_obj_set_style_bg_opa(ui_timeline_fill, theme.bar.progress_active_background_alpha, MU_OBJ_MAIN_DEFAULT);

    timeline_bar_layout = -1;
    lv_obj_add_flag(ui_bar_timeline, LV_OBJ_FLAG_HIDDEN);
}

static void layout_timeline_bar(const int mode) {
    const int thickness = 3;

    switch (mode) {
        case timeline_bar_top:
        case timeline_bar_top_reversed:
            lv_obj_set_size(ui_bar_timeline, device.mux.width, thickness);
            lv_obj_align(ui_bar_timeline, LV_ALIGN_TOP_LEFT, 0, 0);
            break;
        case timeline_bar_left:
        case timeline_bar_left_reversed:
            lv_obj_set_size(ui_bar_timeline, thickness, device.mux.height);
            lv_obj_align(ui_bar_timeline, LV_ALIGN_TOP_LEFT, 0, 0);
            break;
        case timeline_bar_right:
        case timeline_bar_right_reversed:
            lv_obj_set_size(ui_bar_timeline, thickness, device.mux.height);
            lv_obj_align(ui_bar_timeline, LV_ALIGN_TOP_RIGHT, 0, 0);
            break;
        default:
            lv_obj_set_size(ui_bar_timeline, device.mux.width, thickness);
            lv_obj_align(ui_bar_timeline, LV_ALIGN_BOTTOM_LEFT, 0, 0);
            break;
    }

    if (timeline_bar_vertical(mode)) {
        lv_obj_set_size(ui_timeline_fill, thickness, 0);
        lv_obj_align(ui_timeline_fill, LV_ALIGN_TOP_MID, 0, 0);
    } else {
        lv_obj_set_size(ui_timeline_fill, 0, thickness);
        lv_obj_align(ui_timeline_fill, LV_ALIGN_LEFT_MID, 0, 0);
    }

    timeline_bar_layout = mode;
    timeline_progress_shown = -1;
}

void pause_menu_set_timeline_progress(const int visible, int progress) {
    if (!ui_bar_timeline) return;

    const int mode = session_settings.timeline_bar;
    const int want_visible = visible && !active && mode > timeline_bar_off && mode < timeline_bar_count;
    if (!want_visible) {
        if (!lv_obj_has_flag(ui_bar_timeline, LV_OBJ_FLAG_HIDDEN)) lv_obj_add_flag(ui_bar_timeline, LV_OBJ_FLAG_HIDDEN);
        timeline_progress_shown = -1;
        return;
    }

    if (mode != timeline_bar_layout) layout_timeline_bar(mode);

    const int was_hidden = lv_obj_has_flag(ui_bar_timeline, LV_OBJ_FLAG_HIDDEN);
    if (progress < 0) progress = 0;
    if (progress > 1000) progress = 1000;
    if (progress != timeline_progress_shown) {
        const int filled = timeline_bar_reversed(mode) ? 1000 - progress : progress;
        if (timeline_bar_vertical(mode))
            lv_obj_set_height(ui_timeline_fill, (lv_coord_t) (device.mux.height * filled / 1000));
        else
            lv_obj_set_width(ui_timeline_fill, (lv_coord_t) (device.mux.width * filled / 1000));
        timeline_progress_shown = progress;
    }

    if (was_hidden) {
        lv_obj_clear_flag(ui_bar_timeline, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(ui_bar_timeline);
    }
}

void pause_menu_set_speed_indicator(const char *text, const char *glyph) {
    if (!ui_lbl_speed_mode) return;
    lv_obj_t *panel = lv_obj_get_parent(ui_lbl_speed_mode);

    if (!text || !text[0] || !capable(cap_onscreen)) {
        lv_obj_add_flag(panel, LV_OBJ_FLAG_HIDDEN);
        return;
    }

    if (glyph) set_corner_glyph(ui_img_speed_glyph, glyph);

    lv_label_set_text(ui_lbl_speed_mode, text);
    reflow_bottom_right();
    lv_obj_clear_flag(panel, LV_OBJ_FLAG_HIDDEN);
}

static void set_toast_glyph(const char *glyph) {
    if (!ui_img_toast_glyph) return;
    if (!glyph || !glyph[0]) {
        lv_obj_add_flag(ui_img_toast_glyph, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_width(ui_lbl_message, device.mux.width - 50);
        return;
    }

    char embed[MAX_BUFFER_SIZE];
    if (!get_glyph_path("muxretro", glyph, embed, sizeof(embed))) {
        lv_obj_add_flag(ui_img_toast_glyph, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_width(ui_lbl_message, device.mux.width - 50);
        return;
    }

    set_list_glyph_image(ui_img_toast_glyph, embed);
    lv_obj_set_style_img_recolor(ui_img_toast_glyph, lv_color_hex(theme.message.text), MU_OBJ_MAIN_DEFAULT);
    lv_obj_set_style_img_recolor_opa(ui_img_toast_glyph, theme.message.text_alpha, MU_OBJ_MAIN_DEFAULT);
    lv_obj_clear_flag(ui_img_toast_glyph, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_width(ui_lbl_message, device.mux.width - 50 - theme.mux.item.height);
}

static void toast_effect_end(void) {
    if (!toast_effect_active) return;
    toast_effect_active = 0;

    lv_obj_set_style_translate_y(ui_pnl_message, 0, MU_OBJ_MAIN_DEFAULT);
    lv_obj_set_style_opa(ui_pnl_message, LV_OPA_COVER, MU_OBJ_MAIN_DEFAULT);
    lv_obj_set_style_border_color(ui_pnl_message, lv_color_hex(theme.message.border), MU_OBJ_MAIN_DEFAULT);
    lv_obj_set_style_border_opa(ui_pnl_message, theme.message.border_alpha, MU_OBJ_MAIN_DEFAULT);
    lv_img_set_zoom(ui_img_toast_glyph, LV_IMG_ZOOM_NONE);
}

static void toast_effect_frame(const uint32_t now) {
    const uint32_t elapsed = now - toast_effect_start;
    const uint32_t remaining = MU_TICKS_PASSED(now, toast_expire_tick) ? 0 : toast_expire_tick - now;
    const int still = config.visual.reduce_motion;

    float shown = 1.0f;
    if (elapsed < TOAST_EFFECT_IN_MS) shown = (float) elapsed / TOAST_EFFECT_IN_MS;
    if (remaining < TOAST_EFFECT_OUT_MS) shown = fminf(shown, (float) remaining / TOAST_EFFECT_OUT_MS);

    const float away = (1.0f - shown) * (1.0f - shown) * (1.0f - shown);
    const lv_coord_t travel = still ? 0 : lv_obj_get_height(ui_pnl_message);
    lv_obj_set_style_translate_y(ui_pnl_message, (lv_coord_t) lroundf(away * (float) travel), MU_OBJ_MAIN_DEFAULT);
    lv_obj_set_style_opa(ui_pnl_message, (lv_opa_t) lroundf(fminf(1.0f, shown * 1.6f) * 255.0f), MU_OBJ_MAIN_DEFAULT);

    if (!still) {
        const float pop = elapsed < TOAST_EFFECT_IN_MS ? sinf(shown * (float) M_PI) * 0.35f : 0.0f;
        lv_img_set_zoom(ui_img_toast_glyph, (uint16_t) lroundf(LV_IMG_ZOOM_NONE * (1.0f + pop)));
    }

    const float glow = elapsed < TOAST_EFFECT_GLOW_MS ? 1.0f - (float) elapsed / TOAST_EFFECT_GLOW_MS : 0.0f;
    lv_obj_set_style_border_opa(ui_pnl_message, (lv_opa_t) lroundf(120.0f + glow * 135.0f), MU_OBJ_MAIN_DEFAULT);
}

static void toast_effect_begin(void) {
    toast_effect_active = 1;
    toast_effect_start = SDL_GetTicks();
    toast_effect_deadline = toast_effect_start;

    const lv_color_t gold = lv_color_hex(TOAST_EFFECT_COLOUR);
    lv_obj_set_style_border_color(ui_pnl_message, gold, MU_OBJ_MAIN_DEFAULT);
    lv_obj_set_style_img_recolor(ui_img_toast_glyph, gold, MU_OBJ_MAIN_DEFAULT);
    lv_obj_set_style_img_recolor_opa(ui_img_toast_glyph, LV_OPA_COVER, MU_OBJ_MAIN_DEFAULT);
}

static void toast_effect_tick(const uint32_t now) {
    if (!toast_effect_active || !MU_TICKS_PASSED(now, toast_effect_deadline)) return;
    toast_effect_deadline = now + 16;

    const uint32_t elapsed = now - toast_effect_start;
    const int leaving = MU_TICKS_PASSED(now + TOAST_EFFECT_OUT_MS, toast_expire_tick);
    static int settled = 0;
    if (elapsed >= TOAST_EFFECT_GLOW_MS && !leaving) {
        if (settled) return;
        settled = 1;
    } else {
        settled = 0;
    }

    toast_effect_frame(now);
}

static void show_glyph_toast(const char *msg, const char *glyph, uint32_t duration_ms, int effect);

void pause_menu_show_glyph_toast_timed(const char *msg, const char *glyph, const uint32_t duration_ms) {
    show_glyph_toast(msg, glyph, duration_ms, 0);
}

void pause_menu_show_achievement_toast(const char *msg, const uint32_t duration_ms) {
    show_glyph_toast(msg, "trophy", duration_ms, config.visual.pickles_achievement);
}

static void show_glyph_toast(const char *msg, const char *glyph, const uint32_t duration_ms, const int effect) {
    if (!ui_pnl_message || !ui_lbl_message || !capable(cap_notification)) return;
    toast_effect_end();

    const int ui_was_hidden = !active && display_ui_is_hidden();
    if (ui_was_hidden) display_clear_ui_layer();

    set_toast_glyph(glyph);
    lv_label_set_text(ui_lbl_message, msg);
    lv_obj_clear_flag(ui_pnl_message, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_opa(ui_pnl_message, LV_OPA_COVER, MU_OBJ_MAIN_DEFAULT);
    lv_obj_move_foreground(ui_pnl_message);

    lv_obj_mark_layout_as_dirty(ui_pnl_message);
    lv_obj_update_layout(ui_pnl_message);

    if (active && !effect) transition_panel_play_in(ui_pnl_message, config.visual.element_transition);
    toast_expire_tick = SDL_GetTicks() + duration_ms;
    toast_active = 1;
    if (effect) {
        toast_effect_begin();
        toast_effect_frame(toast_effect_start);
    }

    lv_obj_invalidate(ui_screen);
    if (!active) {
        display_set_ui_hidden(0);
        const uint64_t present_before_refresh = display_present_serial();
        lv_refr_now(NULL);
        if (display_present_serial() == present_before_refresh) display_composite_frame();
    }
}

void pause_menu_show_toast_timed(const char *msg, const uint32_t duration_ms) {
    pause_menu_show_glyph_toast_timed(msg, NULL, duration_ms);
}

void pause_menu_show_toast(const char *msg) {
    pause_menu_show_toast_timed(msg, TOAST_DURATION_MS);
}

void pause_menu_clear_toast(void) {
    if (!toast_active) return;

    toast_effect_end();
    lv_obj_add_flag(ui_pnl_message, LV_OBJ_FLAG_HIDDEN);
    lv_obj_invalidate(ui_screen);
    toast_active = 0;
}

static void pause_menu_toast_tick(const uint32_t now) {
    if (!toast_active) return;
    if (!MU_TICKS_PASSED(now, toast_expire_tick)) {
        toast_effect_tick(now);
        return;
    }

    toast_effect_end();
    lv_obj_add_flag(ui_pnl_message, LV_OBJ_FLAG_HIDDEN);
    lv_obj_invalidate(ui_screen);
    toast_active = 0;
}

static void apply_gameplay_header_overlay(void) {
    if (session_settings.header_visibility == header_visibility_none) {
        lv_obj_add_flag(ui_pnl_header, LV_OBJ_FLAG_HIDDEN);
        header_fading = 0;
        return;
    }

    lv_obj_clear_flag(ui_pnl_header, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_bg_opa(ui_pnl_header, 0, MU_OBJ_MAIN_DEFAULT);

    lv_obj_add_flag(ui_lbl_title, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(ui_sta_bluetooth, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(ui_sta_network, LV_OBJ_FLAG_HIDDEN);

    const int show_clock = session_settings.header_visibility == header_visibility_clock
                           || session_settings.header_visibility == header_visibility_both;
    const int show_battery = session_settings.header_visibility == header_visibility_battery
                             || session_settings.header_visibility == header_visibility_both;

    if (show_clock) {
        lv_obj_clear_flag(ui_lbl_datetime, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(ui_lbl_datetime, LV_OBJ_FLAG_HIDDEN);
    }

    if (show_battery) {
        switch (config.visual.battery) {
            case 1: // Text Only
                lv_obj_add_flag(ui_sta_capacity, LV_OBJ_FLAG_HIDDEN);
                lv_obj_clear_flag(ui_lbl_battery_percent, LV_OBJ_FLAG_HIDDEN);
                break;
            case 2: // Text + Icon
                lv_obj_clear_flag(ui_sta_capacity, LV_OBJ_FLAG_HIDDEN);
                lv_obj_clear_flag(ui_lbl_battery_percent, LV_OBJ_FLAG_HIDDEN);
                break;
            case 3: // Hidden
                lv_obj_add_flag(ui_sta_capacity, LV_OBJ_FLAG_HIDDEN);
                lv_obj_add_flag(ui_lbl_battery_percent, LV_OBJ_FLAG_HIDDEN);
                break;
            default: // Icon Only (0)
                lv_obj_clear_flag(ui_sta_capacity, LV_OBJ_FLAG_HIDDEN);
                lv_obj_add_flag(ui_lbl_battery_percent, LV_OBJ_FLAG_HIDDEN);
                break;
        }
    } else {
        lv_obj_add_flag(ui_sta_capacity, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(ui_lbl_battery_percent, LV_OBJ_FLAG_HIDDEN);
    }

    datetime_task(NULL);
    battery_capacity_task(NULL);

    if (header_fade_played) {
        lv_obj_set_style_opa(ui_pnl_header, LV_OPA_COVER, MU_OBJ_MAIN_DEFAULT);
        return;
    }
    header_fade_played = 1;

    header_fade_start_tick = SDL_GetTicks();
    header_fading = 1;
    lv_obj_set_style_opa(ui_pnl_header, LV_OPA_TRANSP, MU_OBJ_MAIN_DEFAULT);
}

static void pause_menu_header_fade_tick(const uint32_t now) {
    if (!header_fading) return;

    const uint32_t elapsed = now - header_fade_start_tick;
    if (elapsed >= HEADER_FADE_MS) {
        lv_obj_set_style_opa(ui_pnl_header, LV_OPA_COVER, MU_OBJ_MAIN_DEFAULT);
        header_fading = 0;
        return;
    }

    lv_obj_set_style_opa(ui_pnl_header, (lv_opa_t) (255 * elapsed / HEADER_FADE_MS), MU_OBJ_MAIN_DEFAULT);
}

void pause_menu_service_tick(const uint32_t now) {
    static uint32_t playtime_deadline;
    static uint32_t header_deadline;
    static int previous_active = -1;

    pause_menu_toast_tick(now);
    pause_menu_menu_key_tick(now);

    if (active != previous_active || MU_TICKS_PASSED(now, playtime_deadline)) {
        pause_menu_playtime_tick();
        playtime_deadline = now + 250;
        previous_active = active;
    }

    if (header_fading && MU_TICKS_PASSED(now, header_deadline)) {
        pause_menu_header_fade_tick(now);
        header_deadline = now + 16;
    }
}

static void restore_header_chrome(void) {
    header_fading = 0;
    lv_obj_set_style_opa(ui_pnl_header, LV_OPA_COVER, MU_OBJ_MAIN_DEFAULT);
    lv_obj_set_style_bg_opa(ui_pnl_header, theme.header.background_alpha, MU_OBJ_MAIN_DEFAULT);

    lv_obj_clear_flag(ui_lbl_title, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(ui_sta_bluetooth, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(ui_sta_network, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(ui_lbl_datetime, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(ui_sta_capacity, LV_OBJ_FLAG_HIDDEN);

    process_visual_element(vis_headertitle, ui_lbl_title);
    process_visual_element(vis_bluetooth, ui_sta_bluetooth);
    process_visual_element(vis_network, ui_sta_network);
    process_visual_element(vis_clock, ui_lbl_datetime);
    process_visual_element(vis_battery, ui_sta_capacity);

    lv_label_set_text(ui_lbl_datetime, get_datetime());
    update_battery_capacity(ui_sta_capacity, &theme);
    update_battery_percent_label(ui_lbl_battery_percent, &theme);
}

void pause_menu_update_header(void) {
    if (session_settings.header_visibility == header_visibility_none) return;
    datetime_task(NULL);
    battery_capacity_task(NULL);
}

void pause_menu_apply_header_visibility(void) {
    if (active) return;
    apply_gameplay_header_overlay();
}

int pause_menu_gameplay_hud_active(void) {
    if (session_settings.show_fps && ui_lbl_fps && !lv_obj_has_flag(lv_obj_get_parent(ui_lbl_fps), LV_OBJ_FLAG_HIDDEN))
        return 1;

    if (session_settings.header_visibility != header_visibility_none && ui_pnl_header
        && !lv_obj_has_flag(ui_pnl_header, LV_OBJ_FLAG_HIDDEN))
        return 1;

    if (toast_active) return 1;

    if (ui_lbl_gb_slot && !lv_obj_has_flag(lv_obj_get_parent(ui_lbl_gb_slot), LV_OBJ_FLAG_HIDDEN)) return 1;

    if (ui_lbl_speed_mode && !lv_obj_has_flag(lv_obj_get_parent(ui_lbl_speed_mode), LV_OBJ_FLAG_HIDDEN)) return 1;

    if (session_settings.show_playtime && ui_lbl_playtime
        && !lv_obj_has_flag(lv_obj_get_parent(ui_lbl_playtime), LV_OBJ_FLAG_HIDDEN))
        return 1;

    if (ui_pnl_progress_volume && !lv_obj_has_flag(ui_pnl_progress_volume, LV_OBJ_FLAG_HIDDEN)) return 1;
    if (ui_pnl_progress_brightness && !lv_obj_has_flag(ui_pnl_progress_brightness, LV_OBJ_FLAG_HIDDEN)) return 1;

    if (header_fading) return 1;

    if (ui_bar_timeline && !lv_obj_has_flag(ui_bar_timeline, LV_OBJ_FLAG_HIDDEN)) return 1;

    return 0;
}

static const char *row_help[PAUSE_ROW_MAX];
static int row_help_count;

static void add_label(const char *glyph, const char *text, const char *help) {
    if (row_help_count >= PAUSE_ROW_MAX) return;

    gen_label("muxretro", glyph, text);

    const lv_obj_t *panel = lv_obj_get_child(ui_pnl_content, row_help_count);
    if (panel) lv_obj_set_user_data(lv_obj_get_child(panel, 0), (void *) help);

    row_help[row_help_count++] = help;
}

static void pause_menu_show_help(void) {
    struct help_msg help_messages[PAUSE_ROW_MAX];

    for (int i = 0; i < row_help_count; i++) {
        help_messages[i].key = (char *) row_help[i];
        help_messages[i].message = (char *) row_help[i];
    }

    gen_help(current_item_index, help_messages, (size_t) row_help_count, ui_group, NULL);
}

void pause_menu_rebuild(void) {
    content_switch_active = 0;
    content_switch_free(&content_switch_items);
    if (!netplay_is_active() && !link_is_engaged()) content_switch_load(&content_switch_items, core_content_path);
    lv_obj_clean(ui_pnl_content);
    reset_ui_groups();

    ui_count_static = 0;
    current_item_index = 0;
    row_help_count = 0;

    compute_row_indices();

    if (row_resume >= 0) add_label("resume", lang.muxretro.resume, lang.muxretro.help.pause.resume);
    if (row_game_state >= 0) add_label("state", lang.muxretro.game_state, lang.muxretro.help.pause.game_state);
    if (row_netplay >= 0) add_label("network", lang.muxretro.network_play, lang.muxretro.help.pause.network_play);
    if (row_cheevo >= 0) add_label("trophy", lang.muxretro.cheevo.achievements, lang.muxretro.help.pause.cheevo);
    if (row_game_link >= 0) add_label("network", lang.muxretro.link.game_link, lang.muxretro.help.pause.game_link);
    if (row_disc_control >= 0) add_label("disc", lang.muxretro.disc_control, lang.muxretro.help.pause.disc_control);
    if (row_cheats >= 0) add_label("cheat", lang.muxretro.cheats, lang.muxretro.help.pause.cheats);
    if (row_patches >= 0) add_label("patch", lang.muxretro.patches, lang.muxretro.help.pause.patches);
    if (row_content_switch >= 0) add_label("switch", lang.content_switch.title, lang.content_switch.help);
    if (row_settings >= 0) add_label("settings", lang.muxretro.settings, lang.muxretro.help.pause.settings);
    add_label("info", lang.muxretro.information, lang.muxretro.help.pause.information);
    add_label("restart", lang.muxretro.restart, lang.muxretro.help.pause.restart);
    add_label("exit", lang.muxretro.quit, lang.muxretro.help.pause.quit);

    ui_count_static = row_count;
    first_open = 0;
    lv_label_set_text(ui_lbl_title, lang.muxretro.title);
    lv_label_set_text(ui_lbl_screen_message, "");
}

static void content_switch_open(void) {
    content_switch_active = 1;
    lv_obj_clean(ui_pnl_content);
    reset_ui_groups();
    ui_count_static = 0;
    current_item_index = 0;
    first_open = 0;

    for (size_t index = 0; index < content_switch_items.count; index++) {
        const content_switch_entry *entry = &content_switch_items.entries[index];
        gen_label("muxretro", entry->native == content_switch_native_wasabi ? "wasabi" : "pickles", entry->title);
        ui_count_static++;
    }

    lv_label_set_text(ui_lbl_title, lang.content_switch.title);
    lv_label_set_text(ui_lbl_screen_message, content_switch_items.count ? "" : lang.content_switch.empty);
    setup_nav((struct nav_bar[]) {{ui_lbl_nav_a_glyph, "", 0},
                                  {ui_lbl_nav_a, lang.generic.select, 0},
                                  {ui_lbl_nav_b_glyph, "", 0},
                                  {ui_lbl_nav_b, lang.generic.back, 0},
                                  {NULL, NULL, 0}});
    pause_menu_fix_nav_order();
    if (content_switch_items.count) gen_step_movement((int) content_switch_items.selected, 1, 1, 0, 0);
}

static int content_switch_select(void) {
    if (current_item_index < 0 || (size_t) current_item_index >= content_switch_items.count) return 0;
    const content_switch_entry *entry = &content_switch_items.entries[current_item_index];
    if (!content_switch_write_request(entry->path, entry->native)) {
        play_sound(snd_error);
        return 0;
    }
    if (state_saves_allowed() && session_settings_auto_save_on_quit()) gamestate_autosave_save();
    content_switch_requested = 1;
    loading_message_show(lang.generic.loading);
    return 1;
}

static void set_chrome_visible(const int visible) {
    if (visible) {
        lv_obj_clear_flag(ui_pnl_header, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(ui_pnl_content, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(ui_pnl_footer, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(dim_overlay, LV_OBJ_FLAG_HIDDEN);

        if (ui_lbl_fps) lv_obj_add_flag(lv_obj_get_parent(ui_lbl_fps), LV_OBJ_FLAG_HIDDEN);
        if (ui_lbl_playtime) lv_obj_add_flag(lv_obj_get_parent(ui_lbl_playtime), LV_OBJ_FLAG_HIDDEN);
        if (ui_lbl_break) lv_obj_add_flag(lv_obj_get_parent(ui_lbl_break), LV_OBJ_FLAG_HIDDEN);
        if (ui_lbl_gb_slot) lv_obj_add_flag(lv_obj_get_parent(ui_lbl_gb_slot), LV_OBJ_FLAG_HIDDEN);
        if (ui_bar_timeline) lv_obj_add_flag(ui_bar_timeline, LV_OBJ_FLAG_HIDDEN);
        pause_menu_set_speed_indicator(NULL, NULL);
        restore_header_chrome();
    } else {
        lv_obj_add_flag(ui_pnl_content, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(ui_pnl_footer, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(dim_overlay, LV_OBJ_FLAG_HIDDEN);

        pause_menu_set_fps_visible(session_settings.show_fps);
        pause_menu_playtime_tick();
        pause_menu_refresh_gb_slot();
        apply_gameplay_header_overlay();
    }
}

static void focus_item(const int index) {
    if (index < 0 || index >= ui_count_static) return;
    current_item_index = index;

    lv_obj_t *panel = lv_obj_get_child(ui_pnl_content, index);
    if (!panel) return;

    lv_obj_t *label = lv_obj_get_child(panel, 0);
    lv_obj_t *glyph = lv_obj_get_child(panel, 1);

    nav_suppress_next_shake();

    if (label) lv_group_focus_obj(label);
    if (glyph) lv_group_focus_obj(glyph);
    lv_group_focus_obj(panel);

    update_scroll_position(
        theme.mux.item.count, theme.mux.item.panel, ui_count_static, current_item_index, ui_pnl_content
    );
}

void pause_menu_focus_gamestate_item(void) {
    focus_item(row_game_state);
}

void pause_menu_focus_diskcontrol_item(void) {
    focus_item(row_disc_control);
}

void pause_menu_focus_cheats_item(void) {
    focus_item(row_cheats);
}

void pause_menu_focus_patches_item(void) {
    focus_item(row_patches);
}

void pause_menu_focus_settings_item(void) {
    focus_item(row_settings);
}

void pause_menu_focus_information_item(void) {
    focus_item(row_information);
}

void pause_menu_focus_netplay_item(void) {
    focus_item(row_netplay);
}

void pause_menu_focus_game_link_item(void) {
    focus_item(row_game_link);
}

void pause_menu_focus_cheevo_item(void) {
    focus_item(row_cheevo);
}

void pause_menu_fix_nav_order(void) {
    lv_obj_move_foreground(ui_lbl_nav_lr_glyph);
    lv_obj_move_foreground(ui_lbl_nav_lr);
    lv_obj_move_foreground(ui_lbl_nav_a_glyph);
    lv_obj_move_foreground(ui_lbl_nav_a);
    lv_obj_move_foreground(ui_lbl_nav_b_glyph);
    lv_obj_move_foreground(ui_lbl_nav_b);
    lv_obj_move_foreground(ui_lbl_nav_x_glyph);
    lv_obj_move_foreground(ui_lbl_nav_x);
    lv_obj_move_foreground(ui_lbl_nav_y_glyph);
    lv_obj_move_foreground(ui_lbl_nav_y);
}

void pause_menu_show_nav_hints(void) {
    nav_show_lr(0);

    setup_nav((struct nav_bar[]) {{ui_lbl_nav_a_glyph, "", 0},
                                  {ui_lbl_nav_a, lang.generic.select, 0},
                                  {ui_lbl_nav_b_glyph, "", 0},
                                  {ui_lbl_nav_b, lang.muxretro.resume, 0},
                                  {NULL, NULL, 0}});
    if (core_child_process_lost()) {
        lv_obj_add_flag(ui_lbl_nav_b_glyph, MU_OBJ_FLAG_HIDE_FLOAT);
        lv_obj_add_flag(ui_lbl_nav_b, MU_OBJ_FLAG_HIDE_FLOAT);
    }
    pause_menu_fix_nav_order();
}

void pause_menu_init(void) {
    content_switch_requested = 0;
    init_ui_common_screen(&theme, &device, &lang, lang.muxretro.title);
    // Background transparency levels are handled by SDL so ui_screen must be set to transparent
    lv_obj_set_style_bg_opa(ui_screen, LV_OPA_TRANSP, MU_OBJ_MAIN_DEFAULT);
    set_gradient_visible(0);

    ui_img_toast_glyph = lv_img_create(ui_pnl_message);
    lv_obj_move_to_index(ui_img_toast_glyph, 0);
    lv_obj_add_flag(ui_img_toast_glyph, LV_OBJ_FLAG_HIDDEN);

    init_fonts();

    audio_bridge_load_ui_sounds(config.settings.general.sound);

    create_dim_overlay();
    create_fps_label();
    create_gb_slot_label();
    create_break_label();
    create_playtime_label();
    create_speed_mode_label();
    create_timeline_bar();
    gamestate_menu_init();
    if (device.board.has_network) {
        netplay_menu_init();
        cheevo_menu_init();
    }
    settings_menu_init();
    cheats_menu_init();
    patch_menu_init();
    manual_menu_init();
    dialogue_init_confirm(
        &destructive_dlg, &theme, ui_screen, lang.generic.confirm, lang.muxretro.help.pause.restart,
        lang.generic.confirm, lang.generic.cancel, lang.generic.select, lang.generic.cancel
    );
    destructive_dlg.safe_default = mux_confirm_nah;

    pause_menu_rebuild();

    header_and_footer_setup();
    pause_menu_show_nav_hints();

    lv_obj_set_user_data(ui_screen, mux_module);
    lv_label_set_text(ui_lbl_datetime, get_datetime());

    set_chrome_visible(0);
    fade_in_instant();
}

void pause_menu_shutdown(void) {
    content_switch_free(&content_switch_items);
    ui_lbl_gb_slot = NULL;
    ui_img_gb_slot_glyph = NULL;
    ui_bar_timeline = NULL;
    ui_timeline_fill = NULL;
    timeline_bar_layout = -1;
    timeline_progress_shown = -1;
    link_menu_teardown();
    ui_screen_teardown();

    if (ui_screen_container) lv_obj_del(ui_screen_container);
    ui_screen_container = NULL;
}

int pause_menu_is_active(void) {
    return active;
}

int pause_menu_content_switch_requested(void) {
    return content_switch_requested;
}

static int capture_clean_frame(const char *path, uint8_t *pixels, const int restore_visibility) {
    const uint64_t capture_start = perf_begin();
    const int fps_was_visible = ui_lbl_fps && !lv_obj_has_flag(lv_obj_get_parent(ui_lbl_fps), LV_OBJ_FLAG_HIDDEN);
    const int header_was_visible = ui_pnl_header && !lv_obj_has_flag(ui_pnl_header, LV_OBJ_FLAG_HIDDEN);
    const int toast_was_visible = ui_pnl_message && !lv_obj_has_flag(ui_pnl_message, LV_OBJ_FLAG_HIDDEN);
    const int timeline_was_visible = ui_bar_timeline && !lv_obj_has_flag(ui_bar_timeline, LV_OBJ_FLAG_HIDDEN);

    if (fps_was_visible) lv_obj_add_flag(lv_obj_get_parent(ui_lbl_fps), LV_OBJ_FLAG_HIDDEN);
    if (header_was_visible) lv_obj_add_flag(ui_pnl_header, LV_OBJ_FLAG_HIDDEN);
    if (toast_was_visible) lv_obj_add_flag(ui_pnl_message, LV_OBJ_FLAG_HIDDEN);
    if (timeline_was_visible) lv_obj_add_flag(ui_bar_timeline, LV_OBJ_FLAG_HIDDEN);

    // Keep the frame off the screen so the markers do not blink
    display_set_composite_suppressed(1);

    // The savestate screenshots should not keep the fancy graphics
    colour_set_suppressed(1);
    overlay_bridge_set_suppressed(1);

    lv_obj_invalidate(ui_screen);
    lv_refr_now(NULL);
    const int result = pixels ? display_capture_clean_pixels(pixels, device.screen.width, device.screen.height)
                              : display_capture_clean_frame(path);

    colour_set_suppressed(0);
    overlay_bridge_set_suppressed(0);
    display_set_composite_suppressed(0);

    if (!restore_visibility) {
        perf_end(perf_stage_screenshot, capture_start);
        return result;
    }

    if (fps_was_visible) lv_obj_clear_flag(lv_obj_get_parent(ui_lbl_fps), LV_OBJ_FLAG_HIDDEN);
    if (header_was_visible) lv_obj_clear_flag(ui_pnl_header, LV_OBJ_FLAG_HIDDEN);
    if (toast_was_visible) lv_obj_clear_flag(ui_pnl_message, LV_OBJ_FLAG_HIDDEN);
    if (timeline_was_visible) lv_obj_clear_flag(ui_bar_timeline, LV_OBJ_FLAG_HIDDEN);

    if (fps_was_visible || header_was_visible || toast_was_visible || timeline_was_visible)
        lv_obj_invalidate(ui_screen);

    perf_end(perf_stage_screenshot, capture_start);
    return result;
}

int pause_menu_capture_clean_screenshot(const char *path, const int restore_visibility) {
    return capture_clean_frame(path, NULL, restore_visibility);
}

int pause_menu_capture_clean_pixels(uint8_t *pixels, const int restore_visibility) {
    return pixels ? capture_clean_frame(NULL, pixels, restore_visibility) : -1;
}

int pause_menu_store_clean_screenshot(const char *path, const int restore_visibility) {
    if (!path || !*path) return -1;

    uint8_t *pixels = image_writer_available() ? image_writer_claim(device.screen.width, device.screen.height) : NULL;
    if (!pixels) return capture_clean_frame(path, NULL, restore_visibility);

    if (capture_clean_frame(NULL, pixels, restore_visibility) != 0) {
        image_writer_release();
        return -1;
    }

    image_writer_commit(path, NULL, 0);
    return 0;
}

void pause_menu_toggle(void) {
    active = !active;
    LOG_DEBUG(mux_module, "pause_menu_toggle: active=%d", active);

    pause_menu_sync_input_mask();
    rumble_bridge_set_suppressed(active);

    if (active) {
        if (!netplay_is_playing() && !link_is_engaged()) core_freeze_child_processes();
        if (!netplay_is_playing()) audio_bridge_set_paused(1);
        if (state_saves_allowed()) gamestate_capture_pending(0);
        hotkeys_pause_menu_opened(session_settings.speed_persistence);
        display_clear_ui_layer();
    } else {
        input_bridge_suppress_held();
    }

    set_chrome_visible(active);

    if (!active) hotkeys_refresh_indicator();

    if (active) {
        pause_menu_rebuild();
        if (remembered_row && *remembered_row > 0) focus_item(*remembered_row);
        lv_label_set_text(ui_lbl_datetime, get_datetime());
        lv_obj_invalidate(ui_screen);
    }
}

static unsigned input_serial = 0;

unsigned pause_menu_input_serial(void) {
    return input_serial;
}

int pause_menu_at_top_level(void) {
    return active && !gamestate_notice_is_active() && !gamestate_menu_is_active() && !netplay_menu_is_active()
           && !cheevo_menu_is_active() && !link_menu_is_active() && !diskcontrol_menu_is_active()
           && !cheats_menu_is_active() && !patch_menu_is_active() && !manual_menu_is_active()
           && !information_menu_is_active() && !settings_menu_is_active() && !dialogue_active(&destructive_dlg)
           && !content_switch_active;
}

int pause_menu_tick(void) {
    if (!active) return 0;

    if (gamestate_notice_is_active()) {
        gamestate_notice_tick();
        return 0;
    }

    if (gamestate_menu_is_active()) {
        gamestate_menu_tick();
        return 0;
    }

    if (netplay_menu_is_active()) {
        netplay_menu_tick();
        return 0;
    }

    if (cheevo_menu_is_active()) {
        cheevo_menu_tick();
        return 0;
    }

    if (link_menu_is_active()) {
        link_menu_tick();
        return 0;
    }

    if (diskcontrol_menu_is_active()) {
        diskcontrol_menu_tick();
        return 0;
    }

    if (cheats_menu_is_active()) {
        cheats_menu_tick();
        return 0;
    }

    if (patch_menu_is_active()) {
        patch_menu_tick();
        return 0;
    }

    if (manual_menu_is_active()) {
        manual_menu_tick();
        return 0;
    }

    if (settings_menu_is_active()) {
        settings_menu_tick();
        return core_restart_requested;
    }

    if (information_menu_is_active()) {
        information_menu_tick();
        return 0;
    }

    const uint64_t mask = current_nav_mask();
    const uint64_t edge = mask & ~prev_nav_mask;
    prev_nav_mask = mask;
    if (edge) input_serial++;

    if (dialogue_active(&destructive_dlg)) {
        if (edge & (BIT(0) | BIT(1))) {
            dialogue_handle_dpad(&destructive_dlg, &theme, edge & BIT(1) ? 1 : -1, 1);
        } else if (edge & BIT(2)) {
            const mux_confirm_opt option = (mux_confirm_opt) destructive_dlg.selected;
            const destructive_action action = pending_destructive_action;
            dialogue_dismiss(&destructive_dlg);
            pending_destructive_action = destructive_none;
            if (option == mux_confirm_yep) {
                if (action == destructive_restart) return perform_restart();
                if (action == destructive_quit) return perform_quit();
            }
        } else if (edge & BIT(3)) {
            dialogue_mark_cancelled(&destructive_dlg);
            dialogue_dismiss(&destructive_dlg);
            pending_destructive_action = destructive_none;
        }
        return 0;
    }

    const int menu_tap = pause_menu_take_menu_tap();
    if (pause_menu_help_input(edge & BIT(0), edge & BIT(1), menu_tap || edge & (BIT(2) | BIT(3)))) return 0;

    if (menu_tap && !content_switch_active) {
        pause_menu_show_help();
        return 0;
    }

    if (nav_input_halted()) return 0;

    const uint32_t now = SDL_GetTicks();

    int do_up = nav_repeat_step(&rpt_up, edge & BIT(0), mask & BIT(0), current_item_index > 0, now);
    int do_down =
        nav_repeat_step(&rpt_down, edge & BIT(1), mask & BIT(1), current_item_index < ui_count_static - 1, now);

    if (ui_count_static < 2) {
        do_up = 0;
        do_down = 0;
    }

    if (do_up) {
        nav_set_last_dir(nav_dir_up);
        nav_unsuppress_shake();
        gen_step_movement(1, -1, 1, 0, 1);
    } else if (do_down) {
        nav_set_last_dir(nav_dir_down);
        nav_unsuppress_shake();
        gen_step_movement(1, +1, 1, 0, 1);
    } else if (nav_page_tick(edge, mask, 1)) {
        // do nothing!
    } else if (edge & BIT(3)) {
        play_sound(snd_back);
        if (content_switch_active) {
            pause_menu_rebuild();
            pause_menu_show_nav_hints();
            focus_item(row_content_switch);
        } else {
            pause_menu_toggle();
        }
    } else if (edge & BIT(2)) {
        if (content_switch_active) {
            play_sound(snd_confirm);
            return content_switch_select();
        }
        if (current_item_index == row_resume) {
            pause_menu_toggle();
        } else if (current_item_index == row_game_state) {
            play_sound(snd_confirm);
            remembered_row = &row_game_state;
            gamestate_menu_open();
        } else if (row_netplay >= 0 && current_item_index == row_netplay) {
            play_sound(snd_confirm);
            remembered_row = &row_netplay;
            netplay_menu_open();
        } else if (row_cheevo >= 0 && current_item_index == row_cheevo) {
            play_sound(snd_confirm);
            remembered_row = &row_cheevo;
            cheevo_menu_open();
        } else if (row_game_link >= 0 && current_item_index == row_game_link) {
            play_sound(snd_confirm);
            remembered_row = &row_game_link;
            link_menu_open();
        } else if (has_disc_control && current_item_index == row_disc_control) {
            play_sound(snd_confirm);
            remembered_row = &row_disc_control;
            diskcontrol_menu_open();
        } else if (row_cheats >= 0 && current_item_index == row_cheats) {
            play_sound(snd_confirm);
            remembered_row = &row_cheats;
            cheats_menu_open();
        } else if (row_patches >= 0 && current_item_index == row_patches) {
            play_sound(snd_confirm);
            remembered_row = &row_patches;
            patch_menu_open();
        } else if (row_content_switch >= 0 && current_item_index == row_content_switch) {
            play_sound(snd_confirm);
            remembered_row = &row_content_switch;
            content_switch_open();
        } else if (current_item_index == row_settings) {
            play_sound(snd_confirm);
            remembered_row = &row_settings;
            settings_menu_open();
        } else if (current_item_index == row_information) {
            play_sound(snd_confirm);
            remembered_row = &row_information;
            information_menu_open();
        } else if (current_item_index == row_restart) {
            play_sound(snd_confirm);
            if (gamestate_autosave_exists) return perform_restart();
            request_destructive_action(destructive_restart);
        } else if (current_item_index == row_quit) {
            play_sound(snd_confirm);
            if (state_saves_allowed() && session_settings_auto_save_on_quit() && gamestate_autosave_save())
                return perform_quit();
            if (gamestate_autosave_exists) return perform_quit();
            request_destructive_action(destructive_quit);
        }
    }

    return 0;
}
