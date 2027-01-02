#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <common/platform/input.h>
#include <common/ui/common.h>
#include <common/ui/dialogue.h>
#include <common/ui/osk.h>
#include "../../module/muxshare.h"
#include "cheatbook.h"
#include "cheats.h"
#include "../core/muxretro.h"
#include "../input/nav_repeat.h"

static int active = 0;
static uint64_t prev_nav_mask = 0;

static nav_repeat_t rpt_up = {0};
static nav_repeat_t rpt_down = {0};
static nav_repeat_t rpt_left = {0};
static nav_repeat_t rpt_right = {0};
static nav_repeat_t rpt_osk_up = {0};
static nav_repeat_t rpt_osk_down = {0};
static nav_repeat_t rpt_osk_left = {0};
static nav_repeat_t rpt_osk_right = {0};
static nav_repeat_t rpt_osk_backspace = {0};

static mux_dialogue manage_dlg;
static mux_dialogue delete_dlg;
static const char *manage_options[2];
enum { manage_edit = 0, manage_delete };

typedef enum { row_own = 0, row_group, row_book } row_kind;

struct cheat_row {
    row_kind kind;
    int index;
};

static struct cheat_row *rows;
static int open_group = -1;
static int group_row;
static int hint_row = -1;

typedef enum { editor_closed = 0, editor_name, editor_code } editor_stage;

static editor_stage editor = editor_closed;
static int editing_index = -1;
static char draft_name[CHEAT_DESC_MAX];
static char draft_code[CHEAT_CODE_MAX];
static mux_item_t *entry_panel;
static mux_item_t *entry_heading;
static mux_item_t *entry_text;
static uint64_t modal_prev_mask;

static uint64_t current_nav_mask(void) {
    const int confirm = mux_input_pressed(mux_input_a);
    const int back = mux_input_pressed(mux_input_b);
    const int manage = mux_input_pressed(mux_input_x);
    const int add = mux_input_pressed(mux_input_y);
    const int select_btn = mux_input_pressed(mux_input_select);
    const int start_btn = mux_input_pressed(mux_input_start);

    return nav_dir_bits() | (confirm ? BIT(4) : 0) | (back ? BIT(5) : 0) | (manage ? BIT(6) : 0) | (add ? BIT(7) : 0)
           | (select_btn ? BIT(8) : 0) | (start_btn ? BIT(9) : 0) | nav_mask_page();
}

static const char *row_name(const struct cheat_row *row) {
    if (row->kind == row_own) return cheats_list[row->index].desc;
    if (row->kind == row_group) return cheat_book_group_at(row->index)->name;
    return cheat_book_code_at(row->index)->name;
}

static const char *row_value_text(const struct cheat_row *row) {
    static char counts[32];

    if (row->kind == row_group) {
        snprintf(
            counts, sizeof(counts), "%d/%d", cheat_book_enabled_count(row->index),
            cheat_book_group_at(row->index)->count
        );
        return counts;
    }

    const int enabled =
        row->kind == row_own ? cheats_list[row->index].enabled : cheat_book_code_at(row->index)->enabled;
    return enabled ? lang.generic.enabled : lang.generic.disabled;
}

static void add_row(const row_kind kind, const int index) {
    rows[ui_count_static++] = (struct cheat_row) {.kind = kind, .index = index};
}

static void list_rows(void) {
    free(rows);
    ui_count_static = 0;
    rows = calloc((size_t) (cheats_count + cheat_book_group_count() + cheat_book_code_count() + 1), sizeof(*rows));
    if (!rows) return;

    if (open_group >= 0) {
        const struct cheat_book_group *group = cheat_book_group_at(open_group);
        for (int index = 0; group && index < group->count; index++)
            add_row(row_book, group->first + index);
        return;
    }

    for (int index = 0; index < cheats_count; index++)
        add_row(row_own, index);
    for (int index = 0; index < cheat_book_group_count(); index++)
        if (cheat_book_group_at(index)->count > 0) add_row(row_group, index);
    for (int index = 0; index < cheat_book_code_count(); index++)
        if (cheat_book_code_at(index)->group < 0) add_row(row_book, index);
}

static const struct cheat_row *focused_row(void) {
    return current_item_index >= 0 && current_item_index < ui_count_static ? &rows[current_item_index] : NULL;
}

static int own_row_focused(void) {
    const struct cheat_row *row = focused_row();
    return row && row->kind == row_own;
}

