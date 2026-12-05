#include "muxshare.h"
#include <common/ui/orientation.h>
#include <common/ui/empty_state.h>
#include <vendor/json/json.h>

#define PORTAL_DIR     "/tmp/portal"
#define PORTAL_PAGE    PORTAL_DIR "/page.json"
#define PORTAL_ANSWERS PORTAL_DIR "/answers.json"
#define PORTAL_SCRIPT  OPT_PATH "script/web/portal.py"
#define PORTAL_TIMEOUT 60

#define PASS_ENCODE "********"

#define PORTAL_FIELDS  24
#define PORTAL_OPTIONS 16
#define PORTAL_TEXT    4096

enum portal_kind { kind_text, kind_email, kind_password, kind_check, kind_choice, kind_page, kind_submit };

typedef struct {
    enum portal_kind kind;
    int id;
    char label[MAX_BUFFER_SIZE];
    char value[MAX_BUFFER_SIZE];
    int option_count;
    int option_index;
    char option_label[PORTAL_OPTIONS][64];
    char option_value[PORTAL_OPTIONS][64];
    lv_obj_t *value_label;
} portal_row;

static portal_row rows[PORTAL_FIELDS + 2];
static int row_count = 0;

static char page_title[MAX_BUFFER_SIZE];
static char page_text[PORTAL_TEXT];
static int page_insecure = 0;

static int busy = 0;
static int edit_row = -1;

static lv_obj_t *ui_pnl_entry_portal;
static lv_obj_t *ui_txt_entry_portal;

static void start_probe(void);

static const char *row_glyph(const enum portal_kind kind) {
    switch (kind) {
        case kind_password:
            return "password";
        case kind_check:
            return "hidden";
        case kind_choice:
            return "priority";
        case kind_page:
            return "dns";
        case kind_submit:
            return "connect";
        default:
            return "identifier";
    }
}

static void row_value_text(const portal_row *row, char *out, const size_t size) {
    switch (row->kind) {
        case kind_password:
            snprintf(out, size, "%s", *row->value ? PASS_ENCODE : "");
            break;
        case kind_check:
            snprintf(out, size, "%s", strcmp(row->value, "1") == 0 ? lang.generic.yes : lang.generic.no);
            break;
        case kind_choice:
            snprintf(out, size, "%s", row->option_count ? row->option_label[row->option_index] : "");
            break;
        case kind_page:
        case kind_submit:
            out[0] = '\0';
            break;
        default:
            snprintf(out, size, "%s", row->value);
            break;
    }
}

static void refresh_row(const portal_row *row) {
    if (!row->value_label) return;

    char text[MAX_BUFFER_SIZE];
    row_value_text(row, text, sizeof(text));
    lv_label_set_text(row->value_label, text);
}

static void add_row(portal_row *row) {
    ui_count_static++;

    lv_obj_t *panel = lv_obj_create(ui_pnl_content);
    apply_theme_list_panel(panel);

    lv_obj_t *label = lv_label_create(panel);
    apply_theme_option_item_label(&theme, label, row->label, 1);

    row->value_label = lv_label_create(panel);
    char text[MAX_BUFFER_SIZE];
    row_value_text(row, text, sizeof(text));
    apply_theme_list_value(&theme, row->value_label, text);

    lv_obj_t *glyph = lv_img_create(panel);
    apply_theme_list_glyph(&theme, glyph, "muxnetprofile", row_glyph(row->kind));

    lv_group_add_obj(ui_group, label);
    lv_group_add_obj(ui_group_value, row->value_label);
    lv_group_add_obj(ui_group_glyph, glyph);
    lv_group_add_obj(ui_group_panel, panel);
}

static void clear_rows(void) {
    lv_obj_clean(ui_pnl_content);
    reset_ui_groups();
    ui_count_static = 0;
    row_count = 0;
}

