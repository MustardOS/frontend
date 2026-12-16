#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <drm/drm.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_mode.h>
#include <SDL2/SDL_syswm.h>
#include <common/runtime/init.h>
#include <common/runtime/log.h>
#include <common/platform/device.h>
#include <common/platform/display.h>
#include "scanout.h"
#include "store_copy.h"

enum { scanout_buffers = 3, scanout_max_props = 16, scanout_max_planes = 16, scanout_flip_wait_ms = 100 };

enum { scanout_fill_tries = 5, scanout_fill_slack_pct = 4 };

enum { plane_type_overlay = 0, plane_type_primary = 1 };

typedef struct {
    uint32_t fb_id;
    uint32_t crtc_id;
    uint32_t src_x;
    uint32_t src_y;
    uint32_t src_w;
    uint32_t src_h;
    uint32_t crtc_x;
    uint32_t crtc_y;
    uint32_t crtc_w;
    uint32_t crtc_h;
} plane_props;

typedef struct {
    uint32_t handle;
    uint32_t fb_id;
    uint32_t pitch;
    uint64_t size;
    uint8_t *map;
    uint32_t offsets[3];
    uint32_t pitches[3];
} dumb_buffer;

static int drm_fd = -1;
static int probed = 0;
static int usable = 0;
static int active = 0;

static uint32_t crtc_id = 0;
static int display_crtc_index = -1;
static uint32_t mode_w = 0;
static uint32_t mode_h = 0;
static uint32_t connector_id = 0;
static uint32_t crtc_active_prop = 0;
static uint32_t crtc_mode_prop = 0;
static uint32_t connector_crtc_prop = 0;
static uint32_t mode_blob = 0;
static uint32_t primary_id = 0;
static uint32_t primary_fb = 0;
static plane_props primary_props;

static uint32_t plane_ids[scanout_max_planes];
static int plane_count = 0;
static uint32_t scaler_id = 0;
static plane_props scaler_props;

static dumb_buffer buffers[scanout_buffers];
static int buf_w = 0;
static int buf_h = 0;
static uint32_t buf_format = 0;
static unsigned buf_bpp = 0;
static int buf_planar = 0;
static int back = 0;
static int latest = -1;
static int shown = -1;
static int previous = -1;
static int ready = 0;
static int frame_w = 0;
static int frame_h = 0;
static int org_x = 0;
static int org_y = 0;
static int filled = 0;
static int lend_ok = 1;
static unsigned layout_gen = 1;
static unsigned buffer_gen[scanout_buffers];

typedef struct {
    int buf_w;
    int buf_h;
    int org_x;
    int org_y;
    int filled;
    SDL_Rect src;
    SDL_Rect dst;
} scanout_layout;

static SDL_Rect cur_src;
static SDL_Rect cur_dst;
static SDL_Rect committed_src;
static SDL_Rect committed_dst;
static SDL_Rect req_src;
static SDL_Rect req_dst;
static SDL_Rect failed_src;
static SDL_Rect failed_dst;
static uint32_t failed_format = 0;

typedef struct {
    uint32_t objs[4];
    uint32_t counts[4];
    uint32_t props[4 * scanout_max_props];
    uint64_t values[4 * scanout_max_props];
    int obj_count;
    int prop_count;
} atomic_req;

static void req_add(atomic_req *req, const uint32_t obj, const uint32_t prop, const uint64_t value) {
    if (!prop) return;

    if (req->obj_count == 0 || req->objs[req->obj_count - 1] != obj) {
        if (req->obj_count == 4) return;
        req->objs[req->obj_count] = obj;
        req->counts[req->obj_count] = 0;
        req->obj_count++;
    }

    if (req->prop_count == 4 * scanout_max_props) return;
    req->props[req->prop_count] = prop;
    req->values[req->prop_count] = value;
    req->prop_count++;
    req->counts[req->obj_count - 1]++;
}

static int req_commit(const atomic_req *req, const uint32_t flags, const uint64_t user_data) {
    struct drm_mode_atomic atomic = {
        .flags = flags,
        .count_objs = (uint32_t) req->obj_count,
        .objs_ptr = (uint64_t) (uintptr_t) req->objs,
        .count_props_ptr = (uint64_t) (uintptr_t) req->counts,
        .props_ptr = (uint64_t) (uintptr_t) req->props,
        .prop_values_ptr = (uint64_t) (uintptr_t) req->values,
        .user_data = user_data,
    };

    return ioctl(drm_fd, DRM_IOCTL_MODE_ATOMIC, &atomic) == 0 ? 0 : -errno;
}