static void build_cheat_row(const struct cheat_row *row) {
    const char *name = row_name(row);
    mux_item_t *panel = mux_box_new(ui_pnl_content);
    mux_item_t *label = mux_text_new(panel);
    mux_item_t *icon = mux_image_new(panel);
    mux_item_t *value = mux_text_new(panel);

    apply_theme_list_panel(panel);
    apply_theme_option_item_label(&theme, label, name, 1);
    apply_theme_list_glyph(&theme, icon, "muxretro", row->kind == row_group ? "folder" : "cheat");
    apply_theme_list_value(&theme, value, row_value_text(row));
    apply_size_to_content(&theme, ui_pnl_content, label, icon, name);
    apply_text_long_dot(&theme, label);

    mux_focus_list_add(ui_group, label);
    mux_focus_list_add(ui_group_glyph, icon);
    mux_focus_list_add(ui_group_panel, panel);
    mux_focus_list_add(ui_group_value, value);
}

static void refresh_value(const int row) {
    mux_item_t *panel = mux_get_child(ui_pnl_content, row);
    mux_item_t *value = panel ? mux_get_child(panel, 2) : NULL;
    if (value) mux_text_set(value, row_value_text(&rows[row]));
}

static void refresh_row(const int row, const enum nav_direction shake_dir) {
    const int group = rows[row].kind == row_book ? cheat_book_code_at(rows[row].index)->group : -1;
    if (group >= 0 && cheat_book_group_at(group)->exclusive)
        for (int other = 0; other < ui_count_static; other++)
            if (other != row) refresh_value(other);

    mux_item_t *panel = mux_get_child(ui_pnl_content, row);
    if (!panel) return;

    mux_item_t *value = mux_get_child(panel, 2);
    if (!value) return;

    mux_text_set(value, row_value_text(&rows[row]));
    nav_play_shake(value, shake_dir);
}

static void apply_list_nav(void) {
    const struct cheat_row *row = focused_row();
    const int group = row && row->kind == row_group;
    const int toggles = row && !group;

    hint_row = current_item_index;
    nav_show_text(nav_btn_a, group ? lang.generic.select : toggles ? lang.muxretro.cheats_screen.toggle : NULL);
    nav_show_text(nav_btn_x, own_row_focused() ? lang.muxretro.cheats_screen.manage : NULL);
    nav_show_text(nav_btn_y, open_group < 0 && cheats_count < CHEAT_MAX ? lang.generic.add : NULL);
    nav_show_text(nav_btn_lr, toggles ? lang.generic.change : NULL);

    setup_nav((struct nav_bar[]) {{nav_btn_b, lang.generic.back}, {0}});
}

static void rebuild_cheat_rows_at(const int focus) {
    mux_remove_children(ui_pnl_content);
    reset_ui_groups();

    current_item_index = 0;
    list_rows();

    for (int row = 0; row < ui_count_static; row++)
        build_cheat_row(&rows[row]);

    first_open = 0;

    mux_text_set(ui_lbl_screen_message, ui_count_static > 0 ? "" : lang.muxretro.cheats_screen.empty_help);

    if (ui_count_static > 0 && focus > 0) {
        const int wanted = focus < ui_count_static ? focus : ui_count_static - 1;
        gen_step_movement(wanted, +1, 2, 0, 0);
    }

    apply_list_nav();
}

static void rebuild_cheat_rows(void) {
    rebuild_cheat_rows_at(0);
}

static void open_cheat_group(const int index) {
    group_row = current_item_index;
    open_group = index;
    rebuild_cheat_rows();
}

static void close_cheat_group(void) {
    open_group = -1;
    rebuild_cheat_rows_at(group_row);
}

static void close_cheats(void) {
    active = 0;
    free(rows);
    rows = NULL;
    mux_text_set(ui_lbl_screen_message, "");
    nav_show(nav_btn_x, 0);
    nav_show(nav_btn_y, 0);

    pause_menu_rebuild();
    pause_menu_focus_cheats_item();
    pause_menu_show_nav_hints();
    pause_menu_sync_input_mask();
}

