#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <common/ui/font.h>
#include <common/ui/rich_text.h>
#include <common/config/config.h>

static const uint32_t rich_text_palette[16] = {
    0x000000, 0x0000AA, 0x00AA00, 0x00AAAA, 0xAA0000, 0xAA00AA, 0xFFAA00, 0xAAAAAA,
    0x555555, 0x5555FF, 0x55FF55, 0x55FFFF, 0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF,
};

typedef struct {
    int bold;
    int italic;
    int underline;
    int strike;
    int obfuscated;
    int colour;
} rich_text_state;

#define RICH_OBFUSCATE_FIRST 0x21
#define RICH_OBFUSCATE_LAST  0x7E
#define RICH_OBFUSCATE_COUNT (RICH_OBFUSCATE_LAST - RICH_OBFUSCATE_FIRST + 1)
#define RICH_OBFUSCATE_MS    66

typedef struct {
    mux_piece_t *span;
    char *original;
    const mux_font_t *font;
} rich_obfuscated_span;

typedef struct {
    rich_obfuscated_span *spans;
    size_t count;
    size_t capacity;
    mux_timer_t *timer;
    const mux_font_t *width_font;
    uint16_t widths[RICH_OBFUSCATE_COUNT];
    mux_timer_t *follow;
    char *markup;
    int follow_mode;
    mux_px_t follow_x;
} rich_obfuscated;

static void rich_obfuscated_clear(rich_obfuscated *obfuscated) {
    if (!obfuscated) return;

    if (obfuscated->timer) {
        mux_timer_stop(obfuscated->timer);
        obfuscated->timer = NULL;
    }

    for (size_t i = 0; i < obfuscated->count; i++)
        free(obfuscated->spans[i].original);

    obfuscated->count = 0;
    obfuscated->width_font = NULL;
}

static void rich_obfuscated_deleted(mux_signal_t *event) {
    rich_obfuscated *obfuscated = event->data;
    rich_obfuscated_clear(obfuscated);
    if (obfuscated->follow) mux_timer_stop(obfuscated->follow);
    free(obfuscated->markup);
    free(obfuscated->spans);
    free(obfuscated);
}

static rich_obfuscated *rich_obfuscated_get(mux_item_t *group, const int create) {
    rich_obfuscated *obfuscated = mux_get_data(group);
    if (obfuscated || !create) return obfuscated;

    obfuscated = calloc(1, sizeof(*obfuscated));
    if (!obfuscated) return NULL;

    mux_set_data(group, obfuscated);
    mux_listen(group, MUX_ON_REMOVE, rich_obfuscated_deleted, obfuscated);
    return obfuscated;
}

static void rich_obfuscated_widths(rich_obfuscated *obfuscated, const mux_font_t *font) {
    if (obfuscated->width_font == font) return;

    for (int i = 0; i < RICH_OBFUSCATE_COUNT; i++)
        obfuscated->widths[i] = mux_font_get_letter_width(font, (uint32_t) (RICH_OBFUSCATE_FIRST + i), 0);

    obfuscated->width_font = font;
}

static char rich_obfuscated_pick(const rich_obfuscated *obfuscated, const char original) {
    const uint16_t width = obfuscated->widths[original - RICH_OBFUSCATE_FIRST];
    int matches = 0;

    for (int i = 0; i < RICH_OBFUSCATE_COUNT; i++)
        if (obfuscated->widths[i] == width) matches++;

    if (matches <= 1) return original;

    int choice = rand() % matches;
    for (int i = 0; i < RICH_OBFUSCATE_COUNT; i++) {
        if (obfuscated->widths[i] != width) continue;
        if (choice-- == 0) return (char) (RICH_OBFUSCATE_FIRST + i);
    }

    return original;
}

