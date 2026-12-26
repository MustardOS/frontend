#include <stdio.h>
#include <string.h>
#include <common/compat/sdl.h>
#include <common/compat/sdl_image.h>
#include <mux/mux.h>
#include <common/display/image.h>

static const uint8_t png_sig[8] = {0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a};

static bool dims_png(const uint8_t *d, const uint32_t n, mux_px_t *w, mux_px_t *h) {
    if (n < 24 || memcmp(d, png_sig, 8) != 0) return false;

    *w = (mux_px_t) ((uint32_t) d[16] << 24 | (uint32_t) d[17] << 16 | (uint32_t) d[18] << 8 | d[19]);
    *h = (mux_px_t) ((uint32_t) d[20] << 24 | (uint32_t) d[21] << 16 | (uint32_t) d[22] << 8 | d[23]);

    return *w && *h;
}

static bool dims_gif(const uint8_t *d, const uint32_t n, mux_px_t *w, mux_px_t *h) {
    if (n < 10 || memcmp(d, "GIF8", 4) != 0) return false;

    *w = (uint16_t) d[6] | (uint16_t) d[7] << 8;
    *h = (uint16_t) d[8] | (uint16_t) d[9] << 8;

    return *w && *h;
}

static bool dims_bmp(const uint8_t *d, const uint32_t n, mux_px_t *w, mux_px_t *h) {
    if (n < 26 || d[0] != 'B' || d[1] != 'M') return false;

    const int32_t bw =
        (int32_t) ((uint32_t) d[18] | (uint32_t) d[19] << 8 | (uint32_t) d[20] << 16 | (uint32_t) d[21] << 24);
    const int32_t bh =
        (int32_t) ((uint32_t) d[22] | (uint32_t) d[23] << 8 | (uint32_t) d[24] << 16 | (uint32_t) d[25] << 24);

    if (bw <= 0 || bh == 0) return false;

    *w = (mux_px_t) bw;
    *h = bh < 0 ? -bh : bh;

    return true;
}

static bool dims_webp(const uint8_t *d, const uint32_t n, mux_px_t *w, mux_px_t *h) {
    if (n < 30 || memcmp(d, "RIFF", 4) != 0 || memcmp(d + 8, "WEBP", 4) != 0) return false;

    const uint8_t *type = d + 12;
    if (memcmp(type, "VP8X", 4) == 0) {
        *w = (mux_px_t) ((uint32_t) d[24] | (uint32_t) d[25] << 8 | (uint32_t) d[26] << 16) + 1;
        *h = (mux_px_t) ((uint32_t) d[27] | (uint32_t) d[28] << 8 | (uint32_t) d[29] << 16) + 1;

        return true;
    }

    if (memcmp(type, "VP8L", 4) == 0 && d[20] == 0x2F) {
        const uint32_t b = (uint32_t) d[21] | (uint32_t) d[22] << 8 | (uint32_t) d[23] << 16 | (uint32_t) d[24] << 24;

        *w = (mux_px_t) (b & 0x3FFF) + 1;
        *h = (mux_px_t) (b >> 14 & 0x3FFF) + 1;

        return true;
    }

    if (memcmp(type, "VP8 ", 4) == 0 && (d[20] & 0x01) == 0 && d[23] == 0x9D && d[24] == 0x01 && d[25] == 0x2A) {
        *w = ((uint16_t) d[26] | (uint16_t) d[27] << 8) & 0x3FFF;
        *h = ((uint16_t) d[28] | (uint16_t) d[29] << 8) & 0x3FFF;

        return *w && *h;
    }

    return false;
}

static bool dims_pcx(const uint8_t *d, const uint32_t n, mux_px_t *w, mux_px_t *h) {
    if (n < 12 || d[0] != 0x0A || d[1] > 5) return false;

    const uint16_t xmin = (uint16_t) d[4] | (uint16_t) d[5] << 8;
    const uint16_t ymin = (uint16_t) d[6] | (uint16_t) d[7] << 8;

    const uint16_t xmax = (uint16_t) d[8] | (uint16_t) d[9] << 8;
    const uint16_t ymax = (uint16_t) d[10] | (uint16_t) d[11] << 8;

    if (xmax < xmin || ymax < ymin) return false;

    *w = xmax - xmin + 1;
    *h = ymax - ymin + 1;

    return *w && *h;
}