static void create_editor_objects(void) {
    entry_panel = mux_box_new(ui_screen);
    mux_set_width(entry_panel, device.mux.width);
    mux_set_height(entry_panel, device.mux.height);
    mux_set_anchor(entry_panel, MUX_AT_CENTRE);
    mux_set_flow(entry_panel, MUX_FLOW_DOWN_WRAP);
    mux_set_pack(entry_panel, MUX_PACK_CENTRE, MUX_PACK_CENTRE, MUX_PACK_CENTRE);
    mux_hide(entry_panel);
    mux_clear_trait(entry_panel, MUX_SCROLLS);
    mux_look_corner(entry_panel, 0, MUX_BODY);
    mux_look_back_colour(entry_panel, mux_hex(0x000000), MUX_BODY);
    mux_look_back_alpha(entry_panel, 192, MUX_BODY);
    mux_look_border_width(entry_panel, 0, MUX_BODY);
    mux_look_padding(entry_panel, 5, MUX_BODY);
    mux_look_row_gap(entry_panel, 5, MUX_BODY);

    entry_heading = mux_text_new(entry_panel);
    mux_set_width(entry_heading, device.mux.width * 5 / 6);
    mux_look_text_side(entry_heading, MUX_TEXT_CENTRE, MUX_BODY);
    mux_look_text_colour(entry_heading, mux_hex(theme.osk.text), MUX_BODY);

    entry_text = mux_field_new(entry_panel);
    mux_set_width(entry_text, device.mux.width * 5 / 6);
    mux_set_height(entry_text, MUX_HUG);
    mux_set_anchor(entry_text, MUX_AT_CENTRE);
    mux_field_set_one_line(entry_text, 1);
    mux_look_corner(entry_text, theme.osk.radius, MUX_BODY);
    mux_look_border_colour(entry_text, mux_hex(theme.osk.border), MUX_BODY);
    mux_look_border_alpha(entry_text, theme.osk.border_alpha, MUX_BODY);
    mux_look_border_width(entry_text, 2, MUX_BODY);
}

static void trim_entry(char *value) {
    char *start = value;
    while (*start == ' ' || *start == '\t')
        start++;
    if (start != value) memmove(value, start, strlen(start) + 1);

    size_t length = strlen(value);
    while (length > 0 && (value[length - 1] == ' ' || value[length - 1] == '\t'))
        value[--length] = '\0';
}

static void open_editor_stage(const editor_stage stage, const char *seed) {
    editor = stage;
    mux_text_set(
        entry_heading, stage == editor_name ? lang.muxretro.cheats_screen.name : lang.muxretro.cheats_screen.code
    );
    init_osk(entry_panel, entry_text, 0, 0, (uint16_t) ((stage == editor_name ? CHEAT_DESC_MAX : CHEAT_CODE_MAX) - 1));
    key_show = 1;
    osk_show(entry_panel);
    mux_field_set(entry_text, seed ? seed : "");
    modal_prev_mask = current_nav_mask();
}

static void start_editor(const int index) {
    if (index < -1 || index >= cheats_count) return;
    if (index < 0 && cheats_count >= CHEAT_MAX) {
        pause_menu_show_toast(lang.muxretro.cheats_screen.limit_reached);
        return;
    }

    editing_index = index;
    if (index >= 0) {
        snprintf(draft_name, sizeof(draft_name), "%s", cheats_list[index].desc);
        snprintf(draft_code, sizeof(draft_code), "%s", cheats_list[index].code);
    } else {
        draft_name[0] = '\0';
        draft_code[0] = '\0';
    }

    open_editor_stage(editor_name, draft_name);
}

static void hide_editor(void) {
    editor = editor_closed;
    key_show = 0;
    reset_osk(key_entry);
    mux_field_set(entry_text, "");
    mux_focus_list_watch(ui_group, NULL);
    osk_hide(entry_panel);
}

static void cancel_editor(void) {
    const int focus = editing_index;
    editing_index = -1;
    close_osk(key_entry, ui_group, entry_text, entry_panel);
    editor = editor_closed;
    rebuild_cheat_rows_at(focus);
    prev_nav_mask = current_nav_mask();
}

static void finish_editor_stage(void) {
    const char *text = mux_field_get(entry_text);

    if (editor == editor_name) {
        snprintf(draft_name, sizeof(draft_name), "%s", text ? text : "");
        trim_entry(draft_name);
        if (!draft_name[0]) {
            pause_menu_show_toast(lang.muxretro.cheats_screen.name_needed);
            return;
        }

        open_editor_stage(editor_code, draft_code);
        return;
    }

    snprintf(draft_code, sizeof(draft_code), "%s", text ? text : "");
    trim_entry(draft_code);
    if (!draft_code[0]) {
        pause_menu_show_toast(lang.muxretro.cheats_screen.code_needed);
        return;
    }

    const int focus = editing_index < 0 ? cheats_count : editing_index;
    const int saved = editing_index < 0 ? cheats_create(draft_name, draft_code)
                                        : cheats_update(editing_index, draft_name, draft_code);
    hide_editor();
    editing_index = -1;
    rebuild_cheat_rows_at(focus);
    pause_menu_show_toast(saved ? lang.muxretro.cheats_screen.saved : lang.muxretro.cheats_screen.save_failed);
    prev_nav_mask = current_nav_mask();
}

