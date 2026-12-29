#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <common/compat/sdl.h>

#define STB_IMAGE_WRITE_IMPLEMENTATION

#include <stb/stb_image_write.h>
#include <common/display/screenshot.h>
#include <mugl/frame.h>

#define DRM_IOCTL_BASE     'd'
#define DRM_IOWR(nr, type) _IOWR(DRM_IOCTL_BASE, nr, type)

#define DRM_IOCTL_PRIME_HANDLE_TO_FD DRM_IOWR(0x2d, drm_prime_handle)
#define DRM_IOCTL_MODE_GETRESOURCES  DRM_IOWR(0xA0, drm_mode_card_res)
#define DRM_IOCTL_MODE_GETCRTC       DRM_IOWR(0xA1, drm_mode_crtc)
#define DRM_IOCTL_MODE_GETFB         DRM_IOWR(0xAD, drm_mode_fb_cmd)
#define DRM_IOCTL_MODE_MAP_DUMB      DRM_IOWR(0xB3, drm_mode_map_dumb)

#define DRM_MAX_CRTCS 8
#define DRM_MAX_CARDS 4

#define FBDEV_MAX 4

#define MUGL_WAIT_MS  300
#define MUGL_POLL_US  2000
#define MUGL_ATTEMPTS 4

#define BLANK_SAMPLE_STEP    256
#define BLANK_NONZERO_NEEDED 4

typedef struct {
    uint64_t fb_id_ptr __attribute__((unused));
    uint64_t crtc_id_ptr;
    uint64_t connector_id_ptr __attribute__((unused));
    uint64_t encoder_id_ptr __attribute__((unused));
    uint32_t count_fbs __attribute__((unused));
    uint32_t count_crtcs;
    uint32_t count_connectors __attribute__((unused));
    uint32_t count_encoders __attribute__((unused));
    uint32_t min_width __attribute__((unused));
    uint32_t max_width __attribute__((unused));
    uint32_t min_height __attribute__((unused));
    uint32_t max_height __attribute__((unused));
} drm_mode_card_res;

typedef struct {
    uint32_t clock __attribute__((unused));
    uint16_t hdisplay __attribute__((unused));
    uint16_t hsync_start __attribute__((unused));
    uint16_t hsync_end __attribute__((unused));
    uint16_t htotal __attribute__((unused));
    uint16_t hskew __attribute__((unused));
    uint16_t vdisplay __attribute__((unused));
    uint16_t vsync_start __attribute__((unused));
    uint16_t vsync_end __attribute__((unused));
    uint16_t vtotal __attribute__((unused));
    uint16_t vscan __attribute__((unused));
    uint32_t vrefresh __attribute__((unused));
    uint32_t flags __attribute__((unused));
    uint32_t type __attribute__((unused));
    char name[32] __attribute__((unused));
} drm_mode_modeinfo;

typedef struct {
    uint64_t set_connectors_ptr __attribute__((unused));
    uint32_t count_connectors __attribute__((unused));
    uint32_t crtc_id;
    uint32_t fb_id;
    uint32_t x __attribute__((unused));
    uint32_t y __attribute__((unused));
    uint32_t gamma_size __attribute__((unused));
    uint32_t mode_valid;
    drm_mode_modeinfo mode __attribute__((unused));
} drm_mode_crtc;

typedef struct {
    uint32_t fb_id;
    uint32_t width;
    uint32_t height;
    uint32_t pitch;
    uint32_t bpp;
    uint32_t depth __attribute__((unused));
    uint32_t handle;
} drm_mode_fb_cmd;

typedef struct {
    uint32_t handle;
    uint32_t pad __attribute__((unused));
    uint64_t offset;
} drm_mode_map_dumb;

typedef struct {
    uint32_t handle;
    uint32_t flags;
    int32_t fd;
} drm_prime_handle;

static uint8_t scale_bits(const uint32_t value, const uint32_t bits) {
    if (bits == 0) return 0;
    if (bits >= 8) return (uint8_t) (value >> (bits - 8));

    return (uint8_t) (value * 255U / ((1U << bits) - 1U));
}

