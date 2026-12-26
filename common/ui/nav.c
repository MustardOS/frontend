#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <stdatomic.h>
#include <common/runtime/init.h>
#include <common/runtime/perf.h>
#include <limits.h>
#include <common/ui/common.h>
#include <common/ui/footer.h>
#include <common/ui/nav.h>
#include <common/ui/modal.h>
#include <common/ui/orientation.h>
#include <common/ui/grid.h>
#include <common/ui/nav/grid_motion.h>
#include <common/ui/transition.h>
#include <common/ui/rich_text.h>
#include <common/platform/audio.h>
#include <common/storage/fileio.h>
#include <common/config/config.h>
#include <common/display/theme.h>
#include <module/muxshare.h>

char progress_bar_message[MAX_BUFFER_SIZE];
_Atomic int progress_bar_value = 0;
mux_timer_t *timer_update_progress;

static int progress_bar_last_value = -1;

static mux_timer_t *timer_bounce_progress = NULL;
static int bounce_pos = 0;
static int bounce_direction = 1;

static char bounce_base_message[MAX_BUFFER_SIZE];
static int bounce_timeout = 0;
static time_t bounce_start = 0;
static int bounce_last_remaining = -1;

#define BOUNCE_SEGMENT_WIDTH 15
#define BOUNCE_STEP          2

static void help_panel_y_cb(void *item, const int32_t y) {
    mux_look_shift_y(item, y, MUX_BODY);
}

static void help_panel_x_cb(void *item, const int32_t x) {
    mux_look_shift_x(item, x, MUX_BODY);
}

static void help_panel_alpha_cb(void *item, const int32_t alpha) {
    mux_look_alpha(item, (mux_alpha_t) alpha, MUX_BODY);
}

static void help_dim_alpha_cb(void *item, const int32_t alpha) {
    mux_look_back_alpha(item, (mux_alpha_t) alpha, MUX_BODY);
}

static void help_hide_ready_cb(mux_motion_t *a) {
    (void) a;
    mux_hide(ui_pnl_help);
    mux_look_alpha(ui_pnl_help, MUX_ALPHA_FULL, MUX_BODY);
    mux_look_back_alpha(ui_pnl_help, 155, MUX_BODY);
    mux_look_shift_x(ui_pnl_help_message, 0, MUX_BODY);
    mux_look_shift_y(ui_pnl_help_message, 0, MUX_BODY);
    mux_look_alpha(ui_pnl_help_message, MUX_ALPHA_FULL, MUX_BODY);
}

static mux_item_t *help_rich_text(const int create) {
    mux_item_t *parent = mux_get_parent(ui_lbl_help_content);
    if (!parent) return NULL;

    for (uint32_t i = 0; i < mux_get_child_count(parent); i++) {
        mux_item_t *child = mux_get_child(parent, (int32_t) i);
        if (mux_is_kind(child, &mux_rich_kind)) return child;
    }

    if (!create) return NULL;

    mux_item_t *group = rich_text_create(parent, "", mux_get_look_font(ui_lbl_help_content, MUX_BODY));
    if (!group) return NULL;

    mux_set_width(group, MUX_PERCENT(100));
    mux_set_height(group, MUX_HUG);
    mux_set_anchor(group, MUX_AT_TOP_LEFT);
    mux_look_text_colour(group, mux_get_look_text_colour(ui_lbl_help_content, MUX_BODY), MUX_BODY);
    mux_look_text_alpha(group, MUX_ALPHA_FULL, MUX_BODY);
    mux_look_line_gap(group, 5, MUX_BODY);
    mux_hide(group);

    return group;
}

static int
message_input(void *owner __attribute__((unused)), const mux_input_type type, const mux_input_action action) {
    return type == mux_input_x && action == mux_input_press && orientation_handle_skip();
}