static bool dims_qoi(const uint8_t *d, const uint32_t n, mux_px_t *w, mux_px_t *h) {
    if (n < 12 || memcmp(d, "qoif", 4) != 0) return false;

    *w = (mux_px_t) ((uint32_t) d[4] << 24 | (uint32_t) d[5] << 16 | (uint32_t) d[6] << 8 | d[7]);
    *h = (mux_px_t) ((uint32_t) d[8] << 24 | (uint32_t) d[9] << 16 | (uint32_t) d[10] << 8 | d[11]);

    return *w && *h;
}

static bool dims_tga(const uint8_t *d, const uint32_t n, mux_px_t *w, mux_px_t *h) {
    if (n < 16 || d[1] > 1) return false;

    const uint8_t t = d[2];
    if (!((t >= 1 && t <= 3) || (t >= 9 && t <= 11))) return false;

    *w = (uint16_t) d[12] | (uint16_t) d[13] << 8;
    *h = (uint16_t) d[14] | (uint16_t) d[15] << 8;

    return *w && *h;
}

static bool dims_jpeg(const uint8_t *d, const uint32_t n, mux_px_t *w, mux_px_t *h) {
    if (n < 4 || d[0] != 0xFF || d[1] != 0xD8) return false;
    uint32_t pos = 2;

    while (pos + 3 < n) {
        if (d[pos] != 0xFF) return false;

        pos++;
        while (pos < n && d[pos] == 0xFF)
            pos++;

        if (pos >= n) return false;
        const uint8_t marker = d[pos++];

        if (marker == 0xD9) return false;
        if (marker == 0xD8 || (marker >= 0xD0 && marker <= 0xD7) || marker == 0x01) continue;
        if (pos + 2 > n) return false;

        const uint16_t seg = (uint16_t) ((uint16_t) d[pos] << 8 | d[pos + 1]);
        if (seg < 2) return false;

        pos += 2;
        if ((marker >= 0xC0 && marker <= 0xC3) || (marker >= 0xC5 && marker <= 0xC7)
            || (marker >= 0xC9 && marker <= 0xCB) || (marker >= 0xCD && marker <= 0xCF)) {
            if (pos + 4 >= n) return false;

            *h = (mux_px_t) d[pos + 1] << 8 | d[pos + 2];
            *w = (mux_px_t) d[pos + 3] << 8 | d[pos + 4];

            return *w && *h;
        }

        if (pos + (uint32_t) (seg - 2) > n) return false;
        pos += (uint32_t) (seg - 2);
    }

    return false;
}

typedef bool (*dims_fn_t)(const uint8_t *, uint32_t, mux_px_t *, mux_px_t *);

static const char *path_ext(const char *path) {
    const char *dot = strrchr(path, '.');
    return dot && !strchr(dot, '/') ? dot + 1 : "";
}

static int ext_to_dims(const char *ext, dims_fn_t *fn, uint32_t *hdr_len) {
    static const struct {
        const char *ext;
        dims_fn_t fn;
        uint32_t hdr_len;
    } table[] = {
        {"png", dims_png, 24},   {"gif", dims_gif, 10},    {"bmp", dims_bmp, 26},
        {"webp", dims_webp, 30}, {"jpg", dims_jpeg, 8192}, {"jpeg", dims_jpeg, 8192},
        {"pcx", dims_pcx, 12},   {"qoi", dims_qoi, 12},    {"tga", dims_tga, 16},
    };

    for (int i = 0; i < (int) (sizeof(table) / sizeof(table[0])); i++) {
        if (strcmp(ext, table[i].ext) == 0) {
            *fn = table[i].fn;
            *hdr_len = table[i].hdr_len;
            return 1;
        }
    }
    return 0;
}

static int supports_magic(const uint8_t *d, const uint32_t n) {
    if (n >= 8 && memcmp(d, png_sig, 8) == 0) return 1;

    if (n >= 4 && memcmp(d, "GIF8", 4) == 0) return 1;

    if (n >= 2 && d[0] == 'B' && d[1] == 'M') return 1;

    if (n >= 2 && d[0] == 0xFF && d[1] == 0xD8) return 1;

    if (n >= 12 && memcmp(d, "RIFF", 4) == 0 && memcmp(d + 8, "WEBP", 4) == 0) return 1;

    if (n >= 3 && d[0] == 0x0A && d[1] <= 5 && d[2] <= 1) return 1;

    if (n >= 4 && memcmp(d, "qoif", 4) == 0) return 1;

    return 0;
}