static void load_field(const struct json field) {
    if (row_count >= PORTAL_FIELDS) return;

    portal_row *row = &rows[row_count];
    memset(row, 0, sizeof(*row));

    char kind[16] = "";
    json_string_copy(json_object_get(field, "kind"), kind, sizeof(kind));

    if (strcmp(kind, "email") == 0) {
        row->kind = kind_email;
    } else if (strcmp(kind, "password") == 0) {
        row->kind = kind_password;
    } else if (strcmp(kind, "check") == 0) {
        row->kind = kind_check;
    } else if (strcmp(kind, "choice") == 0) {
        row->kind = kind_choice;
    } else {
        row->kind = kind_text;
    }

    row->id = json_int(json_object_get(field, "id"));
    json_string_copy(json_object_get(field, "label"), row->label, sizeof(row->label));
    json_string_copy(json_object_get(field, "value"), row->value, sizeof(row->value));

    if (row->kind == kind_choice) {
        const struct json options = json_object_get(field, "options");
        const size_t count = json_array_count(options);
        for (size_t i = 0; i < count && row->option_count < PORTAL_OPTIONS; i++) {
            const struct json option = json_array_get(options, i);
            const int slot = row->option_count++;
            json_string_copy(json_object_get(option, "label"), row->option_label[slot], 64);
            json_string_copy(json_object_get(option, "value"), row->option_value[slot], 64);
            if (strcmp(row->option_value[slot], row->value) == 0) row->option_index = slot;
        }
    }

    if (!*row->label) snprintf(row->label, sizeof(row->label), "%s", lang.generic.unknown);
    row_count++;
}

static void add_fixed_row(const enum portal_kind kind, const char *label) {
    portal_row *row = &rows[row_count++];
    memset(row, 0, sizeof(*row));
    row->kind = kind;
    row->id = -1;
    snprintf(row->label, sizeof(row->label), "%s", label);
}

static void show_page(void) {
    const char *body = *page_text ? page_text : lang.generic.unknown;
    if (!page_insecure) {
        show_info_box(*page_title ? page_title : lang.muxportal.title, body, 1);
        return;
    }

    static char warned[PORTAL_TEXT + MAX_BUFFER_SIZE];
    snprintf(warned, sizeof(warned), "%s\n\n%s", lang.muxportal.insecure, body);
    show_info_box(*page_title ? page_title : lang.muxportal.title, warned, 1);
}

static void leave(void) {
    write_text_to_file(MUOS_PDI_LOAD, "w", CHAR, "net_profile");
    mux_input_stop();
}

static void load_page(const int after_submit) {
    clear_rows();
    page_title[0] = page_text[0] = '\0';
    page_insecure = 0;

    char *json_str = read_all_char_from(PORTAL_PAGE);
    if (!json_str || !json_valid(json_str)) {
        free(json_str);
        empty_state_show_action(lang.muxportal.failed, lang.muxportal.failed_hint, "x", lang.generic.retry);
        return;
    }

    const struct json page = json_parse(json_str);
    char state[16] = "";
    json_string_copy(json_object_get(page, "state"), state, sizeof(state));

    if (strcmp(state, "online") == 0) {
        free(json_str);
        play_sound(snd_confirm);
        toast_message(after_submit ? lang.muxportal.signed_in : lang.muxportal.online, tst_wait_m);
        leave();
        return;
    }

    if (strcmp(state, "portal") != 0) {
        char report[MAX_BUFFER_SIZE] = "";
        json_string_copy(json_object_get(page, "report"), report, sizeof(report));
        free(json_str);

        if (after_submit) play_sound(snd_error);

        const int unsupported = strcmp(state, "unsupported") == 0;
        const char *headline = unsupported ? lang.muxportal.unsupported : lang.muxportal.failed;
        const char *hint = unsupported ? lang.muxportal.unsupported_hint : lang.muxportal.failed_hint;

        static char guidance[MAX_BUFFER_SIZE * 3];
        if (*report) {
            char saved[MAX_BUFFER_SIZE * 2];
            snprintf(saved, sizeof(saved), lang.muxportal.report, report);
            snprintf(guidance, sizeof(guidance), "%s\n\n%s", hint, saved);
        } else {
            snprintf(guidance, sizeof(guidance), "%s", hint);
        }

        empty_state_show_action(headline, guidance, "x", lang.generic.retry);
        return;
    }

    json_string_copy(json_object_get(page, "title"), page_title, sizeof(page_title));
    json_string_copy(json_object_get(page, "text"), page_text, sizeof(page_text));
    page_insecure = json_bool(json_object_get(page, "insecure"));

    if (*page_text || page_insecure) add_fixed_row(kind_page, lang.muxportal.page);

    const struct json fields = json_object_get(page, "fields");
    const size_t count = json_array_count(fields);
    for (size_t i = 0; i < count; i++)
        load_field(json_array_get(fields, i));

    add_fixed_row(kind_submit, lang.muxportal.sign_in);
    free(json_str);

    empty_state_hide();
    for (int i = 0; i < row_count; i++)
        add_row(&rows[i]);

    lv_obj_update_layout(ui_pnl_content);
    gen_step_movement(0, +1, 1, 0, 0);

    if (after_submit) toast_message(lang.muxportal.next_step, tst_wait_m);
}