void show_info_box(const char *title, const char *content, const int is_content) {
    if (msgbox_active == 0) {
        modal_claim_input(MODAL_MASK_MESSAGE, message_input, NULL);

        mux_motion_stop(ui_pnl_help, help_dim_alpha_cb);
        mux_motion_stop(ui_pnl_help, help_panel_alpha_cb);
        mux_motion_stop(ui_pnl_help_message, help_panel_y_cb);
        mux_motion_stop(ui_pnl_help_message, help_panel_x_cb);
        mux_motion_stop(ui_pnl_help_message, help_panel_alpha_cb);

        mux_look_alpha(ui_pnl_help, MUX_ALPHA_FULL, MUX_BODY);
        mux_look_shift_x(ui_pnl_help_message, 0, MUX_BODY);
        mux_look_shift_y(ui_pnl_help_message, 0, MUX_BODY);
        mux_look_alpha(ui_pnl_help_message, MUX_ALPHA_FULL, MUX_BODY);

        mux_show(ui_pnl_help);
        mux_to_front(ui_pnl_help);

        if (is_content) {
            mux_hide(ui_pnl_help_preview);
            mux_show(ui_pnl_help_message);
        }

        msgbox_active = 1;
        msgbox_element = ui_pnl_help;

        mux_text_set(ui_lbl_help_header, title);
        const int formatted = rich_text_has_codes(content);
        mux_text_set(ui_lbl_help_content, formatted ? "" : content);

        mux_item_t *rich = help_rich_text(formatted);
        if (formatted && rich) {
            rich_text_set(rich, content, mux_get_look_font(ui_lbl_help_content, MUX_BODY));
            mux_hide(ui_lbl_help_content);
            mux_show(rich);
        } else {
            if (rich) mux_hide(rich);
            mux_show(ui_lbl_help_content);
        }

        if (is_content) mux_text_set(ui_lbl_help_preview_header, title);

        mux_item_t *ui_pnl_item = mux_get_parent(ui_lbl_help_content);
        mux_scroll_to_y(ui_pnl_item, 0, MUX_JUMP);
        mux_layout_now(ui_pnl_help_message);
        const int can_scroll = mux_get_hidden_below(ui_pnl_item) > 0;

        if (can_scroll) {
            mux_show(ui_lbl_help_nav_ud_glyph);
            mux_show(ui_lbl_help_nav_ud);
        } else {
            mux_hide(ui_lbl_help_nav_ud_glyph);
            mux_hide(ui_lbl_help_nav_ud);
        }

        if (orientation_showing()) {
            mux_show(ui_lbl_help_nav_x_glyph);
            mux_show(ui_lbl_help_nav_x);
        } else {
            mux_hide(ui_lbl_help_nav_x_glyph);
            mux_hide(ui_lbl_help_nav_x);
        }

        const int trans = config.visual.element_transition;

        mux_curve_fn path;
        uint32_t duration;
        switch (trans) {
            case TSN_BOUNCE_RIGHT:
            case TSN_BOUNCE_LEFT:
            case TSN_BOUNCE_UP:
            case TSN_BOUNCE_DOWN:
                path = mux_curve_bounce;
                duration = 450;
                break;
            case TSN_SHOOT_RIGHT:
            case TSN_SHOOT_LEFT:
            case TSN_SHOOT_UP:
            case TSN_SHOOT_DOWN:
                path = mux_curve_overshoot;
                duration = 350;
                break;
            default:
                path = mux_curve_out;
                duration = 250;
                break;
        }

        if (trans < TSN_FADE_IN || trans >= TSN_DISABLED) {
            mux_look_back_alpha(ui_pnl_help, 155, MUX_BODY);
            mux_look_alpha(ui_pnl_help_message, MUX_ALPHA_FULL, MUX_BODY);
            return;
        }

        mux_motion_start(&(mux_motion_t) {.target = ui_pnl_help,
                                          .apply = help_dim_alpha_cb,
                                          .from = MUX_ALPHA_NONE,
                                          .to = 155,
                                          .time = 200,
                                          .curve = mux_curve_out});

        mux_motion_t ap = {.target = ui_pnl_help_message, .time = duration, .curve = path};

        const mux_px_t w = mux_screen_width();
        const mux_px_t h = mux_screen_height();

        switch (trans) {
            case TSN_FADE_IN:
                mux_look_alpha(ui_pnl_help_message, MUX_ALPHA_NONE, MUX_BODY);
                ap.apply = help_panel_alpha_cb;
                ap.from = MUX_ALPHA_NONE;
                ap.to = MUX_ALPHA_FULL;
                break;
            case TSN_SLIDE_RIGHT:
            case TSN_BOUNCE_RIGHT:
            case TSN_SHOOT_RIGHT:
                mux_look_shift_x(ui_pnl_help_message, w, MUX_BODY);
                ap.apply = help_panel_x_cb;
                ap.from = w;
                ap.to = 0;
                break;
            case TSN_SLIDE_LEFT:
            case TSN_BOUNCE_LEFT:
            case TSN_SHOOT_LEFT:
                mux_look_shift_x(ui_pnl_help_message, -w, MUX_BODY);
                ap.apply = help_panel_x_cb;
                ap.from = -w;
                ap.to = 0;
                break;
            case TSN_SLIDE_DOWN:
            case TSN_BOUNCE_DOWN:
            case TSN_SHOOT_DOWN:
                mux_look_shift_y(ui_pnl_help_message, -h, MUX_BODY);
                ap.apply = help_panel_y_cb;
                ap.from = -h;
                ap.to = 0;
                break;
            case TSN_SLIDE_UP:
            case TSN_BOUNCE_UP:
            case TSN_SHOOT_UP:
                mux_look_shift_y(ui_pnl_help_message, h, MUX_BODY);
                ap.apply = help_panel_y_cb;
                ap.from = h;
                ap.to = 0;
                break;
            default:
                return;
        }

        mux_motion_start(&ap);
    }
}

void hide_info_box(void) {
    if (!ui_pnl_help) return;

    modal_release();

    mux_motion_stop(ui_pnl_help, help_dim_alpha_cb);
    mux_motion_stop(ui_pnl_help_message, help_panel_y_cb);
    mux_motion_stop(ui_pnl_help_message, help_panel_x_cb);
    mux_motion_stop(ui_pnl_help_message, help_panel_alpha_cb);

    const int trans = config.visual.element_transition;
    if (trans < TSN_FADE_IN || trans >= TSN_DISABLED) {
        help_hide_ready_cb(NULL);
        return;
    }

    mux_motion_start(&(mux_motion_t) {.target = ui_pnl_help_message,
                                      .apply = help_panel_alpha_cb,
                                      .from = MUX_ALPHA_FULL,
                                      .to = MUX_ALPHA_NONE,
                                      .time = 150,
                                      .curve = mux_curve_even});

    mux_motion_start(&(mux_motion_t) {.target = ui_pnl_help,
                                      .apply = help_dim_alpha_cb,
                                      .from = 155,
                                      .to = MUX_ALPHA_NONE,
                                      .time = 150,
                                      .curve = mux_curve_even,
                                      .done = help_hide_ready_cb});
}

void nav_move(mux_focus_list_t *group, const int direction) {
    (direction < 0 ? nav_prev : nav_next)(group, 1);
}

void nav_prev(mux_focus_list_t *group, const int count) {
    for (int i = 0; i < count; i++)
        mux_focus_previous(group);
}

void nav_next(mux_focus_list_t *group, const int count) {
    for (int i = 0; i < count; i++)
        mux_focus_next(group);
}