static int buffer_is_blank(const uint8_t *buf, const size_t len) {
    size_t nonzero = 0;
    for (size_t i = 0; i + 2 < len; i += BLANK_SAMPLE_STEP) {
        if (buf[i] || buf[i + 1] || buf[i + 2]) {
            if (++nonzero >= BLANK_NONZERO_NEEDED) return 0;
        }
    }
    return 1;
}

static int hue_red = 0;
static int hue_green = 0;
static int hue_blue = 0;

static float range_weight(const float hue, const float centre) {
    float diff = fabsf(hue - centre);
    if (diff > 180.0f) diff = 360.0f - diff;
    if (diff >= 120.0f) return 0.0f;

    return 1.0f - diff / 120.0f;
}

static void hue_adjust(uint8_t *rgb, const size_t pixels) {
    if (!hue_red && !hue_green && !hue_blue) return;

    for (size_t i = 0; i < pixels; i++) {
        uint8_t *p = rgb + i * 3U;

        const float r = (float) p[0] / 255.0f;
        const float g = (float) p[1] / 255.0f;
        const float b = (float) p[2] / 255.0f;

        const float mx = fmaxf(r, fmaxf(g, b));
        const float mn = fminf(r, fminf(g, b));

        const float c = mx - mn;

        if (c <= 0.0f) continue;

        float h;
        if (mx == r)
            h = fmodf((g - b) / c, 6.0f);
        else if (mx == g)
            h = (b - r) / c + 2.0f;
        else
            h = (r - g) / c + 4.0f;

        h *= 60.0f;
        if (h < 0.0f) h += 360.0f;

        h += range_weight(h, 0.0f) * (float) hue_red + range_weight(h, 120.0f) * (float) hue_green
             + range_weight(h, 240.0f) * (float) hue_blue;

        h = fmodf(h, 360.0f);
        if (h < 0.0f) h += 360.0f;

        const float k = h / 60.0f;
        const float x = c * (1.0f - fabsf(fmodf(k, 2.0f) - 1.0f));
        float r1 = 0.0f, g1 = 0.0f, b1 = 0.0f;

        if (k < 1.0f) {
            r1 = c;
            g1 = x;
        } else if (k < 2.0f) {
            r1 = x;
            g1 = c;
        } else if (k < 3.0f) {
            g1 = c;
            b1 = x;
        } else if (k < 4.0f) {
            g1 = x;
            b1 = c;
        } else if (k < 5.0f) {
            r1 = x;
            b1 = c;
        } else {
            r1 = c;
            b1 = x;
        }

        p[0] = (uint8_t) lroundf((r1 + mn) * 255.0f);
        p[1] = (uint8_t) lroundf((g1 + mn) * 255.0f);
        p[2] = (uint8_t) lroundf((b1 + mn) * 255.0f);
    }
}

static int png_write(const char *path, uint8_t *rgb, const uint32_t width, const uint32_t height) {
    if (!width || !height) return -1;

    hue_adjust(rgb, (size_t) width * height);

    stbi_write_png_compression_level = 1;
    stbi_write_force_png_filter = 0;

    return stbi_write_png(path, (int) width, (int) height, 3, rgb, (int) (width * 3U)) ? 0 : -1;
}