static mux_item_t *active_keyboard(void) {
    return key_show == 2 && num_entry ? num_entry : key_entry;
}

static void tick_editor(const uint64_t edge, const uint64_t mask) {
    if (edge & BIT(9)) {
        finish_editor_stage();
        return;
    }

    if (edge & BIT(4)) {
        play_sound(snd_keypress);
        mux_item_t *keyboard = active_keyboard();
        const char *key = keyboard ? mux_keys_get_text(keyboard, key_curr) : NULL;
        if (key && strcasecmp(key, OSK_DONE) == 0)
            finish_editor_stage();
        else if (keyboard)
            mux_send(keyboard, MUX_ON_PRESS, &key_curr);
        return;
    }

    if (edge & BIT(6)) {
        cancel_editor();
        return;
    }

    if (edge & BIT(7)) {
        key_space(entry_text);
        return;
    }

    if (edge & BIT(8)) {
        key_clear(entry_text);
        return;
    }

    if (edge & NAV_PAGE_UP_BIT) {
        key_swap_back();
        return;
    }

    if (edge & NAV_PAGE_DOWN_BIT) {
        key_swap();
        return;
    }

    const uint32_t now = SDL_GetTicks();
    const int up = nav_repeat_step(&rpt_osk_up, edge & BIT(0), mask & BIT(0), 1, now);
    const int down = nav_repeat_step(&rpt_osk_down, edge & BIT(1), mask & BIT(1), 1, now);
    const int left = nav_repeat_step(&rpt_osk_left, edge & BIT(2), mask & BIT(2), 1, now);
    const int right = nav_repeat_step(&rpt_osk_right, edge & BIT(3), mask & BIT(3), 1, now);
    const int backspace = nav_repeat_step(&rpt_osk_backspace, edge & BIT(5), mask & BIT(5), 1, now);

    if (up)
        key_up();
    else if (down)
        key_down();
    else if (left)
        key_left();
    else if (right)
        key_right();
    else if (backspace)
        key_backspace(entry_text);
}

static void apply_delete(void) {
    const int focus = current_item_index;
    if (cheats_delete(focus)) {
        rebuild_cheat_rows_at(focus);
        pause_menu_show_toast(lang.muxretro.cheats_screen.deleted);
    } else {
        pause_menu_show_toast(lang.muxretro.cheats_screen.save_failed);
    }
}

static int modal_tick(void) {
    if (editor == editor_closed && !dialogue_active(&manage_dlg) && !dialogue_active(&delete_dlg)) return 0;

    const uint64_t mask = current_nav_mask();
    const uint64_t edge = mask & ~modal_prev_mask;
    modal_prev_mask = mask;

    if (editor != editor_closed) {
        tick_editor(edge, mask);
        return 1;
    }

    if (dialogue_active(&manage_dlg)) {
        if (edge & (BIT(0) | BIT(1))) {
            dialogue_handle_dpad(&manage_dlg, &theme, edge & BIT(1) ? 1 : -1, 1);
        } else if (edge & BIT(4)) {
            const int choice = manage_dlg.selected;
            dialogue_dismiss(&manage_dlg);
            if (choice == manage_edit) {
                start_editor(current_item_index);
            } else {
                dialogue_open(&delete_dlg, &theme);
                modal_prev_mask = current_nav_mask();
            }
        } else if (edge & BIT(5)) {
            dialogue_mark_cancelled(&manage_dlg);
            dialogue_dismiss(&manage_dlg);
            prev_nav_mask = mask;
        }
        return 1;
    }

    if (edge & (BIT(0) | BIT(1))) {
        dialogue_handle_dpad(&delete_dlg, &theme, edge & BIT(1) ? 1 : -1, 1);
    } else if (edge & BIT(4)) {
        const mux_confirm_opt option = (mux_confirm_opt) delete_dlg.selected;
        dialogue_dismiss(&delete_dlg);
        if (option == mux_confirm_yep)
            apply_delete();
        else
            prev_nav_mask = mask;
    } else if (edge & BIT(5)) {
        dialogue_mark_cancelled(&delete_dlg);
        dialogue_dismiss(&delete_dlg);
        prev_nav_mask = mask;
    }

    return 1;
}