void move_option(mux_item_t *element, const int count) {
    if (!count) return;

    const uint16_t total = mux_option_get_count(element);
    if (total <= 1) return;

    play_sound(snd_option);

    const uint16_t current = mux_option_get(element);
    int next = (int) current + count;

    if (next < 0) next = total + next % total;
    next %= total;

    mux_option_set(element, (uint16_t) next);

    apply_option_value_long_dot(element);
    set_option_value_scroll_mode(element);

    nav_play_shake(element, count < 0 ? nav_dir_left : nav_dir_right);
}

void watermark(mux_item_t *screen) {
    if (!TEST_IMAGE) return;

    static const uint8_t enc[] = {0xF1, 0xED, 0xEC, 0xF6, 0x85, 0xEC, 0xF6, 0x85, 0xE4, 0x85, 0xF1, 0xE0,
                                  0xF6, 0xF1, 0x85, 0xEC, 0xE8, 0xE4, 0xE2, 0xE0, 0x84, 0x85, 0x88, 0x85,
                                  0xF5, 0xE9, 0xE0, 0xE4, 0xF6, 0xE0, 0x85, 0xF7, 0xE0, 0xF5, 0xEA, 0xF7,
                                  0xF1, 0x85, 0xE4, 0xEB, 0xFC, 0x85, 0xEC, 0xF6, 0xF6, 0xF0, 0xE0, 0xF6,
                                  0x85, 0xF7, 0xE0, 0xF6, 0xF5, 0xEA, 0xEB, 0xF6, 0xEC, 0xE7, 0xE9, 0xFC};

    char msg[sizeof(enc) + 1];
    for (size_t i = 0; i < sizeof(enc); i++)
        msg[i] = (char) (enc[i] ^ 0xA5);
    msg[sizeof(enc)] = '\0';

    mux_item_t *ui_con_test = mux_box_new(screen);
    mux_clear_looks(ui_con_test);
    mux_set_size(ui_con_test, MUX_PERCENT(100), MUX_PERCENT(100));
    mux_set_anchor(ui_con_test, MUX_AT_CENTRE);
    mux_clear_trait(ui_con_test, MUX_SCROLLS);
    mux_look_text_colour(ui_con_test, mux_hex(0xFFFFFF), MUX_BODY);
    mux_look_font(ui_con_test, load_font_notice(), MUX_BODY);

    mux_item_t *ui_lbl_test_top = mux_text_new(ui_con_test);
    mux_set_size(ui_lbl_test_top, MUX_HUG, MUX_HUG);
    mux_set_anchor(ui_lbl_test_top, MUX_AT_TOP);
    mux_set_y(ui_lbl_test_top, 4);
    mux_text_set(ui_lbl_test_top, msg);
    mux_set_trait(ui_lbl_test_top, MUX_FLOATS);

    mux_item_t *ui_lbl_test_bottom = mux_text_new(ui_con_test);
    mux_set_size(ui_lbl_test_bottom, MUX_HUG, MUX_HUG);
    mux_set_anchor(ui_lbl_test_bottom, MUX_AT_BOTTOM);
    mux_set_y(ui_lbl_test_bottom, -4);
    mux_text_set(ui_lbl_test_bottom, msg);
    mux_set_trait(ui_lbl_test_bottom, MUX_FLOATS);

    mux_to_front(ui_con_test);
}

void process_visual_element(const enum visual_type visual, mux_item_t *element) {
    switch (visual) {
        case vis_clock:
            if (!config.visual.clock) mux_hide(element);
            break;
        case vis_bluetooth:
            if (!config.visual.bluetooth) mux_hide(element);
            break;
        case vis_network:
            if (!config.visual.network) mux_hide(element);
            break;
        case vis_battery:
            switch (config.visual.battery) {
                case 1: // Text Only
                    mux_hide(element);
                    mux_show(ui_lbl_battery_percent);
                    break;
                case 2: // Text + Icon
                    mux_show(element);
                    mux_show(ui_lbl_battery_percent);
                    break;
                case 3: // Hidden
                    mux_hide(element);
                    mux_hide(ui_lbl_battery_percent);
                    break;
                default: // Icon Only (0)
                    mux_show(element);
                    mux_hide(ui_lbl_battery_percent);
                    break;
            }
            break;
        case vis_headertitle:
            if (!config.visual.header_title) mux_hide(element);
            break;
    }
}

void update_grid_scroll_position(
    const int row_count, const int row_height, const int current_item_index, mux_item_t *ui_pnl_grid
) {
    const uint8_t cell_row_index = get_grid_row_index(current_item_index);
    const mux_px_t scroll_y = mux_get_scrolled_y(ui_pnl_grid);
    const int first_visible_row = scroll_y / row_height;
    const int last_visible_row = first_visible_row + row_count - 1;

    // Check if the current cell is within the visible range
    if (cell_row_index >= first_visible_row && cell_row_index <= last_visible_row) {
        // The cell is already within the visible range; no scroll needed
        return;
    }

    int y_offset = 0;

    // If the cell is below the visible range, scroll to bring it into view at the bottom
    if (cell_row_index > last_visible_row) {
        y_offset = (cell_row_index - row_count + 1) * row_height;
    }

    // If the cell is above the visible range, scroll to bring it into view at the top
    if (cell_row_index < first_visible_row) {
        y_offset = cell_row_index * row_height;
    }

    mux_scroll_to_y(ui_pnl_grid, y_offset, theme.grid.animation_time > 0 ? MUX_GLIDE : MUX_JUMP);
}

