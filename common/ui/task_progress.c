#include <stdio.h>
#include <string.h>
#include <common/ui/task_progress.h>
#include <common/ui/task_prompt.h>
#include <common/ui/dialogue.h>
#include <common/platform/audio.h>
#include <common/platform/device.h>
#include <common/ui/modal.h>
#include <common/display/language.h>
#include <common/ui/common.h>
#include <common/ui/footer.h>
#include <common/ui/glyph.h>

#define BOUNCE_WIDTH    20
#define BOUNCE_CYCLE_MS 1500

static struct theme_config *theme_ref = NULL;

static mux_item_t *dim = NULL;
static mux_item_t *panel = NULL;
static mux_item_t *lbl_title = NULL;
static mux_item_t *lbl_status = NULL;
static mux_item_t *lbl_detail = NULL;
static mux_item_t *bar = NULL;
static mux_item_t *lbl_elapsed = NULL;
static mux_item_t *nav_glyph = NULL;
static mux_item_t *nav_label = NULL;

static int active = 0;
static int bounce_pos = 0;

static mux_dialogue cancel_dlg;
static int cancel_asking = 0;

typedef enum { nav_offers_none = 0, nav_offers_a, nav_offers_b } nav_offer;

static nav_offer offered = nav_offers_none;

static void close_cancel_ask(void);