static void rich_obfuscated_scramble(mux_item_t *group, rich_obfuscated *obfuscated) {
    for (size_t i = 0; i < obfuscated->count; i++) {
        rich_obfuscated_span *entry = &obfuscated->spans[i];
        char *scrambled = strdup(entry->original);
        if (!scrambled) continue;

        rich_obfuscated_widths(obfuscated, entry->font);
        for (char *cursor = scrambled; *cursor; cursor++) {
            if (*cursor >= RICH_OBFUSCATE_FIRST && *cursor <= RICH_OBFUSCATE_LAST)
                *cursor = rich_obfuscated_pick(obfuscated, *cursor);
        }

        mux_piece_set(entry->span, scrambled);
        free(scrambled);
    }

    mux_rich_update(group);
    mux_repaint(group);
}

static void rich_obfuscated_tick(mux_timer_t *timer) {
    mux_item_t *group = timer->data;
    if (!mux_exists(group) || mux_is_hidden(group)) return;

    rich_obfuscated *obfuscated = mux_get_data(group);
    if (obfuscated && obfuscated->count) rich_obfuscated_scramble(group, obfuscated);
}

static void rich_obfuscated_track(mux_item_t *group, mux_piece_t *span, const char *text, const mux_font_t *font) {
    rich_obfuscated *obfuscated = rich_obfuscated_get(group, 1);
    if (!obfuscated) return;

    if (obfuscated->count == obfuscated->capacity) {
        const size_t grown = obfuscated->capacity ? obfuscated->capacity * 2 : 4;
        rich_obfuscated_span *spans = realloc(obfuscated->spans, grown * sizeof(*spans));
        if (!spans) return;
        obfuscated->spans = spans;
        obfuscated->capacity = grown;
    }

    char *original = strdup(text);
    if (!original) return;

    obfuscated->spans[obfuscated->count++] = (rich_obfuscated_span) {span, original, font};
}

static int rich_text_sign(const char *text) {
    return (unsigned char) text[0] == 0xC2 && (unsigned char) text[1] == 0xA7;
}

static int rich_text_colour_index(const char code) {
    if (code >= '0' && code <= '9') return code - '0';
    if (code >= 'a' && code <= 'f') return code - 'a' + 10;
    if (code >= 'A' && code <= 'F') return code - 'A' + 10;
    return -1;
}

static int rich_text_known_code(const char code) {
    return code && (rich_text_colour_index(code) >= 0 || strchr("lLoOnNmMrRkK", code) != NULL);
}

int rich_text_has_codes(const char *text) {
    return text && strstr(text, "\xC2\xA7") != NULL;
}

void rich_text_strip(const char *text, char *out, const size_t out_size) {
    if (!out || !out_size) return;

    size_t used = 0;
    for (const char *cursor = text ? text : ""; *cursor && used + 1 < out_size;) {
        if (rich_text_sign(cursor)) {
            if (rich_text_sign(cursor + 2)) {
                if (used + 2 >= out_size) break;
                out[used++] = cursor[0];
                out[used++] = cursor[1];
                cursor += 4;
                continue;
            }
            if (cursor[2] && rich_text_known_code(cursor[2])) {
                cursor += 3;
                continue;
            }
        }
        out[used++] = *cursor++;
    }
    out[used] = '\0';
}