static void convert_16_b(uint8_t *dst, const uint8_t *src, const uint32_t width) {
    const uint8_t *s = src;

    uint8_t *d = dst;
    uint32_t x = width;

    while (x >= 4) {
        const uint16_t p0 = (uint16_t) s[0] | (uint16_t) s[1] << 8;
        const uint16_t p1 = (uint16_t) s[2] | (uint16_t) s[3] << 8;
        const uint16_t p2 = (uint16_t) s[4] | (uint16_t) s[5] << 8;
        const uint16_t p3 = (uint16_t) s[6] | (uint16_t) s[7] << 8;

        d[0] = scale_bits(p0 >> 11 & 0x1F, 5);
        d[1] = scale_bits(p0 >> 5 & 0x3F, 6);
        d[2] = scale_bits(p0 & 0x1F, 5);

        d[3] = scale_bits(p1 >> 11 & 0x1F, 5);
        d[4] = scale_bits(p1 >> 5 & 0x3F, 6);
        d[5] = scale_bits(p1 & 0x1F, 5);

        d[6] = scale_bits(p2 >> 11 & 0x1F, 5);
        d[7] = scale_bits(p2 >> 5 & 0x3F, 6);
        d[8] = scale_bits(p2 & 0x1F, 5);

        d[9] = scale_bits(p3 >> 11 & 0x1F, 5);
        d[10] = scale_bits(p3 >> 5 & 0x3F, 6);
        d[11] = scale_bits(p3 & 0x1F, 5);

        s += 8;
        d += 12;
        x -= 4;
    }

    while (x--) {
        const uint16_t pix = (uint16_t) s[0] | (uint16_t) s[1] << 8;

        d[0] = scale_bits(pix >> 11 & 0x1F, 5);
        d[1] = scale_bits(pix >> 5 & 0x3F, 6);
        d[2] = scale_bits(pix & 0x1F, 5);

        s += 2;
        d += 3;
    }
}

static void convert_24_b(uint8_t *dst, const uint8_t *src, const uint32_t width) {
    const uint8_t *s = src;

    uint8_t *d = dst;
    uint32_t x = width;

    while (x >= 4) {
        d[0] = s[2];
        d[1] = s[1];
        d[2] = s[0];

        d[3] = s[5];
        d[4] = s[4];
        d[5] = s[3];

        d[6] = s[8];
        d[7] = s[7];
        d[8] = s[6];

        d[9] = s[11];
        d[10] = s[10];
        d[11] = s[9];

        s += 12;
        d += 12;
        x -= 4;
    }

    while (x--) {
        d[0] = s[2];
        d[1] = s[1];
        d[2] = s[0];

        s += 3;
        d += 3;
    }
}

static void convert_32_b(uint8_t *dst, const uint8_t *src, const uint32_t width) {
    const uint8_t *s = src;

    uint8_t *d = dst;
    uint32_t x = width;

    while (x >= 4) {
        d[0] = s[2];
        d[1] = s[1];
        d[2] = s[0];

        d[3] = s[6];
        d[4] = s[5];
        d[5] = s[4];

        d[6] = s[10];
        d[7] = s[9];
        d[8] = s[8];

        d[9] = s[14];
        d[10] = s[13];
        d[11] = s[12];

        s += 16;
        d += 12;
        x -= 4;
    }

    while (x--) {
        d[0] = s[2];
        d[1] = s[1];
        d[2] = s[0];

        s += 4;
        d += 3;
    }
}

static void convert_fbdev(
    uint8_t *dst, const uint8_t *src, const uint32_t width, const uint32_t source_width, const uint32_t height,
    const uint32_t pitch, const struct fb_var_screeninfo *var
) {
    const uint32_t bytes_pp = (var->bits_per_pixel + 7U) / 8U;

    if (bytes_pp == 4 && source_width == width && var->red.length == 8 && var->green.length == 8
        && var->blue.length == 8 && !(var->red.offset % 8) && !(var->green.offset % 8) && !(var->blue.offset % 8)) {
        const uint32_t r = var->red.offset / 8U;
        const uint32_t g = var->green.offset / 8U;
        const uint32_t b = var->blue.offset / 8U;

        for (uint32_t y = 0; y < height; y++) {
            const uint8_t *s = src + (size_t) y * pitch;
            uint8_t *d = dst + (size_t) y * width * 3U;
            for (uint32_t x = 0; x < width; x++, s += 4, d += 3) {
                d[0] = s[r];
                d[1] = s[g];
                d[2] = s[b];
            }
        }
        return;
    }

    for (uint32_t y = 0; y < height; y++) {
        const uint8_t *src_row = src + (size_t) y * pitch;
        uint8_t *dst_row = dst + (size_t) y * width * 3U;
        uint32_t source_x = 0;
        uint32_t source_remainder = 0;

        for (uint32_t x = 0; x < width; x++) {
            const uint8_t *p = src_row + (size_t) source_x * bytes_pp;
            uint32_t pix = 0;

            if (bytes_pp == 2) {
                pix = (uint32_t) p[0] | (uint32_t) p[1] << 8;
            } else if (bytes_pp == 3) {
                pix = (uint32_t) p[0] | (uint32_t) p[1] << 8 | (uint32_t) p[2] << 16;
            } else {
                pix = (uint32_t) p[0] | (uint32_t) p[1] << 8 | (uint32_t) p[2] << 16 | (uint32_t) p[3] << 24;
            }

            dst_row[x * 3 + 0] = scale_bits(pix >> var->red.offset & ((1U << var->red.length) - 1U), var->red.length);
            dst_row[x * 3 + 1] =
                scale_bits(pix >> var->green.offset & ((1U << var->green.length) - 1U), var->green.length);
            dst_row[x * 3 + 2] =
                scale_bits(pix >> var->blue.offset & ((1U << var->blue.length) - 1U), var->blue.length);

            source_remainder += source_width;
            if (source_remainder >= width) {
                source_remainder -= width;
                source_x++;
            }
        }
    }
}

