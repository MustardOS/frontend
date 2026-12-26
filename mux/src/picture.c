#include "picture.h"

#define BUCKETS    256
#define KEEP_SIZE  24
#define KEEP_COUNT 1024

struct mux_loader {
    mux_loader_t *next;
    mux_probe_fn probe;
    mux_open_fn open;
    mux_close_fn close;
};

static mux_loader_t *loaders;
static picture_t *buckets[BUCKETS];
static size_t held;
static uint32_t frame, serials, count;

mux_source_t mux_source_of(const void *source) {
    if (!source) return MUX_SOURCE_NONE;
    const uint8_t first = *(const uint8_t *) source;
    return first >= 0x20 && first < 0x80 ? MUX_SOURCE_FILE : MUX_SOURCE_MEMORY;
}

mux_bitmap_t *mux_bitmap_new(const mux_px_t width, const mux_px_t height, const mux_pixels_t format) {
    if (width <= 0 || height <= 0) return NULL;
    const size_t size = (size_t) width * (size_t) height * MUX_PIXEL_BYTES;
    mux_bitmap_t *bitmap = malloc(sizeof(*bitmap));
    void *data = calloc(1, size);
    if (!bitmap || !data) {
        free(bitmap);
        free(data);
        return NULL;
    }
    *bitmap = (mux_bitmap_t) {{format, (uint32_t) width, (uint32_t) height}, (uint32_t) size, data};
    return bitmap;
}

void mux_bitmap_free(mux_bitmap_t *bitmap) {
    if (!bitmap) return;
    free((void *) bitmap->data);
    free(bitmap);
}

void mux_loader_add(const mux_probe_fn probe, const mux_open_fn open, const mux_close_fn close) {
    mux_loader_t *loader = malloc(sizeof(*loader));
    if (!loader) return;
    *loader = (mux_loader_t) {loaders, probe, open, close};
    loaders = loader;
}

static const mux_bitmap_t *plain_pixels(const void *source) {
    if (mux_source_of(source) != MUX_SOURCE_MEMORY) return NULL;
    const mux_bitmap_t *bitmap = source;
    const mux_image_info_t *info = &bitmap->info;
    const bool plain = bitmap->data && info->format != MUX_PIXELS_NONE
                       && bitmap->size >= (uint64_t) info->width * info->height * MUX_PIXEL_BYTES;
    return plain ? bitmap : NULL;
}

static bool ask_loaders(const void *source, mux_image_info_t *info) {
    *info = (mux_image_info_t) {0};
    if (!source) return false;
    for (const mux_loader_t *loader = loaders; loader; loader = loader->next)
        if (loader->probe(source, info)) return true;
    if (mux_source_of(source) != MUX_SOURCE_MEMORY) return false;
    *info = ((const mux_bitmap_t *) source)->info;
    return info->format != MUX_PIXELS_NONE;
}

bool mux_image_probe(const void *source, mux_image_info_t *info) {
    if (mux_source_of(source) != MUX_SOURCE_FILE) return ask_loaders(source, info);
    const picture_t *picture = picture_find(source, false);
    *info = picture ? picture->info : (mux_image_info_t) {0};
    return picture;
}

bool mux_image_open(mux_loading_t *loading, const void *source) {
    *loading = (mux_loading_t) {.source = source, .from = mux_source_of(source)};
    if (!source) return false;
    for (mux_loader_t *loader = loaders; loader; loader = loader->next) {
        if (!loader->probe(source, &loading->info) || !loader->open(loading)) continue;
        loading->loader = loader;
        return true;
    }
    const mux_bitmap_t *bitmap = plain_pixels(source);
    if (!bitmap) return false;
    loading->info = bitmap->info;
    loading->pixels = bitmap->data;
    return true;
}

void mux_image_close(mux_loading_t *loading) {
    if (loading->loader) loading->loader->close(loading);
    loading->loader = NULL;
    loading->pixels = NULL;
}

static uint32_t bucket_of(const void *source, const bool file) {
    uint32_t hash = 2166136261u;
    if (!file) return (uint32_t) ((uintptr_t) source >> 4) * 2654435761u >> 24;
    for (const uint8_t *byte = source; *byte; byte++)
        hash = (hash ^ *byte) * 16777619u;
    return hash >> 24;
}

static void drop_texture(picture_t *picture) {
    if (!picture->texture) return;
    held -= (size_t) picture->w * (size_t) picture->h * 4;
    gpu_discard(picture->texture);
    picture->texture = NULL;
}

static void drop(picture_t **at) {
    picture_t *picture = *at;
    *at = picture->next;
    drop_texture(picture);
    if (picture->file) free((void *) picture->source);
    free(picture);
    count--;
}

void mux_image_forget(const void *source) {
    const bool file = mux_source_of(source) == MUX_SOURCE_FILE;
    const uint32_t first = source ? bucket_of(source, file) : 0, last = source ? first : BUCKETS - 1;
    for (uint32_t bucket = first; bucket <= last; bucket++) {
        for (picture_t **at = &buckets[bucket]; *at;) {
            picture_t *picture = *at;
            const bool same =
                !source || (file ? picture->file && !strcmp(picture->source, source) : picture->source == source);
            if (same && (!source || file)) {
                drop(at);
                continue;
            }
            if (same) picture->stale = true;
            at = &picture->next;
        }
    }
}

