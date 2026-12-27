#include "core.h"

typedef enum { DIR_LEFT, DIR_RIGHT, DIR_NUMBER, DIR_ARABIC_NUMBER, DIR_NEUTRAL } letter_dir_t;

typedef struct {
    uint32_t letter, byte;
    uint8_t dir, level;
} letter_t;

typedef struct {
    text_run_t run;
    uint32_t at;
    bool shaped;
} ruler_t;

typedef struct {
    uint16_t letter, isolated;
    uint8_t forms;
} joining_t;

static const joining_t joining[] = {
    {0x0621, 0xFE80, 1}, {0x0622, 0xFE81, 2}, {0x0623, 0xFE83, 2}, {0x0624, 0xFE85, 2}, {0x0625, 0xFE87, 2},
    {0x0626, 0xFE89, 4}, {0x0627, 0xFE8D, 2}, {0x0628, 0xFE8F, 4}, {0x0629, 0xFE93, 2}, {0x062A, 0xFE95, 4},
    {0x062B, 0xFE99, 4}, {0x062C, 0xFE9D, 4}, {0x062D, 0xFEA1, 4}, {0x062E, 0xFEA5, 4}, {0x062F, 0xFEA9, 2},
    {0x0630, 0xFEAB, 2}, {0x0631, 0xFEAD, 2}, {0x0632, 0xFEAF, 2}, {0x0633, 0xFEB1, 4}, {0x0634, 0xFEB5, 4},
    {0x0635, 0xFEB9, 4}, {0x0636, 0xFEBD, 4}, {0x0637, 0xFEC1, 4}, {0x0638, 0xFEC5, 4}, {0x0639, 0xFEC9, 4},
    {0x063A, 0xFECD, 4}, {0x0641, 0xFED1, 4}, {0x0642, 0xFED5, 4}, {0x0643, 0xFED9, 4}, {0x0644, 0xFEDD, 4},
    {0x0645, 0xFEE1, 4}, {0x0646, 0xFEE5, 4}, {0x0647, 0xFEE9, 4}, {0x0648, 0xFEED, 2}, {0x0649, 0xFEEF, 2},
    {0x064A, 0xFEF1, 4}, {0x0671, 0xFB50, 2}, {0x0679, 0xFB66, 4}, {0x067A, 0xFB5E, 4}, {0x067B, 0xFB52, 4},
    {0x067E, 0xFB56, 4}, {0x067F, 0xFB62, 4}, {0x0680, 0xFB5A, 4}, {0x0683, 0xFB76, 4}, {0x0684, 0xFB72, 4},
    {0x0686, 0xFB7A, 4}, {0x0687, 0xFB7E, 4}, {0x0688, 0xFB88, 2}, {0x068C, 0xFB84, 2}, {0x068D, 0xFB82, 2},
    {0x068E, 0xFB86, 2}, {0x0691, 0xFB8C, 2}, {0x0698, 0xFB8A, 2}, {0x06A4, 0xFB6A, 4}, {0x06A6, 0xFB6E, 4},
    {0x06A9, 0xFB8E, 4}, {0x06AD, 0xFBD3, 4}, {0x06AF, 0xFB92, 4}, {0x06B1, 0xFB9A, 4}, {0x06B3, 0xFB96, 4},
    {0x06BA, 0xFB9E, 2}, {0x06BB, 0xFBA0, 4}, {0x06BE, 0xFBAA, 4}, {0x06C0, 0xFBA4, 2}, {0x06C1, 0xFBA6, 4},
    {0x06C5, 0xFBE0, 2}, {0x06C6, 0xFBD9, 2}, {0x06C7, 0xFBD7, 2}, {0x06C8, 0xFBDB, 2}, {0x06C9, 0xFBE2, 2},
    {0x06CB, 0xFBDE, 2}, {0x06CC, 0xFBFC, 4}, {0x06D0, 0xFBE4, 4}, {0x06D2, 0xFBAE, 2}, {0x06D3, 0xFBB0, 2},
};

static const uint16_t mirrored[][2] = {
    {'(', ')'}, {'<', '>'}, {'[', ']'}, {'{', '}'}, {0xAB, 0xBB}, {0x2039, 0x203A}, {0x3008, 0x3009}, {0x300A, 0x300B},
};

