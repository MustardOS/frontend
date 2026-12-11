#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <png.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <zlib.h>

typedef struct {
    int width;
    int height;
    uint8_t *rgb;
} image_t;

static void usage(const char *name) {
    fprintf(
        stderr,
        "Usage: %s INPUT OUTPUT WIDTH HEIGHT MAX_BYTES\n\n"
        "Converts a BMP or PNG to a WIDTHxHEIGHT 24-bit BMP, gzips it and writes OUTPUT\n"
        "when the result fits in MAX_BYTES. The output is what U-Boot's unzip and bmp\n"
        "display read from a logo slot in SPI flash.\n",
        name
    );
}

static uint32_t le16(const uint8_t *p) {
    return (uint32_t) p[0] | ((uint32_t) p[1] << 8);
}

static uint32_t le32(const uint8_t *p) {
    return (uint32_t) p[0] | ((uint32_t) p[1] << 8) | ((uint32_t) p[2] << 16) | ((uint32_t) p[3] << 24);
}

static void put16(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t) v;
    p[1] = (uint8_t) (v >> 8);
}

static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t) v;
    p[1] = (uint8_t) (v >> 8);
    p[2] = (uint8_t) (v >> 16);
    p[3] = (uint8_t) (v >> 24);
}

static uint8_t *read_file(const char *path, size_t *size) {
    FILE *fp = fopen(path, "rb");
    if (!fp) return NULL;

    uint8_t *data = NULL;
    size_t used = 0;
    size_t cap = 0;
    for (;;) {
        if (used == cap) {
            const size_t next = cap ? cap * 2 : 1 << 20;
            if (next > (size_t) 64 << 20) break;
            uint8_t *grown = realloc(data, next);
            if (!grown) break;
            data = grown;
            cap = next;
        }
        const size_t got = fread(data + used, 1, cap - used, fp);
        used += got;
        if (got == 0) break;
    }

    const int failed = ferror(fp) || (used == cap && !feof(fp));
    fclose(fp);
    if (failed) {
        free(data);
        return NULL;
    }

    *size = used;
    return data;
}

static int decode_bmp(const uint8_t *data, size_t size, image_t *img) {
    if (size < 54 || data[0] != 'B' || data[1] != 'M') return -1;

    const uint32_t offset = le32(data + 10);
    const uint32_t header = le32(data + 14);
    if (header < 40 || 14 + (size_t) header > size) return -1;

    const int32_t width = (int32_t) le32(data + 18);
    const int32_t raw_height = (int32_t) le32(data + 22);
    const uint32_t bpp = le16(data + 28);
    const uint32_t compression = le32(data + 30);
    uint32_t colours = le32(data + 46);

    if (width <= 0 || width > 8192 || raw_height == 0 || raw_height < -8192 || raw_height > 8192) return -1;
    if (compression != 0 && !(compression == 3 && bpp == 32)) return -1;
    if (bpp != 8 && bpp != 24 && bpp != 32) return -1;

    const int top_down = raw_height < 0;
    const int height = top_down ? -raw_height : raw_height;
    const size_t stride = (((size_t) width * bpp + 31) / 32) * 4;
    if (offset > size || stride * (size_t) height > size - offset) return -1;

    const uint8_t *palette = data + 14 + header;
    if (bpp == 8) {
        if (colours == 0 || colours > 256) colours = 256;
        if ((size_t) (palette - data) + (size_t) colours * 4 > offset) return -1;
    }

    img->width = width;
    img->height = height;
    img->rgb = malloc((size_t) width * (size_t) height * 3);
    if (!img->rgb) return -1;

    for (int y = 0; y < height; y++) {
        const uint8_t *row = data + offset + stride * (size_t) (top_down ? y : height - 1 - y);
        uint8_t *out = img->rgb + (size_t) y * (size_t) width * 3;
        for (int x = 0; x < width; x++) {
            const uint8_t *px;
            if (bpp == 8) {
                const uint8_t index = row[x];
                px = palette + (size_t) (index < colours ? index : 0) * 4;
            } else {
                px = row + (size_t) x * (bpp / 8);
            }
            out[x * 3] = px[2];
            out[x * 3 + 1] = px[1];
            out[x * 3 + 2] = px[0];
        }
    }

    return 0;
}

