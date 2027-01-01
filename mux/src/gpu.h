#pragma once

#include "../mux_sdl.h"
#include "core.h"

#define GPU_ATLAS_WIDTH 1024.0f

typedef enum { MIX_NORMAL, MIX_LAYER, MIX_CLEAR, MIX_MASK } mix_t;

typedef struct page page_t;

typedef struct {
    float x, y, u, v;
    mux_colour_t colour;
} corner_t;

typedef struct {
    page_t *page;
    mux_rect_t rect;
} tile_t;

struct mux_painter {
    mux_rect_t clip;
    page_t *page;
    mux_px_t left, top;
    int depth;
};

extern const mux_display_t *gpu_display;
extern bool gpu_software;

void gpu_open(const mux_display_t *display);
void gpu_begin(void);
void gpu_end(void);
void gpu_canvas(mux_painter_t *painter, const mux_rect_t *clip);
bool gpu_layer(const mux_painter_t *parent, mux_painter_t *layer, const mux_rect_t *area);

void gpu_fill(const mux_painter_t *painter, const mux_rect_t *area, mux_colour_t colour);
void gpu_clear(const mux_painter_t *painter, const mux_rect_t *area);
void gpu_tile(
    const mux_painter_t *painter, const tile_t *tile, const mux_rect_t *part, mux_px_t x, mux_px_t y, int flip,
    mux_colour_t colour, mix_t mix
);
void gpu_stretch(
    const mux_painter_t *painter, SDL_Texture *texture, float w, float h, const mux_rect_t *part, const mux_rect_t *to,
    mux_colour_t colour, mix_t mix
);
void gpu_mesh(
    const mux_painter_t *painter, SDL_Texture *texture, const corner_t *corners, uint32_t count, const uint16_t *order,
    uint32_t order_count, mix_t mix
);
void gpu_pull(
    const mux_painter_t *painter, const tile_t *tile, const mux_rect_t *part, const mux_rect_t *to, int flip,
    mux_colour_t colour
);
SDL_Texture *gpu_atlas_texture(const tile_t *tile);
SDL_Texture *gpu_page_texture(const mux_painter_t *layer, float *w, float *h);
void gpu_discard(SDL_Texture *texture);

const tile_t *atlas_find(uint64_t a, uint64_t b);
uint32_t *atlas_add(uint64_t a, uint64_t b, mux_px_t w, mux_px_t h, uint32_t *pitch, const tile_t **out);
float atlas_height(const tile_t *tile);
void atlas_solid(corner_t *corner, const tile_t *tile);

static inline mux_colour_t faded(mux_colour_t colour, const mux_alpha_t alpha) {
    colour.alpha = alpha;
    return colour;
}

enum { FLIP_NONE = 0, FLIP_X = 1, FLIP_Y = 2 };