uint32_t text_next(const char *text, uint32_t *at) {
    const uint8_t *byte = (const uint8_t *) text + *at;
    const uint32_t lead = byte[0];
    if (!lead) return 0;

    const uint32_t extra = lead < 0xC0 ? 0 : lead < 0xE0 ? 1 : lead < 0xF0 ? 2 : lead < 0xF8 ? 3 : 0;
    uint32_t letter = extra ? lead & (0x3Fu >> extra) : lead;
    for (uint32_t i = 1; i <= extra; i++) {
        if ((byte[i] & 0xC0) != 0x80) {
            *at += 1;
            return lead;
        }
        letter = letter << 6 | (byte[i] & 0x3Fu);
    }
    *at += extra + 1;
    return letter;
}

uint32_t text_peek(const char *text) {
    uint32_t at = 0;
    return text_next(text, &at);
}

uint32_t text_previous(const char *text, uint32_t at) {
    if (at) at--;
    while (at && ((uint8_t) text[at] & 0xC0) == 0x80)
        at--;
    return at;
}

uint32_t text_offset(const char *text, uint32_t letters) {
    uint32_t at = 0;
    while (letters-- && text_next(text, &at)) {
    }
    return at;
}

uint32_t text_encode(const uint32_t letter, char *out) {
    if (letter < 0x80) {
        out[0] = (char) letter;
        return 1;
    }
    const uint32_t extra = letter < 0x800 ? 1 : letter < 0x10000 ? 2 : 3;
    out[0] = (char) ((0xFF80u >> extra & 0xFFu) | letter >> 6 * extra);
    for (uint32_t i = 1; i <= extra; i++)
        out[i] = (char) (0x80u | (letter >> 6 * (extra - i) & 0x3Fu));
    return extra + 1;
}

uint32_t mux_letter_count(const char *text) {
    uint32_t count = 0;
    for (; *text; text++)
        count += ((uint8_t) *text & 0xC0) != 0x80;
    return count;
}

static bool may_be_rtl(const char *text, const uint32_t length) {
    for (uint32_t i = 0; i < length && text[i]; i++) {
        const uint8_t byte = (uint8_t) text[i];
        if ((byte >= 0xD6 && byte <= 0xDF) || byte == 0xEF) return true;
    }
    return false;
}

static letter_dir_t letter_dir(const uint32_t letter) {
    if (letter < 0x80) {
        if (letter >= '0' && letter <= '9') return DIR_NUMBER;
        return (letter | 0x20) >= 'a' && (letter | 0x20) <= 'z' ? DIR_LEFT : DIR_NEUTRAL;
    }
    if ((letter >= 0x0660 && letter <= 0x0669) || letter == 0x066B || letter == 0x066C) return DIR_ARABIC_NUMBER;
    if (letter >= 0x06F0 && letter <= 0x06F9) return DIR_NUMBER;
    if ((letter >= 0x0590 && letter <= 0x08FF) || letter == 0x200F) return DIR_RIGHT;
    if ((letter >= 0xFB1D && letter <= 0xFDFF) || (letter >= 0xFE70 && letter <= 0xFEFC)) return DIR_RIGHT;
    if (letter < 0xC0 && letter != 0xAA && letter != 0xB5 && letter != 0xBA) return DIR_NEUTRAL;
    if (letter == 0xD7 || letter == 0xF7) return DIR_NEUTRAL;
    if (letter >= 0x2000 && letter <= 0x2BFF && letter != 0x200E) return DIR_NEUTRAL;
    if (letter >= 0x3000 && letter <= 0x3004) return DIR_NEUTRAL;
    if (letter >= 0x3008 && letter <= 0x3020) return DIR_NEUTRAL;
    return DIR_LEFT;
}

static bool reads_right(const char *text) {
    for (uint32_t at = 0; text[at];) {
        const letter_dir_t dir = letter_dir(text_next(text, &at));
        if (dir == DIR_LEFT) return false;
        if (dir == DIR_RIGHT) return true;
    }
    return false;
}

