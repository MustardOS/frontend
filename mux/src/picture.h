#pragma once

#include "gpu.h"

enum { ATLAS_IMAGE = 1, ATLAS_CORNER, ATLAS_RING, ATLAS_SHADOW, ATLAS_FONTS };

typedef struct picture {
    struct picture *next;
    const void *source;
    SDL_Texture *texture;
    mux_image_info_t info;
    mux_px_t w, h;
    uint32_t serial, failed, frame;
    bool mask, file, stale, reload;
} picture_t;

picture_t *picture_find(const void *src, bool mask);
const tile_t *picture_tile(picture_t *picture);
SDL_Texture *picture_texture(picture_t *picture);