static bool dims_for_file(const char *path, mux_px_t *w, mux_px_t *h) {
    dims_fn_t fn;
    uint32_t hdr_len;
    if (!ext_to_dims(path_ext(path), &fn, &hdr_len)) return false;

    FILE *file = fopen(path, "rb");
    if (!file) return false;

    uint8_t buf[8192];
    const size_t got = fread(buf, 1, hdr_len, file);
    fclose(file);

    return fn(buf, (uint32_t) got, w, h);
}

static bool dims_for_data(const uint8_t *d, const uint32_t n, mux_px_t *w, mux_px_t *h) {
    if (n >= 8 && memcmp(d, png_sig, 8) == 0) return dims_png(d, n, w, h);

    if (n >= 4 && memcmp(d, "GIF8", 4) == 0) return dims_gif(d, n, w, h);

    if (n >= 2 && d[0] == 'B' && d[1] == 'M') return dims_bmp(d, n, w, h);

    if (n >= 2 && d[0] == 0xFF && d[1] == 0xD8) return dims_jpeg(d, n, w, h);

    if (n >= 12 && memcmp(d, "RIFF", 4) == 0 && memcmp(d + 8, "WEBP", 4) == 0) return dims_webp(d, n, w, h);

    if (n >= 3 && d[0] == 0x0A && d[1] <= 5) return dims_pcx(d, n, w, h);

    if (n >= 4 && memcmp(d, "qoif", 4) == 0) return dims_qoi(d, n, w, h);

    return false;
}

static uint8_t *surface_to_mux_pixels(SDL_Surface *src) {
    SDL_Surface *bgra = SDL_ConvertSurface(src, SDL_PIXELFORMAT_BGRA32);
    SDL_DestroySurface(src);
    if (!bgra) return NULL;

    const uint32_t row = (uint32_t) bgra->w * 4;
    const uint32_t total = row * (uint32_t) bgra->h;
    uint8_t *pixels = malloc(total);

    if (pixels) {
        if (bgra->pitch == (int) row) {
            memcpy(pixels, bgra->pixels, total);
        } else {
            for (int y = 0; y < bgra->h; y++)
                memcpy(pixels + (uint32_t) y * row, (uint8_t *) bgra->pixels + y * bgra->pitch, row);
        }
    }

    SDL_DestroySurface(bgra);
    return pixels;
}

static bool image_probe(const void *source, mux_image_info_t *info) {
    mux_px_t width = 0, height = 0;
    const mux_bitmap_t *bitmap = source;
    const bool found = mux_source_of(source) == MUX_SOURCE_FILE
                           ? dims_for_file(source, &width, &height)
                           : dims_for_data(bitmap->data, bitmap->size, &width, &height);
    if (found) *info = (mux_image_info_t) {MUX_PIXELS_ALPHA, (uint32_t) width, (uint32_t) height};
    return found;
}

static SDL_Surface *surface_from_file(const char *path) {
    dims_fn_t fn;
    uint32_t hdr_len;
    if (!ext_to_dims(path_ext(path), &fn, &hdr_len)) return NULL;

    FILE *file = fopen(path, "rb");
    if (!file) return NULL;

    fseek(file, 0, SEEK_END);
    const long size = ftell(file);
    rewind(file);

    void *buf = size > 0 ? SDL_malloc((size_t) size) : NULL;
    const size_t got = buf ? fread(buf, 1, (size_t) size, file) : 0;
    fclose(file);

    SDL_IOStream *stream = buf && got == (size_t) size ? SDL_IOFromMem(buf, (int) size) : NULL;
    SDL_Surface *surface = stream ? IMG_Load_IO(stream, 1) : NULL;
    SDL_free(buf);
    return surface;
}

static SDL_Surface *surface_from_memory(const mux_bitmap_t *bitmap) {
    if (!supports_magic(bitmap->data, bitmap->size)) return NULL;
    SDL_IOStream *stream = SDL_IOFromConstMem(bitmap->data, (int) bitmap->size);
    return stream ? IMG_Load_IO(stream, 1) : NULL;
}

static bool image_open(mux_loading_t *loading) {
    SDL_Surface *surface =
        loading->from == MUX_SOURCE_FILE ? surface_from_file(loading->source) : surface_from_memory(loading->source);
    if (surface) loading->pixels = surface_to_mux_pixels(surface);
    return loading->pixels;
}

static void image_close(mux_loading_t *loading) {
    free((void *) loading->pixels);
}

void img_init(void) {
    mux_loader_add(image_probe, image_open, image_close);
}