void text_settle(text_shape_t *shape, const char *text) {
    shape->rtl = may_be_rtl(text, UINT32_MAX) && reads_right(text);
    if (shape->side == MUX_TEXT_NATURAL) shape->side = shape->rtl ? MUX_TEXT_RIGHT : MUX_TEXT_LEFT;
}

static const joining_t *joining_of(const uint32_t letter) {
    uint32_t low = 0, high = sizeof(joining) / sizeof(joining[0]);
    while (low < high) {
        const uint32_t middle = (low + high) / 2;
        if (joining[middle].letter == letter) return &joining[middle];
        if (joining[middle].letter < letter)
            low = middle + 1;
        else
            high = middle;
    }
    return NULL;
}

static bool is_mark(const uint32_t letter) {
    return (letter >= 0x064B && letter <= 0x065F) || letter == 0x0670 || (letter >= 0x06D6 && letter <= 0x06DC);
}

static uint32_t lam_with(const uint32_t letter) {
    switch (letter) {
        case 0x0622:
            return 0xFEF5;
        case 0x0623:
            return 0xFEF7;
        case 0x0625:
            return 0xFEF9;
        case 0x0627:
            return 0xFEFB;
        default:
            return 0;
    }
}

static uint32_t after_marks(const char *text, uint32_t at) {
    uint32_t letter;
    do
        letter = text_next(text, &at);
    while (is_mark(letter));
    return letter;
}

char *text_prepare(const char *text) {
    const size_t length = strlen(text);
    char *ready = malloc(length * 2 + 1);
    if (!may_be_rtl(text, (uint32_t) length)) return memcpy(ready, text, length + 1);

    uint32_t out = 0;
    bool joined = false;
    for (uint32_t at = 0; text[at];) {
        uint32_t letter = text_next(text, &at);
        if (is_mark(letter)) {
            out += text_encode(letter, ready + out);
            continue;
        }

        const uint32_t following = after_marks(text, at);
        if (letter == 0x0644 && lam_with(text_peek(text + at))) {
            const uint32_t pair = lam_with(text_next(text, &at));
            out += text_encode(pair + joined, ready + out);
            joined = false;
            continue;
        }

        const joining_t *form = joining_of(letter);
        const joining_t *next = joining_of(following);
        const bool joins_on = (form && form->forms == 4) || letter == 0x0640;
        const bool joins_next = joins_on && ((next && next->forms > 1) || following == 0x0640);
        if (form) letter = form->isolated + (form->forms > 1 && joined) + (joins_next ? 2u : 0u);
        joined = joins_next;
        out += text_encode(letter, ready + out);
    }
    ready[out] = '\0';
    return ready;
}

static bool separates_numbers(const uint32_t letter) {
    return letter == '.' || letter == ',' || letter == ':' || letter == '/' || letter == '+' || letter == '-';
}

static letter_dir_t as_strong(const uint8_t dir) {
    return dir == DIR_LEFT ? DIR_LEFT : dir == DIR_NEUTRAL ? DIR_NEUTRAL : DIR_RIGHT;
}

static int mirror_of(const uint32_t letter, uint32_t *other) {
    for (size_t i = 0; i < sizeof(mirrored) / sizeof(mirrored[0]); i++) {
        if (mirrored[i][0] == letter) {
            *other = mirrored[i][1];
            return 1;
        }
        if (mirrored[i][1] == letter) {
            *other = mirrored[i][0];
            return -1;
        }
    }
    return 0;
}

static void settle_numbers(letter_t *line, const uint32_t count, const letter_dir_t base) {
    letter_dir_t strong = base;
    for (uint32_t i = 0; i < count; i++) {
        if (i && i + 1 < count && separates_numbers(line[i].letter) && line[i - 1].dir == DIR_NUMBER
            && line[i + 1].dir == DIR_NUMBER)
            line[i].dir = DIR_NUMBER;
        if (line[i].letter == '%' && i && line[i - 1].dir == DIR_NUMBER) line[i].dir = DIR_NUMBER;
    }
    for (uint32_t i = 0; i < count; i++) {
        if (line[i].dir <= DIR_RIGHT)
            strong = line[i].dir;
        else if (line[i].dir == DIR_NUMBER && strong == DIR_LEFT)
            line[i].dir = DIR_LEFT;
    }
}