static int object_props(const uint32_t obj, const uint32_t type, uint32_t *ids, uint64_t *values, uint32_t max) {
    struct drm_mode_obj_get_properties get = {.obj_id = obj, .obj_type = type};
    if (ioctl(drm_fd, DRM_IOCTL_MODE_OBJ_GETPROPERTIES, &get) != 0) return -1;
    if (get.count_props > max) get.count_props = max;

    get.props_ptr = (uint64_t) (uintptr_t) ids;
    get.prop_values_ptr = (uint64_t) (uintptr_t) values;
    if (ioctl(drm_fd, DRM_IOCTL_MODE_OBJ_GETPROPERTIES, &get) != 0) return -1;

    return (int) get.count_props;
}

static uint32_t find_obj_prop(const uint32_t obj, const uint32_t type, const char *name, uint64_t *value) {
    uint32_t ids[64];
    uint64_t values[64];
    const int count = object_props(obj, type, ids, values, 64);

    for (int i = 0; i < count; i++) {
        struct drm_mode_get_property prop = {.prop_id = ids[i]};
        if (ioctl(drm_fd, DRM_IOCTL_MODE_GETPROPERTY, &prop) != 0) continue;
        if (strcmp(prop.name, name) != 0) continue;
        if (value) *value = values[i];
        return ids[i];
    }

    return 0;
}

static uint32_t find_prop(const uint32_t obj, const char *name, uint64_t *value) {
    return find_obj_prop(obj, DRM_MODE_OBJECT_PLANE, name, value);
}

static int load_plane_props(const uint32_t plane, plane_props *props) {
    props->fb_id = find_prop(plane, "FB_ID", NULL);
    props->crtc_id = find_prop(plane, "CRTC_ID", NULL);
    props->src_x = find_prop(plane, "SRC_X", NULL);
    props->src_y = find_prop(plane, "SRC_Y", NULL);
    props->src_w = find_prop(plane, "SRC_W", NULL);
    props->src_h = find_prop(plane, "SRC_H", NULL);
    props->crtc_x = find_prop(plane, "CRTC_X", NULL);
    props->crtc_y = find_prop(plane, "CRTC_Y", NULL);
    props->crtc_w = find_prop(plane, "CRTC_W", NULL);
    props->crtc_h = find_prop(plane, "CRTC_H", NULL);

    return props->fb_id && props->crtc_id && props->src_w && props->src_h && props->crtc_w && props->crtc_h;
}

static void req_plane(
    atomic_req *req, const uint32_t plane, const plane_props *props, const uint32_t fb, const SDL_Rect *src,
    const SDL_Rect *dst
) {
    req_add(req, plane, props->fb_id, fb);
    req_add(req, plane, props->crtc_id, fb ? crtc_id : 0);
    if (!fb) return;

    req_add(req, plane, props->src_x, (uint64_t) src->x << 16);
    req_add(req, plane, props->src_y, (uint64_t) src->y << 16);
    req_add(req, plane, props->src_w, (uint64_t) src->w << 16);
    req_add(req, plane, props->src_h, (uint64_t) src->h << 16);
    req_add(req, plane, props->crtc_x, (uint64_t) (uint32_t) dst->x);
    req_add(req, plane, props->crtc_y, (uint64_t) (uint32_t) dst->y);
    req_add(req, plane, props->crtc_w, (uint64_t) dst->w);
    req_add(req, plane, props->crtc_h, (uint64_t) dst->h);
}

static int plane_has_format(const uint32_t plane, const uint32_t format, uint32_t *possible_crtcs) {
    uint32_t formats[64];
    struct drm_mode_get_plane get = {.plane_id = plane};
    if (ioctl(drm_fd, DRM_IOCTL_MODE_GETPLANE, &get) != 0) return 0;
    if (possible_crtcs) *possible_crtcs = get.possible_crtcs;
    if (get.count_format_types > 64) get.count_format_types = 64;

    get.format_type_ptr = (uint64_t) (uintptr_t) formats;
    if (ioctl(drm_fd, DRM_IOCTL_MODE_GETPLANE, &get) != 0) return 0;

    for (uint32_t i = 0; i < get.count_format_types; i++)
        if (formats[i] == format) return 1;

    return 0;
}

static int crtc_index(void) {
    uint32_t crtcs[8];
    struct drm_mode_card_res res = {0};
    if (ioctl(drm_fd, DRM_IOCTL_MODE_GETRESOURCES, &res) != 0) return -1;
    if (res.count_crtcs > 8) res.count_crtcs = 8;

    struct drm_mode_card_res list = {.crtc_id_ptr = (uint64_t) (uintptr_t) crtcs, .count_crtcs = res.count_crtcs};
    if (ioctl(drm_fd, DRM_IOCTL_MODE_GETRESOURCES, &list) != 0) return -1;

    for (uint32_t i = 0; i < list.count_crtcs && i < 8; i++)
        if (crtcs[i] == crtc_id) return (int) i;

    return -1;
}