void cheats_menu_init(void) {
    manage_options[manage_edit] = lang.muxretro.cheats_screen.edit;
    manage_options[manage_delete] = lang.muxretro.cheats_screen.delete;
    dialogue_init(
        &manage_dlg, &theme, ui_screen, lang.muxretro.cheats_screen.manage, NULL, manage_options, 2,
        lang.generic.select, lang.generic.cancel
    );
    dialogue_init_confirm(
        &delete_dlg, &theme, ui_screen, lang.muxretro.cheats_screen.delete_title,
        lang.muxretro.cheats_screen.delete_desc, lang.muxretro.cheats_screen.delete, lang.generic.cancel,
        lang.generic.select, lang.generic.cancel
    );
    delete_dlg.safe_default = mux_confirm_nah;
    create_editor_objects();
}

void cheats_menu_open(void) {
    active = 1;
    editor = editor_closed;
    editing_index = -1;
    open_group = -1;
    prev_nav_mask = current_nav_mask();
    cheats_open_book();
    rebuild_cheat_rows();
}

int cheats_menu_is_active(void) {
    return active;
}

void cheats_menu_tick(void) {
    if (modal_tick()) return;

    const uint64_t mask = current_nav_mask();
    const uint64_t edge = mask & ~prev_nav_mask;
    prev_nav_mask = mask;

    const int menu_tap = pause_menu_take_menu_tap();
    if (pause_menu_help_input(edge & BIT(0), edge & BIT(1), menu_tap || edge & (BIT(4) | BIT(5)))) return;

    if (menu_tap) {
        play_sound(snd_info_open);
        show_info_box(lang.muxretro.cheats, lang.muxretro.help.screen.cheats, 0);
        return;
    }

    if (nav_input_halted()) return;

    const struct cheat_row *row = focused_row();
    const int toggles = row && row->kind != row_group;

    const uint32_t now = SDL_GetTicks();
    int do_up = nav_repeat_step(&rpt_up, edge & BIT(0), mask & BIT(0), current_item_index > 0, now);
    int do_down =
        nav_repeat_step(&rpt_down, edge & BIT(1), mask & BIT(1), current_item_index < ui_count_static - 1, now);
    const int do_left = nav_repeat_step(&rpt_left, edge & BIT(2), mask & BIT(2), toggles, now);
    const int do_right = nav_repeat_step(&rpt_right, edge & BIT(3), mask & BIT(3), toggles, now);

    if (ui_count_static < 2) {
        do_up = 0;
        do_down = 0;
    }

    if (do_up) {
        nav_set_last_dir(nav_dir_up);
        nav_unsuppress_shake();
        gen_step_movement(1, -1, 2, 0, 1);
    } else if (do_down) {
        nav_set_last_dir(nav_dir_down);
        nav_unsuppress_shake();
        gen_step_movement(1, +1, 2, 0, 1);
    } else if (row && row->kind == row_group && edge & BIT(4)) {
        play_sound(snd_confirm);
        open_cheat_group(row->index);
    } else if (toggles && (do_left || do_right || edge & BIT(4))) {
        play_sound(snd_option);
        if (row->kind == row_own ? cheats_toggle(row->index) : cheats_book_toggle(row->index))
            refresh_row(current_item_index, do_left ? nav_dir_left : nav_dir_right);
        else
            pause_menu_show_toast(lang.muxretro.cheats_screen.save_failed);
    } else if (edge & BIT(6) && own_row_focused()) {
        play_sound(snd_confirm);
        dialogue_open(&manage_dlg, &theme);
        modal_prev_mask = current_nav_mask();
    } else if (edge & BIT(7) && open_group < 0) {
        play_sound(snd_confirm);
        start_editor(-1);
    } else if (nav_page_tick(edge, mask, 2)) {
        // Page navigation is handled by the shared list helper.
    } else if (edge & BIT(5)) {
        play_sound(snd_back);
        if (open_group >= 0)
            close_cheat_group();
        else
            close_cheats();
    }

    if (active && hint_row != current_item_index) apply_list_nav();
}
