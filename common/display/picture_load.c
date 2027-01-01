#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <png.h>
#include <jpeglib.h>
#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif
#include <common/compat/sdl_image.h>
#include <common/display/picture_load.h>

#define PICTURE_MAX_SIDE   8192
#define PICTURE_MAX_PIXELS (16 * 1024 * 1024)
#define PICTURE_MAX_BYTES  (32 * 1024 * 1024)
#define RECIPROCAL_LIMIT   4096u

typedef struct {
    uint32_t count;
    uint32_t reciprocal;
} divisor_t;

typedef struct {
    int w, h, tw, th;
    int *x0, *x1, *y0, *y1;
    uint8_t *band;
    size_t pitch;
    uint8_t *out;
    picture_wanted_t wanted;
    void *user;
} scaler_t;

typedef int (*read_rows_t)(void *from, uint8_t *rows, size_t pitch, int count);

typedef enum { PICTURE_FAILED, PICTURE_DONE, PICTURE_UNSUITABLE } outcome_t;

typedef struct {
    struct jpeg_error_mgr base;
    jmp_buf back;
} jpeg_trouble_t;

static void divisor_set(divisor_t *divisor, const uint32_t count) {
    if (divisor->count == count) return;
    divisor->count = count;
    divisor->reciprocal = count > 1u && count <= RECIPROCAL_LIMIT ? UINT32_MAX / count + 1u : 0u;
}

static void average(uint8_t *out, const uint32_t sum[4], const divisor_t *divisor) {
    if (divisor->reciprocal) {
        for (int c = 0; c < 4; c++)
            out[c] = (uint8_t) ((uint64_t) sum[c] * divisor->reciprocal >> 32);
        return;
    }
    for (int c = 0; c < 4; c++)
        out[c] = (uint8_t) (sum[c] / divisor->count);
}

static void scale_row(const scaler_t *scaler, uint8_t *out, const uint8_t *pixels, const int rows) {
    divisor_t divisor[2] = {0};

    for (int x = 0; x < scaler->tw; x++, out += 4) {
        const int columns = scaler->x1[x] - scaler->x0[x];
        const uint8_t *row = pixels + (size_t) scaler->x0[x] * 4u;
        uint32_t sum[4] = {0};
#if defined(__ARM_NEON)
        uint32x4_t total = vdupq_n_u32(0);
        for (int y = 0; y < rows; y++, row += scaler->pitch) {
            const uint8_t *p = row;
            int left = columns;
            for (; left >= 4; left -= 4, p += 16) {
                const uint8x16_t four = vld1q_u8(p);
                const uint16x8_t pair = vaddl_u8(vget_low_u8(four), vget_high_u8(four));
                total = vaddq_u32(total, vaddl_u16(vget_low_u16(pair), vget_high_u16(pair)));
            }
            if (left >= 2) {
                const uint16x8_t pair = vmovl_u8(vld1_u8(p));
                total = vaddq_u32(total, vaddl_u16(vget_low_u16(pair), vget_high_u16(pair)));
                left -= 2;
                p += 8;
            }
            if (left) {
                uint32_t pixel;
                memcpy(&pixel, p, sizeof(pixel));
                total = vaddw_u16(total, vget_low_u16(vmovl_u8(vcreate_u8(pixel))));
            }
        }
        vst1q_u32(sum, total);
#else
        for (int y = 0; y < rows; y++, row += scaler->pitch) {
            for (const uint8_t *p = row; p < row + (size_t) columns * 4u; p += 4) {
                sum[0] += p[0];
                sum[1] += p[1];
                sum[2] += p[2];
                sum[3] += p[3];
            }
        }
#endif
        divisor_t *shared = &divisor[columns & 1];
        divisor_set(shared, (uint32_t) columns * (uint32_t) rows);
        average(out, sum, shared);
    }
}