static int decode_png(const char *path, image_t *img) {
    png_image png;
    memset(&png, 0, sizeof(png));
    png.version = PNG_IMAGE_VERSION;
    if (!png_image_begin_read_from_file(&png, path)) return -1;

    png.format = PNG_FORMAT_RGB;
    if (png.width == 0 || png.height == 0 || png.width > 8192 || png.height > 8192) {
        png_image_free(&png);
        return -1;
    }

    img->width = (int) png.width;
    img->height = (int) png.height;
    img->rgb = malloc(PNG_IMAGE_SIZE(png));
    if (!img->rgb) {
        png_image_free(&png);
        return -1;
    }

    const png_color black = {0, 0, 0};
    if (!png_image_finish_read(&png, &black, img->rgb, 0, NULL)) {
        free(img->rgb);
        img->rgb = NULL;
        return -1;
    }

    return 0;
}

static int scale(const image_t *src, int width, int height, image_t *dst) {
    dst->width = width;
    dst->height = height;
    dst->rgb = malloc((size_t) width * (size_t) height * 3);
    if (!dst->rgb) return -1;

    if (src->width == width && src->height == height) {
        memcpy(dst->rgb, src->rgb, (size_t) width * (size_t) height * 3);
        return 0;
    }

    const double fx = (double) src->width / width;
    const double fy = (double) src->height / height;
    for (int y = 0; y < height; y++) {
        double sy = (y + 0.5) * fy - 0.5;
        if (sy < 0) sy = 0;
        int y0 = (int) sy;
        if (y0 > src->height - 1) y0 = src->height - 1;
        const int y1 = y0 + 1 < src->height ? y0 + 1 : y0;
        const double wy = sy - y0;

        for (int x = 0; x < width; x++) {
            double sx = (x + 0.5) * fx - 0.5;
            if (sx < 0) sx = 0;
            int x0 = (int) sx;
            if (x0 > src->width - 1) x0 = src->width - 1;
            const int x1 = x0 + 1 < src->width ? x0 + 1 : x0;
            const double wx = sx - x0;

            for (int c = 0; c < 3; c++) {
                const double a = src->rgb[((size_t) y0 * src->width + x0) * 3 + c];
                const double b = src->rgb[((size_t) y0 * src->width + x1) * 3 + c];
                const double d = src->rgb[((size_t) y1 * src->width + x0) * 3 + c];
                const double e = src->rgb[((size_t) y1 * src->width + x1) * 3 + c];
                const double v = (a * (1 - wx) + b * wx) * (1 - wy) + (d * (1 - wx) + e * wx) * wy;
                dst->rgb[((size_t) y * width + x) * 3 + c] = (uint8_t) (v + 0.5);
            }
        }
    }

    return 0;
}

static uint8_t *encode_bmp(const image_t *img, size_t *size) {
    const size_t stride = (((size_t) img->width * 24 + 31) / 32) * 4;
    const size_t pixels = stride * (size_t) img->height;
    const size_t total = 54 + pixels;

    uint8_t *bmp = calloc(1, total);
    if (!bmp) return NULL;

    bmp[0] = 'B';
    bmp[1] = 'M';
    put32(bmp + 2, (uint32_t) total);
    put32(bmp + 10, 54);
    put32(bmp + 14, 40);
    put32(bmp + 18, (uint32_t) img->width);
    put32(bmp + 22, (uint32_t) img->height);
    put16(bmp + 26, 1);
    put16(bmp + 28, 24);
    put32(bmp + 34, (uint32_t) pixels);
    put32(bmp + 38, 2835);
    put32(bmp + 42, 2835);

    for (int y = 0; y < img->height; y++) {
        const uint8_t *in = img->rgb + (size_t) (img->height - 1 - y) * (size_t) img->width * 3;
        uint8_t *out = bmp + 54 + (size_t) y * stride;
        for (int x = 0; x < img->width; x++) {
            out[x * 3] = in[x * 3 + 2];
            out[x * 3 + 1] = in[x * 3 + 1];
            out[x * 3 + 2] = in[x * 3];
        }
    }

    *size = total;
    return bmp;
}

