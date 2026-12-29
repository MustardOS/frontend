#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include <common/platform/fbdev.h>

#define EASE_MS     50
#define CREEP_MS    200
#define REPAIR_MS   500
#define LIFETIME_MS 60000
#define MAX_PAGES   4
#define EASE        0.25
#define CREEP_RATE  0.08
#define CREEP_SHARE 0.6

typedef struct {
    int fd;
    uint8_t *mem;
    size_t mem_size;
    size_t page_size;
    int pages;
    int width;
    int height;
    int stride;
    int bytes;
    int buffered;
    struct fb_var_screeninfo var;
} fb_t;

typedef struct {
    int x;
    int y;
    int w;
    int h;
} rect_t;

static volatile sig_atomic_t running = 1;

static void stop(const int sig) {
    (void) sig;
    running = 0;
}

static void usage(const char *name) {
    fprintf(
        stderr,
        "Usage: %s [options] PROGRESS_FILE STOP_PATH...\n\n"
        "Draws a progress bar on the framebuffer until any STOP_PATH exists.\n"
        "PROGRESS_FILE holds a percentage that only moves the bar forward.\n\n"
        "Options:\n"
        "  -f PATH     Framebuffer device, default /dev/fb0\n"
        "  -r DEGREES  Screen rotation: 0, 90, 180 or 270\n"
        "  -y PERCENT  Bar centre as a percentage of the screen height, or top, default 68\n"
        "  -w PERCENT  Bar width as a percentage of the screen width, default 50\n"
        "  -H PIXELS   Bar height, default 10\n"
        "  -c RRGGBB   Fill colour, or auto for white or black against the screen, default D9AE0F\n"
        "  -t RRGGBB   Track colour, or none, default 3C3C3C\n",
        name
    );
}

static int parse_colour(const char *s, uint8_t rgb[3]) {
    if (*s == '#') s++;
    if (strlen(s) != 6) return -1;

    char *end = NULL;
    const unsigned long v = strtoul(s, &end, 16);
    if (!end || *end) return -1;

    rgb[0] = (uint8_t) (v >> 16);
    rgb[1] = (uint8_t) (v >> 8);
    rgb[2] = (uint8_t) v;
    return 0;
}

static int parse_int(const char *s, const int lo, const int hi, int *out) {
    char *end = NULL;
    errno = 0;
    const long v = strtol(s, &end, 10);
    if (errno || !end || *end || v < lo || v > hi) return -1;
    *out = (int) v;
    return 0;
}

static uint32_t pack(const fb_t *fb, const uint8_t rgb[3]) {
    const struct fb_bitfield *f[3] = {&fb->var.red, &fb->var.green, &fb->var.blue};
    uint32_t px = 0;

    for (int i = 0; i < 3; i++) {
        if (!f[i]->length) continue;
        const uint32_t max = (1u << f[i]->length) - 1u;
        px |= ((uint32_t) rgb[i] * max + 127u) / 255u << f[i]->offset;
    }

    if (fb->var.transp.length) px |= ((1u << fb->var.transp.length) - 1u) << fb->var.transp.offset;
    return px;
}

static uint32_t read_pixel(const fb_t *fb, const size_t off) {
    uint8_t raw[4] = {0};

    if (fb->mem) {
        memcpy(raw, fb->mem + off, (size_t) fb->bytes);
    } else if (pread(fb->fd, raw, (size_t) fb->bytes, (off_t) off) != fb->bytes) {
        return 0;
    }

    if (fb->bytes == 2) return (uint32_t) raw[0] | (uint32_t) raw[1] << 8;
    if (fb->bytes == 3) return (uint32_t) raw[0] | (uint32_t) raw[1] << 8 | (uint32_t) raw[2] << 16;

    uint32_t px;
    memcpy(&px, raw, sizeof(px));
    return px;
}

static uint32_t channel(const uint32_t px, const struct fb_bitfield *f) {
    if (!f->length) return 0;
    const uint32_t max = (1u << f->length) - 1u;
    return ((px >> f->offset & max) * 255u + max / 2u) / max;
}

