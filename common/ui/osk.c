#include <mux/mux.h>
#include <common/config/config.h>
#include <common/platform/device.h>
#include <common/display/theme.h>
#include <common/display/language.h>
#include <common/runtime/init.h>
#include <common/platform/audio.h>
#include <common/ui/osk.h>
#include <common/ui/common.h>
#include <common/ui/glyph.h>

int key_show;
int key_curr;
int key_map;

mux_item_t *key_entry;
mux_item_t *num_entry;
mux_item_t *hex_entry;

typedef struct {
    mux_item_t *box;
    mux_item_t *glyph;
    mux_item_t *label;
} osk_nav_hint_t;

static mux_item_t *nav_hint_container = NULL;

static osk_nav_hint_t nav_hint_a = {NULL, NULL, NULL};
static osk_nav_hint_t nav_hint_b = {NULL, NULL, NULL};
static osk_nav_hint_t nav_hint_x = {NULL, NULL, NULL};
static osk_nav_hint_t nav_hint_y = {NULL, NULL, NULL};

enum { osk_map_lower = 0, osk_map_upper_once = 1, osk_map_special = 2, osk_map_upper_lock = 3 };

static int last_letter_btn = -1;
static uint16_t osk_max_len = 0;
static int shift_once = 0;
static int shift_pressed = 0;
static int caps_lock_active = 0;

#define OSK_PRESS_FLASH_MS 80

#define OSK_MODE_BTN_INDEX  40
#define OSK_SPACE_BTN_INDEX 41
#define OSK_OK_BTN_INDEX    42

#define OSK_SIDE_BTN_WIDTH  2
#define OSK_SPACE_BTN_WIDTH 7

#define OSK_MAX_BTNS 64
#define OSK_MAX_ROWS 8

#define OSK_NAV_HINT_PAIR_GAP 23
#define OSK_NAV_HINT_ITEM_GAP 7

const char *key_lower_map[] = {"1", "2", "3", "4", "5", "6", "7", "8",  "9",   "0",  "\n",     "q",
                               "w", "e", "r", "t", "y", "u", "i", "o",  "p",   "\n", "a",      "s",
                               "d", "f", "g", "h", "j", "k", "l", "'",  "\n",  "z",  "x",      "c",
                               "v", "b", "n", "m", ",", ".", "/", "\n", "abc", " ",  OSK_DONE, NULL};

const char *key_upper_map[] = {"1", "2", "3", "4", "5", "6", "7", "8",  "9",   "0",  "\n",     "Q",
                               "W", "E", "R", "T", "Y", "U", "I", "O",  "P",   "\n", "A",      "S",
                               "D", "F", "G", "H", "J", "K", "L", "\"", "\n",  "Z",  "X",      "C",
                               "V", "B", "N", "M", "<", ">", "?", "\n", "ABC", " ",  OSK_DONE, NULL};

const char *key_upper_lock_map[] = {"1", "2", "3", "4", "5", "6", "7", "8",  "9",   "0",  "\n",     "Q",
                                    "W", "E", "R", "T", "Y", "U", "I", "O",  "P",   "\n", "A",      "S",
                                    "D", "F", "G", "H", "J", "K", "L", "\"", "\n",  "Z",  "X",      "C",
                                    "V", "B", "N", "M", "<", ">", "?", "\n", "CAP", " ",  OSK_DONE, NULL};

const char *key_special_map[] = {"!", "@", "#", "$", "%", "^", "&",  "*",  "(",   ")",  "\n",     "`",
                                 "~", "_", "-", "+", "=", "[", "]",  "{",  "}",   "\n", "|",      "\\",
                                 ":", ";", "<", ">", "?", "/", "\"", "'",  "\n",  "€",  "£",      "¥",
                                 "•", "·", "§", "¶", "©", "®", "™",  "\n", "#$&", " ",  OSK_DONE, NULL};

const char *key_number_map[] = {"7", "8", "9", "\n", "4", "5", "6",      "\n",
                                "1", "2", "3", "\n", "0", ".", OSK_DONE, NULL};

const char *key_hex_map[] = {"A", "B", "C", "\n", "D", "E", "F", "\n", "7", "8",      "9", "\n",
                             "4", "5", "6", "\n", "1", "2", "3", "\n", "0", OSK_DONE, NULL};

typedef struct {
    uint16_t btn_count;
    uint16_t row_count;
    uint16_t row_start[OSK_MAX_ROWS];
    uint16_t row_size[OSK_MAX_ROWS];
    uint16_t row_of[OSK_MAX_BTNS];
    uint16_t col_of[OSK_MAX_BTNS];
} osk_layout_t;

static osk_layout_t key_layout;

