#include "core.h"

#include <math.h>
#include <stdio.h>

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MULTIPLE_MASTERS_H
#include <harfbuzz/hb-ot.h>
#include <harfbuzz/hb.h>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include <stb/stb_truetype.h>
#pragma GCC diagnostic pop

#define SLOTS 512

typedef struct {
    uint32_t letter;
    int32_t glyph, advance;
    int16_t x, y;
    uint16_t w, h;
} metric_t;

typedef struct {
    uint32_t left, right;
    uint16_t advance;
} pair_t;

typedef struct {
    stbtt_fontinfo info;
    FT_Face face;
    hb_font_t *shaper;
    hb_buffer_t *buffer;
    const uint8_t *data;
    size_t size;
    unsigned int index;
    mux_px_t pixels;
    float scale;
    bool outline, kerned;
    uint8_t *canvas;
    size_t canvas_size;
    metric_t metrics[SLOTS];
    pair_t pairs[SLOTS];
} vector_font_t;

typedef struct {
    uint32_t data, first;
    uint16_t length, glyph, entries;
    uint8_t format;
} glyph_range_t;

typedef struct {
    uint8_t *file;
    size_t size;
    glyph_range_t *ranges;
    uint32_t range_count, glyph_count, locations, glyphs, kerning;
    uint16_t fixed_advance, kerning_scale;
    uint8_t wide_locations, wide_ids, fine_advance, depth, xy_bits, wh_bits, advance_bits;
    uint8_t *canvas;
    size_t canvas_size;
} bitmap_font_t;

typedef struct {
    const uint8_t *data;
    size_t bit, bits;
} bits_t;

static FT_Library library;
static uint32_t serials;

static bool is_blank(const uint32_t letter) {
    return letter < 0x20 || letter == 0xF8FF || letter == 0x200C || letter == 0x200E || letter == 0x200F;
}

bool mux_font_get_letter(const mux_font_t *font, mux_letter_t *out, const uint32_t letter, const uint32_t next) {
    memset(out, 0, sizeof(*out));
    if (is_blank(letter)) return true;

    for (const mux_font_t *source = font; source; source = source->fallback) {
        if (!source->get_letter || !source->get_letter(source, out, letter, next)) continue;
        if (!out->source) out->source = source;
        return true;
    }

    *out = (mux_letter_t) {
        .width = (uint16_t) (font->height / 2),
        .advance = (uint16_t) (font->height / 2 + 2),
        .height = (uint16_t) font->height,
        .missing = true,
    };
    return false;
}

uint16_t mux_font_get_letter_width(const mux_font_t *font, const uint32_t letter, const uint32_t next) {
    mux_letter_t glyph;
    mux_font_get_letter(font, &glyph, letter, next);
    return glyph.advance;
}

static uint8_t *canvas_for(uint8_t **canvas, size_t *size, const size_t need) {
    if (need > *size) {
        free(*canvas);
        *canvas = malloc(need);
        *size = need;
    }
    return *canvas;
}

static uint32_t slot_of(const uint32_t a, const uint32_t b) {
    return ((a * 31u) ^ b) * 2654435761u >> 23;
}

static int glyph_index(const vector_font_t *vector, const uint32_t letter) {
    if (letter >= GLYPH_ID) return (int) (letter - GLYPH_ID);
    if (vector->face) return (int) FT_Get_Char_Index(vector->face, letter);
    return stbtt_FindGlyphIndex(&vector->info, (int) letter);
}

static bool face_load(const vector_font_t *vector, const int glyph, const FT_Int32 flags) {
    return FT_Load_Glyph(vector->face, (FT_UInt) glyph, flags | FT_LOAD_TARGET_NORMAL) == 0;
}