static int probe(void) {
    if (probed) return usable;
    probed = 1;

#if defined(SDL_VIDEO_DRIVER_KMSDRM)
    SDL_SysWMinfo info;
    SDL_VERSION(&info.version);
    SDL_Window *window = display_get_window();
    if (!window || !SDL_GetWindowWMInfo(window, &info) || info.subsystem != SDL_SYSWM_KMSDRM) {
        LOG_INFO(mux_module, "Hardware scaler unavailable: the display is not KMS");
        return 0;
    }
    drm_fd = info.info.kmsdrm.drm_fd;
#endif
    if (drm_fd < 0) {
        LOG_INFO(mux_module, "Hardware scaler unavailable: no KMS device");
        return 0;
    }

    struct drm_set_client_cap cap = {.capability = DRM_CLIENT_CAP_UNIVERSAL_PLANES, .value = 1};
    if (ioctl(drm_fd, DRM_IOCTL_SET_CLIENT_CAP, &cap) != 0) return 0;
    cap.capability = DRM_CLIENT_CAP_ATOMIC;
    if (ioctl(drm_fd, DRM_IOCTL_SET_CLIENT_CAP, &cap) != 0) {
        LOG_INFO(mux_module, "Hardware scaler unavailable: atomic KMS refused");
        return 0;
    }

    uint32_t ids[scanout_max_planes];
    struct drm_mode_get_plane_res res = {0};
    if (ioctl(drm_fd, DRM_IOCTL_MODE_GETPLANERESOURCES, &res) != 0) return 0;
    if (res.count_planes > scanout_max_planes) res.count_planes = scanout_max_planes;
    res.plane_id_ptr = (uint64_t) (uintptr_t) ids;
    if (ioctl(drm_fd, DRM_IOCTL_MODE_GETPLANERESOURCES, &res) != 0) return 0;

    for (uint32_t i = 0; i < res.count_planes && i < scanout_max_planes; i++) {
        uint64_t type = plane_type_overlay;
        find_prop(ids[i], "type", &type);

        struct drm_mode_get_plane plane = {.plane_id = ids[i]};
        if (ioctl(drm_fd, DRM_IOCTL_MODE_GETPLANE, &plane) != 0) continue;

        if (type == plane_type_primary && plane.crtc_id && plane.fb_id && !primary_id) {
            primary_id = ids[i];
            crtc_id = plane.crtc_id;
        } else if (type == plane_type_overlay) {
            plane_ids[plane_count++] = ids[i];
        }
    }

    if (!primary_id || !plane_count || !load_plane_props(primary_id, &primary_props)) {
        LOG_INFO(mux_module, "Hardware scaler unavailable: no overlay plane");
        return 0;
    }

    struct drm_mode_crtc crtc = {.crtc_id = crtc_id};
    if (ioctl(drm_fd, DRM_IOCTL_MODE_GETCRTC, &crtc) != 0 || !crtc.mode_valid) return 0;
    mode_w = crtc.mode.hdisplay;
    mode_h = crtc.mode.vdisplay;

    struct drm_mode_create_blob blob = {.data = (uint64_t) (uintptr_t) &crtc.mode, .length = sizeof(crtc.mode)};
    if (ioctl(drm_fd, DRM_IOCTL_MODE_CREATEPROPBLOB, &blob) != 0) return 0;
    mode_blob = blob.blob_id;

    crtc_active_prop = find_obj_prop(crtc_id, DRM_MODE_OBJECT_CRTC, "ACTIVE", NULL);
    crtc_mode_prop = find_obj_prop(crtc_id, DRM_MODE_OBJECT_CRTC, "MODE_ID", NULL);

    uint32_t connectors[8];
    struct drm_mode_card_res res_count = {0};
    if (ioctl(drm_fd, DRM_IOCTL_MODE_GETRESOURCES, &res_count) != 0) return 0;
    if (res_count.count_connectors > 8) res_count.count_connectors = 8;
    struct drm_mode_card_res res_list = {
        .connector_id_ptr = (uint64_t) (uintptr_t) connectors, .count_connectors = res_count.count_connectors
    };
    if (ioctl(drm_fd, DRM_IOCTL_MODE_GETRESOURCES, &res_list) != 0) return 0;

    for (uint32_t i = 0; i < res_list.count_connectors && i < 8; i++) {
        uint64_t bound = 0;
        const uint32_t prop = find_obj_prop(connectors[i], DRM_MODE_OBJECT_CONNECTOR, "CRTC_ID", &bound);
        if (prop && bound == crtc_id) {
            connector_id = connectors[i];
            connector_crtc_prop = prop;
            break;
        }
    }

    if (!crtc_active_prop || !crtc_mode_prop || !connector_id) {
        LOG_INFO(mux_module, "Hardware scaler unavailable: display connector not found");
        return 0;
    }

    display_crtc_index = crtc_index();
    if (display_crtc_index < 0) return 0;

    usable = 1;
    return 1;
}