void scroll_object_to_middle(mux_item_t *container, const mux_item_t *item) {
    const mux_px_t scroll_y = mux_get_y(item) - mux_get_height(container) / 2 + mux_get_height(item) / 2;
    mux_scroll_to(container, mux_get_scrolled_x(container), scroll_y, MUX_JUMP);
}

void update_scroll_position(
    const int mux_item_count, const int mux_item_panel, const int ui_count_static, const int current_item_index,
    mux_item_t *ui_pnl_content
) {
    // how many items should be above the currently selected item when scrolling
    const double item_distribution = (mux_item_count - 1) / (double) 2;
    // how many items are off screen
    double scroll_multiplier = current_item_index > item_distribution ? current_item_index - item_distribution : 0;
    // max scroll value
    const int is_at_bottom = current_item_index >= ui_count_static - item_distribution - 1;
    if (is_at_bottom) scroll_multiplier = ui_count_static - mux_item_count;

    if (mux_item_count % 2 == 0 && current_item_index > item_distribution && !is_at_bottom) {
        mux_set_snap(ui_pnl_content, MUX_SNAP_CENTRE);
    } else {
        mux_set_snap(ui_pnl_content, MUX_SNAP_START);
    }

    const int content_panel_y = (int) round(scroll_multiplier * mux_item_panel);

    mux_scroll_to_y(ui_pnl_content, content_panel_y, MUX_JUMP);

    const mux_px_t scroll_range = mux_get_hidden_above(ui_pnl_content) + mux_get_hidden_below(ui_pnl_content);
    if (scroll_range > 0) mux_snap_now(ui_pnl_content, MUX_JUMP);
}

static int row_dim_active = 0;
static int row_dim_index = -1;

static void blank_overflow_rows(const mux_item_t *panel) {
    mux_rect_t panel_area;
    mux_get_rect(panel, &panel_area);

    const uint32_t child_count = mux_get_child_count(panel);

    int fade_active = 0;
    int fade_row = -1;
    if (theme.list_3d.fade > 0 && ui_group) {
        mux_item_t *focused = mux_get_focused(ui_group);
        while (focused && mux_get_parent(focused) != panel)
            focused = mux_get_parent(focused);

        if (focused) {
            fade_active = 1;
            int ordinal = 0;
            for (uint32_t i = 0; i < child_count; i++) {
                mux_item_t *child = mux_get_child(panel, (int32_t) i);
                if (!child || mux_is_hidden(child)) continue;
                if (child == focused) {
                    fade_row = ordinal;
                    break;
                }
                ordinal++;
            }
        }
    }

    int fade_ordinal = 0;
    for (uint32_t i = 0; i < child_count; i++) {
        mux_item_t *child = mux_get_child(panel, (int32_t) i);
        if (!child) continue;

        mux_rect_t child_area;
        mux_get_rect(child, &child_area);

        const mux_px_t tr_y = mux_get_look_shift_y(child, MUX_BODY);
        const mux_px_t y1 = child_area.top - tr_y;
        const mux_px_t y2 = child_area.bottom - tr_y;

        // 2px grace covers row padding, hopefully it is enough!
        const int outside = y2 <= panel_area.top + 2 || y1 >= panel_area.bottom - 2;
        const int peeking = !outside && (y1 < panel_area.top - 2 || y2 > panel_area.bottom + 2);

        mux_alpha_t want = MUX_ALPHA_FULL;
        if (outside) {
            want = MUX_ALPHA_NONE;
        } else if (peeking) {
            want = theme.misc.peek_opacity;
        }

        if (row_dim_active && want != MUX_ALPHA_NONE && (int) i != row_dim_index) want = (mux_alpha_t) (want / 2);

        if (fade_active && !mux_is_hidden(child)) {
            if (want != MUX_ALPHA_NONE) {
                int keep = 100 - theme.list_3d.fade * abs(fade_ordinal - fade_row);
                if (keep < 0) keep = 0;
                want = (mux_alpha_t) (want * keep / 100);
            }
            fade_ordinal++;
        }

        mux_value_t normal_alpha;
        if (!mux_get_own_look(child, MUX_PROP_ALPHA, &normal_alpha, MUX_BODY) || normal_alpha.num != want)
            mux_look_alpha(child, want, MUX_BODY);
    }
}

static void blank_overflow_rows_cb(mux_signal_t *e) {
    blank_overflow_rows(e->item);
}

static mux_item_t *raise_row = NULL;

static void raise_row_draw_cb(mux_signal_t *e);

void nav_watch_list_overflow(mux_item_t *panel) {
    mux_listen(panel, MUX_ON_SCROLL, blank_overflow_rows_cb, NULL);
    mux_listen(panel, MUX_ON_LAYOUT, blank_overflow_rows_cb, NULL);
    mux_listen(panel, MUX_ON_PAINT_AFTER, raise_row_draw_cb, NULL);
}

void nav_refresh_list_overflow(mux_item_t *panel) {
    if (!panel || !mux_exists(panel)) return;

    mux_layout_now(panel);
    blank_overflow_rows(panel);
}

void update_windowed_list(
    const mux_item_t *ui_pnl_content, const int direction, const int current_item_index, const int total_count,
    const int visible_count, void (*update_item_cb)(mux_item_t *ui_lbl_item, mux_item_t *ui_lbl_item_glyph, int index),
    void (*update_items_cb)(int start_index)
) {
    if (total_count <= visible_count) return;

    const int items_before = (visible_count - visible_count % 2) / 2;
    const int items_after = (visible_count - 1) / 2;

    if (direction < 0) {
        if (current_item_index == total_count - 1) {
            update_items_cb(total_count - visible_count);
        } else if (current_item_index >= items_before && current_item_index < total_count - items_after - 1) {
            mux_item_t *last_item = mux_get_child(ui_pnl_content, visible_count - 1);
            mux_set_order(last_item, 0);
            update_item_cb(mux_get_child(last_item, 0), mux_get_child(last_item, 1), current_item_index - items_before);
        }
    } else {
        if (current_item_index == 0) {
            update_items_cb(0);
        } else if (current_item_index > items_before && current_item_index < total_count - items_after) {
            mux_item_t *first_item = mux_get_child(ui_pnl_content, 0);
            mux_set_order(first_item, visible_count - 1);
            update_item_cb(
                mux_get_child(first_item, 0), mux_get_child(first_item, 1), current_item_index + items_after
            );
        }
    }
}