static bool measure_letter(const vector_font_t *vector, metric_t *metric, const uint32_t letter) {
    *metric = (metric_t) {.letter = letter, .glyph = glyph_index(vector, letter)};
    if (metric->glyph <= 0) return false;

    if (vector->face) {
        if (!face_load(vector, metric->glyph, FT_LOAD_DEFAULT)) {
            metric->glyph = 0;
            return false;
        }
        const FT_Glyph_Metrics *box = &vector->face->glyph->metrics;
        metric->advance = (int32_t) vector->face->glyph->advance.x;
        metric->w = (uint16_t) ((box->width + 63) >> 6);
        metric->h = (uint16_t) ((box->height + 63) >> 6);
        metric->x = (int16_t) (box->horiBearingX >> 6);
        metric->y = (int16_t) (((box->horiBearingY + 63) >> 6) - metric->h);
        return true;
    }

    int x1, y1, x2, y2, advance, bearing;
    stbtt_GetGlyphBitmapBox(&vector->info, metric->glyph, vector->scale, vector->scale, &x1, &y1, &x2, &y2);
    stbtt_GetGlyphHMetrics(&vector->info, metric->glyph, &advance, &bearing);
    metric->advance = advance;
    metric->w = (uint16_t) (x2 - x1);
    metric->h = (uint16_t) (y2 - y1);
    metric->x = (int16_t) x1;
    metric->y = (int16_t) (1 - y2);
    return true;
}

static const metric_t *metric_of(vector_font_t *vector, const uint32_t letter) {
    metric_t *metric = &vector->metrics[slot_of(letter, 0)];
    if (metric->letter != letter) measure_letter(vector, metric, letter);
    return metric->glyph > 0 ? metric : NULL;
}

static uint16_t rounded_advance(const vector_font_t *vector, const int32_t units) {
    if (vector->face) return (uint16_t) MUX_MAX(0, (units + 32) >> 6);
    return (uint16_t) MUX_MAX(0.0f, floorf((float) units * vector->scale + 0.5f));
}

static uint16_t kerned_advance(vector_font_t *vector, const metric_t *left, const uint32_t next) {
    pair_t *pair = &vector->pairs[slot_of(left->letter, next)];
    if (pair->left == left->letter && pair->right == next) return pair->advance;

    const int right = glyph_index(vector, next);
    int32_t kerning = 0;
    if (right > 0 && vector->face) {
        FT_Vector by = {0, 0};
        FT_Get_Kerning(vector->face, (FT_UInt) left->glyph, (FT_UInt) right, FT_KERNING_DEFAULT, &by);
        kerning = (int32_t) by.x;
    } else if (right > 0)
        kerning = stbtt_GetGlyphKernAdvance(&vector->info, left->glyph, right);

    *pair = (pair_t) {left->letter, next, rounded_advance(vector, left->advance + kerning)};
    return pair->advance;
}

static bool vector_glyph(const mux_font_t *font, mux_letter_t *out, const uint32_t letter, const uint32_t next) {
    vector_font_t *vector = font->face;
    const metric_t *metric = metric_of(vector, letter);
    if (!metric) return false;

    out->advance = vector->kerned && next && letter < GLYPH_ID ? kerned_advance(vector, metric, next)
                                                               : rounded_advance(vector, metric->advance);
    out->width = metric->w;
    out->height = metric->h;
    out->offset_x = metric->x;
    out->offset_y = metric->y;
    return true;
}

static uint8_t face_pixel(const FT_Bitmap *bitmap, const uint8_t *row, const unsigned int x) {
    switch (bitmap->pixel_mode) {
        case FT_PIXEL_MODE_MONO:
            return row[x >> 3] & (0x80u >> (x & 7)) ? 255 : 0;
        case FT_PIXEL_MODE_GRAY2:
            return (uint8_t) ((row[x >> 2] >> (6 - 2 * (x & 3)) & 3) * 85);
        case FT_PIXEL_MODE_GRAY4:
            return (uint8_t) ((row[x >> 1] >> (4 - 4 * (x & 1)) & 15) * 17);
        case FT_PIXEL_MODE_BGRA:
            return row[x * 4 + 3];
        default:
            return bitmap->num_grays > 1 && bitmap->num_grays < 256 ? (uint8_t) (row[x] * 255 / (bitmap->num_grays - 1))
                                                                    : row[x];
    }
}