static void probe_done(const int exit_code __attribute__((unused))) {
    busy = 0;
    hide_bounce_progress_bar();
    load_page(0);
}

static void submit_done(const int exit_code __attribute__((unused))) {
    busy = 0;
    hide_bounce_progress_bar();
    load_page(1);
}

static void start_probe(void) {
    if (busy) return;
    busy = 1;

    clear_rows();
    empty_state_hide();
    remove(PORTAL_PAGE);

    show_bounce_progress_bar(lang.muxportal.finding, PORTAL_TIMEOUT);

    const char *args[] = {"python3", PORTAL_SCRIPT, "probe", PORTAL_DIR, NULL};
    run_exec(args, A_SIZE(args), 1, 0, NULL, probe_done);
}

static void start_submit(void) {
    if (busy) return;

    FILE *file = fopen(PORTAL_ANSWERS, "w");
    if (!file) {
        play_sound(snd_error);
        return;
    }

    fputc('{', file);
    int first = 1;
    for (int i = 0; i < row_count; i++) {
        const portal_row *row = &rows[i];
        if (row->id < 0) continue;

        const char *value =
            row->kind == kind_choice && row->option_count ? row->option_value[row->option_index] : row->value;
        char escaped[MAX_BUFFER_SIZE * 2];
        json_escape(value, escaped, sizeof(escaped));
        fprintf(file, "%s\"%d\":%s", first ? "" : ",", row->id, escaped);
        first = 0;
    }
    fputs("}\n", file);
    fclose(file);

    busy = 1;
    play_sound(snd_confirm);
    show_bounce_progress_bar(lang.muxportal.signing, PORTAL_TIMEOUT);

    const char *args[] = {"python3", PORTAL_SCRIPT, "submit", PORTAL_DIR, PORTAL_ANSWERS, NULL};
    run_exec(args, A_SIZE(args), 1, 0, NULL, submit_done);
}

static portal_row *focused_row(void) {
    if (!ui_count_static || current_item_index < 0 || current_item_index >= row_count) return NULL;
    return &rows[current_item_index];
}

static void change_row(const int direction) {
    portal_row *row = focused_row();
    if (!row) return;

    if (row->kind == kind_check) {
        snprintf(row->value, sizeof(row->value), "%s", strcmp(row->value, "1") == 0 ? "0" : "1");
    } else if (row->kind == kind_choice && row->option_count > 1) {
        row->option_index = (row->option_index + direction + row->option_count) % row->option_count;
    } else {
        return;
    }

    play_sound(snd_navigate);
    refresh_row(row);
}

static void open_entry(portal_row *row) {
    edit_row = (int) (row - rows);
    key_show = 1;

    lv_textarea_set_password_mode(ui_txt_entry_portal, row->kind == kind_password);
    lv_textarea_set_text(ui_txt_entry_portal, row->value);
    osk_show(ui_pnl_entry_portal);
}

static void close_entry(const int keep) {
    if (keep && edit_row >= 0) {
        portal_row *row = &rows[edit_row];
        snprintf(row->value, sizeof(row->value), "%s", lv_textarea_get_text(ui_txt_entry_portal));
        refresh_row(row);
    }

    key_show = 0;
    edit_row = -1;

    reset_osk(key_entry);
    lv_textarea_set_text(ui_txt_entry_portal, "");
    lv_group_set_focus_cb(ui_group, NULL);
    osk_hide(ui_pnl_entry_portal);
}