static int open_fb(const char *path, fb_t *fb) {
    memset(fb, 0, sizeof(*fb));

    fb->fd = open(path, O_RDWR | O_CLOEXEC);
    if (fb->fd < 0) return -1;

    struct fb_fix_screeninfo fix;
    if (ioctl(fb->fd, FBIOGET_FSCREENINFO, &fix) < 0 || ioctl(fb->fd, FBIOGET_VSCREENINFO, &fb->var) < 0) return -1;

    const int bpp = (int) fb->var.bits_per_pixel;
    if (bpp != 16 && bpp != 24 && bpp != 32) return -1;

    fb->bytes = bpp / 8;
    fb->stride = (int) fix.line_length;
    fb->mem_size = fix.smem_len;
    fb->width = (int) fb->var.xres;
    fb->height = (int) fb->var.yres;

    const int row = fb->stride / fb->bytes;
    if (row < fb->width && row == fb->height) {
        fb->width = (int) fb->var.yres;
        fb->height = (int) fb->var.xres;
    }

    fb->page_size = (size_t) fb->stride * (size_t) fb->height;
    if (!fb->page_size || fb->page_size > fb->mem_size) return -1;

    size_t pages = fb->mem_size / fb->page_size;
    if (fb->var.yres && fb->var.yres_virtual >= fb->var.yres && fb->var.yres_virtual / fb->var.yres < pages) {
        pages = fb->var.yres_virtual / fb->var.yres;
    }
    if (pages > MAX_PAGES) pages = MAX_PAGES;
    fb->pages = pages ? (int) pages : 1;

    fb->buffered = fbdev_needs_copy(path, fix.id);
    if (!fb->buffered) {
        fb->mem = mmap(NULL, fb->mem_size, PROT_READ | PROT_WRITE, MAP_SHARED, fb->fd, 0);
        if (fb->mem == MAP_FAILED) {
            fb->mem = NULL;
            fb->buffered = 1;
        }
    }

    return 0;
}

static rect_t to_fb(const fb_t *fb, const int rotate, const rect_t r) {
    const int lw = (rotate == 90 || rotate == 270) ? fb->height : fb->width;
    const int lh = (rotate == 90 || rotate == 270) ? fb->width : fb->height;

    switch (rotate) {
        case 90:
            return (rect_t) {lh - r.y - r.h, r.x, r.h, r.w};
        case 180:
            return (rect_t) {lw - r.x - r.w, lh - r.y - r.h, r.w, r.h};
        case 270:
            return (rect_t) {r.y, lw - r.x - r.w, r.h, r.w};
        default:
            return r;
    }
}

static int dark_under(const fb_t *fb, const int rotate, const rect_t logical) {
    const rect_t r = to_fb(fb, rotate, logical);
    const size_t page = (size_t) fb->var.yoffset * (size_t) fb->stride;
    uint64_t sum = 0;
    uint32_t count = 0;

    for (int y = r.y; y < r.y + r.h; y++) {
        if (y < 0 || y >= fb->height) continue;
        for (int x = r.x; x < r.x + r.w; x += 4) {
            if (x < 0 || x >= fb->width) continue;
            const size_t off = page + (size_t) y * fb->stride + (size_t) x * fb->bytes;
            if (off + (size_t) fb->bytes > fb->mem_size) continue;

            const uint32_t px = read_pixel(fb, off);
            sum += 299u * channel(px, &fb->var.red) + 587u * channel(px, &fb->var.green)
                   + 114u * channel(px, &fb->var.blue);
            count++;
        }
    }

    return !count || sum / count < 128000u;
}

static void fill(const fb_t *fb, const int rotate, const rect_t logical, const uint32_t px, uint8_t *row) {
    if (logical.w <= 0 || logical.h <= 0) return;

    rect_t r = to_fb(fb, rotate, logical);
    if (r.x < 0) {
        r.w += r.x;
        r.x = 0;
    }
    if (r.y < 0) {
        r.h += r.y;
        r.y = 0;
    }
    if (r.x + r.w > fb->width) r.w = fb->width - r.x;
    if (r.y + r.h > fb->height) r.h = fb->height - r.y;
    if (r.w <= 0 || r.h <= 0) return;

    for (int i = 0; i < r.w; i++)
        memcpy(row + (size_t) i * fb->bytes, &px, (size_t) fb->bytes);

    const size_t len = (size_t) r.w * (size_t) fb->bytes;
    for (int page = 0; page < fb->pages; page++) {
        for (int y = r.y; y < r.y + r.h; y++) {
            const size_t off = (size_t) page * fb->page_size + (size_t) y * fb->stride + (size_t) r.x * fb->bytes;
            if (off + len > fb->mem_size) continue;

            if (fb->mem) {
                memcpy(fb->mem + off, row, len);
            } else if (pwrite(fb->fd, row, len, (off_t) off) < 0 && errno != EINTR) {
                return;
            }
        }
    }
}

static int read_target(const char *path, int *fd, int *target) {
    if (*fd < 0) *fd = open(path, O_RDONLY | O_CLOEXEC);
    if (*fd < 0) return -1;

    char buf[16];
    const ssize_t n = pread(*fd, buf, sizeof(buf) - 1, 0);
    if (n <= 0) return -1;

    buf[n] = '\0';
    char *end = NULL;
    const long v = strtol(buf, &end, 10);
    if (end == buf) return -1;

    *target = v < 0 ? 0 : v > 100 ? 100 : (int) v;
    return 0;
}