static void free_buffers(void) {
    for (int i = 0; i < scanout_buffers; i++) {
        dumb_buffer *b = &buffers[i];
        if (b->map) munmap(b->map, b->size);
        if (b->fb_id) ioctl(drm_fd, DRM_IOCTL_MODE_RMFB, &b->fb_id);
        if (b->handle) {
            struct drm_mode_destroy_dumb destroy = {.handle = b->handle};
            ioctl(drm_fd, DRM_IOCTL_MODE_DESTROY_DUMB, &destroy);
        }
        memset(b, 0, sizeof(*b));
    }

    buf_w = 0;
    buf_h = 0;
    buf_format = 0;
    buf_planar = 0;
    frame_w = 0;
    frame_h = 0;
    org_x = 0;
    org_y = 0;
    filled = 0;
    lend_ok = 1;
    req_src = (SDL_Rect) {0};
    req_dst = (SDL_Rect) {0};
    latest = -1;
    shown = -1;
    previous = -1;
    ready = 0;
}

static int format_planar(const uint32_t format) {
    return format == DRM_FORMAT_YUV420;
}

static void clear_buffer(const int index) {
    dumb_buffer *b = &buffers[index];
    if (!buf_planar) {
        memset(b->map, 0, b->size);
        return;
    }

    memset(b->map, 16, b->offsets[1]);
    memset(b->map + b->offsets[1], 128, b->size - b->offsets[1]);
}

static int alloc_buffers(const int width, const int height, const uint32_t format, const unsigned bpp) {
    if (buf_w == width && buf_h == height && buf_format == format) return 1;

    free_buffers();
    const int planar = format_planar(format);
    buf_planar = planar;

    for (int i = 0; i < scanout_buffers; i++) {
        dumb_buffer *b = &buffers[i];
        struct drm_mode_create_dumb create = {
            .width = (uint32_t) width,
            .height = (uint32_t) (planar ? height + height / 2 : height),
            .bpp = planar ? 8 : bpp * 8
        };
        if (ioctl(drm_fd, DRM_IOCTL_MODE_CREATE_DUMB, &create) != 0) goto fail;
        b->handle = create.handle;
        b->pitch = create.pitch;
        b->size = create.size;
        b->pitches[0] = b->pitch;
        b->offsets[0] = 0;
        if (planar) {
            if (b->pitch & 1) goto fail;
            b->pitches[1] = b->pitches[2] = b->pitch / 2;
            b->offsets[1] = b->pitch * (uint32_t) height;
            b->offsets[2] = b->offsets[1] + b->pitches[1] * (uint32_t) (height / 2);
        }

        struct drm_mode_fb_cmd2 fb = {
            .width = (uint32_t) width,
            .height = (uint32_t) height,
            .pixel_format = format,
            .handles = {b->handle, planar ? b->handle : 0, planar ? b->handle : 0},
            .pitches = {b->pitches[0], b->pitches[1], b->pitches[2]},
            .offsets = {b->offsets[0], b->offsets[1], b->offsets[2]},
        };
        if (ioctl(drm_fd, DRM_IOCTL_MODE_ADDFB2, &fb) != 0) goto fail;
        b->fb_id = fb.fb_id;

        struct drm_mode_map_dumb map = {.handle = b->handle};
        if (ioctl(drm_fd, DRM_IOCTL_MODE_MAP_DUMB, &map) != 0) goto fail;
        void *ptr = mmap(NULL, b->size, PROT_READ | PROT_WRITE, MAP_SHARED, drm_fd, (off_t) map.offset);
        if (ptr == MAP_FAILED) goto fail;
        b->map = ptr;
        clear_buffer(i);
        buffer_gen[i] = layout_gen;
    }

    buf_w = width;
    buf_h = height;
    buf_format = format;
    buf_bpp = planar ? 1 : bpp;
    back = 0;
    return 1;

fail:
    LOG_WARN(mux_module, "Hardware scaler buffers could not be created: %s", strerror(errno));
    free_buffers();
    return 0;
}

static int same_rect(const SDL_Rect *a, const SDL_Rect *b) {
    return a->x == b->x && a->y == b->y && a->w == b->w && a->h == b->h;
}

static int choose_plane(const SDL_Rect *src, const SDL_Rect *dst) {

    for (int i = 0; i < plane_count; i++) {
        uint32_t possible = 0;
        if (!plane_has_format(plane_ids[i], buf_format, &possible)) continue;
        if (!(possible & (1u << display_crtc_index))) continue;

        plane_props props;
        if (!load_plane_props(plane_ids[i], &props)) continue;

        atomic_req req = {0};
        req_plane(&req, primary_id, &primary_props, 0, NULL, NULL);
        req_plane(&req, plane_ids[i], &props, buffers[0].fb_id, src, dst);
        if (req_commit(&req, DRM_MODE_ATOMIC_TEST_ONLY | DRM_MODE_ATOMIC_ALLOW_MODESET, 0) != 0) continue;

        const SDL_Rect half = {src->x, src->y, (src->w / 2) & ~1, src->h / 2};
        if (half.w < 4 || half.h < 4) continue;
        atomic_req scaled = {0};
        req_plane(&scaled, primary_id, &primary_props, 0, NULL, NULL);
        req_plane(&scaled, plane_ids[i], &props, buffers[0].fb_id, &half, dst);
        if (req_commit(&scaled, DRM_MODE_ATOMIC_TEST_ONLY | DRM_MODE_ATOMIC_ALLOW_MODESET, 0) != 0) continue;

        scaler_id = plane_ids[i];
        scaler_props = props;
        LOG_INFO(mux_module, "Hardware scaler on plane %u", scaler_id);
        return 1;
    }

    return 0;
}