static void handle_keyboard_press(void) {
    if (first_open) {
        first_open = 0;
    } else {
        play_sound(snd_keypress);
    }

    const char *is_key = lv_btnmatrix_get_btn_text(key_entry, key_curr);
    if (is_key && strcasecmp(is_key, OSK_DONE) == 0) {
        close_entry(1);
    } else {
        lv_event_send(key_entry, LV_EVENT_CLICKED, &key_curr);
    }
}

static void handle_a(void) {
    if (msgbox_active || hold_call || busy) return;

    if (key_show) {
        handle_keyboard_press();
        return;
    }

    portal_row *row = focused_row();
    if (!row) return;

    switch (row->kind) {
        case kind_page:
            play_sound(snd_info_open);
            show_page();
            break;
        case kind_submit:
            start_submit();
            break;
        case kind_check:
        case kind_choice:
            change_row(+1);
            break;
        default:
            play_sound(snd_confirm);
            open_entry(row);
            break;
    }
}

static void handle_b(void) {
    if (hold_call) return;

    if (msgbox_active) {
        handle_msgbox_dismiss();
        return;
    }

    if (key_show) {
        key_backspace(ui_txt_entry_portal);
        return;
    }

    if (busy) return;

    play_sound(snd_back);
    leave();
}

static void handle_b_hold(void) {
    if (key_show) key_backspace(ui_txt_entry_portal);
}

static void handle_x(void) {
    if (orientation_handle_skip()) return;
    if (msgbox_active || hold_call || busy) return;

    if (key_show) {
        close_entry(0);
        return;
    }

    play_sound(snd_confirm);
    start_probe();
}

static void handle_y(void) {
    if (key_show) key_space(ui_txt_entry_portal);
}

static void handle_help(void) {
    if (msgbox_active || progress_onscreen != -1 || key_show || hold_call) return;

    play_sound(snd_info_open);
    show_info_box(lang.muxportal.title, lang.muxportal.help, 0);
}

static void handle_up(void) {
    key_show ? key_up() : handle_list_nav_up();
}

static void handle_up_hold(void) {
    key_show ? key_up() : handle_list_nav_up_hold();
}

static void handle_down(void) {
    key_show ? key_down() : handle_list_nav_down();
}

static void handle_down_hold(void) {
    key_show ? key_down() : handle_list_nav_down_hold();
}

static void handle_left(void) {
    key_show ? key_left() : change_row(-1);
}

static void handle_right(void) {
    key_show ? key_right() : change_row(+1);
}

static void handle_left_hold(void) {
    if (key_show) key_left();
}

static void handle_right_hold(void) {
    if (key_show) key_right();
}

static void handle_select(void) {
    if (key_show) key_clear(ui_txt_entry_portal);
}

static void handle_start(void) {
    if (key_show) close_entry(1);
}

static void handle_l1(void) {
    if (key_show) {
        key_swap_back();
        return;
    }

    handle_list_nav_page_up();
}

static void handle_r1(void) {
    if (key_show) {
        key_swap();
        return;
    }

    handle_list_nav_page_down();
}

static void on_key_event(const struct input_event ev) {
    if (!key_show) return;

    if (ev.code == KEY_ENTER && ev.value == 1) {
        close_entry(1);
    } else if (ev.code == KEY_ESC && ev.value == 1) {
        close_entry(0);
    } else {
        process_key_event(&ev, ui_txt_entry_portal);
    }
}