static void rich_text_add_span(
    mux_item_t *group, const char *text, const size_t length, size_t *carried_newlines, const mux_font_t *base_font,
    const rich_text_state *state
) {
    size_t body = length;
    size_t trailing = 0;
    while (body > 0 && text[body - 1] == '\n') {
        body--;
        trailing++;
    }

    const size_t leading = *carried_newlines;
    if (body == 0) {
        *carried_newlines = leading + trailing;
        return;
    }

    char *copy = malloc(leading + body + 1);
    if (!copy) return;

    size_t output = leading;
    memset(copy, '\n', leading);
    for (size_t input = 0; input < body; input++) {
        copy[output++] = text[input];
        if (rich_text_sign(text + input) && input + 3 < body && rich_text_sign(text + input + 2)) {
            copy[output++] = text[input + 1];
            input += 3;
        }
    }
    copy[output] = '\0';
    *carried_newlines = trailing;

    mux_piece_t *span = mux_rich_add(group);
    if (span) {
        mux_piece_set(span, copy);

        const mux_font_t *font = font_style_variant(base_font, state->bold, state->italic);
        if (font) mux_sheet_font(&span->looks, font);
        if (state->obfuscated) rich_obfuscated_track(group, span, copy, font ? font : base_font);

        if (state->colour >= 0) mux_sheet_text_colour(&span->looks, mux_hex(rich_text_palette[state->colour]));

        mux_text_line_t decor = MUX_LINE_NONE;
        if (state->underline) decor |= MUX_LINE_UNDER;
        if (state->strike) decor |= MUX_LINE_THROUGH;
        if (decor != MUX_LINE_NONE) mux_sheet_text_line(&span->looks, decor);
    }
    free(copy);
}

void rich_text_set(mux_item_t *group, const char *markup, const mux_font_t *base_font) {
    if (!group || !mux_is_kind(group, &mux_rich_kind)) return;
    if (!markup) markup = "";
    if (!base_font) base_font = mux_get_look_font(group, MUX_BODY);

    rich_obfuscated_clear(rich_obfuscated_get(group, 0));

    mux_piece_t *span;
    while ((span = mux_rich_get(group, 0)) != NULL)
        mux_rich_remove(group, span);

    rich_text_state state = {0, 0, 0, 0, 0, -1};
    size_t carried_newlines = 0;
    const char *run = markup;
    const char *cursor = markup;

    while (*cursor) {
        if (!rich_text_sign(cursor)) {
            cursor++;
            continue;
        }
        if (rich_text_sign(cursor + 2)) {
            cursor += 4;
            continue;
        }

        const char code = cursor[2];
        if (!code || !rich_text_known_code(code)) {
            cursor += 2;
            continue;
        }

        rich_text_add_span(group, run, (size_t) (cursor - run), &carried_newlines, base_font, &state);

        const int colour = rich_text_colour_index(code);
        if (colour >= 0) {
            state.colour = colour;
        } else {
            switch (code) {
                case 'l':
                case 'L':
                    state.bold = 1;
                    break;
                case 'o':
                case 'O':
                    state.italic = 1;
                    break;
                case 'n':
                case 'N':
                    state.underline = 1;
                    break;
                case 'm':
                case 'M':
                    state.strike = 1;
                    break;
                case 'k':
                case 'K':
                    state.obfuscated = 1;
                    break;
                case 'r':
                case 'R':
                    state = (rich_text_state) {0, 0, 0, 0, 0, -1};
                    break;
                default:
                    break;
            }
        }

        cursor += 3;
        run = cursor;
    }
    rich_text_add_span(group, run, (size_t) (cursor - run), &carried_newlines, base_font, &state);

    rich_obfuscated *obfuscated = rich_obfuscated_get(group, 0);
    if (obfuscated && obfuscated->count) {
        rich_obfuscated_scramble(group, obfuscated);
        if (!config.visual.reduce_motion)
            obfuscated->timer = mux_timer_new(RICH_OBFUSCATE_MS, rich_obfuscated_tick, group);
    }

    mux_repaint(group);
}

void rich_text_bold_labels(const char *plain, char *out, const size_t out_size) {
    if (!out || !out_size) return;
    out[0] = '\0';
    if (!plain) return;

    size_t used = 0;
    const char *line = plain;

    while (*line && used + 1 < out_size) {
        const char *end = strchr(line, '\n');
        const size_t length = end ? (size_t) (end - line) : strlen(line);
        const char *colon = memchr(line, ':', length);
        const size_t label = colon ? (size_t) (colon - line) : 0;
        int written;

        if (colon && label > 0 && label <= 32 && (label + 1 == length || colon[1] == ' ')) {
            const char *value = colon + 1;
            while (value < line + length && *value == ' ')
                value++;

            written = snprintf(
                out + used, out_size - used, RICH_TEXT_BOLD "%.*s:" RICH_TEXT_RESET "%s%.*s%s", (int) label, line,
                value < line + length ? " " : "", (int) (line + length - value), value, end ? "\n" : ""
            );
        } else {
            written = snprintf(out + used, out_size - used, "%.*s%s", (int) length, line, end ? "\n" : "");
        }

        if (written < 0 || (size_t) written >= out_size - used) break;
        used += (size_t) written;
        if (!end) break;
        line = end + 1;
    }
}