static void split(int *from, int *to, const int target, const int source) {
    for (int i = 0; i < target; i++) {
        from[i] = (int) ((int64_t) i * source / target);
        to[i] = (int) ((int64_t) (i + 1) * source / target);
        if (to[i] <= from[i]) to[i] = from[i] + 1;
    }
}

static void scaler_close(scaler_t *scaler) {
    if (!scaler) return;
    free(scaler->x0);
    free(scaler->band);
    free(scaler);
}

static scaler_t *scaler_open(const int w, const int h, const int tw, const int th, uint8_t *out) {
    scaler_t *scaler = calloc(1, sizeof(*scaler));
    if (!scaler) return NULL;
    scaler->w = w;
    scaler->h = h;
    scaler->tw = tw;
    scaler->th = th;
    scaler->out = out;
    scaler->pitch = (size_t) w * 4u;
    scaler->x0 = malloc(((size_t) tw + (size_t) th) * 2u * sizeof(*scaler->x0));
    if (!scaler->x0) {
        scaler_close(scaler);
        return NULL;
    }
    scaler->x1 = scaler->x0 + tw;
    scaler->y0 = scaler->x1 + tw;
    scaler->y1 = scaler->y0 + th;
    split(scaler->x0, scaler->x1, tw, w);
    split(scaler->y0, scaler->y1, th, h);
    return scaler;
}

static int scaler_band(scaler_t *scaler) {
    const size_t rows = (size_t) (scaler->h / scaler->th) + 1u;
    scaler->band = malloc(rows * scaler->pitch);
    return scaler->band != NULL;
}

static int scaler_wanted(const scaler_t *scaler, const int y) {
    return (y & 15) != 0 || !scaler->wanted || scaler->wanted(scaler->user);
}

static outcome_t scaler_run(scaler_t *scaler, const read_rows_t read, void *from) {
    int have = 0;
    for (int y = 0; y < scaler->th; y++) {
        if (!scaler_wanted(scaler, y)) return PICTURE_FAILED;
        const int rows = scaler->y1[y] - scaler->y0[y];
        if (scaler->y0[y] >= have) {
            if (!read(from, scaler->band, scaler->pitch, rows)) return PICTURE_FAILED;
            have += rows;
        }
        scale_row(scaler, scaler->out + (size_t) y * (size_t) scaler->tw * 4u, scaler->band, rows);
    }
    return PICTURE_DONE;
}

static void png_trouble(png_structp png, png_const_charp text) {
    (void) text;
    png_longjmp(png, 1);
}

static void png_quiet(png_structp png, png_const_charp text) {
    (void) png;
    (void) text;
}

static int png_rows(void *from, uint8_t *rows, const size_t pitch, const int count) {
    for (int i = 0; i < count; i++)
        png_read_row(from, rows + (size_t) i * pitch, NULL);
    return 1;
}

static outcome_t png_scale(FILE *file, scaler_t *scaler) {
    png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, png_trouble, png_quiet);
    if (!png) return PICTURE_FAILED;
    png_infop info = png_create_info_struct(png);
    if (!info || setjmp(png_jmpbuf(png))) {
        png_destroy_read_struct(&png, &info, NULL);
        return PICTURE_FAILED;
    }

    png_init_io(png, file);
    png_read_info(png, info);
    if (png_get_interlace_type(png, info) != PNG_INTERLACE_NONE || (int) png_get_image_width(png, info) != scaler->w
        || (int) png_get_image_height(png, info) != scaler->h) {
        png_destroy_read_struct(&png, &info, NULL);
        return PICTURE_UNSUITABLE;
    }

    png_set_expand(png);
    png_set_strip_16(png);
    png_set_gray_to_rgb(png);
    png_set_bgr(png);
    png_set_filler(png, 0xFF, PNG_FILLER_AFTER);
    png_read_update_info(png, info);

    outcome_t outcome = PICTURE_FAILED;
    if (png_get_rowbytes(png, info) == scaler->pitch && scaler_band(scaler))
        outcome = scaler_run(scaler, png_rows, png);
    png_destroy_read_struct(&png, &info, NULL);
    return outcome;
}