static const uint8_t *vector_bitmap(const mux_font_t *font, const uint32_t letter) {
    vector_font_t *vector = font->face;
    const metric_t *metric = metric_of(vector, letter);
    if (!metric || !metric->w || !metric->h) return NULL;

    const int w = metric->w, h = metric->h;
    uint8_t *out = canvas_for(&vector->canvas, &vector->canvas_size, (size_t) w * (size_t) h);
    memset(out, 0, (size_t) w * (size_t) h);
    if (!vector->face) {
        stbtt_MakeGlyphBitmap(&vector->info, out, w, h, w, vector->scale, vector->scale, metric->glyph);
        return out;
    }

    if (!face_load(vector, metric->glyph, FT_LOAD_RENDER)) return NULL;
    const FT_Bitmap *bitmap = &vector->face->glyph->bitmap;
    const unsigned int columns = MUX_MIN(bitmap->width, (unsigned int) w);
    const unsigned int rows = MUX_MIN(bitmap->rows, (unsigned int) h);
    const uint8_t *top =
        bitmap->pitch < 0 ? bitmap->buffer - (ptrdiff_t) bitmap->pitch * (bitmap->rows - 1) : bitmap->buffer;
    for (unsigned int y = 0; y < rows; y++)
        for (unsigned int x = 0; x < columns; x++)
            out[y * (unsigned int) w + x] = face_pixel(bitmap, top + (ptrdiff_t) y * bitmap->pitch, x);
    return out;
}

static bool face_size(const vector_font_t *vector) {
    const FT_Face face = vector->face;
    if (!face->num_fixed_sizes) return FT_Set_Pixel_Sizes(face, 0, (FT_UInt) vector->pixels) == 0;

    int nearest = 0;
    long distance = 0x7FFFFFFF;
    for (int i = 0; i < face->num_fixed_sizes; i++) {
        const long off = labs(face->available_sizes[i].y_ppem - (long) vector->pixels * 64);
        if (off >= distance) continue;
        distance = off;
        nearest = i;
    }
    return FT_Select_Size(face, nearest) == 0;
}

static bool open_face(vector_font_t *vector) {
    if (vector->face) return true;
    if (!library && FT_Init_FreeType(&library)) return false;
    if (FT_New_Memory_Face(library, vector->data, (FT_Long) vector->size, (FT_Long) vector->index, &vector->face))
        return false;
    if (!vector->face->charmap && vector->face->num_charmaps) FT_Set_Charmap(vector->face, vector->face->charmaps[0]);
    if (face_size(vector)) return true;
    FT_Done_Face(vector->face);
    vector->face = NULL;
    return false;
}

static void fit(mux_font_t *font) {
    vector_font_t *vector = font->face;
    memset(vector->metrics, 0, sizeof(vector->metrics));
    memset(vector->pairs, 0, sizeof(vector->pairs));
    font->serial = ++serials;

    if (vector->face) {
        const FT_Size_Metrics *size = &vector->face->size->metrics;
        font->height = (mux_px_t) ((size->height + 32) >> 6);
        if (font->height <= 0) font->height = (mux_px_t) ((size->ascender - size->descender + 32) >> 6);
        font->baseline = font->height - (mux_px_t) ((size->ascender + 32) >> 6);
        vector->kerned = FT_HAS_KERNING(vector->face);
    } else {
        int above, below, gap;
        stbtt_GetFontVMetrics(&vector->info, &above, &below, &gap);
        vector->scale = stbtt_ScaleForMappingEmToPixels(&vector->info, (float) vector->pixels);
        font->height = (mux_px_t) (vector->scale * (float) (above - below + gap));
        font->baseline = (mux_px_t) (vector->scale * (float) (gap - below));
        vector->kerned = vector->info.kern || vector->info.gpos;
    }
    font->baseline = MUX_LIMIT(font->baseline, 0, font->height);

    if (!vector->shaper) return;
    const int units = (int) hb_face_get_upem(hb_font_get_face(vector->shaper));
    int x, y;
    if (vector->face) {
        x = (int) FT_MulFix(units, vector->face->size->metrics.x_scale);
        y = (int) FT_MulFix(units, vector->face->size->metrics.y_scale);
    } else
        x = y = (int) lround((double) vector->scale * units * 64.0);
    hb_font_set_scale(vector->shaper, x, y);
    hb_font_set_ppem(vector->shaper, (unsigned int) vector->pixels, (unsigned int) vector->pixels);
}