static void convert_drm(
    uint8_t *dst, const uint8_t *src, const uint32_t width, const uint32_t height, const uint32_t pitch,
    const uint32_t bpp
) {
    void (*conv)(uint8_t *, const uint8_t *, uint32_t);

    if (bpp == 32) {
        conv = convert_32_b;
    } else if (bpp == 24) {
        conv = convert_24_b;
    } else {
        conv = convert_16_b;
    }

    for (uint32_t y = 0; y < height; y++) {
        conv(dst + (size_t) y * width * 3U, src + (size_t) y * pitch, width);
    }
}

static int grab_fbdev_path(const char *fb_path, uint8_t **out, uint32_t *out_width, uint32_t *out_height) {
    const int fd = open(fb_path, O_RDONLY);
    if (fd < 0) return -1;

    uint32_t vsync_screen = 0;
    ioctl(fd, FBIO_WAITFORVSYNC, &vsync_screen);

    struct fb_fix_screeninfo fix;
    struct fb_var_screeninfo var;

    if (ioctl(fd, FBIOGET_FSCREENINFO, &fix) < 0 || ioctl(fd, FBIOGET_VSCREENINFO, &var) < 0) {
        close(fd);
        return -1;
    }

    if (var.xres == 0 || var.yres == 0 || fix.line_length == 0) {
        close(fd);
        return -1;
    }

    if (var.bits_per_pixel != 16 && var.bits_per_pixel != 24 && var.bits_per_pixel != 32) {
        close(fd);
        return -1;
    }

    const uint32_t bytes_pp = (var.bits_per_pixel + 7U) / 8U;
    const size_t xoffset = (size_t) var.xoffset * bytes_pp;
    if (!bytes_pp || xoffset >= fix.line_length) {
        close(fd);
        return -1;
    }

    uint32_t source_width = (uint32_t) ((fix.line_length - xoffset) / bytes_pp);
    if (source_width > var.xres) source_width = var.xres;
    if (!source_width) {
        close(fd);
        return -1;
    }

    size_t map_size = fix.smem_len;
    if (!map_size) {
        const size_t required_rows = (size_t) var.yoffset + var.yres;
        const size_t rows = var.yres_virtual > required_rows ? var.yres_virtual : required_rows;
        if (rows == 0 || fix.line_length > SIZE_MAX / rows) {
            close(fd);
            return -1;
        }
        map_size = (size_t) fix.line_length * rows;
    }

    if (var.yoffset > SIZE_MAX / fix.line_length) {
        close(fd);
        return -1;
    }

    const size_t active_offset = (size_t) var.yoffset * fix.line_length + xoffset;
    const size_t source_row_size = (size_t) source_width * bytes_pp;
    const size_t final_row = (size_t) var.yres - 1;
    if (active_offset >= map_size || source_row_size > map_size - active_offset
        || final_row > SIZE_MAX / fix.line_length
        || final_row * fix.line_length > map_size - active_offset - source_row_size) {
        close(fd);
        return -1;
    }

    uint8_t *fb = mmap(NULL, map_size, PROT_READ, MAP_SHARED, fd, 0);
    if (fb == MAP_FAILED) {
        close(fd);
        return -1;
    }

    const size_t active_size = final_row * fix.line_length + source_row_size;
    uint8_t *active = malloc(active_size);
    if (!active) {
        munmap(fb, map_size);
        close(fd);
        return -1;
    }

    memcpy(active, fb + active_offset, active_size);
    munmap(fb, map_size);
    close(fd);

    if (buffer_is_blank(active, active_size)) {
        free(active);
        return -1;
    }

    const size_t rgb_size = (size_t) var.xres * var.yres * 3U;
    uint8_t *rgb = malloc(rgb_size);
    if (!rgb) {
        free(active);
        return -1;
    }

    convert_fbdev(rgb, active, var.xres, source_width, var.yres, fix.line_length, &var);
    free(active);

    *out = rgb;
    *out_width = var.xres;
    *out_height = var.yres;
    return 0;
}