void task_progress_init(struct theme_config *t, mux_item_t *parent) {
    theme_ref = t;

    active = 0;
    cancel_asking = 0;
    modal_reset();
    offered = nav_offers_none;
    memset(&cancel_dlg, 0, sizeof(cancel_dlg));

    dim = mux_box_new(parent);
    mux_set_size(dim, mux_screen_width(), mux_screen_height());
    mux_set_position(dim, 0, 0);
    mux_look_back_colour(dim, mux_hex(0x000000), MUX_BODY);
    mux_look_back_alpha(dim, t->dialogue.dim_alpha, MUX_BODY);
    mux_look_border_width(dim, 0, MUX_BODY);
    mux_look_corner(dim, 0, MUX_BODY);
    mux_clear_trait(dim, MUX_SCROLLS);
    mux_hide(dim);

    panel = mux_box_new(parent);
    mux_set_width(panel, (int) (device.mux.width * .8));
    mux_set_height(panel, MUX_HUG);
    mux_set_anchor(panel, MUX_AT_CENTRE);
    mux_clear_trait(panel, MUX_SCROLLS);
    mux_hide(panel);

    mux_look_back_colour(panel, mux_hex(t->help.background), MUX_BODY);
    mux_look_back_alpha(panel, t->help.background_alpha, MUX_BODY);
    mux_look_border_colour(panel, mux_hex(t->help.border), MUX_BODY);
    mux_look_border_alpha(panel, t->help.border_alpha, MUX_BODY);
    mux_look_border_width(panel, 2, MUX_BODY);
    mux_look_corner(panel, t->help.radius, MUX_BODY);
    mux_look_padding_x(panel, 16, MUX_BODY);
    mux_look_padding_y(panel, 0, MUX_BODY);
    mux_look_row_gap(panel, 6, MUX_BODY);

    mux_set_layout(panel, MUX_AS_FLOW);
    mux_set_flow(panel, MUX_FLOW_DOWN);

    lbl_title = mux_text_new(panel);
    mux_set_width(lbl_title, MUX_PERCENT(100));
    mux_text_set_fit(lbl_title, MUX_FIT_DOTS);
    mux_look_text_colour(lbl_title, mux_hex(t->help.title), MUX_BODY);
    mux_look_text_side(lbl_title, MUX_TEXT_CENTRE, MUX_BODY);
    mux_look_padding_top(lbl_title, 8, MUX_BODY);
    mux_look_padding_bottom(lbl_title, 8, MUX_BODY);
    mux_look_border_edges(lbl_title, MUX_EDGE_BOTTOM, MUX_BODY);
    mux_look_border_colour(lbl_title, mux_hex(t->list_default.text), MUX_BODY);
    mux_look_border_alpha(lbl_title, t->list_default.text_alpha, MUX_BODY);
    mux_look_border_width(lbl_title, 1, MUX_BODY);
    mux_text_set(lbl_title, "");

    lbl_status = mux_text_new(panel);
    mux_set_width(lbl_status, MUX_PERCENT(100));
    mux_text_set_fit(lbl_status, MUX_FIT_DOTS);
    mux_look_text_colour(lbl_status, mux_hex(t->help.content), MUX_BODY);
    mux_look_text_side(lbl_status, MUX_TEXT_CENTRE, MUX_BODY);
    mux_look_padding_top(lbl_status, 8, MUX_BODY);
    mux_text_set(lbl_status, "");

    bar = mux_bar_new(panel);
    mux_set_width(bar, MUX_PERCENT(100));
    mux_set_height(bar, 12);
    mux_look_corner(bar, t->bar.progress_radius, MUX_BODY);
    mux_look_back_colour(bar, mux_hex(t->bar.progress_main_background), MUX_BODY);
    mux_look_back_alpha(bar, t->bar.progress_main_background_alpha, MUX_BODY);
    mux_look_corner(bar, t->bar.progress_radius, MUX_FILL);
    mux_look_back_colour(bar, mux_hex(t->bar.progress_active_background), MUX_FILL);
    mux_look_back_alpha(bar, t->bar.progress_active_background_alpha, MUX_FILL);
    mux_bar_set_limits(bar, 0, 100);
    mux_bar_set(bar, 0);

    lbl_detail = mux_text_new(panel);
    mux_set_width(lbl_detail, MUX_PERCENT(100));
    mux_text_set_fit(lbl_detail, MUX_FIT_DOTS);
    mux_look_text_colour(lbl_detail, mux_hex(t->help.content), MUX_BODY);
    mux_look_text_alpha(lbl_detail, 160, MUX_BODY);
    mux_look_text_side(lbl_detail, MUX_TEXT_CENTRE, MUX_BODY);
    mux_text_set(lbl_detail, "");

    mux_item_t *footer = mux_box_new(panel);
    mux_set_width(footer, MUX_PERCENT(100));
    mux_set_height(footer, MUX_HUG);
    mux_clear_trait(footer, MUX_SCROLLS);
    mux_look_back_alpha(footer, MUX_ALPHA_NONE, MUX_BODY);
    mux_look_corner(footer, 0, MUX_BODY);
    mux_look_padding(footer, 0, MUX_BODY);
    mux_look_padding_top(footer, 8, MUX_BODY);
    mux_look_padding_bottom(footer, 8, MUX_BODY);
    mux_look_border_edges(footer, MUX_EDGE_TOP, MUX_BODY);
    mux_look_border_colour(footer, mux_hex(t->list_default.text), MUX_BODY);
    mux_look_border_alpha(footer, t->list_default.text_alpha, MUX_BODY);
    mux_look_border_width(footer, 1, MUX_BODY);
    mux_set_flow(footer, MUX_FLOW_DOWN);
    mux_set_pack(footer, MUX_PACK_CENTRE, MUX_PACK_CENTRE, MUX_PACK_CENTRE);
    mux_look_row_gap(footer, 2, MUX_BODY);

    mux_item_t *nav_row = mux_box_new(footer);
    mux_set_width(nav_row, MUX_HUG);
    mux_set_height(nav_row, MUX_HUG);
    mux_clear_trait(nav_row, MUX_SCROLLS);
    mux_look_back_alpha(nav_row, MUX_ALPHA_NONE, MUX_BODY);
    mux_look_border_width(nav_row, 0, MUX_BODY);
    mux_look_padding(nav_row, 0, MUX_BODY);
    mux_set_flow(nav_row, MUX_FLOW_ACROSS);
    mux_set_pack(nav_row, MUX_PACK_CENTRE, MUX_PACK_CENTRE, MUX_PACK_CENTRE);

    nav_glyph = create_button_glyph(nav_row, nav_btn_b);
    nav_label = create_button_text(nav_row, nav_btn_b, "");

    lbl_elapsed = mux_text_new(footer);
    mux_look_text_colour(lbl_elapsed, mux_hex(t->help.content), MUX_BODY);
    mux_look_text_side(lbl_elapsed, MUX_TEXT_CENTRE, MUX_BODY);
    mux_text_set(lbl_elapsed, "");

    task_prompt_init(t, parent);
}