static void rebuild_layout(mux_item_t *osk, osk_layout_t *out) {
    memset(out, 0, sizeof(*out));
    if (!osk || !mux_exists(osk)) return;

    const char **map = mux_keys_get(osk);
    if (!map) return;

    uint16_t btn_idx = 0;
    uint16_t row = 0;
    uint16_t col_in_row = 0;

    out->row_start[0] = 0;

    for (uint16_t i = 0; map[i] != NULL && map[i][0] != '\0'; i++) {
        if (strcmp(map[i], "\n") == 0) {
            out->row_size[row] = col_in_row;
            row++;

            if (row >= OSK_MAX_ROWS) break;

            out->row_start[row] = btn_idx;
            col_in_row = 0;

            continue;
        }

        if (btn_idx >= OSK_MAX_BTNS) break;

        out->row_of[btn_idx] = row;
        out->col_of[btn_idx] = col_in_row;

        btn_idx++;
        col_in_row++;
    }

    if (row < OSK_MAX_ROWS && out->row_size[row] == 0 && col_in_row > 0) {
        out->row_size[row] = col_in_row;
        row++;
    }

    out->btn_count = btn_idx;
    out->row_count = row;
}

static void osk_apply_selection(mux_item_t *osk, const uint16_t btn) {
    if (!osk || !mux_exists(osk)) return;

    osk_layout_t tmp;
    rebuild_layout(osk, &tmp);

    if (tmp.btn_count == 0) return;

    const uint16_t clamped = btn < tmp.btn_count ? btn : (uint16_t) (tmp.btn_count - 1);

    mux_keys_set_picked(osk, clamped);
}

static void osk_dispatch(void) {
    mux_send(key_entry, MUX_ON_SCROLL, &key_curr);
    if (num_entry && mux_exists(num_entry)) mux_send(num_entry, MUX_ON_SCROLL, &key_curr);
    if (hex_entry && mux_exists(hex_entry)) mux_send(hex_entry, MUX_ON_SCROLL, &key_curr);
}

static void style_osk_nav_hint_box(mux_item_t *box) {
    mux_clear_looks(box);
    mux_set_size(box, MUX_HUG, MUX_HUG);
    mux_clear_trait(box, MUX_SCROLLS);

    mux_set_flow(box, MUX_FLOW_ACROSS);
    mux_set_pack(box, MUX_PACK_CENTRE, MUX_PACK_CENTRE, MUX_PACK_CENTRE);

    mux_look_padding(box, 0, MUX_BODY);
    mux_look_column_gap(box, OSK_NAV_HINT_ITEM_GAP, MUX_BODY);
}

static void style_osk_nav_hint_label(mux_item_t *label) {
    mux_set_size(label, MUX_HUG, MUX_HUG);
    mux_clear_trait(label, MUX_SCROLLS);

    mux_look_text_colour(label, mux_hex(theme.osk.text), MUX_BODY);
    mux_look_text_alpha(label, theme.osk.text_alpha, MUX_BODY);
}

static void set_osk_nav_hint_glyph(mux_item_t *glyph, const char *glyph_name, const struct footer_glyph nav_glyph) {
    if (!glyph || !mux_exists(glyph)) return;

    char image_path[MAX_BUFFER_SIZE];
    char image_embed[MAX_BUFFER_SIZE];

    if (nav_glyph.glyph_alpha > 0
        && generate_image_embed(
            mux_dim, "footer", glyph_name, image_path, sizeof(image_path), image_embed, sizeof(image_embed)
        )) {
        set_list_glyph_image(glyph, image_embed);
        mux_show(glyph);
    } else {
        mux_hide(glyph);
    }

    mux_set_size(glyph, MUX_HUG, MUX_HUG);
    mux_clear_trait(glyph, MUX_SCROLLS);

    mux_look_image_alpha(glyph, nav_glyph.glyph_alpha, MUX_BODY);
    mux_look_image_tint(glyph, mux_hex(nav_glyph.glyph), MUX_BODY);
    mux_look_image_tint_alpha(glyph, nav_glyph.glyph_recolour_alpha, MUX_BODY);
}

static osk_nav_hint_t create_osk_nav_hint_item(mux_item_t *parent, const char *text) {
    osk_nav_hint_t item;

    item.box = mux_box_new(parent);
    style_osk_nav_hint_box(item.box);

    item.glyph = mux_image_new(item.box);

    item.label = mux_text_new(item.box);
    mux_text_set(item.label, text);
    style_osk_nav_hint_label(item.label);

    return item;
}

static void set_osk_nav_hint_item(
    osk_nav_hint_t *item, const char *glyph_name, const struct footer_glyph nav_glyph, const char *text
) {
    if (!item || !item->box || !mux_exists(item->box)) return;

    set_osk_nav_hint_glyph(item->glyph, glyph_name, nav_glyph);
    if (item->label && mux_exists(item->label)) mux_text_set(item->label, text);
}