static uint8_t *plane_origin(const int index, const int plane) {
    const dumb_buffer *b = &buffers[index];
    const int shift = plane ? 1 : 0;
    return b->map + b->offsets[plane] + (size_t) (org_y >> shift) * b->pitches[plane]
           + (size_t) (org_x >> shift) * buf_bpp;
}

static uint8_t *frame_origin(const int index) {
    return plane_origin(index, 0);
}

static void prepare_buffer(const int index) {
    if (buffer_gen[index] == layout_gen) return;
    clear_buffer(index);
    buffer_gen[index] = layout_gen;
}

static int exact_ratio(const int out_len, const int in_len) {
    if (device.screen.scaler_ratio_max <= 0) return 1;

    int a = out_len;
    int b = in_len;
    while (b) {
        const int t = a % b;
        a = b;
        b = t;
    }

    return out_len / a <= device.screen.scaler_ratio_max;
}

typedef struct {
    int pad;
    double err;
} fill_axis;

static int fill_candidates(const int src_len, const int dst_len, const int mode_len, const int step, fill_axis *best) {
    const double ideal = (double) mode_len * src_len / dst_len;
    const int low = (int) (ideal * (100 - scanout_fill_slack_pct) / 100.0);
    const int high = (int) (ideal * (100 + scanout_fill_slack_pct) / 100.0 + 1.0);
    int count = 0;

    for (int pad = low > src_len ? low : src_len; pad <= high; pad++) {
        if (pad % step || !exact_ratio(mode_len, pad)) continue;

        double err = (double) src_len * mode_len / pad - dst_len;
        if (err < 0) err = -err;

        int at = count < scanout_fill_tries ? count : scanout_fill_tries;
        while (at > 0 && best[at - 1].err > err) {
            if (at < scanout_fill_tries) best[at] = best[at - 1];
            at--;
        }
        if (at >= scanout_fill_tries) continue;
        best[at] = (fill_axis) {pad, err};
        if (count < scanout_fill_tries) count++;
    }

    return count;
}

static void
plain_layout(scanout_layout *l, const int width, const int height, const SDL_Rect *src, const SDL_Rect *dst) {
    l->buf_w = width;
    l->buf_h = height;
    l->org_x = 0;
    l->org_y = 0;
    l->filled = 0;
    l->src = *src;
    l->dst = *dst;
}

static void fill_layout(
    scanout_layout *l, const int width, const int height, const SDL_Rect *src, const SDL_Rect *dst, const fill_axis *ax,
    const fill_axis *ay, const int step
) {
    const int pad_w = ax->pad;
    const int pad_h = ay->pad;
    int cx = (int) ((double) dst->x * pad_w / mode_w + 0.5);
    int cy = (int) ((double) dst->y * pad_h / mode_h + 0.5);
    if (cx > pad_w - src->w) cx = pad_w - src->w;
    if (cy > pad_h - src->h) cy = pad_h - src->h;
    cx -= cx % step;
    cy -= cy % step;

    const int px = src->x > cx ? src->x - cx : 0;
    const int py = src->y > cy ? src->y - cy : 0;

    l->org_x = px + cx - src->x;
    l->org_y = py + cy - src->y;
    l->buf_w = px + pad_w > l->org_x + width ? px + pad_w : l->org_x + width;
    l->buf_h = py + pad_h > l->org_y + height ? py + pad_h : l->org_y + height;
    l->filled = 1;
    l->src = (SDL_Rect) {px, py, pad_w, pad_h};
    l->dst = (SDL_Rect) {0, 0, (int) mode_w, (int) mode_h};
}

static int test_layout(const scanout_layout *l) {
    atomic_req req = {0};
    req_plane(&req, primary_id, &primary_props, 0, NULL, NULL);
    req_plane(&req, scaler_id, &scaler_props, buffers[0].fb_id, &l->src, &l->dst);
    return req_commit(&req, DRM_MODE_ATOMIC_TEST_ONLY | DRM_MODE_ATOMIC_ALLOW_MODESET, 0) == 0;
}