static int grab_fbdev(uint8_t **out, uint32_t *width, uint32_t *height) {
    char fb_path[32];

    for (int i = 0; i < FBDEV_MAX; i++) {
        snprintf(fb_path, sizeof(fb_path), "/dev/fb%d", i);

        if (access(fb_path, R_OK) != 0) continue;
        if (grab_fbdev_path(fb_path, out, width, height) == 0) return 0;
    }

    return -1;
}

static uint8_t *map_gem_handle(const int drm_fd, const uint32_t handle, const size_t map_size, int *out_prime_fd) {
    *out_prime_fd = -1;

    drm_mode_map_dumb map = {0};
    map.handle = handle;

    if (ioctl(drm_fd, DRM_IOCTL_MODE_MAP_DUMB, &map) == 0 && map.offset <= (uint64_t) INT64_MAX) {
        uint8_t *mem = mmap(NULL, map_size, PROT_READ, MAP_SHARED, drm_fd, (off_t) map.offset);
        if (mem != MAP_FAILED) return mem;
    }

    drm_prime_handle prime = {0};
    prime.handle = handle;
    prime.flags = 0;

    if (ioctl(drm_fd, DRM_IOCTL_PRIME_HANDLE_TO_FD, &prime) < 0) return MAP_FAILED;

    uint8_t *mem = mmap(NULL, map_size, PROT_READ, MAP_SHARED, prime.fd, 0);
    if (mem == MAP_FAILED) {
        close(prime.fd);
        return MAP_FAILED;
    }

    *out_prime_fd = prime.fd;
    return mem;
}

static int
grab_drm_crtc(const int fd, const uint32_t crtc_id, uint8_t **out, uint32_t *out_width, uint32_t *out_height) {
    drm_mode_crtc crtc = {0};

    crtc.crtc_id = crtc_id;

    if (ioctl(fd, DRM_IOCTL_MODE_GETCRTC, &crtc) < 0) return -1;
    if (!crtc.mode_valid || crtc.fb_id == 0) return -1;

    drm_mode_fb_cmd fb = {0};
    fb.fb_id = crtc.fb_id;

    if (ioctl(fd, DRM_IOCTL_MODE_GETFB, &fb) < 0) return -1;
    if (fb.width == 0 || fb.height == 0 || fb.pitch == 0) return -1;
    if (fb.bpp != 16 && fb.bpp != 24 && fb.bpp != 32) return -1;

    const size_t map_size = (size_t) fb.pitch * fb.height;

    int prime_fd = -1;
    uint8_t *mapped = map_gem_handle(fd, fb.handle, map_size, &prime_fd);
    if (mapped == MAP_FAILED) return -1;

    uint8_t *mem = malloc(map_size);
    if (mem) memcpy(mem, mapped, map_size);
    munmap(mapped, map_size);
    if (prime_fd >= 0) close(prime_fd);
    if (!mem) return -1;

    if (buffer_is_blank(mem, map_size)) {
        free(mem);
        return -1;
    }

    const size_t rgb_size = (size_t) fb.width * fb.height * 3U;
    uint8_t *rgb = malloc(rgb_size);
    if (!rgb) {
        free(mem);
        return -1;
    }

    convert_drm(rgb, mem, fb.width, fb.height, fb.pitch, fb.bpp);
    free(mem);

    *out = rgb;
    *out_width = fb.width;
    *out_height = fb.height;
    return 0;
}