static void update_nav_hint(void) {
    if (!nav_hint_container || !mux_exists(nav_hint_container)) return;

    const int swap = config.settings.remap.layout;

    set_osk_nav_hint_item(&nav_hint_a, swap ? "b" : "a", theme.nav.a, lang.generic.type);
    set_osk_nav_hint_item(&nav_hint_b, swap ? "a" : "b", theme.nav.b, lang.generic.backspace);
    set_osk_nav_hint_item(&nav_hint_x, swap ? "y" : "x", theme.nav.x, lang.generic.cancel);
    set_osk_nav_hint_item(&nav_hint_y, swap ? "x" : "y", theme.nav.y, lang.generic.space);

    if (nav_hint_y.box && mux_exists(nav_hint_y.box)) {
        if (key_show == 2 || key_show == 3) {
            mux_hide(nav_hint_y.box);
        } else {
            mux_show(nav_hint_y.box);
        }
    }
}

void apply_osk_theme(mux_item_t *osk) {
    mux_look_border_width(osk, 3, MUX_CELLS | MUX_CHECKED);
    mux_look_border_width(osk, 1, MUX_CELLS);
    mux_look_border_width(osk, 2, MUX_BODY);

    mux_look_back_colour(osk, mux_hex(theme.osk.background), MUX_BODY);
    mux_look_back_colour(osk, mux_hex(theme.osk.item.background), MUX_CELLS);
    mux_look_back_colour(osk, mux_hex(theme.osk.item.background_focus), MUX_CELLS | MUX_CHECKED);

    mux_look_back_alpha(osk, theme.osk.background_alpha, MUX_BODY);
    mux_look_back_alpha(osk, theme.osk.item.background_alpha, MUX_CELLS);
    mux_look_back_alpha(osk, theme.osk.item.background_focus_alpha, MUX_CELLS | MUX_CHECKED);

    mux_look_text_colour(osk, mux_hex(theme.osk.text), MUX_CELLS);
    mux_look_text_colour(osk, mux_hex(theme.osk.text_focus), MUX_CELLS | MUX_CHECKED);

    mux_look_text_alpha(osk, theme.osk.text_alpha, MUX_CELLS);
    mux_look_text_alpha(osk, theme.osk.text_focus_alpha, MUX_CELLS | MUX_CHECKED);

    mux_look_border_colour(osk, mux_hex(theme.osk.border), MUX_BODY);
    mux_look_border_colour(osk, mux_hex(theme.osk.item.border), MUX_CELLS);
    mux_look_border_colour(osk, mux_hex(theme.osk.item.border_focus), MUX_CELLS | MUX_CHECKED);

    mux_look_border_alpha(osk, theme.osk.border_alpha, MUX_BODY);
    mux_look_border_alpha(osk, theme.osk.item.border_alpha, MUX_CELLS);
    mux_look_border_alpha(osk, theme.osk.item.border_focus_alpha, MUX_CELLS | MUX_CHECKED);

    mux_look_corner(osk, theme.osk.radius, MUX_BODY);
    mux_look_corner(osk, theme.osk.item.radius, MUX_CELLS);
    mux_look_corner(osk, theme.osk.item.radius, MUX_CELLS | MUX_CHECKED);

    mux_look_padding_top(osk, 10, MUX_BODY);
    mux_look_padding_bottom(osk, 5, MUX_BODY);
    mux_look_padding_left(osk, 10, MUX_BODY);
    mux_look_padding_right(osk, 5, MUX_BODY);
    mux_look_gap(osk, 10, MUX_BODY);
}

typedef struct {
    mux_item_t *osk;
} osk_flash_ctx_t;

static void flash_revert_cb(mux_timer_t *timer) {
    osk_flash_ctx_t *ctx = timer->data;

    if (ctx && ctx->osk && mux_exists(ctx->osk)) {
        mux_look_back_colour(ctx->osk, mux_hex(theme.osk.item.background_focus), MUX_CELLS | MUX_CHECKED);
    }

    free(ctx);
    mux_timer_stop(timer);
}

static void osk_flash_press(mux_item_t *osk) {
    const mux_colour_t flash =
        mux_colour_mix(mux_hex(0xFFFFFF), mux_hex(theme.osk.item.background_focus), MUX_ALPHA(30));
    mux_look_back_colour(osk, flash, MUX_CELLS | MUX_CHECKED);

    osk_flash_ctx_t *ctx = malloc(sizeof(osk_flash_ctx_t));
    if (!ctx) return;

    ctx->osk = osk;
    mux_timer_new(OSK_PRESS_FLASH_MS, flash_revert_cb, ctx);
}