static void settle_brackets(letter_t *line, const uint32_t count, const letter_dir_t base) {
    struct {
        uint32_t at, closes;
    } open[16];
    int depth = 0;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t other;
        const int side = line[i].dir == DIR_NEUTRAL ? mirror_of(line[i].letter, &other) : 0;
        if (side > 0 && depth < 16) {
            open[depth].at = i;
            open[depth++].closes = other;
        }
        if (side >= 0) continue;

        int match = depth;
        while (match && open[match - 1].closes != line[i].letter)
            match--;
        if (!match) continue;
        depth = match - 1;

        const uint32_t start = open[depth].at;
        letter_dir_t inside = DIR_NEUTRAL;
        for (uint32_t k = start + 1; k < i && inside != base; k++)
            if (as_strong(line[k].dir) != DIR_NEUTRAL) inside = as_strong(line[k].dir);
        if (inside == DIR_NEUTRAL) continue;
        if (inside != base) {
            letter_dir_t before = base;
            for (uint32_t k = 0; k < start; k++)
                if (as_strong(line[k].dir) != DIR_NEUTRAL) before = as_strong(line[k].dir);
            if (before != inside) inside = base;
        }
        line[start].dir = line[i].dir = (uint8_t) inside;
    }
}

static void settle_neutrals(letter_t *line, const uint32_t count, const letter_dir_t base) {
    letter_dir_t before = base;
    for (uint32_t i = 0; i < count; i++) {
        if (line[i].dir != DIR_NEUTRAL) {
            before = as_strong(line[i].dir);
            continue;
        }
        uint32_t end = i;
        while (end < count && line[end].dir == DIR_NEUTRAL)
            end++;
        const letter_dir_t after = end < count ? as_strong(line[end].dir) : base;
        for (; i < end; i++)
            line[i].dir = (uint8_t) (before == after ? before : base);
        i--;
    }
}

static void order_letters(letter_t *line, const uint32_t count, const bool rtl) {
    const letter_dir_t base = rtl ? DIR_RIGHT : DIR_LEFT;
    settle_numbers(line, count, base);
    settle_brackets(line, count, base);
    settle_neutrals(line, count, base);

    uint8_t deepest = 0;
    for (uint32_t i = 0; i < count; i++) {
        letter_t *letter = &line[i];
        letter->level = letter->dir == DIR_RIGHT ? 1 : letter->dir == DIR_LEFT ? (rtl ? 2 : 0) : 2;
        deepest = MUX_MAX(deepest, letter->level);
        uint32_t other;
        if ((letter->level & 1) && mirror_of(letter->letter, &other)) letter->letter = other;
    }

    for (uint8_t level = deepest; level; level--) {
        for (uint32_t i = 0; i < count; i++) {
            if (line[i].level < level) continue;
            uint32_t end = i;
            while (end < count && line[end].level >= level)
                end++;
            for (uint32_t a = i, b = end - 1; a < b; a++, b--) {
                const letter_t swap = line[a];
                line[a] = line[b];
                line[b] = swap;
            }
            i = end;
        }
    }
}

text_glyph_t *text_run_room(text_run_t *run, const uint32_t count) {
    if (count > run->room) {
        run->room = count;
        run->glyphs = realloc(run->glyphs, count * sizeof(*run->glyphs));
    }
    run->count = count;
    return run->glyphs;
}

mux_px_t text_shift(const mux_text_side_t align, const mux_px_t spare) {
    return align == MUX_TEXT_CENTRE ? spare / 2 : align == MUX_TEXT_RIGHT ? spare : 0;
}

void text_run_free(text_run_t *run) {
    free(run->glyphs);
    memset(run, 0, sizeof(*run));
}

static void space_run(text_run_t *run, const mux_px_t space) {
    mux_px_t x = 0;
    for (uint32_t i = 0; i < run->count; i++) {
        run->glyphs[i].x = x;
        if (run->glyphs[i].advance > 0) x += run->glyphs[i].advance + space;
    }
    run->width = x > 0 ? x - space : 0;
}