static int grab_drm_card(const char *card_path, uint8_t **out, uint32_t *width, uint32_t *height) {
    const int fd = open(card_path, O_RDWR);
    if (fd < 0) return -1;

    drm_mode_card_res res;
    uint32_t crtc_ids[DRM_MAX_CRTCS];

    memset(&res, 0, sizeof(res));
    memset(crtc_ids, 0, sizeof(crtc_ids));

    res.crtc_id_ptr = (uintptr_t) crtc_ids;
    res.count_crtcs = DRM_MAX_CRTCS;

    if (ioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &res) < 0) {
        close(fd);
        return -1;
    }

    if (res.count_crtcs == 0) {
        close(fd);
        return -1;
    }

    uint32_t limit = res.count_crtcs;
    if (limit > DRM_MAX_CRTCS) limit = DRM_MAX_CRTCS;

    for (uint32_t i = 0; i < limit; i++) {
        if (crtc_ids[i] == 0) continue;

        if (grab_drm_crtc(fd, crtc_ids[i], out, width, height) == 0) {
            close(fd);
            return 0;
        }
    }

    close(fd);
    return -1;
}

static int grab_drm(uint8_t **out, uint32_t *width, uint32_t *height) {
    static const char *cards[DRM_MAX_CARDS] = {
        "/dev/dri/card0",
        "/dev/dri/card1",
        "/dev/dri/card2",
        "/dev/dri/card3",
    };

    for (size_t i = 0; i < DRM_MAX_CARDS; i++) {
        if (access(cards[i], R_OK) != 0) continue;
        if (grab_drm_card(cards[i], out, width, height) == 0) return 0;
    }

    return -1;
}

static void convert_mugl(uint8_t *dst, const uint8_t *src, const uint32_t width, const uint32_t height) {
    for (uint32_t y = 0; y < height; y++) {
        const uint8_t *row = src + (size_t) (height - 1U - y) * width * 4U;
        uint8_t *out = dst + (size_t) y * width * 3U;
        for (uint32_t x = 0; x < width; x++) {
            out[x * 3U] = row[x * 4U];
            out[x * 3U + 1U] = row[x * 4U + 1U];
            out[x * 3U + 2U] = row[x * 4U + 2U];
        }
    }
}

static int mugl_wait_frame(mugl_frame_header *frame, const uint32_t request) {
    for (int waited = 0; waited < MUGL_WAIT_MS * 1000; waited += MUGL_POLL_US) {
        const uint32_t served = __atomic_load_n(&frame->served, __ATOMIC_ACQUIRE);
        if ((int32_t) (served - request) >= 0) return 1;
        usleep(MUGL_POLL_US);
    }
    return __atomic_load_n(&frame->seq, __ATOMIC_ACQUIRE) != 0;
}