static void jpeg_trouble(const j_common_ptr jpeg) {
    longjmp(((jpeg_trouble_t *) jpeg->err)->back, 1);
}

static void jpeg_quiet(const j_common_ptr jpeg) {
    (void) jpeg;
}

static int jpeg_rows(void *from, uint8_t *rows, const size_t pitch, const int count) {
    for (int i = 0; i < count; i++) {
        JSAMPROW row = rows + (size_t) i * pitch;
        if (jpeg_read_scanlines(from, &row, 1) != 1) return 0;
    }
    return 1;
}

static outcome_t jpeg_scale(FILE *file, scaler_t *scaler) {
    struct jpeg_decompress_struct jpeg;
    jpeg_trouble_t trouble;
    memset(&jpeg, 0, sizeof(jpeg));
    jpeg.err = jpeg_std_error(&trouble.base);
    trouble.base.error_exit = jpeg_trouble;
    trouble.base.output_message = jpeg_quiet;
    if (setjmp(trouble.back)) {
        jpeg_destroy_decompress(&jpeg);
        return PICTURE_FAILED;
    }

    jpeg_create_decompress(&jpeg);
    jpeg_stdio_src(&jpeg, file);
    jpeg_read_header(&jpeg, TRUE);
    if (jpeg.num_components == 4 || (int) jpeg.image_width != scaler->w || (int) jpeg.image_height != scaler->h) {
        jpeg_destroy_decompress(&jpeg);
        return PICTURE_UNSUITABLE;
    }

    jpeg.out_color_space = JCS_EXT_BGRA;
    jpeg.quantize_colors = FALSE;
    jpeg_start_decompress(&jpeg);

    outcome_t outcome = PICTURE_FAILED;
    if (scaler_band(scaler)) outcome = scaler_run(scaler, jpeg_rows, &jpeg);
    jpeg_destroy_decompress(&jpeg);
    return outcome;
}

static int
whole_scale(const char *path, const int w, const int h, uint8_t *bgra, const picture_wanted_t wanted, void *user) {
    SDL_Surface *loaded = IMG_Load(path);
    if (!loaded) return 0;
    const int keep = picture_size_allowed(loaded->w, loaded->h) && (!wanted || wanted(user));
    SDL_Surface *surface = keep ? SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_BGRA32) : NULL;
    SDL_DestroySurface(loaded);
    if (!surface) return 0;

    scaler_t *scaler = scaler_open(surface->w, surface->h, w, h, bgra);
    int done = scaler != NULL;
    if (scaler) {
        scaler->pitch = (size_t) surface->pitch;
        scaler->wanted = wanted;
        scaler->user = user;
    }
    for (int y = 0; done && y < h; y++) {
        done = scaler_wanted(scaler, y);
        if (!done) break;
        scale_row(
            scaler, bgra + (size_t) y * (size_t) w * 4u,
            (const uint8_t *) surface->pixels + (size_t) scaler->y0[y] * scaler->pitch, scaler->y1[y] - scaler->y0[y]
        );
    }
    scaler_close(scaler);
    SDL_DestroySurface(surface);
    return done;
}

static int is_png(const unsigned char *head, const size_t size) {
    return size >= 24 && !png_sig_cmp(head, 0, 8);
}

static int is_jpeg(const unsigned char *head, const size_t size) {
    return size >= 2 && head[0] == 0xFF && head[1] == 0xD8;
}

