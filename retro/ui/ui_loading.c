#include <stdlib.h>
#include <string.h>
#include <common/config/capability.h>
#include <common/display/language.h>
#include <common/display/theme.h>
#include <common/ui/common.h>
#include <common/platform/display.h>
#include <common/platform/device.h>
#include <common/ui/font.h>
#include <common/ui/dialogue.h>
#include <common/ui/image.h>
#include <common/platform/input.h>
#include <common/platform/video.h>
#include <common/content/catalogue.h>
#include <common/content/core/common.h>
#include <common/base/strutil.h>
#include <common/config/config.h>
#include <common/runtime/init.h>
#include <common/runtime/log.h>
#include <mux/mux.h>
#include <common/compat/sdl.h>
#include "ui_loading.h"
#include "../core/power_protocol.h"

static mux_item_t *loading_root = NULL;
static mux_item_t *loading_dim = NULL;
static mux_item_t *loading_panel = NULL;
static mux_item_t *loading_label = NULL;
static int owns_root = 0;

static void style_plain(mux_item_t *item) {
    mux_clear_trait(item, MUX_SCROLLS);
    mux_look_padding(item, 0, MUX_BODY);
    mux_look_border_width(item, 0, MUX_BODY);
}

static mux_item_t *loading_parent(void) {
    if (ui_screen && mux_exists(ui_screen)) {
        owns_root = 0;
        return ui_screen;
    }

    if (owns_root && loading_root && mux_exists(loading_root)) return loading_root;

    loading_root = mux_box_new(NULL);
    style_plain(loading_root);
    mux_look_back_colour(loading_root, mux_hex(theme.system.background), MUX_BODY);
    mux_look_back_alpha(loading_root, MUX_ALPHA_FULL, MUX_BODY);
    mux_show_screen(loading_root);
    load_font_text(loading_root);
    owns_root = 1;

    return loading_root;
}

static void loading_present(void) {
    mux_run_timers();
    mux_draw_now();
    display_composite_frame();
}

static int already_showing(const char *message) {
    return message && loading_label && mux_exists(loading_label) && strcmp(mux_text_get(loading_label), message) == 0;
}

void loading_startup_progress(const char *message, const int show_message) {
    if (show_message && !already_showing(message)) loading_message_show(message);
}

void loading_message_show(const char *message) {
    if (!message || !*message || !capable(cap_loading)) return;

    if (loading_label && mux_exists(loading_label)) {
        mux_text_set(loading_label, message);
        mux_to_front(loading_dim);
        mux_to_front(loading_panel);
        mux_layout_now(loading_panel);
        mux_repaint(mux_get_screen());
        mux_draw_now();
        display_composite_frame();
        return;
    }

    mux_item_t *parent = loading_parent();

    loading_dim = mux_box_new(parent);
    style_plain(loading_dim);
    mux_set_size(loading_dim, mux_screen_width(), mux_screen_height());
    mux_place(loading_dim, MUX_AT_CENTRE, 0, 0);
    mux_look_back_colour(loading_dim, mux_hex(0x000000), MUX_BODY);
    mux_look_back_alpha(loading_dim, theme.dialogue.dim_alpha, MUX_BODY);

    loading_panel = mux_box_new(parent);
    mux_clear_trait(loading_panel, MUX_SCROLLS);
    mux_set_width(loading_panel, MUX_PERCENT(70));
    mux_set_height(loading_panel, MUX_HUG);
    mux_place(loading_panel, MUX_AT_CENTRE, 0, 0);
    mux_look_back_colour(loading_panel, mux_hex(theme.dialogue.background), MUX_BODY);
    mux_look_back_alpha(loading_panel, theme.dialogue.background_alpha, MUX_BODY);
    mux_look_border_width(loading_panel, 1, MUX_BODY);
    mux_look_border_colour(loading_panel, mux_hex(theme.dialogue.border), MUX_BODY);
    mux_look_border_alpha(loading_panel, theme.dialogue.border_alpha, MUX_BODY);
    mux_look_corner(loading_panel, theme.dialogue.radius.main, MUX_BODY);
    mux_look_padding(loading_panel, 18, MUX_BODY);

    loading_label = mux_text_new(loading_panel);
    mux_text_set(loading_label, message);
    mux_text_set_fit(loading_label, MUX_FIT_WRAP);
    mux_set_width(loading_label, MUX_PERCENT(100));
    mux_look_text_side(loading_label, MUX_TEXT_CENTRE, MUX_BODY);
    mux_look_text_colour(loading_label, mux_hex(theme.dialogue.content), MUX_BODY);

    mux_to_front(loading_dim);
    mux_to_front(loading_panel);
    mux_layout_now(parent);
    mux_repaint(parent);
    mux_draw_now();
    display_composite_frame();
}