static void run_letters(text_run_t *run, const mux_font_t *font, const letter_t *line, const uint32_t count) {
    text_glyph_t *glyphs = text_run_room(run, count);
    for (uint32_t i = 0; i < count; i++) {
        mux_letter_t glyph;
        mux_font_get_letter(font, &glyph, line[i].letter, i + 1 < count ? line[i + 1].letter : 0);
        glyphs[i] = (text_glyph_t) {glyph.source, line[i].letter, line[i].byte, 0, glyph.advance};
    }
}

void text_run_shape(text_run_t *run, const char *text, uint32_t length, const text_shape_t *shape) {
    run->count = 0;
    run->width = 0;
    if (!length) return;

    const bool mixed = may_be_rtl(text, length);
    if (!mixed && font_shape_run(shape->font, text, length, run)) {
        space_run(run, shape->letter_gap);
        return;
    }

    letter_t near[128];
    letter_t *line = length <= 128 ? near : malloc(length * sizeof(*line));
    uint32_t count = 0;
    for (uint32_t at = 0; at < length && text[at];) {
        const uint32_t byte = at, letter = text_next(text, &at);
        line[count++] = (letter_t) {letter, byte, mixed ? (uint8_t) letter_dir(letter) : 0, 0};
    }
    if (mixed) order_letters(line, count, shape->rtl);
    run_letters(run, shape->font, line, count);
    space_run(run, shape->letter_gap);
    if (line != near) free(line);
}

static ruler_t ruler_for(const char *text, const uint32_t length, const text_shape_t *shape) {
    ruler_t ruler = {0};
    if (font_shapes(shape->font) && !may_be_rtl(text, length))
        ruler.shaped = font_shape_run(shape->font, text, length, &ruler.run);
    return ruler;
}

static mux_px_t ruler_next(ruler_t *ruler, const text_shape_t *shape, const uint32_t letter, const uint32_t following) {
    if (ruler->shaped && ruler->at < ruler->run.count) return ruler->run.glyphs[ruler->at++].advance;
    return mux_font_get_letter_width(shape->font, letter, following);
}

mux_px_t text_width(const char *text, const uint32_t length, const text_shape_t *shape) {
    mux_px_t width = 0;
    ruler_t ruler = ruler_for(text, length, shape);
    for (uint32_t at = 0; at < length && text[at];) {
        const uint32_t letter = text_next(text, &at);
        const mux_px_t advance = ruler_next(&ruler, shape, letter, at < length ? text_peek(text + at) : 0);
        if (advance > 0) width += advance + shape->letter_gap;
    }
    text_run_free(&ruler.run);
    return width > 0 ? width - shape->letter_gap : 0;
}

uint32_t text_fit(const char *text, const uint32_t length, const text_shape_t *shape, const mux_px_t room) {
    mux_px_t width = 0;
    uint32_t at = 0;
    ruler_t ruler = ruler_for(text, length, shape);
    while (at < length && text[at]) {
        const uint32_t start = at, letter = text_next(text, &at);
        const mux_px_t advance = ruler_next(&ruler, shape, letter, at < length ? text_peek(text + at) : 0);
        if (width + advance > room) {
            at = start;
            break;
        }
        if (advance > 0) width += advance + shape->letter_gap;
    }
    text_run_free(&ruler.run);
    return at;
}

static bool is_ideograph(const uint32_t letter) {
    return (letter >= 0x3000 && letter <= 0x30FF) || (letter >= 0x3400 && letter <= 0x4DBF)
           || (letter >= 0x4E00 && letter <= 0x9FFF) || (letter >= 0xFF00 && letter <= 0xFFEF);
}

static bool never_starts(const uint32_t letter) {
    switch (letter) {
        case 0x3001:
        case 0x3002:
        case 0x3005:
        case 0x3009:
        case 0x300B:
        case 0x300D:
        case 0x300F:
        case 0x3011:
        case 0x30FB:
        case 0x30FC:
        case 0xFF01:
        case 0xFF09:
        case 0xFF0C:
        case 0xFF0E:
        case 0xFF1A:
        case 0xFF1B:
        case 0xFF1F:
            return true;
        default:
            return false;
    }
}