static void apply_action_row_widths(mux_item_t *osk) {
    if (!osk || !mux_exists(osk)) return;

    mux_keys_set_width(osk, OSK_MODE_BTN_INDEX, OSK_SIDE_BTN_WIDTH);
    mux_keys_set_width(osk, OSK_SPACE_BTN_INDEX, OSK_SPACE_BTN_WIDTH);
    mux_keys_set_width(osk, OSK_OK_BTN_INDEX, OSK_SIDE_BTN_WIDTH);
}

void osk_handler(mux_signal_t *e) {
    const mux_signal_kind_t code = e->kind;
    mux_item_t *item = e->item;
    mux_item_t *element = e->data;

    if (!item || !mux_exists(item)) return;
    if (!element || !mux_exists(element)) return;

    switch (code) {
        case MUX_ON_SCROLL:
            osk_apply_selection(item, (uint16_t) key_curr);
            break;
        case MUX_ON_PRESS: {
            const uint16_t sel = mux_keys_get_picked(item);

            const char *txt = mux_keys_get_text(item, sel);
            if (!txt) break;

            if (item == key_entry && sel == OSK_MODE_BTN_INDEX) {
                osk_flash_press(item);
                key_swap();
                break;
            }

            if (strcmp(txt, OSK_DONE) == 0) {
                osk_flash_press(item);
                break;
            }

            if (osk_max_len > 0) {
                const char *current = mux_field_get(element);
                if (current && strlen(current) >= osk_max_len) break;
            }

            mux_field_add_text(element, txt);
            osk_flash_press(item);

            if (shift_once && key_map == osk_map_upper_once) {
                shift_once = 0;
                key_map = osk_map_lower;

                mux_keys_set(key_entry, key_lower_map);
                apply_action_row_widths(key_entry);

                rebuild_layout(key_entry, &key_layout);
                osk_apply_selection(key_entry, (uint16_t) key_curr);
            }
            break;
        }

        default:
            break;
    }
}

char get_shifted_char(const uint16_t key) {
    const int alpha_shifted = (shift_pressed && !caps_lock_active) || (!shift_pressed && caps_lock_active);

    switch (key) {
        case KEY_A:
            return alpha_shifted ? 'A' : 'a';
        case KEY_B:
            return alpha_shifted ? 'B' : 'b';
        case KEY_C:
            return alpha_shifted ? 'C' : 'c';
        case KEY_D:
            return alpha_shifted ? 'D' : 'd';
        case KEY_E:
            return alpha_shifted ? 'E' : 'e';
        case KEY_F:
            return alpha_shifted ? 'F' : 'f';
        case KEY_G:
            return alpha_shifted ? 'G' : 'g';
        case KEY_H:
            return alpha_shifted ? 'H' : 'h';
        case KEY_I:
            return alpha_shifted ? 'I' : 'i';
        case KEY_J:
            return alpha_shifted ? 'J' : 'j';
        case KEY_K:
            return alpha_shifted ? 'K' : 'k';
        case KEY_L:
            return alpha_shifted ? 'L' : 'l';
        case KEY_M:
            return alpha_shifted ? 'M' : 'm';
        case KEY_N:
            return alpha_shifted ? 'N' : 'n';
        case KEY_O:
            return alpha_shifted ? 'O' : 'o';
        case KEY_P:
            return alpha_shifted ? 'P' : 'p';
        case KEY_Q:
            return alpha_shifted ? 'Q' : 'q';
        case KEY_R:
            return alpha_shifted ? 'R' : 'r';
        case KEY_S:
            return alpha_shifted ? 'S' : 's';
        case KEY_T:
            return alpha_shifted ? 'T' : 't';
        case KEY_U:
            return alpha_shifted ? 'U' : 'u';
        case KEY_V:
            return alpha_shifted ? 'V' : 'v';
        case KEY_W:
            return alpha_shifted ? 'W' : 'w';
        case KEY_X:
            return alpha_shifted ? 'X' : 'x';
        case KEY_Y:
            return alpha_shifted ? 'Y' : 'y';
        case KEY_Z:
            return alpha_shifted ? 'Z' : 'z';
        case KEY_1:
            return shift_pressed ? '!' : '1';
        case KEY_2:
            return shift_pressed ? '@' : '2';
        case KEY_3:
            return shift_pressed ? '#' : '3';
        case KEY_4:
            return shift_pressed ? '$' : '4';
        case KEY_5:
            return shift_pressed ? '%' : '5';
        case KEY_6:
            return shift_pressed ? '^' : '6';
        case KEY_7:
            return shift_pressed ? '&' : '7';
        case KEY_8:
            return shift_pressed ? '*' : '8';
        case KEY_9:
            return shift_pressed ? '(' : '9';
        case KEY_0:
            return shift_pressed ? ')' : '0';
        case KEY_MINUS:
            return shift_pressed ? '_' : '-';
        case KEY_EQUAL:
            return shift_pressed ? '+' : '=';
        case KEY_LEFTBRACE:
            return shift_pressed ? '{' : '[';
        case KEY_RIGHTBRACE:
            return shift_pressed ? '}' : ']';
        case KEY_SEMICOLON:
            return shift_pressed ? ':' : ';';
        case KEY_APOSTROPHE:
            return shift_pressed ? '"' : '\'';
        case KEY_GRAVE:
            return shift_pressed ? '~' : '`';
        case KEY_BACKSLASH:
            return shift_pressed ? '|' : '\\';
        case KEY_COMMA:
            return shift_pressed ? '<' : ',';
        case KEY_DOT:
            return shift_pressed ? '>' : '.';
        case KEY_SLASH:
            return shift_pressed ? '?' : '/';
        case KEY_SPACE:
            return ' ';
        default:
            return 0;
    }
}