static mux_item_t *rich_text_label_overlay(mux_item_t *label) {
    for (uint32_t i = 0; i < mux_get_child_count(label); i++) {
        mux_item_t *frame = mux_get_child(label, (int32_t) i);
        if (mux_get_child_count(frame) != 1) continue;

        mux_item_t *child = mux_get_child(frame, 0);
        if (mux_is_kind(child, &mux_rich_kind)) return child;
    }

    return NULL;
}

static mux_item_t *rich_text_overlay_label(mux_item_t *overlay) {
    mux_item_t *frame = mux_get_parent(overlay);
    return frame ? mux_get_parent(frame) : NULL;
}

static void rich_text_label_reveal(mux_item_t *label) {
    mux_clear_look(label, MUX_PROP_TEXT_ALPHA, MUX_BODY);
    mux_clear_look(label, MUX_PROP_TEXT_ALPHA, MUX_BODY | MUX_FOCUSED);
}

static int rich_text_label_scroll_mode(const mux_item_t *label) {
    const mux_text_fit_t mode = mux_text_get_fit(label);
    if (mode == MUX_FIT_LOOP) return 2;
    if (mode == MUX_FIT_SWAY) return 1;
    return 0;
}

static void rich_text_overlay_fit(mux_item_t *overlay, const int mode) {
    mux_item_t *frame = mux_get_parent(overlay);
    mux_item_t *label = rich_text_overlay_label(overlay);
    if (!frame || !label) return;

    mux_layout_now(label);
    const mux_px_t width = mux_get_inner_width(label);
    const mux_px_t height = mux_get_inner_height(label);

    if (mux_get_width(frame) != width || mux_get_height(frame) != height) mux_set_size(frame, width, height);

    if (mode == 0) {
        if (mux_get_width(overlay) != width || mux_get_height(overlay) != height) mux_set_size(overlay, width, height);
    } else if (mux_get_height(overlay) != height) {
        mux_set_height(overlay, height);
    }
}

static void rich_text_overlay_layout(mux_item_t *overlay, rich_obfuscated *state, const int mode) {
    mux_item_t *label = rich_text_overlay_label(overlay);
    const mux_font_t *font = mux_get_look_font(label, MUX_BODY);
    const char *markup = state->markup ? state->markup : "";

    if (mode == 0) {
        mux_rich_set_fit(overlay, MUX_RICH_FIXED);
        mux_rich_set_overflow(overlay, MUX_RICH_DOTS);
        mux_set_x(overlay, 0);
        rich_text_set(overlay, markup, font);
    } else {
        mux_rich_set_fit(overlay, MUX_RICH_ONE_LINE);
        mux_rich_set_overflow(overlay, MUX_RICH_CUT);

        if (mode == 2) {
            const size_t length = strlen(markup);
            char *twice = malloc(length * 2 + 16);
            if (twice) {
                snprintf(twice, length * 2 + 16, "%s" RICH_TEXT_RESET "   %s", markup, markup);
                rich_text_set(overlay, twice, font);
                free(twice);
            } else {
                rich_text_set(overlay, markup, font);
            }
        } else {
            rich_text_set(overlay, markup, font);
        }
    }

    state->follow_mode = mode;
    state->follow_x = 0;
    rich_text_overlay_fit(overlay, mode);
}