static int grab_mugl(uint8_t **out, uint32_t *out_width, uint32_t *out_height) {
    const int fd = open(MUGL_FRAME_PATH, O_RDWR | O_CLOEXEC);
    if (fd < 0) return -1;

    struct stat st;
    if (fstat(fd, &st) != 0 || (size_t) st.st_size < MUGL_FRAME_DATA) {
        close(fd);
        return -1;
    }

    const size_t size = (size_t) st.st_size;
    uint8_t *map = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (map == MAP_FAILED) return -1;

    mugl_frame_header *frame = (mugl_frame_header *) map;
    const uint32_t width = frame->width;
    const uint32_t height = frame->height;
    const size_t pixels = (size_t) width * height;
    int ok = __atomic_load_n(&frame->magic, __ATOMIC_ACQUIRE) == MUGL_FRAME_MAGIC && width && height
             && size >= MUGL_FRAME_DATA + pixels * 4U && (kill((pid_t) frame->server_pid, 0) == 0 || errno == EPERM);

    uint8_t *rgb = ok ? malloc(pixels * 3U) : NULL;
    ok = rgb != NULL;

    if (ok) {
        const uint32_t request = __atomic_add_fetch(&frame->request, 1, __ATOMIC_ACQ_REL);
        ok = mugl_wait_frame(frame, request);
    }

    int copied = 0;
    for (int attempt = 0; ok && !copied && attempt < MUGL_ATTEMPTS; attempt++) {
        const uint32_t before = __atomic_load_n(&frame->seq, __ATOMIC_ACQUIRE);
        if (before & 1U) {
            usleep(MUGL_POLL_US);
            continue;
        }
        convert_mugl(rgb, map + MUGL_FRAME_DATA, width, height);
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        copied = __atomic_load_n(&frame->seq, __ATOMIC_ACQUIRE) == before;
    }

    munmap(map, size);
    if (!copied) {
        free(rgb);
        return -1;
    }

    *out = rgb;
    *out_width = width;
    *out_height = height;
    return 0;
}

int screenshot_write_rgb(const char *path, uint8_t *rgb, const uint32_t width, const uint32_t height) {
    if (!path || !*path || !rgb || !width || !height) return -1;

    stbi_write_png_compression_level = 1;
    stbi_write_force_png_filter = 0;

    return stbi_write_png(path, (int) width, (int) height, 3, rgb, (int) (width * 3U)) ? 0 : -1;
}

int screenshot_save_renderer(SDL_Renderer *renderer, const char *path, const screenshot_hue hue) {
    if (!renderer || !path || !*path) return -1;

    hue_red = hue.red;
    hue_green = hue.green;
    hue_blue = hue.blue;

    int width = 0, height = 0;
    SDL_Texture *target = SDL_GetRenderTarget(renderer);

    if (target) {
        if (!mu_texture_query(target, NULL, NULL, &width, &height)) return -1;
    } else if (!SDL_GetCurrentRenderOutputSize(renderer, &width, &height)) {
        return -1;
    }

    if (width <= 0 || height <= 0) return -1;

    const size_t pixel_count = (size_t) width * (size_t) height;
    uint8_t *rgb = malloc(pixel_count * 3);
    if (!rgb) return -1;

    SDL_FlushRenderer(renderer);
    if (!mu_render_read_pixels(renderer, NULL, SDL_PIXELFORMAT_RGB24, rgb, width * 3)) {
        free(rgb);
        return -1;
    }

    const int ret = png_write(path, rgb, (uint32_t) width, (uint32_t) height);
    free(rgb);
    return ret;
}

int screenshot_grab(const screenshot_mode mode, uint8_t **rgb, uint32_t *width, uint32_t *height) {
    if (!rgb || !width || !height) return -1;
    *rgb = NULL;

    switch (mode) {
        case screenshot_fbdev:
            return grab_fbdev(rgb, width, height);
        case screenshot_drm:
            return grab_drm(rgb, width, height);
        case screenshot_auto:
        default:
            if (grab_mugl(rgb, width, height) == 0) return 0;
            if (grab_drm(rgb, width, height) == 0) return 0;
            return grab_fbdev(rgb, width, height);
    }
}

int screenshot_save(const char *path, const screenshot_mode mode, const screenshot_hue hue) {
    if (!path || !*path) return -1;

    hue_red = hue.red;
    hue_green = hue.green;
    hue_blue = hue.blue;

    uint8_t *rgb = NULL;
    uint32_t width = 0;
    uint32_t height = 0;
    if (screenshot_grab(mode, &rgb, &width, &height) != 0) return -1;

    const int ret = png_write(path, rgb, width, height);
    free(rgb);

    if (ret != 0) unlink(path);
    return ret;
}