static int plan_layout(
    scanout_layout *chosen, const int width, const int height, const uint32_t format, const unsigned bpp,
    const SDL_Rect *src, const SDL_Rect *dst
) {
    scanout_layout plain;
    plain_layout(&plain, width, height, src, dst);

    scanout_layout fills[scanout_fill_tries * scanout_fill_tries];
    int fill_count = 0;
    const int fills_screen = dst->x == 0 && dst->y == 0 && dst->w == (int) mode_w && dst->h == (int) mode_h;

    const int step = format_planar(format) ? 2 : 1;
    if (device.screen.scaler_fill && !fills_screen) {
        fill_axis ws[scanout_fill_tries];
        fill_axis hs[scanout_fill_tries];
        const int wc = fill_candidates(src->w, dst->w, (int) mode_w, step, ws);
        const int hc = fill_candidates(src->h, dst->h, (int) mode_h, step, hs);

        for (int sum = 0; sum <= wc + hc - 2; sum++) {
            for (int i = 0; i < wc; i++) {
                const int j = sum - i;
                if (j < 0 || j >= hc) continue;
                fill_layout(&fills[fill_count++], width, height, src, dst, &ws[i], &hs[j], step);
            }
        }
    }

    int need_w = plain.buf_w;
    int need_h = plain.buf_h;
    for (int i = 0; i < fill_count; i++) {
        if (fills[i].buf_w > need_w) need_w = fills[i].buf_w;
        if (fills[i].buf_h > need_h) need_h = fills[i].buf_h;
    }

    if (active && (buf_w != need_w || buf_h != need_h || buf_format != format)) {
        const void *unused_pixels;
        int unused_w, unused_h;
        size_t unused_pitch;
        scanout_leave(&unused_pixels, &unused_w, &unused_h, &unused_pitch);
    }

    if (!alloc_buffers(need_w, need_h, format, bpp)) return 0;
    for (int i = 0; !scaler_id && i < fill_count; i++)
        choose_plane(&fills[i].src, &fills[i].dst);
    if (!scaler_id && !choose_plane(&plain.src, &plain.dst)) return 0;

    for (int i = 0; i < fill_count; i++) {
        if (!test_layout(&fills[i])) continue;
        *chosen = fills[i];
        return 1;
    }

    if (!test_layout(&plain)) return 0;
    *chosen = plain;
    return 1;
}

static int buffer_holding(const void *data) {
    for (int i = 0; i < scanout_buffers; i++) {
        const uint8_t *map = buffers[i].map;
        if (map && (const uint8_t *) data >= map && (const uint8_t *) data < map + buffers[i].size) return i;
    }
    return -1;
}

int scanout_lend(const int width, const int height, const uint32_t drm_format, void **data, size_t *pitch) {
    if (!active || !lend_ok || frame_w != width || frame_h != height || buf_format != drm_format) return 0;

    for (int i = 0; i < scanout_buffers; i++) {
        const int candidate = (back + i) % scanout_buffers;
        if (candidate == shown || candidate == previous || (ready && candidate == latest)) continue;
        prepare_buffer(candidate);
        *data = frame_origin(candidate);
        *pitch = buffers[candidate].pitch;
        return 1;
    }
    return 0;
}

static void copy_rows(
    uint8_t *dst, const uint32_t dst_pitch, const void *src, const size_t src_pitch, const size_t row, const int h
) {
    if (dst_pitch == row && src_pitch == row) {
        store_copy(dst, src, row * (size_t) h);
        return;
    }

    for (int y = 0; y < h; y++)
        store_copy(dst + (size_t) y * dst_pitch, (const uint8_t *) src + (size_t) y * src_pitch, row);
}