void process_key_event(const struct input_event *ev, mux_item_t *entry) {
    if (ev->type != EV_KEY) return;

    if (ev->code == KEY_LEFTSHIFT || ev->code == KEY_RIGHTSHIFT) {
        shift_pressed = ev->value > 0;
        return;
    }

    if (ev->code == KEY_CAPSLOCK && ev->value == 1) {
        caps_lock_active = !caps_lock_active;
        return;
    }

    if (ev->value > 0) {
        const char key_char = get_shifted_char(ev->code);
        if (key_char) {
            if (osk_max_len > 0) {
                const char *current = mux_field_get(entry);
                if (current && strlen(current) >= osk_max_len) return;
            }
            mux_field_add_letter(entry, key_char);
        } else if (ev->code == KEY_BACKSPACE) {
            mux_field_remove_letter(entry);
        }
    }
}

void osk_screen_reset(void) {
    key_entry = NULL;
    num_entry = NULL;
    hex_entry = NULL;

    nav_hint_container = NULL;
    nav_hint_a = (osk_nav_hint_t) {NULL, NULL, NULL};
    nav_hint_b = (osk_nav_hint_t) {NULL, NULL, NULL};
    nav_hint_x = (osk_nav_hint_t) {NULL, NULL, NULL};
    nav_hint_y = (osk_nav_hint_t) {NULL, NULL, NULL};
}