int task_progress_active(void) {
    return active;
}

void task_progress_show(void) {
    if (!panel) return;

    active = 1;
    bounce_pos = 0;
    cancel_asking = 0;
    offered = nav_offers_none;

    mux_show(bar);

    modal_claim(MODAL_MASK_ACKNOWLEDGE);

    mux_show(dim);
    mux_show(panel);

    mux_to_front(dim);
    mux_to_front(panel);
}

void task_progress_hide(void) {
    if (!panel) return;

    close_cancel_ask();

    active = 0;
    modal_release();

    mux_hide(panel);
    mux_hide(dim);
}

static void set_nav(const nav_button button, const char *text) {
    if (!nav_label) return;

    if (!text || !text[0]) {
        offered = nav_offers_none;

        mux_hide(nav_label);
        if (nav_glyph) mux_hide(nav_glyph);
        return;
    }

    offered = button == nav_btn_a ? nav_offers_a : nav_offers_b;

    if (nav_glyph) set_button_glyph(nav_glyph, button);

    mux_text_set(nav_label, text);

    mux_show(nav_label);
    if (nav_glyph) mux_show(nav_glyph);
}

static void ask_cancel(void) {
    if (cancel_dlg.panel) {
        if (cancel_dlg.dim && mux_exists(cancel_dlg.dim)) mux_remove(cancel_dlg.dim);
        if (mux_exists(cancel_dlg.panel)) mux_remove(cancel_dlg.panel);

        memset(&cancel_dlg, 0, sizeof(cancel_dlg));
    }

    dialogue_init_confirm(
        &cancel_dlg, theme_ref, mux_get_parent(panel), lang.generic.warning, lang.generic.cancel_task,
        lang.generic.confirm, lang.generic.back, lang.generic.select, lang.generic.back
    );

    dialogue_show(&cancel_dlg);
    mux_to_front(cancel_dlg.dim);
    mux_to_front(cancel_dlg.panel);

    cancel_dlg.selected = mux_confirm_nah;
    dialogue_refresh(&cancel_dlg, theme_ref);

    cancel_asking = 1;
}

static void close_cancel_ask(void) {
    if (!cancel_asking) return;

    cancel_asking = 0;
    dialogue_mark_silent(&cancel_dlg);
    dialogue_hide(&cancel_dlg);
}

void task_progress_reset(void) {
    theme_ref = NULL;

    dim = NULL;
    panel = NULL;
    lbl_title = NULL;
    lbl_status = NULL;
    lbl_detail = NULL;
    bar = NULL;
    lbl_elapsed = NULL;
    nav_glyph = NULL;
    nav_label = NULL;

    active = 0;
    cancel_asking = 0;
    offered = nav_offers_none;

    memset(&cancel_dlg, 0, sizeof(cancel_dlg));
}