static uint8_t *gzip_buffer(const uint8_t *data, size_t size, size_t *out_size) {
    z_stream zs;
    memset(&zs, 0, sizeof(zs));
    if (deflateInit2(&zs, 9, Z_DEFLATED, 15 + 16, 9, Z_DEFAULT_STRATEGY) != Z_OK) return NULL;

    const uLong bound = deflateBound(&zs, (uLong) size);
    uint8_t *out = malloc(bound);
    if (!out) {
        deflateEnd(&zs);
        return NULL;
    }

    zs.next_in = (Bytef *) data;
    zs.avail_in = (uInt) size;
    zs.next_out = out;
    zs.avail_out = (uInt) bound;

    const int rc = deflate(&zs, Z_FINISH);
    *out_size = zs.total_out;
    deflateEnd(&zs);

    if (rc != Z_STREAM_END) {
        free(out);
        return NULL;
    }

    return out;
}

static int write_atomic(const char *path, const uint8_t *data, size_t size) {
    char temp[4096];
    if (snprintf(temp, sizeof(temp), "%s.new", path) >= (int) sizeof(temp)) return -1;

    const int fd = open(temp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return -1;

    size_t done = 0;
    while (done < size) {
        const ssize_t n = write(fd, data + done, size - done);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) {
            close(fd);
            unlink(temp);
            return -1;
        }
        done += (size_t) n;
    }

    if (fsync(fd) != 0 || close(fd) != 0) {
        unlink(temp);
        return -1;
    }

    if (rename(temp, path) != 0) {
        unlink(temp);
        return -1;
    }

    return 0;
}

static long parse_positive(const char *text, long limit) {
    char *end = NULL;
    errno = 0;
    const long value = strtol(text, &end, 0);
    if (errno || !end || *end || value <= 0 || value > limit) return -1;
    return value;
}

int main(int argc, char *argv[]) {
    if (argc != 6) {
        usage(argv[0]);
        return 2;
    }

    const char *input = argv[1];
    const char *output = argv[2];
    const long width = parse_positive(argv[3], 8192);
    const long height = parse_positive(argv[4], 8192);
    const long max_bytes = parse_positive(argv[5], 64L << 20);
    if (width < 0 || height < 0 || max_bytes < 0) {
        usage(argv[0]);
        return 2;
    }

    size_t size = 0;
    uint8_t *data = read_file(input, &size);
    if (!data) {
        fprintf(stderr, "mubootlogo: cannot read %s\n", input);
        return 1;
    }

    image_t src = {0};
    int rc = -1;
    if (size >= 2 && data[0] == 'B' && data[1] == 'M') {
        rc = decode_bmp(data, size, &src);
    } else if (size >= 8 && png_sig_cmp(data, 0, 8) == 0) {
        rc = decode_png(input, &src);
    }
    free(data);

    if (rc != 0) {
        fprintf(stderr, "mubootlogo: %s is not a supported BMP or PNG\n", input);
        return 1;
    }

    image_t fit = {0};
    if (scale(&src, (int) width, (int) height, &fit) != 0) {
        free(src.rgb);
        fprintf(stderr, "mubootlogo: out of memory\n");
        return 1;
    }
    free(src.rgb);

    size_t bmp_size = 0;
    uint8_t *bmp = encode_bmp(&fit, &bmp_size);
    free(fit.rgb);
    if (!bmp) {
        fprintf(stderr, "mubootlogo: out of memory\n");
        return 1;
    }

    size_t gz_size = 0;
    uint8_t *gz = gzip_buffer(bmp, bmp_size, &gz_size);
    free(bmp);
    if (!gz) {
        fprintf(stderr, "mubootlogo: compression failed\n");
        return 1;
    }

    if (gz_size > (size_t) max_bytes) {
        fprintf(stderr, "mubootlogo: the logo compresses to %zu bytes, over the %ld byte slot\n", gz_size, max_bytes);
        free(gz);
        return 1;
    }

    if (write_atomic(output, gz, gz_size) != 0) {
        fprintf(stderr, "mubootlogo: cannot write %s: %s\n", output, strerror(errno));
        free(gz);
        return 1;
    }

    free(gz);
    printf("%ldx%ld logo, %zu bytes compressed\n", width, height, gz_size);
    return 0;
}