static void close_shaper(vector_font_t *vector) {
    if (vector->shaper) hb_font_destroy(vector->shaper);
    if (vector->buffer) hb_buffer_destroy(vector->buffer);
    vector->shaper = NULL;
    vector->buffer = NULL;
}

static void open_shaper(vector_font_t *vector) {
    hb_blob_t *blob =
        hb_blob_create((const char *) vector->data, (unsigned int) vector->size, HB_MEMORY_MODE_READONLY, NULL, NULL);
    hb_face_t *face = hb_face_create(blob, vector->index);
    if (hb_face_get_glyph_count(face)) {
        vector->shaper = hb_font_create(face);
        vector->buffer = hb_buffer_create();
        hb_ot_font_set_funcs(vector->shaper);
    }
    hb_face_destroy(face);
    hb_blob_destroy(blob);
}

bool font_shapes(const mux_font_t *font) {
    return font->get_letter == vector_glyph && ((const vector_font_t *) font->face)->shaper;
}

bool font_shape_run(const mux_font_t *font, const char *text, const uint32_t length, text_run_t *run) {
    if (!font_shapes(font)) return false;
    const vector_font_t *vector = font->face;
    hb_buffer_t *buffer = vector->buffer;
    hb_buffer_reset(buffer);
    hb_buffer_set_cluster_level(buffer, HB_BUFFER_CLUSTER_LEVEL_MONOTONE_CHARACTERS);
    hb_buffer_add_utf8(buffer, text, (int) length, 0, (int) length);
    hb_buffer_guess_segment_properties(buffer);
    if (hb_buffer_get_direction(buffer) != HB_DIRECTION_LTR) return false;
    hb_shape(vector->shaper, buffer, NULL, 0);

    unsigned int count;
    const hb_glyph_info_t *info = hb_buffer_get_glyph_infos(buffer, &count);
    const hb_glyph_position_t *place = hb_buffer_get_glyph_positions(buffer, NULL);
    if (!count) return false;

    text_glyph_t *glyphs = text_run_room(run, count);
    uint32_t at = 0;
    for (unsigned int i = 0; i < count; i++) {
        const uint32_t byte = at;
        text_next(text, &at);
        if (!info[i].codepoint || info[i].cluster != byte || place[i].x_advance < 0 || place[i].y_advance
            || place[i].x_offset || place[i].y_offset) {
            run->count = 0;
            return false;
        }
        glyphs[i] =
            (text_glyph_t) {font, GLYPH_ID + info[i].codepoint, byte, 0, (mux_px_t) ((place[i].x_advance + 32) / 64)};
    }
    if (at < length) run->count = 0;
    return at >= length;
}