static void rich_text_overlay_follow(mux_timer_t *timer) {
    mux_item_t *overlay = timer->data;
    if (!mux_exists(overlay)) return;

    rich_obfuscated *state = mux_get_data(overlay);
    mux_item_t *label = rich_text_overlay_label(overlay);
    if (!state || !label) return;

    const int mode = rich_text_label_scroll_mode(label);
    if (mode != state->follow_mode) rich_text_overlay_layout(overlay, state, mode);
    rich_text_overlay_fit(overlay, mode);
    if (!mode) return;

    const mux_px_t x = mux_text_get_scrolled(label);
    if (x != state->follow_x) {
        mux_set_x(overlay, x);
        state->follow_x = x;
    }
}

void rich_text_label_set(mux_item_t *label, const char *text) {
    if (!label) return;
    if (!text) text = "";

    mux_item_t *overlay = rich_text_label_overlay(label);

    if (!rich_text_has_codes(text)) {
        if (overlay) {
            mux_remove(mux_get_parent(overlay));
            rich_text_label_reveal(label);
        }
        mux_text_set(label, text);
        return;
    }

    const size_t plain_size = strlen(text) + 1;
    char *plain = malloc(plain_size);
    if (!plain) {
        mux_text_set(label, text);
        return;
    }

    rich_text_strip(text, plain, plain_size);
    mux_text_set(label, plain);
    free(plain);

    mux_look_text_alpha(label, MUX_ALPHA_NONE, MUX_BODY);
    mux_look_text_alpha(label, MUX_ALPHA_NONE, MUX_BODY | MUX_FOCUSED);

    const int wraps = mux_text_get_fit(label) == MUX_FIT_WRAP;

    if (!overlay) {
        mux_item_t *frame = mux_box_new(label);
        if (!frame) {
            rich_text_label_reveal(label);
            return;
        }

        mux_clear_looks(frame);
        mux_clear_trait(frame, MUX_SCROLLS);
        mux_set_trait(frame, MUX_LOOSE);
        mux_set_anchor(frame, MUX_AT_TOP_LEFT);
        mux_look_text_alpha(frame, MUX_ALPHA_FULL, MUX_BODY);

        overlay = mux_rich_new(frame);
        if (!overlay) {
            mux_remove(frame);
            rich_text_label_reveal(label);
            return;
        }

        mux_clear_trait(overlay, MUX_SCROLLS);
        mux_set_trait(overlay, MUX_LOOSE);
        mux_look_text_alpha(overlay, MUX_ALPHA_FULL, MUX_BODY);
        mux_set_anchor(overlay, MUX_AT_TOP_LEFT);
    }

    if (wraps) {
        mux_layout_now(label);
        const mux_px_t width = mux_get_inner_width(label);
        mux_set_width(mux_get_parent(overlay), width);
        mux_set_height(mux_get_parent(overlay), MUX_HUG);
        mux_set_width(overlay, width);
        mux_rich_set_fit(overlay, MUX_RICH_WRAP);
        mux_set_height(overlay, MUX_HUG);
        rich_text_set(overlay, text, mux_get_look_font(label, MUX_BODY));
        return;
    }

    rich_obfuscated *state = rich_obfuscated_get(overlay, 1);
    if (!state) {
        rich_text_set(overlay, text, mux_get_look_font(label, MUX_BODY));
        return;
    }

    free(state->markup);
    state->markup = strdup(text);
    rich_text_overlay_layout(overlay, state, rich_text_label_scroll_mode(label));

    if (!state->follow) state->follow = mux_timer_new(33, rich_text_overlay_follow, overlay);
}

mux_item_t *rich_text_create(mux_item_t *parent, const char *markup, const mux_font_t *base_font) {
    mux_item_t *group = mux_rich_new(parent);
    if (!group) return NULL;
    mux_rich_set_fit(group, MUX_RICH_WRAP);
    rich_text_set(group, markup, base_font);
    return group;
}