void init_osk(
    mux_item_t *ui_pnl_entry, mux_item_t *ui_txt_entry, const int include_numpad, const int is_password,
    const uint16_t max_len
) {
    if (key_entry && mux_exists(key_entry)) mux_remove(key_entry);
    if (num_entry && mux_exists(num_entry)) mux_remove(num_entry);
    if (hex_entry && mux_exists(hex_entry)) mux_remove(hex_entry);
    if (nav_hint_container && mux_exists(nav_hint_container)) mux_remove(nav_hint_container);

    key_entry = NULL;
    num_entry = NULL;
    hex_entry = NULL;
    nav_hint_container = NULL;
    nav_hint_a = (osk_nav_hint_t) {NULL, NULL, NULL};
    nav_hint_b = (osk_nav_hint_t) {NULL, NULL, NULL};
    nav_hint_x = (osk_nav_hint_t) {NULL, NULL, NULL};
    nav_hint_y = (osk_nav_hint_t) {NULL, NULL, NULL};

    osk_max_len = max_len;
    key_map = osk_map_lower;
    shift_once = 0;
    shift_pressed = 0;
    caps_lock_active = 0;
    last_letter_btn = -1;

    mux_field_set_secret(ui_txt_entry, is_password);
    if (max_len > 0) mux_field_set_limit(ui_txt_entry, max_len);

    const mux_font_t *font = mux_get_look_font(ui_txt_entry, MUX_BODY);
    const int32_t border_width = mux_get_look_border_width(ui_txt_entry, MUX_BODY);

    const mux_px_t font_height = font->height;
    mux_set_height(ui_txt_entry, font_height + 12 + border_width * 2);

    mux_look_text_colour(ui_txt_entry, mux_hex(theme.osk.text), MUX_BODY);
    mux_look_text_alpha(ui_txt_entry, theme.osk.text_alpha, MUX_BODY);
    mux_look_back_colour(ui_txt_entry, mux_hex(theme.osk.background), MUX_BODY);
    mux_look_back_alpha(ui_txt_entry, theme.osk.background_alpha, MUX_BODY);

    mux_look_padding_top(ui_txt_entry, 6, MUX_BODY);
    mux_look_padding_left(ui_txt_entry, 6, MUX_BODY);
    mux_look_padding_right(ui_txt_entry, 6, MUX_BODY);

    const mux_px_t matrix_h = device.mux.height * 5 / 9;
    const mux_px_t matrix_half = matrix_h / 2;
    const mux_px_t hint_gap = 12;

    key_entry = mux_keys_new(ui_pnl_entry);

    mux_set_width(key_entry, device.mux.width * 5 / 6);
    mux_set_height(key_entry, matrix_h);

    mux_keys_set(key_entry, key_lower_map);

    rebuild_layout(key_entry, &key_layout);

    apply_action_row_widths(key_entry);

    osk_apply_selection(key_entry, (uint16_t) key_curr);
    mux_place(key_entry, MUX_AT_CENTRE, 0, 0);

    mux_listen(key_entry, MUX_ON_SCROLL, osk_handler, ui_txt_entry);
    mux_listen(key_entry, MUX_ON_PRESS, osk_handler, ui_txt_entry);

    apply_osk_theme(key_entry);
    mux_shadow_zone_add(
        key_entry, mux_hex(theme.osk.item.shadow_colour), (mux_alpha_t) theme.osk.item.shadow_alpha,
        (int8_t) theme.osk.item.shadow_x_offset, (int8_t) theme.osk.item.shadow_y_offset,
        mux_hex(theme.osk.item.shadow_colour_focus), (mux_alpha_t) theme.osk.item.shadow_alpha_focus,
        (int8_t) theme.osk.item.shadow_x_offset_focus, (int8_t) theme.osk.item.shadow_y_offset_focus
    );

    num_entry = NULL;
    hex_entry = NULL;

    if (include_numpad == 1) {
        num_entry = mux_keys_new(ui_pnl_entry);

        mux_set_width(num_entry, device.mux.width * 5 / 6);
        mux_set_height(num_entry, matrix_h);

        mux_keys_set(num_entry, key_number_map);
        osk_apply_selection(num_entry, (uint16_t) key_curr);

        mux_place(num_entry, MUX_AT_CENTRE, 0, 0);
        mux_listen(num_entry, MUX_ON_SCROLL, osk_handler, ui_txt_entry);
        mux_listen(num_entry, MUX_ON_PRESS, osk_handler, ui_txt_entry);

        apply_osk_theme(num_entry);
        mux_shadow_zone_add(
            num_entry, mux_hex(theme.osk.item.shadow_colour), (mux_alpha_t) theme.osk.item.shadow_alpha,
            (int8_t) theme.osk.item.shadow_x_offset, (int8_t) theme.osk.item.shadow_y_offset,
            mux_hex(theme.osk.item.shadow_colour_focus), (mux_alpha_t) theme.osk.item.shadow_alpha_focus,
            (int8_t) theme.osk.item.shadow_x_offset_focus, (int8_t) theme.osk.item.shadow_y_offset_focus
        );
    } else if (include_numpad == 2) {
        hex_entry = mux_keys_new(ui_pnl_entry);

        mux_set_width(hex_entry, device.mux.width * 5 / 6);
        mux_set_height(hex_entry, matrix_h);

        mux_keys_set(hex_entry, key_hex_map);
        osk_apply_selection(hex_entry, (uint16_t) key_curr);

        mux_place(hex_entry, MUX_AT_CENTRE, 0, 0);
        mux_listen(hex_entry, MUX_ON_SCROLL, osk_handler, ui_txt_entry);
        mux_listen(hex_entry, MUX_ON_PRESS, osk_handler, ui_txt_entry);

        apply_osk_theme(hex_entry);
        mux_shadow_zone_add(
            hex_entry, mux_hex(theme.osk.item.shadow_colour), (mux_alpha_t) theme.osk.item.shadow_alpha,
            (int8_t) theme.osk.item.shadow_x_offset, (int8_t) theme.osk.item.shadow_y_offset,
            mux_hex(theme.osk.item.shadow_colour_focus), (mux_alpha_t) theme.osk.item.shadow_alpha_focus,
            (int8_t) theme.osk.item.shadow_x_offset_focus, (int8_t) theme.osk.item.shadow_y_offset_focus
        );
    }

    nav_hint_container = mux_box_new(ui_pnl_entry);

    mux_clear_looks(nav_hint_container);
    mux_set_size(nav_hint_container, MUX_HUG, MUX_HUG);
    mux_clear_trait(nav_hint_container, MUX_SCROLLS);

    mux_set_flow(nav_hint_container, MUX_FLOW_ACROSS);
    mux_set_pack(nav_hint_container, MUX_PACK_CENTRE, MUX_PACK_CENTRE, MUX_PACK_CENTRE);

    mux_look_padding(nav_hint_container, 0, MUX_BODY);
    mux_look_column_gap(nav_hint_container, OSK_NAV_HINT_PAIR_GAP, MUX_BODY);

    mux_place(nav_hint_container, MUX_AT_CENTRE, 0, matrix_half + hint_gap);

    nav_hint_a = create_osk_nav_hint_item(nav_hint_container, lang.generic.type);
    nav_hint_b = create_osk_nav_hint_item(nav_hint_container, lang.generic.backspace);
    nav_hint_x = create_osk_nav_hint_item(nav_hint_container, lang.generic.cancel);
    nav_hint_y = create_osk_nav_hint_item(nav_hint_container, lang.generic.space);

    update_nav_hint();
}