static int take_planes(
    const uint8_t *const *planes, const size_t *pitches, const int width, const int height, const uint32_t drm_format,
    const unsigned bytes_per_pixel, const SDL_Rect *source, const SDL_Rect *output
) {
    const void *data = planes[0];
    const size_t pitch = pitches[0];
    const int planar = format_planar(drm_format);
    if (!data || width < 4 || height < 4 || !drm_format || !probe()) return 0;

    SDL_Rect src = *source;
    SDL_Rect dst = *output;
    src.w &= ~1;
    dst.w &= ~1;
    if (planar) {
        if ((width | height | src.x | src.y) & 1) return 0;
        src.h &= ~1;
    }
    if (src.w < 4 || src.h < 4 || dst.w < 4 || dst.h < 4) return 0;
    if (src.x < 0 || src.y < 0 || src.x + src.w > width || src.y + src.h > height) return 0;
    if (dst.x < 0 || dst.y < 0 || (uint32_t) (dst.x + dst.w) > mode_w || (uint32_t) (dst.y + dst.h) > mode_h) return 0;

    if (failed_format == drm_format && same_rect(&failed_src, &src) && same_rect(&failed_dst, &dst)) return 0;

    int lent = buffer_holding(data);
    if (lent >= 0
        && (data != frame_origin(lent) || !lend_ok || frame_w != width || frame_h != height || buf_format != drm_format
            || lent == shown || lent == previous))
        return 0;

    const int geometry_changed = !same_rect(&req_src, &src) || !same_rect(&req_dst, &dst) || buf_format != drm_format
                                 || frame_w != width || frame_h != height;

    void *held = NULL;
    if (!scaler_id || geometry_changed) {
        if (lent >= 0) {
            held = malloc(pitch * (size_t) height);
            if (!held) return 0;
            memcpy(held, data, pitch * (size_t) height);
            data = held;
            lent = -1;
        }

        scanout_layout layout;
        if (!plan_layout(&layout, width, height, drm_format, bytes_per_pixel, &src, &dst)) {
            free(held);
            failed_src = src;
            failed_dst = dst;
            failed_format = drm_format;
            LOG_INFO(mux_module, "Hardware scaler refused %dx%d to %dx%d", src.w, src.h, dst.w, dst.h);
            return 0;
        }

        if (layout.org_x != org_x || layout.org_y != org_y || layout.filled != filled
            || !same_rect(&layout.src, &cur_src))
            layout_gen++;

        org_x = layout.org_x;
        org_y = layout.org_y;
        filled = layout.filled;
        frame_w = width;
        frame_h = height;
        lend_ok = !planar && (!filled || (src.x == 0 && src.y == 0 && src.w == width && src.h == height));
        req_src = src;
        req_dst = dst;
        cur_src = layout.src;
        cur_dst = layout.dst;

        if (filled)
            LOG_INFO(
                mux_module, "Hardware scaler fills the screen: %dx%d inside %dx%d", src.w, src.h, layout.src.w,
                layout.src.h
            );
    }

    if (lent >= 0) {
        latest = lent;
        ready = 1;
        back = (lent + 1) % scanout_buffers;
        return 1;
    }

    for (int i = 0; i < scanout_buffers; i++) {
        const int candidate = (back + i) % scanout_buffers;
        if (candidate == shown || candidate == previous) continue;
        back = candidate;
        break;
    }

    prepare_buffer(back);
    dumb_buffer *b = &buffers[back];
    if (planar) {
        for (int p = 0; p < 3; p++) {
            const int shift = p ? 1 : 0;
            const int x = filled ? src.x >> shift : 0;
            const int y = filled ? src.y >> shift : 0;
            const int w = (filled ? src.w : width) >> shift;
            const int h = (filled ? src.h : height) >> shift;
            copy_rows(
                plane_origin(back, p) + (size_t) y * b->pitches[p] + x, b->pitches[p],
                planes[p] + (size_t) y * pitches[p] + x, pitches[p], (size_t) w, h
            );
        }
    } else if (filled) {
        const size_t offset = (size_t) src.x * bytes_per_pixel;
        copy_rows(
            frame_origin(back) + (size_t) src.y * b->pitch + offset, b->pitch,
            (const uint8_t *) data + (size_t) src.y * pitch + offset, pitch, (size_t) src.w * bytes_per_pixel, src.h
        );
    } else {
        copy_rows(frame_origin(back), b->pitch, data, pitch, (size_t) width * bytes_per_pixel, height);
    }
    free(held);
    latest = back;
    ready = 1;
    back = (back + 1) % scanout_buffers;

    return 1;
}

int scanout_take_frame(
    const void *data, const int width, const int height, const size_t pitch, const uint32_t drm_format,
    const unsigned bytes_per_pixel, const SDL_Rect *source, const SDL_Rect *output
) {
    if (format_planar(drm_format)) return 0;
    const uint8_t *planes[3] = {data, NULL, NULL};
    const size_t pitches[3] = {pitch, 0, 0};
    return take_planes(planes, pitches, width, height, drm_format, bytes_per_pixel, source, output);
}

int scanout_take_planes(
    const uint8_t *const planes[3], const int pitches[3], const int width, const int height, const uint32_t drm_format,
    const SDL_Rect *source, const SDL_Rect *output
) {
    if (!format_planar(drm_format) || !planes[0] || !planes[1] || !planes[2]) return 0;
    if (pitches[0] < width || pitches[1] < width / 2 || pitches[2] < width / 2) return 0;
    const size_t sizes[3] = {(size_t) pitches[0], (size_t) pitches[1], (size_t) pitches[2]};
    return take_planes(planes, sizes, width, height, drm_format, 1, source, output);
}

static void wait_vblank(void) {
    const int index = display_crtc_index;

    union drm_wait_vblank vbl = {0};
    vbl.request.type = _DRM_VBLANK_RELATIVE;
    if (index == 1)
        vbl.request.type |= _DRM_VBLANK_SECONDARY;
    else if (index > 1)
        vbl.request.type |= ((uint32_t) index << _DRM_VBLANK_HIGH_CRTC_SHIFT) & _DRM_VBLANK_HIGH_CRTC_MASK;
    vbl.request.sequence = 1;
    ioctl(drm_fd, DRM_IOCTL_WAIT_VBLANK, &vbl);
}

int scanout_frame_ready(void) {
    return ready && latest >= 0;
}