void list_win_focus_group(const int index) {
    if (index < 0 || index >= theme.mux.item.count) return;
    mux_item_t *panel = mux_get_child(ui_pnl_content, index);

    if (!panel) return;

    mux_focus(panel);
    mux_focus(mux_get_child(panel, 0));
    mux_focus(mux_get_child(panel, 1));
}

static int list_win_focus_index_total(const int total) {
    const int before = (theme.mux.item.count - theme.mux.item.count % 2) / 2;
    const int after = (theme.mux.item.count - 1) / 2;

    if (current_item_index < before) return current_item_index;
    if (current_item_index >= total - after) return theme.mux.item.count - (total - current_item_index);

    return before;
}

int list_win_focus_index(void) {
    return list_win_focus_index_total((int) item_count);
}

void list_win_move_index(const int direction) {
    if (direction < 0) {
        current_item_index = current_item_index == 0 ? ui_count_static - 1 : current_item_index - 1;
    } else {
        current_item_index = current_item_index == ui_count_static - 1 ? 0 : current_item_index + 1;
    }
}

static void list_win_update_items_total(
    const int start_index, const int total,
    void (*update_item_cb)(mux_item_t *ui_lbl_item, mux_item_t *ui_lbl_item_glyph, int index)
) {
    const int max = total - start_index;
    if (max <= 0) return;

    const uint64_t list_start = fe_perf_begin();

    int count = theme.mux.item.count;
    if (count > max) count = max;

    for (int index = 0; index < count; ++index) {
        const mux_item_t *panel_item = mux_get_child(ui_pnl_content, index);
        update_item_cb(mux_get_child(panel_item, 0), mux_get_child(panel_item, 1), start_index + index);
    }

    fe_perf_end(fe_perf_stage_list, list_start);
}

void list_win_update_items(
    const int start_index, void (*update_item_cb)(mux_item_t *ui_lbl_item, mux_item_t *ui_lbl_item_glyph, int index)
) {
    list_win_update_items_total(start_index, (int) item_count, update_item_cb);
}

void list_win_focus_initial(void (*update_item_cb)(mux_item_t *ui_lbl_item, mux_item_t *ui_lbl_item_glyph, int index)) {
    const int count = theme.mux.item.count;

    if ((int) item_count <= count) {
        list_win_focus_group(current_item_index);
    } else {
        const int before = (count - count % 2) / 2;
        const int after = (count - 1) / 2;

        int start_index;
        if (current_item_index < before) {
            start_index = 0;
        } else if (current_item_index >= (int) item_count - after) {
            start_index = (int) item_count - count;
        } else {
            start_index = current_item_index - before;
        }

        list_win_update_items(start_index, update_item_cb);

        int new_item_index = current_item_index - start_index;
        if (new_item_index < 0) new_item_index = 0;
        if (new_item_index >= count) new_item_index = count - 1;

        list_win_focus_group(new_item_index);
        list_win_update_peek(update_item_cb);
    }

    set_label_long_mode(&theme, mux_get_focused(ui_group), config.visual.name_scroll);

    nav_moved = 1;
    first_open = 0;
}

static void (*list_win_active_update_item_cb)(mux_item_t *ui_lbl_item, mux_item_t *ui_lbl_item_glyph, int index) = NULL;
static int list_win_active_total = 0;

static void list_win_update_items_trampoline(const int start_index) {
    list_win_update_items_total(start_index, list_win_active_total, list_win_active_update_item_cb);
}

void list_win_step(const list_win_view *view, const int steps, const int direction) {
    if (!ui_count_static || !view) return;
    if (first_open) {
        first_open = 0;
    } else {
        play_sound(snd_navigate);
    }

    const int visible_count = theme.mux.item.count;
    const int windowed = !view->grid && view->total > visible_count;

    if (!view->grid) apply_text_long_dot(&theme, mux_get_focused(ui_group));

    if (!view->grid && !windowed) {
        for (int step = 0; step < steps; ++step)
            list_win_move_index(direction);
        list_win_focus_group(current_item_index);
    } else {
        list_win_active_update_item_cb = view->update_row;
        list_win_active_total = view->total;

        for (int step = 0; step < steps; ++step) {
            list_win_move_index(direction);

            if (!is_carousel_grid_mode()) {
                nav_move(ui_group, direction);
                nav_move(ui_group_glyph, direction);
                nav_move(ui_group_panel, direction);
            }

            if (windowed) {
                update_windowed_list(
                    ui_pnl_content, direction, current_item_index, view->total, visible_count, view->update_row,
                    list_win_update_items_trampoline
                );
                list_win_focus_group(list_win_focus_index_total(view->total));
            } else if (view->update_grid) {
                view->update_grid(direction);
            }
        }

        if (windowed) list_win_update_peek_total(view->total, view->update_row);
    }

    if (!view->grid) set_label_long_mode(&theme, mux_get_focused(ui_group), config.visual.name_scroll);

    nav_moved = 1;
}

