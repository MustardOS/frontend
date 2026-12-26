#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <drm/drm.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_mode.h>
#include <common/compat/sdl.h>
#include <common/runtime/init.h>
#include <common/runtime/log.h>
#include <common/platform/device.h>
#include <common/platform/display.h>
#include "scanout.h"
#include "store_copy.h"

enum { scanout_buffers = 3, scanout_max_props = 16, scanout_max_planes = 32, scanout_flip_wait_ms = 100 };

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

typedef struct {
    int buf_w;
    int buf_h;
    int org_x;
    int org_y;
    int filled;
    SDL_Rect src;
    SDL_Rect dst;
} scanout_layout;

typedef struct {
    int pad;
    double err;
} fill_axis;

typedef struct {
    uint32_t items[4];
    uint32_t counts[4];
    uint32_t props[4 * scanout_max_props];
    uint64_t values[4 * scanout_max_props];
    int item_total;
    int prop_count;
} atomic_req;

struct scanout {
    SDL_Window *window;
    uint32_t target_connector_id;

    int drm_fd;
    int probed;
    int usable;
    int active;

    uint32_t crtc_id;
    int display_crtc_index;
    uint32_t mode_w;
    uint32_t mode_h;
    uint32_t connector_id;
    uint32_t crtc_active_prop;
    uint32_t crtc_mode_prop;
    uint32_t connector_crtc_prop;
    uint32_t mode_blob;
    uint32_t primary_id;
    uint32_t primary_fb;
    plane_props primary_props;

    uint32_t plane_ids[scanout_max_planes];
    int plane_count;
    uint32_t scaler_id;
    plane_props scaler_props;

    dumb_buffer buffers[scanout_buffers];
    int buf_w;
    int buf_h;
    uint32_t buf_format;
    unsigned buf_bpp;
    int buf_planar;
    int back;
    int latest;
    int shown;
    int previous;
    int ready;
    int frame_w;
    int frame_h;
    int org_x;
    int org_y;
    int filled;
    int lend_ok;
    unsigned layout_gen;
    unsigned buffer_gen[scanout_buffers];

    SDL_Rect cur_src;
    SDL_Rect cur_dst;
    SDL_Rect committed_src;
    SDL_Rect committed_dst;
    SDL_Rect req_src;
    SDL_Rect req_dst;
    SDL_Rect failed_src;
    SDL_Rect failed_dst;
    uint32_t failed_format;
};

/* The one remaining file-scope mutable: the single-screen primary instance. */
static scanout_t primary_scanout = {
    .drm_fd = -1,
    .display_crtc_index = -1,
    .latest = -1,
    .shown = -1,
    .previous = -1,
    .lend_ok = 1,
    .layout_gen = 1,
};

static void scanout_reset_defaults(scanout_t *s) {
    s->drm_fd = -1;
    s->display_crtc_index = -1;
    s->latest = -1;
    s->shown = -1;
    s->previous = -1;
    s->lend_ok = 1;
    s->layout_gen = 1;
}

static void req_add(atomic_req *req, const uint32_t item, const uint32_t prop, const uint64_t value) {
    if (!prop) return;

    if (req->item_total == 0 || req->items[req->item_total - 1] != item) {
        if (req->item_total == 4) return;
        req->items[req->item_total] = item;
        req->counts[req->item_total] = 0;
        req->item_total++;
    }

    if (req->prop_count == 4 * scanout_max_props) return;
    req->props[req->prop_count] = prop;
    req->values[req->prop_count] = value;
    req->prop_count++;
    req->counts[req->item_total - 1]++;
}

static int req_commit(const scanout_t *s, const atomic_req *req, const uint32_t flags, const uint64_t user_data) {
    struct drm_mode_atomic atomic = {
        .flags = flags,
        .count_objs = (uint32_t) req->item_total,
        .objs_ptr = (uint64_t) (uintptr_t) req->items,
        .count_props_ptr = (uint64_t) (uintptr_t) req->counts,
        .props_ptr = (uint64_t) (uintptr_t) req->props,
        .prop_values_ptr = (uint64_t) (uintptr_t) req->values,
        .user_data = user_data,
    };

    return ioctl(s->drm_fd, DRM_IOCTL_MODE_ATOMIC, &atomic) == 0 ? 0 : -errno;
}

static int object_props(
    const scanout_t *s, const uint32_t item, const uint32_t type, uint32_t *ids, uint64_t *values, uint32_t max
) {
    struct drm_mode_obj_get_properties get = {.obj_id = item, .obj_type = type};
    if (ioctl(s->drm_fd, DRM_IOCTL_MODE_OBJ_GETPROPERTIES, &get) != 0) return -1;
    if (get.count_props > max) get.count_props = max;

    get.props_ptr = (uint64_t) (uintptr_t) ids;
    get.prop_values_ptr = (uint64_t) (uintptr_t) values;
    if (ioctl(s->drm_fd, DRM_IOCTL_MODE_OBJ_GETPROPERTIES, &get) != 0) return -1;
    if (get.count_props > max) get.count_props = max;

    return (int) get.count_props;
}