int scanout_present(void) {
    if (!ready || latest < 0) {
        if (!active) return 0;
        wait_vblank();
        return 1;
    }

    atomic_req req = {0};

    if (!active) {
        struct drm_mode_get_plane plane = {.plane_id = primary_id};
        if (ioctl(drm_fd, DRM_IOCTL_MODE_GETPLANE, &plane) != 0 || !plane.fb_id) return 0;
        primary_fb = plane.fb_id;
        req_plane(&req, primary_id, &primary_props, 0, NULL, NULL);
    }

    if (active && same_rect(&cur_src, &committed_src) && same_rect(&cur_dst, &committed_dst)) {
        req_add(&req, scaler_id, scaler_props.fb_id, buffers[latest].fb_id);
    } else {
        req_plane(&req, scaler_id, &scaler_props, buffers[latest].fb_id, &cur_src, &cur_dst);
    }

    uint32_t flags = active ? DRM_MODE_ATOMIC_NONBLOCK : 0;
    int err = req_commit(&req, flags, 0);
    if (err == -EINVAL && !active) {
        flags |= DRM_MODE_ATOMIC_ALLOW_MODESET;
        err = req_commit(&req, flags, 0);
    }
    for (int tries = 0; err == -EBUSY && tries < 3; tries++) {
        wait_vblank();
        err = req_commit(&req, flags, 0);
    }
    if (err != 0) {
        LOG_WARN(mux_module, "Hardware scaler commit failed: %s", strerror(-err));
        if (!active) {
            failed_src = cur_src;
            failed_dst = cur_dst;
            failed_format = buf_format;
        }
        ready = 0;
        return 0;
    }

    if (!active) LOG_INFO(mux_module, "Hardware scaler on: %dx%d to %dx%d", cur_src.w, cur_src.h, cur_dst.w, cur_dst.h);

    committed_src = cur_src;
    committed_dst = cur_dst;
    active = 1;
    previous = shown;
    shown = latest;
    ready = 0;
    return 1;
}

int scanout_active(void) {
    return active;
}

int scanout_leave(const void **pixels, int *width, int *height, size_t *pitch) {
    const int frame = latest;
    *pixels = NULL;

    if (!active) {
        ready = 0;
        return 0;
    }

    SDL_Rect full = {0, 0, (int) mode_w, (int) mode_h};
    atomic_req swap = {0};
    req_plane(&swap, scaler_id, &scaler_props, 0, NULL, NULL);
    req_plane(&swap, primary_id, &primary_props, primary_fb, &full, &full);
    int err = req_commit(&swap, 0, 0);

    if (err == -EINVAL) {
        atomic_req off = {0};
        req_plane(&off, scaler_id, &scaler_props, 0, NULL, NULL);
        req_plane(&off, primary_id, &primary_props, 0, NULL, NULL);
        req_add(&off, crtc_id, crtc_active_prop, 0);
        req_add(&off, crtc_id, crtc_mode_prop, 0);
        req_add(&off, connector_id, connector_crtc_prop, 0);
        err = req_commit(&off, DRM_MODE_ATOMIC_ALLOW_MODESET, 0);

        if (err == 0) {
            atomic_req on = {0};
            req_add(&on, crtc_id, crtc_active_prop, 1);
            req_add(&on, crtc_id, crtc_mode_prop, mode_blob);
            req_add(&on, connector_id, connector_crtc_prop, crtc_id);
            req_plane(&on, primary_id, &primary_props, primary_fb, &full, &full);
            err = req_commit(&on, DRM_MODE_ATOMIC_ALLOW_MODESET, 0);
        }
    }
    if (err != 0)
        LOG_ERROR(mux_module, "Hardware scaler could not hand the screen back: %s", strerror(-err));
    else
        LOG_INFO(mux_module, "Hardware scaler off");

    active = 0;
    ready = 0;
    shown = -1;
    previous = -1;
    cur_src = (SDL_Rect) {0};
    cur_dst = (SDL_Rect) {0};
    req_src = (SDL_Rect) {0};
    req_dst = (SDL_Rect) {0};

    if (frame < 0 || !buffers[frame].map || buf_planar) return 0;

    *pixels = frame_origin(frame);
    *width = frame_w;
    *height = frame_h;
    *pitch = buffers[frame].pitch;
    return 1;
}

void scanout_shutdown(void) {
    if (drm_fd < 0) return;

    const void *pixels;
    int w, h;
    size_t p;
    scanout_leave(&pixels, &w, &h, &p);
    free_buffers();

    if (mode_blob) {
        struct drm_mode_destroy_blob blob = {.blob_id = mode_blob};
        ioctl(drm_fd, DRM_IOCTL_MODE_DESTROYPROPBLOB, &blob);
        mode_blob = 0;
    }
    probed = 0;
    usable = 0;
    plane_count = 0;
    primary_id = 0;
    connector_id = 0;
    scaler_id = 0;
    failed_format = 0;
}