void list_win_nav_move(
    const int steps, const int direction,
    void (*update_item_cb)(mux_item_t *ui_lbl_item, mux_item_t *ui_lbl_item_glyph, int index)
) {
    const list_win_view view = {(int) item_count, 0, update_item_cb, NULL};
    list_win_step(&view, steps, direction);
}

int list_win_peek_rows(const int total) {
    const int count = theme.mux.item.count;
    return total > count && count % 2 == 0;
}

void list_win_ungroup_peek(const int total) {
    if (!list_win_peek_rows(total)) return;
    mux_item_t *panel = mux_get_child(ui_pnl_content, theme.mux.item.count);
    if (!panel) return;

    mux_focus_list_remove(panel);
    for (uint32_t index = 0; index < mux_get_child_count(panel); index++)
        mux_focus_list_remove(mux_get_child(panel, (int32_t) index));
}

void list_win_update_peek_total(
    const int total, void (*update_item_cb)(mux_item_t *ui_lbl_item, mux_item_t *ui_lbl_item_glyph, int index)
) {
    const int count = theme.mux.item.count;
    if (!list_win_peek_rows(total) || !update_item_cb) return;

    const int window_start = current_item_index - list_win_focus_index_total(total);
    const int peek_index = window_start + count;
    const int middle = current_item_index >= count / 2 && peek_index < total;

    mux_scroll_to_y(ui_pnl_content, middle ? theme.mux.item.panel / 2 : 0, MUX_JUMP);

    if (middle) {
        const mux_item_t *peek_panel = mux_get_child(ui_pnl_content, count);
        if (peek_panel) update_item_cb(mux_get_child(peek_panel, 0), mux_get_child(peek_panel, 1), peek_index);
    }
}

void list_win_update_peek(void (*update_item_cb)(mux_item_t *ui_lbl_item, mux_item_t *ui_lbl_item_glyph, int index)) {
    list_win_update_peek_total((int) item_count, update_item_cb);
}

void add_drop_down_options(mux_item_t *ui_lbl_item_drop_down, char *options[], const int count) {
    mux_option_clear(ui_lbl_item_drop_down);

    for (unsigned int i = 0; i < count; i++) {
        mux_option_add(ui_lbl_item_drop_down, options[i]);
    }
}

void map_drop_down_to_index(
    mux_item_t *dropdown, const int value, const int *options, const int num_options, const int def_index
) {
    for (int i = 0; i < num_options; i++) {
        if (value == options[i]) {
            mux_option_set(dropdown, i);
            return;
        }
    }

    mux_option_set(dropdown, def_index);
}

int map_drop_down_to_value(const int selected_index, const int *options, const int num_options, const int def_value) {
    if (selected_index >= 0 && selected_index < num_options) {
        return options[selected_index];
    }

    return def_value;
}

void show_progress_bar(char *message) {
    progress_bar_value = 0;
    progress_bar_last_value = INT_MIN;

    mux_bar_set_span(ui_bar_progress, MUX_BAR_FROM_START);
    snprintf(progress_bar_message, sizeof(progress_bar_message), "%s", message);
    timer_update_progress = mux_timer_new(TIMER_REFRESH, update_progress_bar, NULL);
}

void update_progress_bar(mux_timer_t *timer) {
    (void) timer;

    const int indeterminate = progress_bar_value == PROGRESS_INDETERMINATE;
    const int was_indeterminate = progress_bar_last_value == PROGRESS_INDETERMINATE;

    if (!indeterminate && progress_bar_last_value == progress_bar_value) return;

    if (indeterminate != was_indeterminate) {
        mux_bar_set_span(ui_bar_progress, indeterminate ? MUX_BAR_BETWEEN : MUX_BAR_FROM_START);

        if (indeterminate) {
            bounce_pos = 0;
            bounce_direction = 1;
        }
    }

    progress_bar_last_value = progress_bar_value;

    if (indeterminate) {
        bounce_pos += bounce_direction * BOUNCE_STEP;

        if (bounce_pos >= 100 - BOUNCE_SEGMENT_WIDTH) {
            bounce_pos = 100 - BOUNCE_SEGMENT_WIDTH;
            bounce_direction = -1;
        } else if (bounce_pos <= 0) {
            bounce_pos = 0;
            bounce_direction = 1;
        }

        mux_bar_set_start(ui_bar_progress, bounce_pos);
        mux_bar_set(ui_bar_progress, bounce_pos + BOUNCE_SEGMENT_WIDTH);
        mux_text_set(ui_lbl_progress, progress_bar_message);
    } else {
        mux_bar_set(ui_bar_progress, progress_bar_value);

        char buf[256];
        snprintf(buf, sizeof(buf), "%s: %d%%", progress_bar_message, progress_bar_value);
        mux_text_set(ui_lbl_progress, buf);
    }

    if (mux_is_hidden(ui_pnl_progress)) {
        mux_show(ui_pnl_progress);
        mux_to_front(ui_pnl_progress);
    }
}

void hide_progress_bar(void) {
    if (timer_update_progress) {
        mux_timer_stop(timer_update_progress);
        timer_update_progress = NULL;
    }

    mux_bar_set_span(ui_bar_progress, MUX_BAR_FROM_START);
    mux_hide(ui_pnl_progress);
}