static void jpeg_size(FILE *file, int *w, int *h) {
    unsigned char mark[2], length[2], frame[5];
    fseek(file, 2, SEEK_SET);
    while (fread(mark, 1, 2, file) == 2 && mark[0] == 0xFF) {
        while (mark[1] == 0xFF)
            if (fread(&mark[1], 1, 1, file) != 1) return;
        if (mark[1] == 0xD9 || mark[1] == 0xDA) return;
        if (mark[1] == 0x01 || (mark[1] >= 0xD0 && mark[1] <= 0xD8)) continue;
        if (fread(length, 1, 2, file) != 2) return;
        if (mark[1] >= 0xC0 && mark[1] <= 0xC3) {
            if (fread(frame, 1, 5, file) != 5) return;
            *h = frame[1] << 8 | frame[2];
            *w = frame[3] << 8 | frame[4];
            return;
        }
        const int size = length[0] << 8 | length[1];
        if (size < 2 || fseek(file, size - 2, SEEK_CUR) != 0) return;
    }
}

void picture_size(const char *path, int *w, int *h) {
    *w = 0;
    *h = 0;
    FILE *file = fopen(path, "rb");
    if (!file) return;

    unsigned char head[24];
    const size_t size = fread(head, 1, sizeof(head), file);
    if (is_png(head, size)) {
        *w = (int) png_get_uint_32(head + 16);
        *h = (int) png_get_uint_32(head + 20);
    } else if (is_jpeg(head, size))
        jpeg_size(file, w, h);
    fclose(file);
}

int picture_size_allowed(const int w, const int h) {
    return w > 0 && h > 0 && w <= PICTURE_MAX_SIDE && h <= PICTURE_MAX_SIDE && (int64_t) w * h <= PICTURE_MAX_PIXELS;
}

int picture_scale(
    const char *path, const int w, const int h, uint8_t *bgra, const picture_wanted_t wanted, void *user
) {
    struct stat st;
    if (!bgra || w <= 0 || h <= 0 || stat(path, &st) != 0 || st.st_size <= 0 || st.st_size > PICTURE_MAX_BYTES)
        return 0;

    int sw = 0, sh = 0;
    picture_size(path, &sw, &sh);
    if (!sw && !sh) return whole_scale(path, w, h, bgra, wanted, user);
    if (!picture_size_allowed(sw, sh)) return 0;

    scaler_t *scaler = scaler_open(sw, sh, w, h, bgra);
    FILE *file = scaler ? fopen(path, "rb") : NULL;
    if (!file) {
        scaler_close(scaler);
        return 0;
    }
    scaler->wanted = wanted;
    scaler->user = user;

    unsigned char head[24];
    const size_t size = fread(head, 1, sizeof(head), file);
    rewind(file);
    outcome_t outcome = is_png(head, size) ? png_scale(file, scaler) : jpeg_scale(file, scaler);
    fclose(file);
    scaler_close(scaler);
    if (outcome == PICTURE_UNSUITABLE) return whole_scale(path, w, h, bgra, wanted, user);
    return outcome == PICTURE_DONE;
}

SDL_Surface *picture_within(const char *path, const int max_w, const int max_h) {
    int w = 0, h = 0;
    picture_size(path, &w, &h);
    if (!w && !h) {
        SDL_Surface *loaded = IMG_Load(path);
        if (!loaded || picture_size_allowed(loaded->w, loaded->h)) return loaded;
        SDL_DestroySurface(loaded);
        return NULL;
    }
    if (!picture_size_allowed(w, h)) return NULL;

    int tw = w, th = h;
    if (tw > max_w) {
        th = (int) ((int64_t) h * max_w / w);
        tw = max_w;
    }
    if (th > max_h) {
        tw = (int) ((int64_t) w * max_h / h);
        th = max_h;
    }
    if (tw < 1) tw = 1;
    if (th < 1) th = 1;

    SDL_Surface *surface = SDL_CreateSurface(tw, th, SDL_PIXELFORMAT_BGRA32);
    if (!surface) return NULL;
    if (surface->pitch != tw * 4 || !picture_scale(path, tw, th, surface->pixels, NULL, NULL)) {
        SDL_DestroySurface(surface);
        return NULL;
    }
    return surface;
}