static bool drop_oldest(const bool textured) {
    picture_t **oldest = NULL;
    for (uint32_t bucket = 0; bucket < BUCKETS; bucket++) {
        for (picture_t **at = &buckets[bucket]; *at; at = &(*at)->next) {
            const picture_t *picture = *at;
            if (picture->frame == frame || (textured && !picture->texture)) continue;
            if (!oldest || picture->frame < (*oldest)->frame) oldest = at;
        }
    }
    if (oldest) drop(oldest);
    return oldest;
}

void image_sweep(void) {
    for (uint32_t bucket = 0; bucket < BUCKETS; bucket++) {
        for (picture_t **at = &buckets[bucket]; *at;) {
            if ((*at)->stale && (*at)->frame != frame)
                drop(at);
            else
                at = &(*at)->next;
        }
    }
    const size_t most = (size_t) gpu_display->width * (size_t) gpu_display->height * 4 * KEEP_SIZE;
    while (held > most && drop_oldest(true)) {
    }
    while (count > KEEP_COUNT && drop_oldest(false)) {
    }
    frame++;
}

picture_t *picture_find(const void *source, const bool mask) {
    const bool file = mux_source_of(source) == MUX_SOURCE_FILE;
    const uint32_t bucket = bucket_of(source, file);
    for (picture_t *picture = buckets[bucket]; picture; picture = picture->next) {
        if (picture->mask != mask || picture->file != file) continue;
        if (file ? strcmp(picture->source, source) : picture->source != source) continue;
        if (picture->stale && picture->frame != frame) {
            mux_image_info_t info;
            if (!ask_loaders(source, &info)) return NULL;
            if ((mux_px_t) info.width != picture->w || (mux_px_t) info.height != picture->h) drop_texture(picture);
            picture->info = info;
            picture->w = (mux_px_t) info.width;
            picture->h = (mux_px_t) info.height;
            picture->serial = ++serials;
            picture->reload = picture->texture != NULL;
            picture->stale = false;
        }
        picture->frame = frame;
        return picture;
    }

    mux_image_info_t info;
    if (!(mask ? mux_image_probe : ask_loaders)(source, &info) || !info.width || !info.height) return NULL;
    picture_t *picture = calloc(1, sizeof(*picture));
    if (!picture) return NULL;
    *picture = (picture_t) {.next = buckets[bucket],
                            .source = file ? strdup(source) : source,
                            .info = info,
                            .w = (mux_px_t) info.width,
                            .h = (mux_px_t) info.height,
                            .serial = ++serials,
                            .frame = frame,
                            .mask = mask,
                            .file = file};
    buckets[bucket] = picture;
    count++;
    return picture;
}

static void
convert(const picture_t *picture, uint32_t *out, const uint32_t pitch, const uint32_t *in, const bool alpha) {
    for (mux_px_t y = 0; y < picture->h; y++, in += picture->w, out += pitch) {
        for (mux_px_t x = 0; x < picture->w; x++) {
            const uint32_t pixel = alpha ? in[x] : in[x] | 0xFF000000u;
            out[x] = picture->mask ? pixel | 0xFFFFFFu : pixel;
        }
    }
}

const tile_t *picture_tile(picture_t *picture) {
    const uint64_t key = (uint64_t) picture->serial << 1 | picture->mask;
    const tile_t *tile = atlas_find(ATLAS_IMAGE, key);
    if (tile) return tile;

    mux_loading_t open;
    if (!mux_image_open(&open, picture->source)) return NULL;
    uint32_t pitch;
    uint32_t *out = open.pixels ? atlas_add(ATLAS_IMAGE, key, picture->w, picture->h, &pitch, &tile) : NULL;
    if (out)
        convert(
            picture, out, pitch, (const uint32_t *) (const void *) open.pixels, open.info.format != MUX_PIXELS_SOLID
        );
    mux_image_close(&open);
    return tile;
}

SDL_Texture *picture_texture(picture_t *picture) {
    if (picture->texture && !picture->reload) return picture->texture;
    if (picture->failed == picture->serial) return NULL;

    mux_loading_t open;
    if (!mux_image_open(&open, picture->source) || !open.pixels) {
        picture->failed = picture->serial;
        return NULL;
    }
    const uint32_t *in = (const uint32_t *) (const void *) open.pixels;
    const bool alpha = open.info.format != MUX_PIXELS_SOLID;
    uint32_t *made = NULL;
    if (picture->mask || !alpha) {
        made = malloc((size_t) picture->w * (size_t) picture->h * sizeof(*made));
        convert(picture, made, (uint32_t) picture->w, in, alpha);
    }

    if (!picture->texture) {
        picture->texture = SDL_CreateTexture(
            gpu_display->renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, picture->w, picture->h
        );
        if (picture->texture) SDL_SetTextureScaleMode(picture->texture, SDL_SCALEMODE_NEAREST);
        if (picture->texture) held += (size_t) picture->w * (size_t) picture->h * 4;
    }
    if (picture->texture) SDL_UpdateTexture(picture->texture, NULL, made ? made : in, picture->w * 4);
    picture->reload = false;
    free(made);
    mux_image_close(&open);
    return picture->texture;
}