static void update_bounce_progress_bar(mux_timer_t *timer) {
    (void) timer;

    bounce_pos += bounce_direction * BOUNCE_STEP;

    if (bounce_pos >= 100 - BOUNCE_SEGMENT_WIDTH) {
        bounce_pos = 100 - BOUNCE_SEGMENT_WIDTH;
        bounce_direction = -1;
    } else if (bounce_pos <= 0) {
        bounce_pos = 0;
        bounce_direction = 1;
    }

    mux_bar_set_start(ui_bar_progress, bounce_pos);
    mux_bar_set(ui_bar_progress, bounce_pos + BOUNCE_SEGMENT_WIDTH);

    if (bounce_timeout > 0) {
        const int elapsed = (int) (time(NULL) - bounce_start);
        const int remaining = bounce_timeout - elapsed > 0 ? bounce_timeout - elapsed : 0;

        if (remaining != bounce_last_remaining) {
            bounce_last_remaining = remaining;

            char buf[MAX_BUFFER_SIZE];
            snprintf(buf, sizeof(buf), "%s (%ds)", bounce_base_message, remaining);
            mux_text_set(ui_lbl_progress, buf);
        }
    }
}

void show_bounce_progress_bar(const char *message, const int timeout_seconds) {
    snprintf(bounce_base_message, sizeof(bounce_base_message), "%s", message);
    bounce_timeout = timeout_seconds;
    bounce_start = time(NULL);
    bounce_last_remaining = -1;

    if (bounce_timeout > 0) {
        char buf[MAX_BUFFER_SIZE];
        snprintf(buf, sizeof(buf), "%s (%ds)", bounce_base_message, bounce_timeout);
        mux_text_set(ui_lbl_progress, buf);
        bounce_last_remaining = bounce_timeout;
    } else {
        mux_text_set(ui_lbl_progress, bounce_base_message);
    }

    mux_bar_set_span(ui_bar_progress, MUX_BAR_BETWEEN);

    bounce_pos = 0;
    bounce_direction = 1;

    mux_bar_set_start(ui_bar_progress, 0);
    mux_bar_set(ui_bar_progress, BOUNCE_SEGMENT_WIDTH);

    mux_show(ui_pnl_progress);
    mux_to_front(ui_pnl_progress);

    timer_bounce_progress = mux_timer_new(TIMER_REFRESH, update_bounce_progress_bar, NULL);
}

void hide_bounce_progress_bar(void) {
    if (timer_bounce_progress) {
        mux_timer_stop(timer_bounce_progress);
        timer_bounce_progress = NULL;
    }

    bounce_timeout = 0;

    mux_bar_set_span(ui_bar_progress, MUX_BAR_FROM_START);
    mux_hide(ui_pnl_progress);
}

int direct_to_previous(mux_item_t **ui_objects, const size_t ui_count_static, int *nav_moved) {
    if (!file_exist(MUOS_PDI_LOAD)) return 0;

    char *prev = read_all_char_from(MUOS_PDI_LOAD);
    if (!prev) return 0;

    int text_hit = 0;
    for (size_t i = 0; i < ui_count_static; i++) {
        const int item_hidden = mux_is_hidden(ui_objects[i]);
        if (!item_hidden && strcasecmp(mux_get_data(ui_objects[i]), prev) == 0) break;
        if (!item_hidden) text_hit++;
    }

    int nav_next_return = 0;
    if (text_hit > 0) {
        *nav_moved = 1;
        nav_next_return = text_hit;
    }

    free(prev);
    remove(MUOS_PDI_LOAD);

    return nav_next_return;
}

static mux_item_t *shake_prev_focused = NULL;
static int shake_suppress = 0;
static mux_motion_fn shake_prev_exec_cb = NULL;

void nav_suppress_next_shake(void) {
    shake_suppress = 1;
    shake_prev_focused = NULL;
}

void nav_unsuppress_shake(void) {
    shake_suppress = 0;
}

static void focus_shake_y_cb(void *item, const int32_t v) {
    mux_look_shift_y(item, v, MUX_BODY);
}

static void focus_shake_x_cb(void *item, const int32_t v) {
    mux_look_shift_x(item, v, MUX_BODY);
}

static void reset_shake_styles(mux_item_t *item) {
    mux_look_shift_y(item, 0, MUX_BODY);
    mux_look_shift_x(item, 0, MUX_BODY);
}

enum { sel_dir_up = 0, sel_dir_down = 1, sel_dir_left = 2, sel_dir_right = 3, sel_dir_all = 4 };

static int last_nav_dir = nav_dir_down;

void nav_set_last_dir(const enum nav_direction dir) {
    last_nav_dir = dir;
}

static mux_item_t *shake_screen_ancestor(mux_item_t *item) {
    mux_item_t *ancestor = item;
    while (ancestor && mux_get_parent(ancestor) != ui_screen) {
        ancestor = mux_get_parent(ancestor);
    }
    return ancestor;
}

static void raise_row_draw_cb(mux_signal_t *e) {
    if (!raise_row || !mux_exists(raise_row)) return;
    if (mux_get_parent(raise_row) != e->item) return;
    if (mux_is_hidden(raise_row)) return;

    mux_draw_item(mux_signal_painter(e), raise_row);
}

static mux_item_t *hoist_panel = NULL;
static uint32_t hoist_index = 0;

static mux_item_t *focus_scroll_label = NULL;
static mux_item_t *focus_scroll_value = NULL;
static mux_item_t *fade_focus = NULL;

static mux_item_t *focus_scroll_track(mux_item_t *previous, mux_focus_list_t *group) {
    mux_item_t *focused = group ? mux_get_focused(group) : NULL;
    if (focused && (!mux_is_kind(focused, &mux_text_kind) || mux_is_hidden(focused))) focused = NULL;

    if (previous && previous != focused && mux_exists(previous) && mux_is_kind(previous, &mux_text_kind)) {
        const mux_text_fit_t mode = mux_text_get_fit(previous);
        if (mode == MUX_FIT_SWAY || mode == MUX_FIT_LOOP) mux_text_set_fit(previous, MUX_FIT_DOTS);
    }

    if (focused && mux_text_get_fit(focused) == MUX_FIT_DOTS && mux_text_is_dotted(focused))
        set_option_label_scroll_mode(focused);

    return focused;
}