void task_progress_tick(void) {
    if (!active || !panel || !mux_exists(panel)) return;

    task_exec_poll();

    const task_exec_status *st = task_exec_get_status();

    if (st->prompt_active && !task_prompt_active()) {
        if (task_prompt_show(&st->prompt) != 0) task_exec_respond(st->prompt.id, st->prompt.fallback);
    } else if (!st->prompt_active && task_prompt_active()) {
        task_prompt_hide();
    }

    mux_text_set(lbl_title, st->title[0] ? st->title : lang.generic.loading);

    mux_text_set(lbl_detail, st->detail);
    if (st->detail[0])
        mux_show(lbl_detail);
    else
        mux_hide(lbl_detail);

    char clock[16];
    snprintf(clock, sizeof(clock), "%lu:%02lu", st->elapsed_ms / 60000UL, st->elapsed_ms / 1000UL % 60UL);

    char elapsed[MAX_BUFFER_SIZE];
    if (st->state == task_state_complete) {
        snprintf(elapsed, sizeof(elapsed), "%s %s", lang.generic.finished_in, clock);
    } else if (st->state == task_state_error) {
        snprintf(elapsed, sizeof(elapsed), "%s %s", lang.generic.stopped_after, clock);
    } else {
        snprintf(elapsed, sizeof(elapsed), "%s", clock);
    }

    mux_text_set(lbl_elapsed, elapsed);

    switch (st->state) {
        case task_state_complete:
            mux_text_set(lbl_status, st->message[0] ? st->message : lang.generic.completed);
            mux_hide(bar);
            set_nav(nav_btn_b, lang.generic.close);
            return;

        case task_state_error:
            mux_text_set(
                lbl_status, st->cancelled    ? lang.generic.cancelled
                            : st->message[0] ? st->message
                                             : lang.generic.failed
            );
            mux_hide(bar);
            set_nav(
                task_exec_can_retry() ? nav_btn_a : nav_btn_b,
                task_exec_can_retry() ? lang.generic.retry : lang.generic.close
            );
            return;

        case task_state_cancelling:
            mux_text_set(lbl_status, lang.generic.cancelled);
            mux_show(bar);
            set_nav(nav_btn_b, "");
            break;

        default:
            mux_text_set(lbl_status, st->status);
            mux_show(bar);
            set_nav(nav_btn_b, st->can_cancel ? lang.generic.cancel : "");
            break;
    }

    if (st->determinate && st->max > 0) {
        const long percent = st->value * 100 / st->max;
        mux_bar_set_span(bar, MUX_BAR_FROM_START);
        mux_bar_set_start(bar, 0);
        mux_bar_set(bar, (int32_t) (percent < 0 ? 0 : percent > 100 ? 100 : percent));
        return;
    }

    const long head = (100 + BOUNCE_WIDTH) * (long) (st->elapsed_ms % BOUNCE_CYCLE_MS) / BOUNCE_CYCLE_MS;
    bounce_pos = (int) (head > BOUNCE_WIDTH ? head - BOUNCE_WIDTH : 0);

    mux_bar_set_span(bar, MUX_BAR_BETWEEN);
    mux_bar_set_start(bar, bounce_pos);
    mux_bar_set(bar, (int32_t) (head < 100 ? head : 100));
}

int task_progress_handle_a(void) {
    if (!active) return 0;
    if (task_prompt_handle_a()) return 1;

    if (cancel_asking) {
        const int stop = cancel_dlg.selected == mux_confirm_yep;

        play_sound(stop ? snd_confirm : snd_back);
        close_cancel_ask();

        if (stop) task_exec_cancel();
        return 1;
    }

    if (task_exec_can_retry()) {
        play_sound(snd_confirm);
        if (task_exec_retry() != 0) play_sound(snd_error);
        return 1;
    }

    return 1;
}

int task_progress_handle_b(void) {
    if (!active) return 0;
    if (task_prompt_handle_b()) return 1;

    if (cancel_asking) {
        play_sound(snd_back);
        close_cancel_ask();
        return 1;
    }

    const task_exec_status *st = task_exec_get_status();

    if (st->state == task_state_complete || st->state == task_state_error) {
        play_sound(snd_back);
        task_exec_acknowledge();
        task_progress_hide();
        return 1;
    }

    if (offered != nav_offers_b) return 1;

    play_sound(snd_info_open);
    ask_cancel();

    return 1;
}

int task_progress_handle_dpad(const int direction) {
    if (!active) return 0;

    if (cancel_asking) {
        dialogue_handle_dpad(&cancel_dlg, theme_ref, direction, 1);
        return 1;
    }

    return task_prompt_handle_dpad(direction);
}

int task_progress_handle_dpad_hold(const int direction) {
    if (!active) return 0;

    if (cancel_asking) {
        dialogue_handle_dpad_hold(&cancel_dlg, theme_ref, direction, 1);
        return 1;
    }

    return task_prompt_handle_dpad_hold(direction);
}