void loading_message_hide(void) {
    if (owns_root && loading_root && mux_exists(loading_root) && mux_get_screen() == loading_root) return;

    if (loading_panel && mux_exists(loading_panel)) mux_remove(loading_panel);
    if (loading_dim && mux_exists(loading_dim)) mux_remove(loading_dim);

    loading_panel = NULL;
    loading_dim = NULL;
    loading_label = NULL;

    if (owns_root && loading_root && mux_exists(loading_root)) {
        mux_remove(loading_root);
        loading_root = NULL;
        owns_root = 0;
        display_clear_ui_layer();
        if (ui_screen && mux_exists(ui_screen)) {
            mux_repaint(ui_screen);
            mux_draw_now();
        }
    } else {
        loading_root = NULL;
        owns_root = 0;
        if (ui_screen && mux_exists(ui_screen)) {
            mux_repaint(ui_screen);
            mux_draw_now();
        }
    }
}

static mux_item_t *loading_prompt_parent(void) {
    if (loading_panel && mux_exists(loading_panel)) mux_remove(loading_panel);
    if (loading_dim && mux_exists(loading_dim)) mux_remove(loading_dim);
    loading_panel = NULL;
    loading_dim = NULL;
    loading_label = NULL;

    return loading_parent();
}

static void loading_prompt_remove(mux_dialogue *prompt) {
    dialogue_hide(prompt);
    if (prompt->panel && mux_exists(prompt->panel)) mux_remove(prompt->panel);
    if (prompt->dim && mux_exists(prompt->dim)) mux_remove(prompt->dim);
    loading_present();
}

static uint64_t loading_prompt_buttons(void) {
    mux_input_poll();

    return (mux_input_pressed(mux_input_dpad_up) || mux_input_pressed(mux_input_dpad_left) ? BIT(0) : 0)
           | (mux_input_pressed(mux_input_dpad_down) || mux_input_pressed(mux_input_dpad_right) ? BIT(1) : 0)
           | (mux_input_pressed(mux_input_a) ? BIT(2) : 0) | (mux_input_pressed(mux_input_b) ? BIT(3) : 0);
}

void loading_prompt_close(const char *title, const char *description, const char *message, const char *nav_b) {
    mux_dialogue prompt = {0};
    dialogue_init_message(&prompt, &theme, loading_prompt_parent(), title, description, message, nav_b);
    dialogue_show(&prompt);

    uint64_t was = loading_prompt_buttons();

    while (!power_protocol_exit_pending()) {
        loading_present();
        SDL_Delay(16);

        const uint64_t now = loading_prompt_buttons();
        if (now & ~was & BIT(3)) break;
        was = now;
    }

    loading_prompt_remove(&prompt);
}

int loading_prompt_confirm(const char *title, const char *description) {
    mux_dialogue prompt = {0};
    dialogue_init_confirm(
        &prompt, &theme, loading_prompt_parent(), title, description, lang.generic.yes, lang.generic.no,
        lang.generic.select, lang.generic.back
    );
    dialogue_show(&prompt);

    uint64_t was = loading_prompt_buttons();
    int confirmed = 0;

    while (!power_protocol_exit_pending()) {
        loading_present();
        SDL_Delay(16);

        const uint64_t now = loading_prompt_buttons();
        const uint64_t edge = now & ~was;
        was = now;

        if (edge & (BIT(0) | BIT(1))) {
            dialogue_handle_dpad(&prompt, &theme, edge & BIT(1) ? 1 : -1, 1);
        } else if (edge & BIT(2)) {
            confirmed = prompt.selected == mux_confirm_yep;
            break;
        } else if (edge & BIT(3)) {
            dialogue_mark_cancelled(&prompt);
            break;
        }
    }

    loading_prompt_remove(&prompt);
    return confirmed;
}