void focus_scroll_tick(void) {
    if (grid_mode_enabled) return;

    focus_scroll_label = focus_scroll_track(focus_scroll_label, ui_group);
    focus_scroll_value = focus_scroll_track(focus_scroll_value, ui_group_value);

    if (theme.list_3d.fade > 0 && ui_group && ui_pnl_content && mux_exists(ui_pnl_content)) {
        mux_item_t *focused = mux_get_focused(ui_group);
        if (focused != fade_focus) {
            fade_focus = focused;
            blank_overflow_rows(ui_pnl_content);
        }
    }
}

void nav_screen_reset(void) {
    footer_reset_scroll();

    focus_scroll_label = NULL;
    focus_scroll_value = NULL;
    fade_focus = NULL;

    raise_row = NULL;
    hoist_panel = NULL;
    hoist_index = 0;

    shake_prev_focused = NULL;
    shake_prev_exec_cb = NULL;
    shake_suppress = 0;

    row_dim_active = 0;
    row_dim_index = -1;
}

static void shake_cleanup_cb(mux_motion_t *a) {
    mux_item_t *item = a->target;
    if (!item || !mux_exists(item)) return;

    mux_item_t *ancestor = shake_screen_ancestor(item);
    if (!ancestor) return;

    if (ancestor == ui_pnl_content && mux_has_trait(ancestor, MUX_SPILLS)) {
        mux_clear_trait(ancestor, MUX_SPILLS);
        mux_repaint(ancestor);

        if (hoist_panel && mux_exists(hoist_panel)) {
            mux_set_order(hoist_panel, (int32_t) hoist_index);
        }
        hoist_panel = NULL;
    }

    const mux_item_t *row = item;
    while (row && mux_get_parent(row) != ancestor)
        row = mux_get_parent(row);

    if (row && row == raise_row) {
        mux_repaint(raise_row);
        raise_row = NULL;
    }
}

static mux_motion_fn play_shake(mux_item_t *item, const enum nav_direction hint) {
    const int level = config.visual.selection_animation;
    if (level <= 0 || level > 6) return NULL;
    if (!item || !mux_exists(item)) return NULL;
    if (grid_motion_owns(item)) return NULL;

    int dir = config.visual.selection_style;
    if (dir == sel_dir_all) {
        switch (hint) {
            case nav_dir_up:
                dir = sel_dir_up;
                break;
            case nav_dir_left:
                dir = sel_dir_left;
                break;
            case nav_dir_right:
                dir = sel_dir_right;
                break;
            case nav_dir_down:
            default:
                dir = sel_dir_down;
                break;
        }
    }

    mux_motion_fn exec_cb;
    int sign;
    switch (dir) {
        case sel_dir_up:
            exec_cb = focus_shake_y_cb;
            sign = -1;
            break;
        case sel_dir_left:
            exec_cb = focus_shake_x_cb;
            sign = -1;
            break;
        case sel_dir_right:
            exec_cb = focus_shake_x_cb;
            sign = 1;
            break;
        case sel_dir_down:
        default:
            exec_cb = focus_shake_y_cb;
            sign = 1;
            break;
    }

    static const int shake_travel[] = {0, 2, 4, 6, 8, 10, 30};

    mux_motion_stop(item, exec_cb);
    reset_shake_styles(item);

    const int travel = sign * shake_travel[level];

    mux_item_t *ancestor = shake_screen_ancestor(item);
    if (ancestor) {
        int poke = 0;

        if (exec_cb == focus_shake_y_cb && ancestor == ui_pnl_content) {
            mux_rect_t item_area;
            mux_rect_t panel_area;
            mux_get_rect(item, &item_area);
            mux_get_rect(ancestor, &panel_area);

            poke = sign < 0 ? item_area.top + travel < panel_area.top : item_area.bottom + travel > panel_area.bottom;
        }

        if (poke) {
            if (!hoist_panel) {
                hoist_index = mux_get_order(ancestor);
                hoist_panel = ancestor;
                mux_to_front(ancestor);
            }

            mux_set_trait(ancestor, MUX_SPILLS);
            blank_overflow_rows(ancestor);
        }

        mux_item_t *row = item;
        while (row && mux_get_parent(row) != ancestor)
            row = mux_get_parent(row);

        if (row && row != ancestor) {
            if (raise_row && raise_row != row && mux_exists(raise_row)) mux_repaint(raise_row);
            raise_row = row;
        }
    }

    mux_motion_start(&(mux_motion_t) {.target = item,
                                      .apply = exec_cb,
                                      .to = travel,
                                      .time = 80,
                                      .back_time = 130,
                                      .back_delay = 20,
                                      .curve = mux_curve_in_out,
                                      .ended = shake_cleanup_cb});

    return exec_cb;
}

void nav_focus_shake_cb(const mux_focus_list_t *group) {
    if (shake_prev_focused && mux_exists(shake_prev_focused) && !grid_motion_owns(shake_prev_focused)) {
        mux_motion_stop(shake_prev_focused, shake_prev_exec_cb);
        reset_shake_styles(shake_prev_focused);
    }

    mux_item_t *focused = mux_get_focused(group);
    shake_prev_focused = focused;

    if (shake_suppress) return;

    const mux_motion_fn exec_cb = play_shake(focused, last_nav_dir);
    if (exec_cb) shake_prev_exec_cb = exec_cb;
}

void nav_play_shake(mux_item_t *item, const enum nav_direction hint) {
    play_shake(item, hint);
}