static bool breaks_between(const uint32_t before, const uint32_t after) {
    if (after == ' ') return false;
    switch (before) {
        case ' ':
        case ',':
        case '.':
        case ';':
        case ':':
        case '-':
            return true;
        default:
            return (is_ideograph(before) || is_ideograph(after)) && !never_starts(after) && before != 0xFF08
                   && before != 0x300C && before != 0x300E;
    }
}

static void add_line(
    text_block_t *block, const uint32_t start, const uint32_t length, const mux_px_t visible, const mux_px_t whole
) {
    if (block->count == block->room) {
        block->room = block->room ? block->room * 2 : 4;
        block->lines = realloc(block->lines, block->room * sizeof(*block->lines));
    }
    block->lines[block->count++] = (text_line_t) {start, length, visible, whole};
    block->width = MUX_MAX(block->width, whole);
}

static void break_paragraph(
    text_block_t *block, const char *text, const uint32_t from, const uint32_t end, const text_shape_t *shape,
    const mux_px_t first, const mux_px_t room
) {
    typedef struct {
        uint32_t at;
        mux_px_t width, visible;
    } mark_t;

    const mux_px_t space = shape->letter_gap;
    ruler_t ruler = ruler_for(text + from, end - from, shape);
    uint32_t start = from, before = 0;
    mux_px_t limit = first;
    mark_t now = {from, 0, 0}, stop = {from, 0, 0};

    while (now.at < end) {
        const uint32_t here = now.at;
        uint32_t next = here;
        const uint32_t letter = text_next(text, &next);
        const mux_px_t advance = ruler_next(&ruler, shape, letter, next < end ? text_peek(text + next) : 0);

        if (here > start && breaks_between(before, letter)) stop = now;
        if (limit < MUX_PX_MAX && letter != ' ' && (here > start || limit < room) && now.width + advance > limit) {
            if (stop.at <= start && limit == room) stop = now;
            add_line(block, start, stop.at - start, stop.visible, stop.visible);
            now.width -= stop.width;
            start = stop.at;
            limit = room;
        }
        if (advance > 0) now.width += advance + space;
        if (letter != ' ') now.visible = now.width - space;
        now.at = next;
        before = letter;
    }

    add_line(block, start, end - start, MUX_MAX(0, now.visible), now.width > 0 ? now.width - space : 0);
    text_run_free(&ruler.run);
}

void text_flow(text_block_t *block, const char *text, const text_shape_t *shape, mux_px_t first, const mux_px_t room) {
    block->count = 0;
    block->width = 0;
    for (uint32_t at = 0;;) {
        uint32_t end = at;
        while (text[end] && text[end] != '\n' && text[end] != '\r')
            end++;
        break_paragraph(block, text, at, end, shape, first, room);
        first = room;
        if (!text[end]) break;
        at = end + 1;
        if (text[end] == '\r' && text[at] == '\n') at++;
    }
    const mux_px_t count = (mux_px_t) block->count;
    block->height = count * shape->font->height + (count - 1) * shape->line_gap;
}

void text_break(text_block_t *block, const char *text, const text_shape_t *shape, const mux_px_t room) {
    text_flow(block, text, shape, room, room);
}

void text_block_free(text_block_t *block) {
    free(block->lines);
    memset(block, 0, sizeof(*block));
}

void mux_measure_text(
    mux_xy_t *size, const char *text, const mux_font_t *font, const mux_px_t letter_gap, const mux_px_t line_gap,
    const mux_px_t room, const mux_wrap_t wrap
) {
    *size = (mux_xy_t) {0, 0};
    if (!text || !font) return;
    const text_shape_t shape = {.font = font, .letter_gap = letter_gap, .line_gap = line_gap};
    char *ready = text_prepare(text);
    text_block_t block = {0};
    text_break(&block, ready, &shape, wrap == MUX_ONE_LINE ? MUX_PX_MAX : room);
    *size = (mux_xy_t) {block.width, block.height};
    text_block_free(&block);
    free(ready);
}

mux_px_t mux_measure_line(const char *text, const uint32_t length, const mux_font_t *font, const mux_px_t letter_gap) {
    if (!text || !font) return 0;
    const text_shape_t shape = {.font = font, .letter_gap = letter_gap};
    return text_width(text, length, &shape);
}