void reset_osk(mux_item_t *osk) {
    if (!osk || !mux_exists(osk)) return;

    key_curr = 0;
    shift_once = 0;
    last_letter_btn = -1;

    mux_keys_set_picked(osk, key_curr);
}

void close_osk(mux_item_t *osk, mux_focus_list_t *ui, mux_item_t *entry, mux_item_t *panel) {
    play_sound(snd_back);

    key_show = 0;
    key_map = osk_map_lower;
    shift_once = 0;

    if (key_entry && mux_exists(key_entry)) {
        mux_keys_set(key_entry, key_lower_map);
        apply_action_row_widths(key_entry);
        rebuild_layout(key_entry, &key_layout);
    }

    reset_osk(osk);
    mux_field_set(entry, "");
    mux_focus_list_watch(ui, NULL);
    osk_hide(panel);
}

static mux_item_t *active_osk(void) {
    if (key_show == 2 && num_entry && mux_exists(num_entry)) return num_entry;
    if (key_show == 3 && hex_entry && mux_exists(hex_entry)) return hex_entry;
    return key_entry;
}

void osk_show(mux_item_t *panel) {
    if (!panel || !mux_exists(panel)) return;

    reset_osk(active_osk());
    mux_show(panel);
    mux_to_front(panel);
}

void osk_hide(mux_item_t *panel) {
    if (!panel || !mux_exists(panel)) return;

    mux_hide(panel);
}

static int is_action_row(const osk_layout_t *l, const uint16_t row) {
    if (l->row_count == 0) return 0;

    return row == l->row_count - 1 && l->row_size[row] <= 3;
}

static uint16_t vert_target(const osk_layout_t *l, const uint16_t cur, const uint16_t target_row) {
    if (target_row >= l->row_count) return cur;

    const uint16_t cur_row = l->row_of[cur];
    const uint16_t cur_col = l->col_of[cur];
    const uint16_t cur_size = l->row_size[cur_row];
    const uint16_t tgt_size = l->row_size[target_row];

    if (cur_size == 0 || tgt_size == 0) return cur;

    const int from_action = is_action_row(l, cur_row);
    const int to_action = is_action_row(l, target_row);

    if (to_action && !from_action) {
        last_letter_btn = (int) cur;

        if (tgt_size == 3) {
            uint16_t scaled = 1;
            if (cur_col == 0) {
                scaled = 0;
            } else if (cur_col + 1 == cur_size) {
                scaled = 2;
            }
            return (uint16_t) (l->row_start[target_row] + scaled);
        }

        if (tgt_size == 2) {
            const uint16_t scaled = cur_col + 1 == cur_size ? 1 : 0;
            return (uint16_t) (l->row_start[target_row] + scaled);
        }

        return l->row_start[target_row];
    }

    if (from_action && !to_action) {
        if (last_letter_btn >= 0 && (uint16_t) last_letter_btn < l->btn_count
            && l->row_of[last_letter_btn] == target_row) {
            const uint16_t saved = (uint16_t) last_letter_btn;
            last_letter_btn = -1;
            return saved;
        }

        last_letter_btn = -1;

        if (cur_size == 3) {
            uint16_t scaled = (uint16_t) (tgt_size / 2);
            if (cur_col == 0) {
                scaled = 0;
            } else if (cur_col == 2) {
                scaled = (uint16_t) (tgt_size - 1);
            }
            return (uint16_t) (l->row_start[target_row] + scaled);
        }

        if (cur_size == 2) {
            const uint16_t scaled = cur_col == 0 ? 0 : (uint16_t) (tgt_size - 1);
            return (uint16_t) (l->row_start[target_row] + scaled);
        }

        return l->row_start[target_row];
    }

    uint32_t scaled = ((uint32_t) cur_col * (uint32_t) tgt_size + cur_size / 2) / cur_size;
    if (scaled >= tgt_size) scaled = tgt_size - 1;

    return (uint16_t) (l->row_start[target_row] + scaled);
}

void key_up(void) {
    play_sound(snd_navigate);
    rebuild_layout(active_osk(), &key_layout);

    if (key_layout.btn_count == 0) return;
    if (key_curr < 0 || (uint16_t) key_curr >= key_layout.btn_count) key_curr = 0;

    const uint16_t row = key_layout.row_of[key_curr];
    if (row == 0) {
        key_curr = vert_target(&key_layout, (uint16_t) key_curr, (uint16_t) (key_layout.row_count - 1));
    } else {
        key_curr = vert_target(&key_layout, (uint16_t) key_curr, (uint16_t) (row - 1));
    }

    osk_dispatch();
}

