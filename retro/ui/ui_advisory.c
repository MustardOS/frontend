#include <ctype.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "../../module/muxshare.h"
#include "../core/muxretro.h"
#include "../input/hotkeys.h"
#include "../netplay/netplay.h"

#define ADVISORY_DELAY_MS (5 * 60 * 1000)
#define ADVISORY_HOLD_MS  3000
#define ADVISORY_STEP_MAX 100
#define ADVISORY_TEXT_MAX 128

static const char advisory_token[] = "706f6b656d6f6e";

static const char advisory_text[] = "41726520796f75207265616c6c7920656e6a6f79696e6720746869732067616d653f";

static int advisory_armed = 0;
static int advisory_spent = 0;

static uint32_t advisory_elapsed = 0;
static uint32_t advisory_since = 0;
static uint32_t advisory_last = 0;

static mux_item_t *ui_pnl_advisory = NULL;
static mux_item_t *ui_lbl_advisory = NULL;

static void decode_pairs(const char *source, char *out, const size_t size) {
    size_t written = 0;

    while (source[0] && source[1] && written + 1 < size) {
        const char pair[3] = {source[0], source[1], '\0'};
        out[written++] = (char) strtol(pair, NULL, 16);
        source += 2;
    }

    out[written] = '\0';
}

static void normalise_title(const char *path, char *out, const size_t size) {
    const char *name = strrchr(path, '/');
    name = name ? name + 1 : path;

    size_t written = 0;
    for (const unsigned char *cursor = (const unsigned char *) name; *cursor && written + 1 < size; cursor++) {
        if (cursor[0] == 0xC3 && cursor[1] == 0xA9) {
            out[written++] = 'e';
            cursor++;
            continue;
        }

        out[written++] = cursor[0] == 0xE9 ? 'e' : (char) tolower(cursor[0]);
    }

    out[written] = '\0';
}

void advisory_init(const char *content_path) {
    advisory_armed = 0;
    advisory_spent = 0;
    advisory_elapsed = 0;
    advisory_since = 0;
    advisory_last = 0;
    ui_pnl_advisory = NULL;
    ui_lbl_advisory = NULL;

    if (!content_path || !*content_path || read_line_int_from(USED_ADVISORY, 1)) return;

    char token[32];
    decode_pairs(advisory_token, token, sizeof(token));

    char title[PATH_MAX];
    normalise_title(content_path, title, sizeof(title));

    advisory_armed = strstr(title, token) != NULL;
}

static void advisory_conceal(void) {
    if (ui_pnl_advisory) mux_hide(ui_pnl_advisory);
}

static void advisory_reveal(void) {
    if (!ui_pnl_advisory) {
        ui_pnl_advisory = mux_box_new(ui_screen);
        if (!ui_pnl_advisory) return;

        mux_set_size(ui_pnl_advisory, MUX_HUG, MUX_HUG);
        mux_look_back_colour(ui_pnl_advisory, mux_hex(0x000000), MUX_BODY);
        mux_look_back_alpha(ui_pnl_advisory, 140, MUX_BODY);
        mux_look_border_width(ui_pnl_advisory, 0, MUX_BODY);
        mux_look_padding(ui_pnl_advisory, 4, MUX_BODY);
        mux_look_corner(ui_pnl_advisory, 4, MUX_BODY);
        mux_clear_trait(ui_pnl_advisory, MUX_SCROLLS);

        char text[ADVISORY_TEXT_MAX];
        decode_pairs(advisory_text, text, sizeof(text));

        ui_lbl_advisory = mux_text_new(ui_pnl_advisory);
        mux_look_font(ui_lbl_advisory, load_font_notice(), MUX_BODY);
        mux_look_text_colour(ui_lbl_advisory, mux_hex(0xFFFFFF), MUX_BODY);
        mux_look_text_alpha(ui_lbl_advisory, MUX_ALPHA_FULL, MUX_BODY);
        mux_text_set(ui_lbl_advisory, text);
    }

    mux_show(ui_pnl_advisory);
    mux_place(ui_pnl_advisory, MUX_AT_CENTRE, 0, 0);
    mux_to_front(ui_pnl_advisory);
}

void advisory_tick(const uint32_t now) {
    if (!advisory_armed) return;

    uint32_t step = advisory_last ? now - advisory_last : 0;
    if (step > ADVISORY_STEP_MAX) step = ADVISORY_STEP_MAX;
    advisory_last = now;

    if (advisory_since) {
        if (pause_menu_is_active() || now - advisory_since >= ADVISORY_HOLD_MS) {
            advisory_conceal();
            advisory_since = 0;
            advisory_armed = 0;
        }
        return;
    }

    if (advisory_spent || pause_menu_is_active()) return;
    if (!hotkeys_is_fast_forward_active() || netplay_is_active()) return;

    advisory_elapsed += step;
    if (advisory_elapsed < ADVISORY_DELAY_MS) return;

    advisory_spent = 1;
    advisory_since = now ? now : 1;
    advisory_reveal();

    write_text_to_file(USED_ADVISORY, "w", INT, 1);
}

void advisory_shutdown(void) {
    if (ui_pnl_advisory && mux_exists(ui_pnl_advisory)) mux_remove(ui_pnl_advisory);

    ui_pnl_advisory = NULL;
    ui_lbl_advisory = NULL;
    advisory_armed = 0;
    advisory_spent = 0;
    advisory_elapsed = 0;
    advisory_since = 0;
    advisory_last = 0;
}