static void create_entry_panel(void) {
    ui_pnl_entry_portal = lv_obj_create(ui_screen);
    lv_obj_set_width(ui_pnl_entry_portal, device.mux.width);
    lv_obj_set_height(ui_pnl_entry_portal, device.mux.height);
    lv_obj_set_align(ui_pnl_entry_portal, LV_ALIGN_CENTER);
    lv_obj_set_flex_flow(ui_pnl_entry_portal, LV_FLEX_FLOW_COLUMN_WRAP);
    lv_obj_set_flex_align(ui_pnl_entry_portal, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_flag(ui_pnl_entry_portal, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(ui_pnl_entry_portal, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_radius(ui_pnl_entry_portal, 0, MU_OBJ_MAIN_DEFAULT);
    lv_obj_set_style_bg_color(ui_pnl_entry_portal, lv_color_hex(0x000000), MU_OBJ_MAIN_DEFAULT);
    lv_obj_set_style_bg_opa(ui_pnl_entry_portal, 128, MU_OBJ_MAIN_DEFAULT);
    lv_obj_set_style_border_width(ui_pnl_entry_portal, 0, MU_OBJ_MAIN_DEFAULT);
    lv_obj_set_style_pad_all(ui_pnl_entry_portal, 5, MU_OBJ_MAIN_DEFAULT);
    lv_obj_set_style_pad_row(ui_pnl_entry_portal, 5, MU_OBJ_MAIN_DEFAULT);
    lv_obj_set_style_pad_column(ui_pnl_entry_portal, 5, MU_OBJ_MAIN_DEFAULT);

    ui_txt_entry_portal = lv_textarea_create(ui_pnl_entry_portal);
    lv_obj_set_width(ui_txt_entry_portal, device.mux.width * 5 / 6);
    lv_obj_set_height(ui_txt_entry_portal, LV_SIZE_CONTENT);
    lv_obj_set_align(ui_txt_entry_portal, LV_ALIGN_CENTER);
    lv_textarea_set_one_line(ui_txt_entry_portal, 1);
    lv_obj_set_style_radius(ui_txt_entry_portal, theme.osk.radius, MU_OBJ_MAIN_DEFAULT);
    lv_obj_set_style_border_color(ui_txt_entry_portal, lv_color_hex(theme.osk.border), MU_OBJ_MAIN_DEFAULT);
    lv_obj_set_style_border_opa(ui_txt_entry_portal, theme.osk.border_alpha, MU_OBJ_MAIN_DEFAULT);
    lv_obj_set_style_border_width(ui_txt_entry_portal, 2, MU_OBJ_MAIN_DEFAULT);
}

static void init_elements(void) {
    header_and_footer_setup();

    setup_nav((struct nav_bar[]) {{ui_lbl_nav_a_glyph, "", 0},
                                  {ui_lbl_nav_a, lang.generic.select, 0},
                                  {ui_lbl_nav_b_glyph, "", 0},
                                  {ui_lbl_nav_b, lang.generic.back, 0},
                                  {ui_lbl_nav_x_glyph, "", 0},
                                  {ui_lbl_nav_x, lang.generic.retry, 0},
                                  {NULL, NULL, 0}});

    overlay_display();
}

int muxportal_main(void) {
    init_module(__func__);
    init_theme(1, 1);

    init_ui_common_screen(&theme, &device, &lang, lang.muxportal.title);

    lv_obj_set_user_data(ui_screen, mux_module);
    lv_label_set_text(ui_lbl_datetime, get_datetime());

    load_wallpaper(ui_screen, NULL, ui_img_wall, wall_general);

    init_fonts();
    create_entry_panel();
    init_elements();

    init_osk(ui_pnl_entry_portal, ui_txt_entry_portal, 0, 0, OSK_MAX);
    init_timer(ui_gen_refresh_task, NULL);

    start_probe();

    mux_input_options input_opts = {
        .swap_axis = theme.misc.navigation_type == 1,
        .press_handler =
            {
                [mux_input_a] = handle_a,
                [mux_input_b] = handle_b,
                [mux_input_x] = handle_x,
                [mux_input_y] = handle_y,
                [mux_input_dpad_up] = handle_up,
                [mux_input_dpad_down] = handle_down,
                [mux_input_dpad_left] = handle_left,
                [mux_input_dpad_right] = handle_right,
                [mux_input_l1] = handle_l1,
                [mux_input_r1] = handle_r1,
                [mux_input_select] = handle_select,
                [mux_input_start] = handle_start,
            },
        .release_handler =
            {
                [mux_input_menu] = handle_help,
            },
        .hold_handler = {
            [mux_input_b] = handle_b_hold,
            [mux_input_dpad_up] = handle_up_hold,
            [mux_input_dpad_down] = handle_down_hold,
            [mux_input_dpad_left] = handle_left_hold,
            [mux_input_dpad_right] = handle_right_hold,
            [mux_input_l1] = handle_l1,
            [mux_input_r1] = handle_r1,
        }
    };

    list_nav_set_callbacks(list_nav_cb_prev, list_nav_cb_next);
    init_input(&input_opts, 1);
    register_key_event_callback(on_key_event);
    orientation_introduce(mux_module, lang.muxportal.title, lang.muxportal.overview);

    mux_input_task(&input_opts);

    return 0;
}