static uint32_t
find_obj_prop(const scanout_t *s, const uint32_t item, const uint32_t type, const char *name, uint64_t *value) {
    uint32_t ids[64];
    uint64_t values[64];
    const int count = object_props(s, item, type, ids, values, 64);

    for (int i = 0; i < count; i++) {
        struct drm_mode_get_property prop = {.prop_id = ids[i]};
        if (ioctl(s->drm_fd, DRM_IOCTL_MODE_GETPROPERTY, &prop) != 0) continue;
        if (strcmp(prop.name, name) != 0) continue;
        if (value) *value = values[i];
        return ids[i];
    }

    return 0;
}

static uint32_t find_prop(const scanout_t *s, const uint32_t item, const char *name, uint64_t *value) {
    return find_obj_prop(s, item, DRM_MODE_OBJECT_PLANE, name, value);
}

static int load_plane_props(const scanout_t *s, const uint32_t plane, plane_props *props) {
    props->fb_id = find_prop(s, plane, "FB_ID", NULL);
    props->crtc_id = find_prop(s, plane, "CRTC_ID", NULL);
    props->src_x = find_prop(s, plane, "SRC_X", NULL);
    props->src_y = find_prop(s, plane, "SRC_Y", NULL);
    props->src_w = find_prop(s, plane, "SRC_W", NULL);
    props->src_h = find_prop(s, plane, "SRC_H", NULL);
    props->crtc_x = find_prop(s, plane, "CRTC_X", NULL);
    props->crtc_y = find_prop(s, plane, "CRTC_Y", NULL);
    props->crtc_w = find_prop(s, plane, "CRTC_W", NULL);
    props->crtc_h = find_prop(s, plane, "CRTC_H", NULL);

    return props->fb_id && props->crtc_id && props->src_w && props->src_h && props->crtc_w && props->crtc_h;
}