static bool shaping_matters(const mux_font_t *font) {
    static const char sample[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    text_run_t run = {0};
    bool matters = false;
    if (font_shape_run(font, sample, sizeof(sample) - 1, &run))
        for (uint32_t i = 0; i < run.count && !matters; i++)
            matters = run.glyphs[i].letter - GLYPH_ID != (uint32_t) glyph_index(font->face, (uint8_t) sample[i]);
    text_run_free(&run);
    return matters;
}

static void close_vector(mux_font_t *font) {
    vector_font_t *vector = font->face;
    close_shaper(vector);
    if (vector->face) FT_Done_Face(vector->face);
    free(vector->canvas);
    free(vector);
}

mux_font_t *mux_font_open_data(const void *data, const size_t size, const mux_px_t pixels, const unsigned int face) {
    if (!data || !size || pixels <= 0) return NULL;
    vector_font_t *vector = calloc(1, sizeof(*vector));
    *vector = (vector_font_t) {.data = data, .size = size, .pixels = pixels, .index = face};

    const int start = stbtt_GetFontOffsetForIndex(data, (int) face);
    vector->outline = start >= 0 && stbtt_InitFont(&vector->info, data, start);
    if (!vector->outline && !open_face(vector)) {
        free(vector);
        return NULL;
    }

    mux_font_t *font = calloc(1, sizeof(*font));
    *font =
        (mux_font_t) {.get_letter = vector_glyph, .get_pixels = vector_bitmap, .release = close_vector, .face = vector};
    open_shaper(vector);
    fit(font);
    if (vector->shaper && !shaping_matters(font)) close_shaper(vector);
    return font;
}

bool mux_font_set_axes(mux_font_t *font, const mux_font_axis_t *axes, const uint32_t count) {
    if (!font || font->get_letter != vector_glyph || !count) return false;
    vector_font_t *vector = font->face;
    FT_MM_Var *info = NULL;
    if (!open_face(vector) || !FT_HAS_MULTIPLE_MASTERS(vector->face) || FT_Get_MM_Var(vector->face, &info))
        return false;

    FT_Fixed *places = malloc(info->num_axis * sizeof(*places));
    hb_variation_t *wanted = malloc(count * sizeof(*wanted));
    for (FT_UInt i = 0; i < info->num_axis; i++)
        places[i] = info->axis[i].def;
    for (uint32_t i = 0; i < count; i++) {
        wanted[i] = (hb_variation_t) {axes[i].tag, axes[i].value};
        for (FT_UInt k = 0; k < info->num_axis; k++) {
            if (info->axis[k].tag != axes[i].tag) continue;
            const float low = (float) info->axis[k].minimum / 65536.0f, high = (float) info->axis[k].maximum / 65536.0f;
            wanted[i].value = MUX_LIMIT(axes[i].value, low, high);
            places[k] = (FT_Fixed) (wanted[i].value * 65536.0f);
            break;
        }
    }

    const bool applied = FT_Set_Var_Design_Coordinates(vector->face, info->num_axis, places) == 0;
    if (applied) {
        if (vector->shaper) hb_font_set_variations(vector->shaper, wanted, count);
        paint_forget_font(font);
        fit(font);
    }
    free(places);
    free(wanted);
    FT_Done_MM_Var(library, info);
    return applied;
}

static uint16_t get16(const uint8_t *data) {
    return (uint16_t) (data[0] | data[1] << 8);
}

static uint32_t get32(const uint8_t *data) {
    return get16(data) | (uint32_t) get16(data + 2) << 16;
}

static uint32_t take(bits_t *bits, const uint32_t count) {
    uint32_t value = 0;
    for (uint32_t i = 0; i < count; i++, bits->bit++) {
        const bool on = bits->bit < bits->bits && bits->data[bits->bit >> 3] & (0x80u >> (bits->bit & 7));
        value = value << 1 | on;
    }
    return value;
}

static int32_t take_signed(bits_t *bits, const uint32_t count) {
    const uint32_t value = take(bits, count);
    return count && value & (1u << (count - 1)) ? (int32_t) (value - (1u << count)) : (int32_t) value;
}

static uint32_t bitmap_index(const bitmap_font_t *bitmap, const uint32_t letter) {
    for (uint32_t i = 0; i < bitmap->range_count; i++) {
        const glyph_range_t *range = &bitmap->ranges[i];
        const uint32_t at = letter - range->first;
        if (letter < range->first || at >= range->length) continue;
        const uint8_t *data = bitmap->file + range->data;
        if (range->format == 2) return range->glyph + at;
        if (range->format == 0) {
            const uint32_t offset = at < range->entries ? data[at] : 0;
            return offset || !at ? range->glyph + offset : 0;
        }

        uint32_t low = 0, high = range->entries;
        while (low < high) {
            const uint32_t middle = (low + high) / 2, found = get16(data + middle * 2);
            if (found < at)
                low = middle + 1;
            else
                high = middle;
        }
        if (low >= range->entries || get16(data + low * 2) != at) return 0;
        return range->glyph + (range->format == 3 ? low : get16(data + range->entries * 2 + low * 2));
    }
    return 0;
}

static int32_t bitmap_kerning(const bitmap_font_t *bitmap, const uint32_t left, const uint32_t right) {
    if (!bitmap->kerning || !left || !right) return 0;
    const uint8_t *table = bitmap->file + bitmap->kerning, *data = table + 4;
    if (table[0] == 3) {
        const uint32_t mapped = get16(data), columns = data[3];
        if (left >= mapped || right >= mapped) return 0;
        const uint32_t row = data[4 + left], column = data[4 + mapped + right];
        if (!row || !column) return 0;
        return (int8_t) data[4 + mapped * 2 + (row - 1) * columns + column - 1];
    }

    const uint32_t count = get32(data), width = bitmap->wide_ids ? 2 : 1;
    const uint8_t *pairs = data + 4;
    uint32_t low = 0, high = count;
    while (low < high) {
        const uint32_t middle = (low + high) / 2;
        const uint8_t *pair = pairs + middle * width * 2;
        const uint32_t a = width == 2 ? get16(pair) : pair[0], b = width == 2 ? get16(pair + 2) : pair[1];
        if (a == left && b == right) return (int8_t) pairs[count * width * 2 + middle];
        if (a < left || (a == left && b < right))
            low = middle + 1;
        else
            high = middle;
    }
    return 0;
}

static bits_t glyph_bits(const bitmap_font_t *bitmap, const uint32_t glyph) {
    const uint8_t *places = bitmap->file + bitmap->locations;
    const uint32_t at = bitmap->wide_locations ? get32(places + glyph * 4) : get16(places + glyph * 2);
    return (bits_t) {bitmap->file, ((size_t) bitmap->glyphs + at) * 8, bitmap->size * 8};
}

static uint32_t read_glyph(const bitmap_font_t *bitmap, bits_t *bits, mux_letter_t *out) {
    uint32_t advance = bitmap->advance_bits ? take(bits, bitmap->advance_bits) : bitmap->fixed_advance;
    if (!bitmap->fine_advance) advance *= 16;
    out->offset_x = (int16_t) take_signed(bits, bitmap->xy_bits);
    out->offset_y = (int16_t) take_signed(bits, bitmap->xy_bits);
    out->width = (uint16_t) take(bits, bitmap->wh_bits);
    out->height = (uint16_t) take(bits, bitmap->wh_bits);
    return advance;
}

static bool bitmap_glyph(const mux_font_t *font, mux_letter_t *out, const uint32_t letter, const uint32_t next) {
    const bitmap_font_t *bitmap = font->face;
    const bool tab = letter == '\t';
    const uint32_t glyph = bitmap_index(bitmap, tab ? ' ' : letter);
    if (!glyph || glyph >= bitmap->glyph_count) return false;

    bits_t bits = glyph_bits(bitmap, glyph);
    const int32_t advance = (int32_t) read_glyph(bitmap, &bits, out) * (tab ? 2 : 1);
    const int32_t kerning = next ? bitmap_kerning(bitmap, glyph, bitmap_index(bitmap, next)) : 0;
    out->advance = (uint16_t) MUX_MAX(0, (advance + (kerning * bitmap->kerning_scale >> 4) + 8) >> 4);
    return true;
}

static const uint8_t *bitmap_pixels(const mux_font_t *font, const uint32_t letter) {
    bitmap_font_t *bitmap = font->face;
    const uint32_t glyph = bitmap_index(bitmap, letter);
    if (!glyph || glyph >= bitmap->glyph_count) return NULL;

    mux_letter_t box;
    bits_t bits = glyph_bits(bitmap, glyph);
    read_glyph(bitmap, &bits, &box);
    const size_t count = (size_t) box.width * box.height;
    if (!count) return NULL;
    uint8_t *out = canvas_for(&bitmap->canvas, &bitmap->canvas_size, count);
    const uint32_t most = (1u << bitmap->depth) - 1;
    for (size_t i = 0; i < count; i++)
        out[i] = (uint8_t) (take(&bits, bitmap->depth) * 255 / most);
    return out;
}

static void close_bitmap(mux_font_t *font) {
    bitmap_font_t *bitmap = font->face;
    free(bitmap->canvas);
    free(bitmap->ranges);
    free(bitmap->file);
    free(bitmap);
}

static uint8_t *read_file(const char *path, size_t *size) {
    FILE *file = fopen(path, "rb");
    if (!file) return NULL;
    fseek(file, 0, SEEK_END);
    const long length = ftell(file);
    rewind(file);
    uint8_t *data = length > 0 ? malloc((size_t) length) : NULL;
    if (data && fread(data, 1, (size_t) length, file) != (size_t) length) {
        free(data);
        data = NULL;
    }
    fclose(file);
    *size = (size_t) length;
    return data;
}

static uint32_t find_table(const bitmap_font_t *bitmap, const char *name, uint32_t *length) {
    for (size_t at = 0; at + 8 <= bitmap->size;) {
        const uint32_t size = get32(bitmap->file + at);
        if (size < 8 || size > bitmap->size - at) return 0;
        if (memcmp(bitmap->file + at + 4, name, 4) == 0) {
            *length = size;
            return (uint32_t) at + 8;
        }
        at += size;
    }
    return 0;
}

static bool read_ranges(bitmap_font_t *bitmap, const uint32_t table, const uint32_t length) {
    const uint8_t *data = bitmap->file + table;
    bitmap->range_count = get32(data);
    if (bitmap->range_count > (length - 12) / 16) return false;
    bitmap->ranges = calloc(bitmap->range_count + 1, sizeof(*bitmap->ranges));
    for (uint32_t i = 0; i < bitmap->range_count; i++) {
        const uint8_t *entry = data + 4 + i * 16;
        glyph_range_t *range = &bitmap->ranges[i];
        *range = (glyph_range_t) {table - 8 + get32(entry), get32(entry + 4),  get16(entry + 8),
                                  get16(entry + 10),        get16(entry + 12), entry[14]};
        const uint32_t width = range->format == 0 ? 1 : range->format == 1 ? 4 : range->format == 3 ? 2 : 0;
        if ((size_t) range->data + (size_t) range->entries * width > bitmap->size) return false;
    }
    return true;
}

mux_font_t *mux_font_open_file(const char *path) {
    bitmap_font_t *bitmap = calloc(1, sizeof(*bitmap));
    mux_font_t *font = calloc(1, sizeof(*font));
    *font =
        (mux_font_t) {.get_letter = bitmap_glyph, .get_pixels = bitmap_pixels, .release = close_bitmap, .face = bitmap};

    bitmap->file = read_file(path, &bitmap->size);
    uint32_t head_size = 0, map_size = 0, place_size = 0, size = 0;
    const uint32_t head = bitmap->file ? find_table(bitmap, "head", &head_size) : 0;
    const uint32_t map = head ? find_table(bitmap, "cmap", &map_size) : 0;
    const uint32_t places = map ? find_table(bitmap, "loca", &place_size) : 0;
    bitmap->glyphs = places ? find_table(bitmap, "glyf", &size) : 0;
    if (!bitmap->glyphs || head_size < 48 || map_size < 12 || place_size < 12 || !read_ranges(bitmap, map, map_size)) {
        mux_font_close(font);
        return NULL;
    }

    const uint8_t *info = bitmap->file + head;
    const int32_t above = get16(info + 8), below = (int16_t) get16(info + 10);
    bitmap->fixed_advance = get16(info + 22);
    bitmap->kerning_scale = get16(info + 24);
    bitmap->wide_locations = info[26];
    bitmap->wide_ids = info[27];
    bitmap->fine_advance = info[28];
    bitmap->depth = info[29];
    bitmap->xy_bits = info[30];
    bitmap->wh_bits = info[31];
    bitmap->advance_bits = info[32];
    bitmap->glyphs -= 8;
    bitmap->glyph_count = get32(bitmap->file + places);
    bitmap->locations = places + 4;
    bitmap->kerning = find_table(bitmap, "kern", &size);
    font->height = above - below;
    font->baseline = -below;
    font->underline_position = (int16_t) get16(info + 36);
    font->underline_thickness = get16(info + 38);
    font->serial = ++serials;

    if (info[33] || !bitmap->depth || bitmap->depth > 8
        || bitmap->glyph_count > (place_size - 12) / (bitmap->wide_locations ? 4 : 2)) {
        mux_font_close(font);
        return NULL;
    }
    return font;
}

void mux_font_close(mux_font_t *font) {
    if (!font) return;
    paint_forget_font(font);
    if (font->release) font->release(font);
    free(font);
}