static int stopped(char *const *paths, const int count) {
    for (int i = 0; i < count; i++) {
        if (access(paths[i], F_OK) == 0) return 1;
    }
    return 0;
}

int main(const int argc, char *argv[]) {
    const char *fb_path = "/dev/fb0";
    int rotate = 0;
    int centre_pct = 68;
    int top = 0;
    int auto_colour = 0;
    int track = 1;
    int width_pct = 50;
    int bar_h = 10;
    uint8_t fill_rgb[3] = {0xD9, 0xAE, 0x0F};
    uint8_t track_rgb[3] = {0x3C, 0x3C, 0x3C};

    for (int opt; (opt = getopt(argc, argv, "f:r:y:w:H:c:t:h")) != -1;) {
        int bad = 0;
        switch (opt) {
            case 'f':
                fb_path = optarg;
                break;
            case 'r':
                bad = parse_int(optarg, 0, 270, &rotate) || rotate % 90;
                break;
            case 'y':
                top = strcmp(optarg, "top") == 0;
                bad = !top && parse_int(optarg, 0, 100, &centre_pct);
                break;
            case 'w':
                bad = parse_int(optarg, 1, 100, &width_pct);
                break;
            case 'H':
                bad = parse_int(optarg, 1, 64, &bar_h);
                break;
            case 'c':
                auto_colour = strcmp(optarg, "auto") == 0;
                bad = !auto_colour && parse_colour(optarg, fill_rgb);
                break;
            case 't':
                track = strcmp(optarg, "none") != 0;
                bad = track && parse_colour(optarg, track_rgb);
                break;
            case 'h':
                usage(argv[0]);
                return 0;
            default:
                bad = 1;
                break;
        }
        if (bad) {
            usage(argv[0]);
            return 2;
        }
    }

    if (argc - optind < 2) {
        usage(argv[0]);
        return 2;
    }

    const char *progress_path = argv[optind];
    char *const *stop_paths = argv + optind + 1;
    const int stop_count = argc - optind - 1;

    struct sigaction sa = {.sa_handler = stop};
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);

    if (stopped(stop_paths, stop_count)) return 0;

    fb_t fb;
    if (open_fb(fb_path, &fb) != 0) {
        fprintf(stderr, "mubootbar: cannot use %s\n", fb_path);
        return 1;
    }

    const int lw = (rotate == 90 || rotate == 270) ? fb.height : fb.width;
    const int lh = (rotate == 90 || rotate == 270) ? fb.width : fb.height;

    rect_t bar;
    bar.w = lw * width_pct / 100;
    bar.h = bar_h;
    bar.x = (lw - bar.w) / 2;
    bar.y = top ? 0 : lh * centre_pct / 100 - bar_h / 2;

    if (auto_colour) {
        const uint8_t shade = dark_under(&fb, rotate, bar) ? 0xFF : 0x00;
        memset(fill_rgb, shade, sizeof(fill_rgb));
    }

    const uint32_t fill_px = pack(&fb, fill_rgb);
    const uint32_t track_px = pack(&fb, track_rgb);

    uint8_t *row = malloc((size_t) (fb.width > fb.height ? fb.width : fb.height) * (size_t) fb.bytes);
    if (!row) return 1;

    int progress_fd = -1;
    int target = 0;
    double shown = 0.0;
    int drawn = -1;
    int since_repair = REPAIR_MS;

    for (int elapsed = 0; running && elapsed < LIFETIME_MS;) {
        int value;
        if (read_target(progress_path, &progress_fd, &value) == 0 && value > target) target = value;

        int step = CREEP_MS;
        if (shown < target) {
            shown += (target - shown) * EASE;
            if (target - shown < 0.05) shown = target;
            step = EASE_MS;
        } else {
            const double ceiling = target + (100 - target) * CREEP_SHARE;
            if (shown < ceiling) shown += (ceiling - shown) * CREEP_RATE;
        }

        const int filled = (int) (bar.w * shown / 100.0);
        if (filled != drawn || since_repair >= REPAIR_MS) {
            if (stopped(stop_paths, stop_count)) break;

            fill(&fb, rotate, (rect_t) {bar.x, bar.y, filled, bar.h}, fill_px, row);
            if (track) fill(&fb, rotate, (rect_t) {bar.x + filled, bar.y, bar.w - filled, bar.h}, track_px, row);
            drawn = filled;
            since_repair = 0;
        }

        const struct timespec tick = {step / 1000, (long) (step % 1000) * 1000000L};
        nanosleep(&tick, NULL);
        elapsed += step;
        since_repair += step;
    }

    if (progress_fd >= 0) close(progress_fd);
    free(row);
    if (fb.mem) munmap(fb.mem, fb.mem_size);
    close(fb.fd);

    return 0;
}