void key_down(void) {
    play_sound(snd_navigate);
    rebuild_layout(active_osk(), &key_layout);

    if (key_layout.btn_count == 0) return;
    if (key_curr < 0 || (uint16_t) key_curr >= key_layout.btn_count) key_curr = 0;

    const uint16_t row = key_layout.row_of[key_curr];
    if (row + 1 >= key_layout.row_count) {
        key_curr = vert_target(&key_layout, (uint16_t) key_curr, 0);
    } else {
        key_curr = vert_target(&key_layout, (uint16_t) key_curr, (uint16_t) (row + 1));
    }

    osk_dispatch();
}

void key_left(void) {
    play_sound(snd_navigate);
    rebuild_layout(active_osk(), &key_layout);

    if (key_layout.btn_count == 0) return;
    if (key_curr < 0 || (uint16_t) key_curr >= key_layout.btn_count) key_curr = 0;

    const uint16_t row = key_layout.row_of[key_curr];
    const uint16_t row_lo = key_layout.row_start[row];
    const uint16_t row_hi = (uint16_t) (row_lo + key_layout.row_size[row] - 1);

    if (is_action_row(&key_layout, row)) last_letter_btn = -1;

    if ((uint16_t) key_curr <= row_lo) {
        key_curr = (int) row_hi;
    } else {
        key_curr = (uint16_t) key_curr - 1;
    }

    osk_dispatch();
}

void key_right(void) {
    play_sound(snd_navigate);
    rebuild_layout(active_osk(), &key_layout);

    if (key_layout.btn_count == 0) return;
    if (key_curr < 0 || (uint16_t) key_curr >= key_layout.btn_count) key_curr = 0;

    const uint16_t row = key_layout.row_of[key_curr];
    const uint16_t row_lo = key_layout.row_start[row];
    const uint16_t row_hi = (uint16_t) (row_lo + key_layout.row_size[row] - 1);

    if (is_action_row(&key_layout, row)) last_letter_btn = -1;

    if ((uint16_t) key_curr >= row_hi) {
        key_curr = (int) row_lo;
    } else {
        key_curr = (uint16_t) key_curr + 1;
    }

    osk_dispatch();
}

static void apply_map_change(const int new_map_id) {
    if (!key_entry || !mux_exists(key_entry)) return;

    const char **new_map;
    int one_shot_shift = 0;

    switch (new_map_id) {
        case osk_map_upper_once:
            new_map = key_upper_map;
            one_shot_shift = 1;
            break;
        case osk_map_upper_lock:
            new_map = key_upper_lock_map;
            break;
        case osk_map_special:
            new_map = key_special_map;
            break;
        case osk_map_lower:
        default:
            new_map = key_lower_map;
            break;
    }

    key_map = new_map_id;
    shift_once = one_shot_shift;
    last_letter_btn = -1;

    mux_keys_set(key_entry, new_map);
    apply_action_row_widths(key_entry);
    rebuild_layout(key_entry, &key_layout);
    osk_apply_selection(key_entry, (uint16_t) key_curr);
}

void key_swap(void) {
    play_sound(snd_option);
    if (key_show != 1) return;

    switch (key_map) {
        case osk_map_lower:
            apply_map_change(osk_map_upper_once);
            break;
        case osk_map_upper_once:
            apply_map_change(osk_map_upper_lock);
            break;
        case osk_map_upper_lock:
            apply_map_change(osk_map_special);
            break;
        case osk_map_special:
        default:
            apply_map_change(osk_map_lower);
            break;
    }
}

void key_swap_back(void) {
    play_sound(snd_option);
    if (key_show != 1) return;

    switch (key_map) {
        case osk_map_lower:
            apply_map_change(osk_map_special);
            break;
        case osk_map_special:
            apply_map_change(osk_map_upper_lock);
            break;
        case osk_map_upper_lock:
            apply_map_change(osk_map_upper_once);
            break;
        case osk_map_upper_once:
        default:
            apply_map_change(osk_map_lower);
            break;
    }
}

void key_backspace(mux_item_t *entry) {
    play_sound(snd_keypress);
    mux_field_remove_letter(entry);
}

void key_clear(mux_item_t *entry) {
    if (!entry || !mux_exists(entry)) return;

    play_sound(snd_keypress);
    mux_field_set(entry, "");
}

void key_space(mux_item_t *entry) {
    if (!entry || !mux_exists(entry)) return;

    if (osk_max_len > 0) {
        const char *current = mux_field_get(entry);
        if (current && strlen(current) >= osk_max_len) {
            play_sound(snd_error);
            return;
        }
    }

    play_sound(snd_keypress);
    mux_field_add_letter(entry, ' ');
}

void osk_refresh_labels(void) {
    update_nav_hint();
}