static void req_plane(
    atomic_req *req, const scanout_t *s, const uint32_t plane, const plane_props *props, const uint32_t fb,
    const SDL_Rect *src, const SDL_Rect *dst
) {
    req_add(req, plane, props->fb_id, fb);
    req_add(req, plane, props->crtc_id, fb ? s->crtc_id : 0);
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

/* Returns 1 when the scaler plane now sits on a foreign CRTC; resets its id. */
static int scaler_lost(scanout_t *s) {
    struct drm_mode_get_plane get = {.plane_id = s->scaler_id};
    if (!s->scaler_id || ioctl(s->drm_fd, DRM_IOCTL_MODE_GETPLANE, &get) != 0) return 0;
    if (!get.crtc_id || get.crtc_id == s->crtc_id) return 0;
    s->scaler_id = 0;
    return 1;
}

static int plane_has_format(const scanout_t *s, const uint32_t plane, const uint32_t format, uint32_t *possible_crtcs) {
    uint32_t formats[64];
    struct drm_mode_get_plane get = {.plane_id = plane};
    if (ioctl(s->drm_fd, DRM_IOCTL_MODE_GETPLANE, &get) != 0) return 0;
    /* A second output must never steal an overlay plane already active on a foreign CRTC. */
    if (get.crtc_id != 0 && get.crtc_id != s->crtc_id) return 0;
    if (possible_crtcs) *possible_crtcs = get.possible_crtcs;
    if (get.count_format_types > 64) get.count_format_types = 64;

    get.format_type_ptr = (uint64_t) (uintptr_t) formats;
    if (ioctl(s->drm_fd, DRM_IOCTL_MODE_GETPLANE, &get) != 0) return 0;
    if (get.count_format_types > 64) get.count_format_types = 64;

    for (uint32_t i = 0; i < get.count_format_types; i++)
        if (formats[i] == format) return 1;

    return 0;
}

static int crtc_index(const scanout_t *s) {
    uint32_t crtcs[16];
    struct drm_mode_card_res res = {0};
    if (ioctl(s->drm_fd, DRM_IOCTL_MODE_GETRESOURCES, &res) != 0) return -1;
    if (res.count_crtcs > 16) res.count_crtcs = 16;

    struct drm_mode_card_res list = {.crtc_id_ptr = (uint64_t) (uintptr_t) crtcs, .count_crtcs = res.count_crtcs};
    if (ioctl(s->drm_fd, DRM_IOCTL_MODE_GETRESOURCES, &list) != 0) return -1;

    for (uint32_t i = 0; i < list.count_crtcs && i < 16; i++)
        if (crtcs[i] == s->crtc_id) return (int) i;

    return -1;
}

static int probe(scanout_t *s) {
    if (s->probed) return s->usable;
    s->probed = 1;

    SDL_Window *window = s->window ? s->window : display_get_window();
    s->drm_fd = window ? mu_window_drm_fd(window) : -1;
    if (s->drm_fd < 0) {
        LOG_INFO(mux_module, "Hardware scaler unavailable: the display is not KMS");
        return 0;
    }

    struct drm_set_client_cap cap = {.capability = DRM_CLIENT_CAP_UNIVERSAL_PLANES, .value = 1};
    if (ioctl(s->drm_fd, DRM_IOCTL_SET_CLIENT_CAP, &cap) != 0) return 0;
    cap.capability = DRM_CLIENT_CAP_ATOMIC;
    if (ioctl(s->drm_fd, DRM_IOCTL_SET_CLIENT_CAP, &cap) != 0) {
        LOG_INFO(mux_module, "Hardware scaler unavailable: atomic KMS refused");
        return 0;
    }

    uint32_t ids[scanout_max_planes];
    struct drm_mode_get_plane_res res = {0};
    if (ioctl(s->drm_fd, DRM_IOCTL_MODE_GETPLANERESOURCES, &res) != 0) return 0;
    if (res.count_planes > scanout_max_planes) res.count_planes = scanout_max_planes;
    res.plane_id_ptr = (uint64_t) (uintptr_t) ids;
    if (ioctl(s->drm_fd, DRM_IOCTL_MODE_GETPLANERESOURCES, &res) != 0) return 0;

    if (s->target_connector_id) {
        uint64_t bound = 0;
        const uint32_t prop = find_obj_prop(s, s->target_connector_id, DRM_MODE_OBJECT_CONNECTOR, "CRTC_ID", &bound);
        if (!prop || !bound) {
            LOG_INFO(mux_module, "Hardware scaler unavailable: display connector not found");
            return 0;
        }

        for (uint32_t i = 0; i < res.count_planes && i < scanout_max_planes; i++) {
            uint64_t type = plane_type_overlay;
            find_prop(s, ids[i], "type", &type);

            struct drm_mode_get_plane plane = {.plane_id = ids[i]};
            if (ioctl(s->drm_fd, DRM_IOCTL_MODE_GETPLANE, &plane) != 0) continue;

            if (type == plane_type_primary && plane.crtc_id == (uint32_t) bound && plane.fb_id) {
                s->primary_id = ids[i];
                s->crtc_id = plane.crtc_id;
            } else if (type == plane_type_overlay) {
                s->plane_ids[s->plane_count++] = ids[i];
            }
        }

        s->connector_id = s->target_connector_id;
        s->connector_crtc_prop = prop;
    } else {
        for (uint32_t i = 0; i < res.count_planes && i < scanout_max_planes; i++) {
            uint64_t type = plane_type_overlay;
            find_prop(s, ids[i], "type", &type);

            struct drm_mode_get_plane plane = {.plane_id = ids[i]};
            if (ioctl(s->drm_fd, DRM_IOCTL_MODE_GETPLANE, &plane) != 0) continue;

            if (type == plane_type_primary && plane.crtc_id && plane.fb_id && !s->primary_id) {
                s->primary_id = ids[i];
                s->crtc_id = plane.crtc_id;
            } else if (type == plane_type_overlay) {
                s->plane_ids[s->plane_count++] = ids[i];
            }
        }
    }

    if (!s->primary_id || !s->plane_count || !load_plane_props(s, s->primary_id, &s->primary_props)) {
        LOG_INFO(mux_module, "Hardware scaler unavailable: no overlay plane");
        return 0;
    }

    struct drm_mode_crtc crtc = {.crtc_id = s->crtc_id};
    if (ioctl(s->drm_fd, DRM_IOCTL_MODE_GETCRTC, &crtc) != 0 || !crtc.mode_valid) return 0;
    s->mode_w = crtc.mode.hdisplay;
    s->mode_h = crtc.mode.vdisplay;

    struct drm_mode_create_blob blob = {.data = (uint64_t) (uintptr_t) &crtc.mode, .length = sizeof(crtc.mode)};
    if (ioctl(s->drm_fd, DRM_IOCTL_MODE_CREATEPROPBLOB, &blob) != 0) return 0;
    s->mode_blob = blob.blob_id;

    s->crtc_active_prop = find_obj_prop(s, s->crtc_id, DRM_MODE_OBJECT_CRTC, "ACTIVE", NULL);
    s->crtc_mode_prop = find_obj_prop(s, s->crtc_id, DRM_MODE_OBJECT_CRTC, "MODE_ID", NULL);

    uint32_t connectors[16];
    struct drm_mode_card_res res_count = {0};
    if (ioctl(s->drm_fd, DRM_IOCTL_MODE_GETRESOURCES, &res_count) != 0) goto fail;
    if (res_count.count_connectors > 16) res_count.count_connectors = 16;
    struct drm_mode_card_res res_list = {
        .connector_id_ptr = (uint64_t) (uintptr_t) connectors, .count_connectors = res_count.count_connectors
    };
    if (ioctl(s->drm_fd, DRM_IOCTL_MODE_GETRESOURCES, &res_list) != 0) goto fail;

    if (!s->target_connector_id) {
        for (uint32_t i = 0; i < res_list.count_connectors && i < 16; i++) {
            uint64_t bound = 0;
            const uint32_t prop = find_obj_prop(s, connectors[i], DRM_MODE_OBJECT_CONNECTOR, "CRTC_ID", &bound);
            if (prop && bound == s->crtc_id) {
                s->connector_id = connectors[i];
                s->connector_crtc_prop = prop;
                break;
            }
        }
    }

    if (!s->crtc_active_prop || !s->crtc_mode_prop || !s->connector_id) {
        LOG_INFO(mux_module, "Hardware scaler unavailable: display connector not found");
        goto fail;
    }

    s->display_crtc_index = crtc_index(s);
    if (s->display_crtc_index < 0) goto fail;

    s->usable = 1;
    return 1;

fail:
    if (s->mode_blob) {
        struct drm_mode_destroy_blob destroy = {.blob_id = s->mode_blob};
        ioctl(s->drm_fd, DRM_IOCTL_MODE_DESTROYPROPBLOB, &destroy);
        s->mode_blob = 0;
    }
    s->primary_id = 0;
    s->crtc_id = 0;
    s->connector_id = 0;
    s->plane_count = 0;
    return 0;
}

static void free_buffers(scanout_t *s) {
    for (int i = 0; i < scanout_buffers; i++) {
        dumb_buffer *b = &s->buffers[i];
        if (b->map) munmap(b->map, b->size);
        if (b->fb_id) ioctl(s->drm_fd, DRM_IOCTL_MODE_RMFB, &b->fb_id);
        if (b->handle) {
            struct drm_mode_destroy_dumb destroy = {.handle = b->handle};
            ioctl(s->drm_fd, DRM_IOCTL_MODE_DESTROY_DUMB, &destroy);
        }
        memset(b, 0, sizeof(*b));
    }

    s->buf_w = 0;
    s->buf_h = 0;
    s->buf_format = 0;
    s->buf_planar = 0;
    s->frame_w = 0;
    s->frame_h = 0;
    s->org_x = 0;
    s->org_y = 0;
    s->filled = 0;
    s->lend_ok = 1;
    s->req_src = (SDL_Rect) {0};
    s->req_dst = (SDL_Rect) {0};
    s->latest = -1;
    s->shown = -1;
    s->previous = -1;
    s->ready = 0;
}

static int format_planar(const uint32_t format) {
    return format == DRM_FORMAT_YUV420;
}

static int take_planes(
    scanout_t *s, const uint8_t *const *planes, const size_t *pitches, int width, int height, uint32_t drm_format,
    unsigned bytes_per_pixel, const SDL_Rect *source, const SDL_Rect *output
);

static void clear_buffer(scanout_t *s, const int index) {
    dumb_buffer *b = &s->buffers[index];
    if (!s->buf_planar) {
        memset(b->map, 0, b->size);
        return;
    }

    memset(b->map, 16, b->offsets[1]);
    memset(b->map + b->offsets[1], 128, b->size - b->offsets[1]);
}

static int alloc_buffers(scanout_t *s, const int width, const int height, const uint32_t format, const unsigned bpp) {
    if (s->buf_w == width && s->buf_h == height && s->buf_format == format) return 1;

    free_buffers(s);
    const int planar = format_planar(format);
    s->buf_planar = planar;

    for (int i = 0; i < scanout_buffers; i++) {
        dumb_buffer *b = &s->buffers[i];
        struct drm_mode_create_dumb create = {
            .width = (uint32_t) width,
            .height = (uint32_t) (planar ? height + height / 2 : height),
            .bpp = planar ? 8 : bpp * 8
        };
        if (ioctl(s->drm_fd, DRM_IOCTL_MODE_CREATE_DUMB, &create) != 0) goto fail;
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
        if (ioctl(s->drm_fd, DRM_IOCTL_MODE_ADDFB2, &fb) != 0) goto fail;
        b->fb_id = fb.fb_id;

        struct drm_mode_map_dumb map = {.handle = b->handle};
        if (ioctl(s->drm_fd, DRM_IOCTL_MODE_MAP_DUMB, &map) != 0) goto fail;
        void *ptr = mmap(NULL, b->size, PROT_READ | PROT_WRITE, MAP_SHARED, s->drm_fd, (off_t) map.offset);
        if (ptr == MAP_FAILED) goto fail;
        b->map = ptr;
        clear_buffer(s, i);
        s->buffer_gen[i] = s->layout_gen;
    }

    s->buf_w = width;
    s->buf_h = height;
    s->buf_format = format;
    s->buf_bpp = planar ? 1 : bpp;
    s->back = 0;
    return 1;

fail:
    LOG_WARN(mux_module, "Hardware scaler buffers could not be created: %s", strerror(errno));
    free_buffers(s);
    return 0;
}

static int same_rect(const SDL_Rect *a, const SDL_Rect *b) {
    return a->x == b->x && a->y == b->y && a->w == b->w && a->h == b->h;
}

static int choose_plane(scanout_t *s, const SDL_Rect *src, const SDL_Rect *dst) {

    for (int i = 0; i < s->plane_count; i++) {
        uint32_t possible = 0;
        if (!plane_has_format(s, s->plane_ids[i], s->buf_format, &possible)) continue;
        if (!(possible & (1u << s->display_crtc_index))) continue;

        plane_props props;
        if (!load_plane_props(s, s->plane_ids[i], &props)) continue;

        atomic_req req = {0};
        req_plane(&req, s, s->primary_id, &s->primary_props, 0, NULL, NULL);
        req_plane(&req, s, s->plane_ids[i], &props, s->buffers[0].fb_id, src, dst);
        if (req_commit(s, &req, DRM_MODE_ATOMIC_TEST_ONLY | DRM_MODE_ATOMIC_ALLOW_MODESET, 0) != 0) continue;

        const SDL_Rect half = {src->x, src->y, (src->w / 2) & ~1, src->h / 2};
        if (half.w < 4 || half.h < 4) continue;
        atomic_req scaled = {0};
        req_plane(&scaled, s, s->primary_id, &s->primary_props, 0, NULL, NULL);
        req_plane(&scaled, s, s->plane_ids[i], &props, s->buffers[0].fb_id, &half, dst);
        if (req_commit(s, &scaled, DRM_MODE_ATOMIC_TEST_ONLY | DRM_MODE_ATOMIC_ALLOW_MODESET, 0) != 0) continue;

        s->scaler_id = s->plane_ids[i];
        s->scaler_props = props;
        LOG_INFO(mux_module, "Hardware scaler on plane %u", s->scaler_id);
        return 1;
    }

    return 0;
}

static uint8_t *plane_origin(const scanout_t *s, const int index, const int plane) {
    const dumb_buffer *b = &s->buffers[index];
    const int shift = plane ? 1 : 0;
    return b->map + b->offsets[plane] + (size_t) (s->org_y >> shift) * b->pitches[plane]
           + (size_t) (s->org_x >> shift) * s->buf_bpp;
}

static uint8_t *frame_origin(const scanout_t *s, const int index) {
    return plane_origin(s, index, 0);
}

static void prepare_buffer(scanout_t *s, const int index) {
    if (s->buffer_gen[index] == s->layout_gen) return;
    clear_buffer(s, index);
    s->buffer_gen[index] = s->layout_gen;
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
    const scanout_t *s, scanout_layout *l, const int width, const int height, const SDL_Rect *src, const SDL_Rect *dst,
    const fill_axis *ax, const fill_axis *ay, const int step
) {
    const int pad_w = ax->pad;
    const int pad_h = ay->pad;
    int cx = (int) ((double) dst->x * pad_w / s->mode_w + 0.5);
    int cy = (int) ((double) dst->y * pad_h / s->mode_h + 0.5);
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
    l->dst = (SDL_Rect) {0, 0, (int) s->mode_w, (int) s->mode_h};
}

static int test_layout(const scanout_t *s, const scanout_layout *l) {
    atomic_req req = {0};
    req_plane(&req, s, s->primary_id, &s->primary_props, 0, NULL, NULL);
    req_plane(&req, s, s->scaler_id, &s->scaler_props, s->buffers[0].fb_id, &l->src, &l->dst);
    return req_commit(s, &req, DRM_MODE_ATOMIC_TEST_ONLY | DRM_MODE_ATOMIC_ALLOW_MODESET, 0) == 0;
}

static int plan_layout(
    scanout_t *s, scanout_layout *chosen, const int width, const int height, const uint32_t format, const unsigned bpp,
    const SDL_Rect *src, const SDL_Rect *dst
) {
    scanout_layout plain;
    plain_layout(&plain, width, height, src, dst);

    scanout_layout fills[scanout_fill_tries * scanout_fill_tries];
    int fill_count = 0;
    const int fills_screen = dst->x == 0 && dst->y == 0 && dst->w == (int) s->mode_w && dst->h == (int) s->mode_h;

    const int step = format_planar(format) ? 2 : 1;
    if (device.screen.scaler_fill && !fills_screen) {
        fill_axis ws[scanout_fill_tries];
        fill_axis hs[scanout_fill_tries];
        const int wc = fill_candidates(src->w, dst->w, (int) s->mode_w, step, ws);
        const int hc = fill_candidates(src->h, dst->h, (int) s->mode_h, step, hs);

        for (int sum = 0; sum <= wc + hc - 2; sum++) {
            for (int i = 0; i < wc; i++) {
                const int j = sum - i;
                if (j < 0 || j >= hc) continue;
                fill_layout(s, &fills[fill_count++], width, height, src, dst, &ws[i], &hs[j], step);
            }
        }
    }

    int need_w = plain.buf_w;
    int need_h = plain.buf_h;
    for (int i = 0; i < fill_count; i++) {
        if (fills[i].buf_w > need_w) need_w = fills[i].buf_w;
        if (fills[i].buf_h > need_h) need_h = fills[i].buf_h;
    }

    if (s->active && (s->buf_w != need_w || s->buf_h != need_h || s->buf_format != format)) {
        const void *unused_pixels;
        int unused_w, unused_h;
        size_t unused_pitch;
        scanout_output_leave(s, &unused_pixels, &unused_w, &unused_h, &unused_pitch);
    }

    if (!alloc_buffers(s, need_w, need_h, format, bpp)) return 0;
    scaler_lost(s);
    for (int i = 0; !s->scaler_id && i < fill_count; i++)
        choose_plane(s, &fills[i].src, &fills[i].dst);
    if (!s->scaler_id && !choose_plane(s, &plain.src, &plain.dst)) return 0;

    for (int i = 0; i < fill_count; i++) {
        if (!test_layout(s, &fills[i])) continue;
        *chosen = fills[i];
        return 1;
    }

    if (!test_layout(s, &plain)) return 0;
    *chosen = plain;
    return 1;
}

static int buffer_holding(const scanout_t *s, const void *data) {
    for (int i = 0; i < scanout_buffers; i++) {
        const uint8_t *map = s->buffers[i].map;
        if (map && (const uint8_t *) data >= map && (const uint8_t *) data < map + s->buffers[i].size) return i;
    }
    return -1;
}

scanout_t *scanout_output_new(SDL_Window *window, uint32_t connector_id) {
    if (!connector_id) return NULL;
    scanout_t *s = calloc(1, sizeof(*s));
    if (!s) return NULL;
    s->window = window;
    s->target_connector_id = connector_id;
    scanout_reset_defaults(s);
    return s;
}

int scanout_output_take_frame(
    scanout_t *s, const void *data, const int width, const int height, const size_t pitch, const uint32_t drm_format,
    const unsigned bytes_per_pixel, const SDL_Rect *source, const SDL_Rect *output
) {
    if (!s) return 0;
    if (format_planar(drm_format)) return 0;
    const uint8_t *planes[3] = {data, NULL, NULL};
    const size_t pitches[3] = {pitch, 0, 0};
    return take_planes(s, planes, pitches, width, height, drm_format, bytes_per_pixel, source, output);
}

int scanout_output_take_planes(
    scanout_t *s, const uint8_t *const planes[3], const int pitches[3], const int width, const int height,
    const uint32_t drm_format, const SDL_Rect *source, const SDL_Rect *output
) {
    if (!s) return 0;
    if (!format_planar(drm_format) || !planes[0] || !planes[1] || !planes[2]) return 0;
    if (pitches[0] < width || pitches[1] < width / 2 || pitches[2] < width / 2) return 0;
    const size_t sizes[3] = {(size_t) pitches[0], (size_t) pitches[1], (size_t) pitches[2]};
    return take_planes(s, planes, sizes, width, height, drm_format, 1, source, output);
}

int scanout_output_lend(scanout_t *s, int width, int height, uint32_t drm_format, void **data, size_t *pitch) {
    if (!s) return 0;
    if (!s->active || !s->lend_ok || s->frame_w != width || s->frame_h != height || s->buf_format != drm_format)
        return 0;

    for (int i = 0; i < scanout_buffers; i++) {
        const int candidate = (s->back + i) % scanout_buffers;
        if (candidate == s->shown || candidate == s->previous || (s->ready && candidate == s->latest)) continue;
        prepare_buffer(s, candidate);
        *data = frame_origin(s, candidate);
        *pitch = s->buffers[candidate].pitch;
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
    scanout_t *s, const uint8_t *const *planes, const size_t *pitches, const int width, const int height,
    const uint32_t drm_format, const unsigned bytes_per_pixel, const SDL_Rect *source, const SDL_Rect *output
) {
    const void *data = planes[0];
    const size_t pitch = pitches[0];
    const int planar = format_planar(drm_format);
    if (!data || width < 4 || height < 4 || !drm_format || !probe(s)) return 0;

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
    if (dst.x < 0 || dst.y < 0 || (uint32_t) (dst.x + dst.w) > s->mode_w || (uint32_t) (dst.y + dst.h) > s->mode_h)
        return 0;

    if (s->failed_format == drm_format && same_rect(&s->failed_src, &src) && same_rect(&s->failed_dst, &dst)) return 0;

    int lent = buffer_holding(s, data);
    if (lent >= 0
        && (data != frame_origin(s, lent) || !s->lend_ok || s->frame_w != width || s->frame_h != height
            || s->buf_format != drm_format || lent == s->shown || lent == s->previous))
        return 0;

    const int geometry_changed = !same_rect(&s->req_src, &src) || !same_rect(&s->req_dst, &dst)
                                 || s->buf_format != drm_format || s->frame_w != width || s->frame_h != height;

    void *held = NULL;
    if (!s->scaler_id || geometry_changed) {
        if (lent >= 0) {
            held = malloc(pitch * (size_t) height);
            if (!held) return 0;
            memcpy(held, data, pitch * (size_t) height);
            data = held;
            lent = -1;
        }

        scanout_layout layout;
        if (!plan_layout(s, &layout, width, height, drm_format, bytes_per_pixel, &src, &dst)) {
            free(held);
            s->failed_src = src;
            s->failed_dst = dst;
            s->failed_format = drm_format;
            LOG_INFO(mux_module, "Hardware scaler refused %dx%d to %dx%d", src.w, src.h, dst.w, dst.h);
            return 0;
        }

        if (layout.org_x != s->org_x || layout.org_y != s->org_y || layout.filled != s->filled
            || !same_rect(&layout.src, &s->cur_src))
            s->layout_gen++;

        s->org_x = layout.org_x;
        s->org_y = layout.org_y;
        s->filled = layout.filled;
        s->frame_w = width;
        s->frame_h = height;
        s->lend_ok = !planar && (!s->filled || (src.x == 0 && src.y == 0 && src.w == width && src.h == height));
        s->req_src = src;
        s->req_dst = dst;
        s->cur_src = layout.src;
        s->cur_dst = layout.dst;

        if (s->filled)
            LOG_INFO(
                mux_module, "Hardware scaler fills the screen: %dx%d inside %dx%d", src.w, src.h, layout.src.w,
                layout.src.h
            );
    }

    if (lent >= 0) {
        s->latest = lent;
        s->ready = 1;
        s->back = (lent + 1) % scanout_buffers;
        return 1;
    }

    for (int i = 0; i < scanout_buffers; i++) {
        const int candidate = (s->back + i) % scanout_buffers;
        if (candidate == s->shown || candidate == s->previous) continue;
        s->back = candidate;
        break;
    }

    prepare_buffer(s, s->back);
    dumb_buffer *b = &s->buffers[s->back];
    if (planar) {
        for (int p = 0; p < 3; p++) {
            const int shift = p ? 1 : 0;
            const int x = s->filled ? src.x >> shift : 0;
            const int y = s->filled ? src.y >> shift : 0;
            const int w = (s->filled ? src.w : width) >> shift;
            const int h = (s->filled ? src.h : height) >> shift;
            copy_rows(
                plane_origin(s, s->back, p) + (size_t) y * b->pitches[p] + x, b->pitches[p],
                planes[p] + (size_t) y * pitches[p] + x, pitches[p], (size_t) w, h
            );
        }
    } else if (s->filled) {
        const size_t offset = (size_t) src.x * bytes_per_pixel;
        copy_rows(
            frame_origin(s, s->back) + (size_t) src.y * b->pitch + offset, b->pitch,
            (const uint8_t *) data + (size_t) src.y * pitch + offset, pitch, (size_t) src.w * bytes_per_pixel, src.h
        );
    } else {
        copy_rows(frame_origin(s, s->back), b->pitch, data, pitch, (size_t) width * bytes_per_pixel, height);
    }
    free(held);
    s->latest = s->back;
    s->ready = 1;
    s->back = (s->back + 1) % scanout_buffers;

    return 1;
}

static void wait_vblank(const scanout_t *s) {
    const int index = s->display_crtc_index;

    union drm_wait_vblank vbl = {0};
    vbl.request.type = _DRM_VBLANK_RELATIVE;
    if (index == 1)
        vbl.request.type |= _DRM_VBLANK_SECONDARY;
    else if (index > 1)
        vbl.request.type |= ((uint32_t) index << _DRM_VBLANK_HIGH_CRTC_SHIFT) & _DRM_VBLANK_HIGH_CRTC_MASK;
    vbl.request.sequence = 1;
    ioctl(s->drm_fd, DRM_IOCTL_WAIT_VBLANK, &vbl);
}

int scanout_output_frame_ready(const scanout_t *s) {
    if (!s) return 0;
    return s->ready && s->latest >= 0;
}

int scanout_output_present(scanout_t *s) {
    if (!s) return 0;
    if (!s->ready || s->latest < 0) {
        if (!s->active) return 0;
        wait_vblank(s);
        return 1;
    }

    atomic_req req = {0};

    if (!s->active) {
        struct drm_mode_get_plane plane = {.plane_id = s->primary_id};
        if (ioctl(s->drm_fd, DRM_IOCTL_MODE_GETPLANE, &plane) != 0 || !plane.fb_id) return 0;
        if (scaler_lost(s)) {
            s->ready = 0;
            return 0;
        }
        s->primary_fb = plane.fb_id;
        req_plane(&req, s, s->primary_id, &s->primary_props, 0, NULL, NULL);
    }

    if (s->active && same_rect(&s->cur_src, &s->committed_src) && same_rect(&s->cur_dst, &s->committed_dst)) {
        req_add(&req, s->scaler_id, s->scaler_props.fb_id, s->buffers[s->latest].fb_id);
    } else {
        req_plane(&req, s, s->scaler_id, &s->scaler_props, s->buffers[s->latest].fb_id, &s->cur_src, &s->cur_dst);
    }

    uint32_t flags = s->active ? DRM_MODE_ATOMIC_NONBLOCK : 0;
    int err = req_commit(s, &req, flags, 0);
    if (err == -EINVAL && !s->active) {
        flags |= DRM_MODE_ATOMIC_ALLOW_MODESET;
        err = req_commit(s, &req, flags, 0);
    }
    for (int tries = 0; err == -EBUSY && tries < 3; tries++) {
        wait_vblank(s);
        err = req_commit(s, &req, flags, 0);
    }
    if (err != 0) {
        LOG_WARN(mux_module, "Hardware scaler commit failed: %s", strerror(-err));
        if (!s->active) {
            s->failed_src = s->cur_src;
            s->failed_dst = s->cur_dst;
            s->failed_format = s->buf_format;
        }
        s->ready = 0;
        return 0;
    }

    if (!s->active)
        LOG_INFO(
            mux_module, "Hardware scaler on: %dx%d to %dx%d", s->cur_src.w, s->cur_src.h, s->cur_dst.w, s->cur_dst.h
        );

    s->committed_src = s->cur_src;
    s->committed_dst = s->cur_dst;
    s->active = 1;
    s->previous = s->shown;
    s->shown = s->latest;
    s->ready = 0;
    return 1;
}

int scanout_output_active(const scanout_t *s) {
    return s && s->active;
}

int scanout_output_leave(scanout_t *s, const void **pixels, int *width, int *height, size_t *pitch) {
    if (!s) {
        if (pixels) *pixels = NULL;
        return 0;
    }

    const int frame = s->latest;
    if (pixels) *pixels = NULL;

    if (!s->active) {
        s->ready = 0;
        return 0;
    }

    SDL_Rect full = {0, 0, (int) s->mode_w, (int) s->mode_h};
    atomic_req swap = {0};
    req_plane(&swap, s, s->scaler_id, &s->scaler_props, 0, NULL, NULL);
    req_plane(&swap, s, s->primary_id, &s->primary_props, s->primary_fb, &full, &full);
    int err = req_commit(s, &swap, 0, 0);

    if (err == -EINVAL) {
        atomic_req off = {0};
        req_plane(&off, s, s->scaler_id, &s->scaler_props, 0, NULL, NULL);
        req_plane(&off, s, s->primary_id, &s->primary_props, 0, NULL, NULL);
        req_add(&off, s->crtc_id, s->crtc_active_prop, 0);
        req_add(&off, s->crtc_id, s->crtc_mode_prop, 0);
        req_add(&off, s->connector_id, s->connector_crtc_prop, 0);
        err = req_commit(s, &off, DRM_MODE_ATOMIC_ALLOW_MODESET, 0);

        if (err == 0) {
            atomic_req on = {0};
            req_add(&on, s->crtc_id, s->crtc_active_prop, 1);
            req_add(&on, s->crtc_id, s->crtc_mode_prop, s->mode_blob);
            req_add(&on, s->connector_id, s->connector_crtc_prop, s->crtc_id);
            req_plane(&on, s, s->primary_id, &s->primary_props, s->primary_fb, &full, &full);
            err = req_commit(s, &on, DRM_MODE_ATOMIC_ALLOW_MODESET, 0);
        }
    }
    if (err != 0)
        LOG_ERROR(mux_module, "Hardware scaler could not hand the screen back: %s", strerror(-err));
    else
        LOG_INFO(mux_module, "Hardware scaler off");

    s->active = 0;
    s->ready = 0;
    /* The next take re-picks a plane; the old one may sit on another CRTC now. */
    s->scaler_id = 0;
    s->shown = -1;
    s->previous = -1;
    s->cur_src = (SDL_Rect) {0};
    s->cur_dst = (SDL_Rect) {0};
    s->req_src = (SDL_Rect) {0};
    s->req_dst = (SDL_Rect) {0};

    if (frame < 0 || !s->buffers[frame].map || s->buf_planar) return 0;

    if (pixels) *pixels = frame_origin(s, frame);
    if (width) *width = s->frame_w;
    if (height) *height = s->frame_h;
    if (pitch) *pitch = s->buffers[frame].pitch;
    return 1;
}

void scanout_output_shutdown(scanout_t *s) {
    if (!s) return;
    if (s->drm_fd < 0) {
        s->probed = 0;
        s->usable = 0;
        return;
    }

    const void *pixels;
    int w, h;
    size_t p;
    scanout_output_leave(s, &pixels, &w, &h, &p);
    free_buffers(s);

    if (s->mode_blob) {
        struct drm_mode_destroy_blob destroy = {.blob_id = s->mode_blob};
        ioctl(s->drm_fd, DRM_IOCTL_MODE_DESTROYPROPBLOB, &destroy);
        s->mode_blob = 0;
    }

    /* SDL owns the fd; never close() it here. */
    s->drm_fd = -1;
    s->display_crtc_index = -1;
    s->probed = 0;
    s->usable = 0;
    s->plane_count = 0;
    s->primary_id = 0;
    s->crtc_id = 0;
    s->connector_id = 0;
    s->scaler_id = 0;
    s->failed_format = 0;
    s->failed_src = (SDL_Rect) {0};
    s->failed_dst = (SDL_Rect) {0};
    s->committed_src = (SDL_Rect) {0};
    s->committed_dst = (SDL_Rect) {0};
    s->crtc_active_prop = 0;
    s->crtc_mode_prop = 0;
    s->connector_crtc_prop = 0;
    s->primary_fb = 0;
    s->mode_w = 0;
    s->mode_h = 0;
}

void scanout_output_free(scanout_t *s) {
    if (!s || s == &primary_scanout) return;
    scanout_output_shutdown(s);
    free(s);
}

int scanout_take_frame(
    const void *data, const int width, const int height, const size_t pitch, const uint32_t drm_format,
    const unsigned bytes_per_pixel, const SDL_Rect *source, const SDL_Rect *output
) {
    return scanout_output_take_frame(
        &primary_scanout, data, width, height, pitch, drm_format, bytes_per_pixel, source, output
    );
}

int scanout_take_planes(
    const uint8_t *const planes[3], const int pitches[3], const int width, const int height, const uint32_t drm_format,
    const SDL_Rect *source, const SDL_Rect *output
) {
    return scanout_output_take_planes(&primary_scanout, planes, pitches, width, height, drm_format, source, output);
}

int scanout_present(void) {
    return scanout_output_present(&primary_scanout);
}

int scanout_frame_ready(void) {
    return scanout_output_frame_ready(&primary_scanout);
}

int scanout_lend(const int width, const int height, const uint32_t drm_format, void **data, size_t *pitch) {
    return scanout_output_lend(&primary_scanout, width, height, drm_format, data, pitch);
}

int scanout_active(void) {
    return scanout_output_active(&primary_scanout);
}

int scanout_leave(const void **pixels, int *width, int *height, size_t *pitch) {
    return scanout_output_leave(&primary_scanout, pixels, width, height, pitch);
}

void scanout_shutdown(void) {
    scanout_output_shutdown(&primary_scanout);
}
