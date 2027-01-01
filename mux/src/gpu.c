#include "gpu.h"

#define ATLAS_WIDTH  ((int) GPU_ATLAS_WIDTH)
#define ATLAS_HEIGHT 1024
#define ATLAS_LEAST  128
#define ATLAS_PAGES  4
#define LAYER_PAGES  16
#define QUAD_RUN     4096
#define SLOTS_START  2048

typedef struct {
    SDL_Texture *texture;
    mux_rect_t clip;
    uint32_t vertex, vertices, index, indices;
    uint8_t mix;
    bool clipped, quads;
} command_t;

typedef struct {
    mux_px_t x, y, row;
} shelf_t;

struct page {
    SDL_Texture *texture;
    command_t *commands;
    uint32_t count, room;
    mux_px_t w, h;
    shelf_t shelf;
    uint32_t *pixels;
    mux_rect_t dirty;
    int depth;
    bool used;
};

typedef struct {
    uint64_t a, b;
    tile_t tile;
} slot_t;

const mux_display_t *gpu_display;
bool gpu_software;

static mux_display_t opened;
static page_t canvas, layers[LAYER_PAGES], atlas[ATLAS_PAGES];
static page_t *order[LAYER_PAGES];
static int order_count, atlas_at;
static bool atlas_full;

static SDL_Vertex *vertices;
static uint32_t vertex_count, vertex_room;
static int *indices, *quad_order;
static uint32_t index_count, index_room;

static SDL_Texture **discarded;
static uint32_t discard_count, discard_room;
static bool recording;

static slot_t *slots;
static uint32_t slot_room, slot_count;

static SDL_BlendMode mixes[4];
static bool plain_layers;

static mux_rect_t empty_area(void) {
    return (mux_rect_t) {MUX_PX_MAX, MUX_PX_MAX, MUX_PX_MIN, MUX_PX_MIN};
}

void gpu_open(const mux_display_t *display) {
    opened = *display;
    gpu_display = &opened;
    const char *name = SDL_GetRendererName(display->renderer);
    gpu_software = !name || strcmp(name, "software") == 0;

    mixes[MIX_NORMAL] = SDL_BLENDMODE_BLEND;
    mixes[MIX_CLEAR] = SDL_BLENDMODE_NONE;
    mixes[MIX_MASK] = SDL_BLENDMODE_NONE;
    plain_layers = gpu_software && MU_SDL_MAJOR == 2;
    mixes[MIX_LAYER] = plain_layers ? SDL_BLENDMODE_BLEND : mu_premultiplied_blend();
    if (!gpu_software) {
        mixes[MIX_MASK] = SDL_ComposeCustomBlendMode(
            SDL_BLENDFACTOR_ZERO, SDL_BLENDFACTOR_SRC_ALPHA, SDL_BLENDOPERATION_ADD, SDL_BLENDFACTOR_ZERO,
            SDL_BLENDFACTOR_SRC_ALPHA, SDL_BLENDOPERATION_ADD
        );
    }

    quad_order = malloc(QUAD_RUN * 6 * sizeof(*quad_order));
    for (int i = 0; i < QUAD_RUN; i++) {
        const int corner[] = {0, 1, 2, 0, 2, 3};
        for (int k = 0; k < 6; k++)
            quad_order[i * 6 + k] = i * 4 + corner[k];
    }
}

static bool shelve(const page_t *page, shelf_t *shelf, const mux_px_t w, const mux_px_t h, mux_rect_t *out) {
    shelf_t next = *shelf;
    if (next.x + w > page->w) next = (shelf_t) {0, next.y + next.row, 0};
    if (next.x + w > page->w || next.y + h > page->h) return false;
    *out = (mux_rect_t) {next.x, next.y, next.x + w - 1, next.y + h - 1};
    next.x += w;
    next.row = MUX_MAX(next.row, h);
    *shelf = next;
    return true;
}

static uint32_t hash(const uint64_t a, const uint64_t b) {
    uint64_t mixed = (a ^ (b * 0x9E3779B97F4A7C15ull)) * 0xD6E8FEB86659FD93ull;
    mixed ^= mixed >> 32;
    return (uint32_t) mixed & (slot_room - 1);
}

const tile_t *atlas_find(const uint64_t a, const uint64_t b) {
    if (!slot_room) return NULL;
    for (uint32_t at = hash(a, b); slots[at].a; at = (at + 1) & (slot_room - 1))
        if (slots[at].a == a && slots[at].b == b) return &slots[at].tile;
    return NULL;
}

static slot_t *put_slot(const uint64_t a, const uint64_t b, const tile_t tile) {
    uint32_t at = hash(a, b);
    while (slots[at].a)
        at = (at + 1) & (slot_room - 1);
    slots[at] = (slot_t) {a, b, tile};
    return &slots[at];
}

static void grow_slots(void) {
    if ((slot_count + 1) * 2 <= slot_room) return;
    slot_t *old = slots;
    const uint32_t old_room = slot_room;
    slot_room = old_room ? old_room * 2 : SLOTS_START;
    slots = calloc(slot_room, sizeof(*slots));
    for (uint32_t i = 0; i < old_room; i++)
        if (old[i].a) put_slot(old[i].a, old[i].b, old[i].tile);
    free(old);
}

static mux_px_t first_atlas_height(void) {
    mux_px_t height = ATLAS_LEAST;
    while (height < ATLAS_HEIGHT && height < opened.height / 3)
        height *= 2;
    return height;
}

static bool open_atlas(page_t *page) {
    if (page->texture) return true;
    page->w = ATLAS_WIDTH;
    page->h = page == &atlas[0] ? first_atlas_height() : ATLAS_HEIGHT;
    page->pixels = calloc((size_t) page->w * (size_t) page->h, sizeof(*page->pixels));
    page->texture = SDL_CreateTexture(
        opened.renderer, SDL_PIXELFORMAT_ARGB8888,
        gpu_software ? SDL_TEXTUREACCESS_STREAMING : SDL_TEXTUREACCESS_STATIC, page->w, page->h
    );
    if (!page->texture || !page->pixels) return false;
    SDL_SetTextureScaleMode(page->texture, SDL_SCALEMODE_NEAREST);
    page->shelf = (shelf_t) {0};
    page->dirty = (mux_rect_t) {0, 0, 1, 1};
    for (int i = 0; i < 4; i++)
        page->pixels[(i / 2) * ATLAS_WIDTH + i % 2] = 0xFFFFFFFFu;
    mux_rect_t solid;
    return shelve(page, &page->shelf, 3, 3, &solid);
}

uint32_t *
atlas_add(const uint64_t a, const uint64_t b, const mux_px_t w, const mux_px_t h, uint32_t *pitch, const tile_t **out) {
    grow_slots();
    tile_t tile = {0};
    if (w <= 0 || h <= 0) {
        *out = &put_slot(a, b, tile)->tile;
        slot_count++;
        return NULL;
    }

    page_t *page = &atlas[atlas_at];
    while (!open_atlas(page) || !shelve(page, &page->shelf, w + 1, h + 1, &tile.rect)) {
        if (atlas_at + 1 >= ATLAS_PAGES || w >= ATLAS_WIDTH - 4 || h >= ATLAS_HEIGHT - 4) {
            atlas_full |= atlas_at + 1 >= ATLAS_PAGES;
            *out = NULL;
            return NULL;
        }
        page = &atlas[++atlas_at];
    }

    tile.page = page;
    tile.rect.right--;
    tile.rect.bottom--;
    page->dirty = (mux_rect_t) {MUX_MIN(page->dirty.left, tile.rect.left), MUX_MIN(page->dirty.top, tile.rect.top),
                                MUX_MAX(page->dirty.right, tile.rect.right + 1),
                                MUX_MAX(page->dirty.bottom, tile.rect.bottom + 1)};
    slot_count++;
    *out = &put_slot(a, b, tile)->tile;
    *pitch = ATLAS_WIDTH;
    return page->pixels + tile.rect.top * ATLAS_WIDTH + tile.rect.left;
}

float atlas_height(const tile_t *tile) {
    return (float) (tile && tile->page ? tile->page : &atlas[0])->h;
}

void atlas_solid(corner_t *corner, const tile_t *tile) {
    corner->u = 1.0f / GPU_ATLAS_WIDTH;
    corner->v = 1.0f / atlas_height(tile);
}

static void reset_atlas(void) {
    memset(slots, 0, slot_room * sizeof(*slots));
    slot_count = 0;
    for (int i = 0; i < ATLAS_PAGES; i++) {
        page_t *page = &atlas[i];
        if (!page->texture) continue;
        SDL_DestroyTexture(page->texture);
        free(page->pixels);
        page->texture = NULL;
        page->pixels = NULL;
    }
    atlas_at = 0;
    atlas_full = false;
}

void gpu_begin(void) {
    if (atlas_full) reset_atlas();
    open_atlas(&atlas[0]);
    vertex_count = 0;
    index_count = 0;
    order_count = 0;
    canvas.count = 0;
    canvas.w = opened.width;
    canvas.h = opened.height;
    for (int i = 0; i < LAYER_PAGES; i++) {
        layers[i].used = false;
        layers[i].count = 0;
        layers[i].shelf = (shelf_t) {0};
    }
    recording = true;
}

void gpu_canvas(mux_painter_t *painter, const mux_rect_t *clip) {
    *painter = (mux_painter_t) {.clip = *clip, .page = &canvas};
}

static page_t *layer_page(const int depth, const mux_px_t w, const mux_px_t h, mux_rect_t *rect) {
    page_t *fresh = NULL;
    for (int i = 0; i < LAYER_PAGES; i++) {
        page_t *page = &layers[i];
        if (page->used && page->depth == depth && shelve(page, &page->shelf, w, h, rect)) return page;
        if (!page->used && (!fresh || (page->w >= w && page->h >= h && (fresh->w < w || fresh->h < h)))) fresh = page;
    }
    if (!fresh) return NULL;

    if (!fresh->texture || fresh->w < w || fresh->h < h) {
        if (fresh->texture) SDL_DestroyTexture(fresh->texture);
        fresh->w = MUX_MAX(MUX_MAX(w, fresh->w), opened.width + 64);
        fresh->h = MUX_MAX(MUX_MAX(h, fresh->h), opened.height + 64);
        fresh->texture =
            SDL_CreateTexture(opened.renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, fresh->w, fresh->h);
        if (!fresh->texture) return NULL;
        SDL_SetTextureScaleMode(fresh->texture, SDL_SCALEMODE_LINEAR);
    }
    fresh->used = true;
    fresh->depth = depth;
    order[order_count++] = fresh;
    return shelve(fresh, &fresh->shelf, w, h, rect) ? fresh : NULL;
}

bool gpu_layer(const mux_painter_t *parent, mux_painter_t *layer, const mux_rect_t *area) {
    mux_rect_t rect;
    page_t *page = layer_page(parent->depth + 1, mux_rect_width(area) + 2, mux_rect_height(area) + 2, &rect);
    if (!page) return false;
    *layer = (mux_painter_t) {.clip = *area,
                              .page = page,
                              .left = rect.left + 1 - area->left,
                              .top = rect.top + 1 - area->top,
                              .depth = parent->depth + 1};
    return true;
}

SDL_Texture *gpu_page_texture(const mux_painter_t *layer, float *w, float *h) {
    *w = (float) layer->page->w;
    *h = (float) layer->page->h;
    return layer->page->texture;
}

static SDL_Vertex *take_vertices(const uint32_t count) {
    if (vertex_count + count > vertex_room) {
        vertex_room = MUX_MAX(vertex_room * 2, vertex_count + count + 4096);
        vertices = realloc(vertices, vertex_room * sizeof(*vertices));
    }
    vertex_count += count;
    return vertices + vertex_count - count;
}

static command_t *take_command(
    page_t *page, SDL_Texture *texture, const mix_t mix, const bool quads, const mux_rect_t *clip,
    const uint32_t vertex_more, const uint32_t index_more
) {
    command_t *last = page->count ? &page->commands[page->count - 1] : NULL;
    const bool same_clip =
        last && last->clipped == (clip != NULL) && (!clip || !memcmp(&last->clip, clip, sizeof(*clip)));
    if (last && last->texture == texture && last->mix == mix && last->quads == quads && same_clip
        && last->vertex + last->vertices == vertex_count && (quads || last->index + last->indices == index_count)
        && (!quads || last->vertices + vertex_more <= QUAD_RUN * 4)) {
        last->vertices += vertex_more;
        last->indices += index_more;
        return last;
    }

    if (page->count == page->room) {
        page->room = page->room ? page->room * 2 : 64;
        page->commands = realloc(page->commands, page->room * sizeof(*page->commands));
    }
    command_t *command = &page->commands[page->count++];
    *command = (command_t) {.texture = texture,
                            .clip = clip ? *clip : (mux_rect_t) {0},
                            .vertex = vertex_count,
                            .vertices = vertex_more,
                            .index = index_count,
                            .indices = index_more,
                            .mix = (uint8_t) mix,
                            .clipped = clip != NULL,
                            .quads = quads};
    return command;
}

static SDL_Color sdl_colour(const mux_colour_t colour, const mix_t mix) {
    if (plain_layers && mix == MIX_LAYER) return (SDL_Color) {255, 255, 255, colour.alpha};
    return (SDL_Color) {colour.red, colour.green, colour.blue, colour.alpha};
}

static void quad(
    const mux_painter_t *painter, SDL_Texture *texture, const mix_t mix, const mux_rect_t *to, const float u1,
    const float v1, const float u2, const float v2, const mux_colour_t colour
) {
    take_command(painter->page, texture, mix, true, NULL, 4, 0);
    SDL_Vertex *corner = take_vertices(4);
    const float x1 = (float) (to->left + painter->left), y1 = (float) (to->top + painter->top);
    const float x2 = (float) (to->right + painter->left + 1), y2 = (float) (to->bottom + painter->top + 1);
    corner[0].position = (SDL_FPoint) {x1, y1};
    corner[1].position = (SDL_FPoint) {x2, y1};
    corner[2].position = (SDL_FPoint) {x2, y2};
    corner[3].position = (SDL_FPoint) {x1, y2};
    corner[0].tex_coord = (SDL_FPoint) {u1, v1};
    corner[1].tex_coord = (SDL_FPoint) {u2, v1};
    corner[2].tex_coord = (SDL_FPoint) {u2, v2};
    corner[3].tex_coord = (SDL_FPoint) {u1, v2};
    corner[0].color = mu_vertex_colour(sdl_colour(colour, mix));
    corner[1].color = corner[2].color = corner[3].color = corner[0].color;
}

static void solid(const mux_painter_t *painter, const mux_rect_t *area, const mux_colour_t colour, const mix_t mix) {
    mux_rect_t part;
    if (!area_meet(&part, area, &painter->clip)) return;
    const float u = 1.0f / GPU_ATLAS_WIDTH, v = 1.0f / atlas_height(NULL);
    quad(painter, gpu_software ? NULL : atlas[0].texture, mix, &part, u, v, u, v, colour);
}

void gpu_fill(const mux_painter_t *painter, const mux_rect_t *area, const mux_colour_t colour) {
    if (colour.alpha) solid(painter, area, colour, MIX_NORMAL);
}

void gpu_clear(const mux_painter_t *painter, const mux_rect_t *area) {
    solid(painter, area, (mux_colour_t) {.full = 0}, MIX_CLEAR);
}

void gpu_tile(
    const mux_painter_t *painter, const tile_t *tile, const mux_rect_t *part, const mux_px_t x, const mux_px_t y,
    const int flip, const mux_colour_t colour, const mix_t mix
) {
    if (!tile || !tile->page) return;
    const mux_rect_t whole = {0, 0, tile->rect.right - tile->rect.left, tile->rect.bottom - tile->rect.top};
    if (!part) part = &whole;
    const mux_rect_t to = {x, y, x + part->right - part->left, y + part->bottom - part->top};
    mux_rect_t seen;
    if (!area_meet(&seen, &to, &painter->clip)) return;

    const mux_px_t left = tile->rect.left + part->left, right = tile->rect.left + part->right + 1;
    const mux_px_t top = tile->rect.top + part->top, bottom = tile->rect.top + part->bottom + 1;
    const float across_by = 1.0f / GPU_ATLAS_WIDTH, down_by = 1.0f / atlas_height(tile);
    float u1 = (float) (left + seen.left - to.left), u2 = (float) (right - (to.right - seen.right));
    float v1 = (float) (top + seen.top - to.top), v2 = (float) (bottom - (to.bottom - seen.bottom));
    if (flip & FLIP_X) {
        u1 = (float) (right - (seen.left - to.left));
        u2 = (float) (left + to.right - seen.right);
    }
    if (flip & FLIP_Y) {
        v1 = (float) (bottom - (seen.top - to.top));
        v2 = (float) (top + to.bottom - seen.bottom);
    }
    quad(painter, tile->page->texture, mix, &seen, u1 * across_by, v1 * down_by, u2 * across_by, v2 * down_by, colour);
}

void gpu_pull(
    const mux_painter_t *painter, const tile_t *tile, const mux_rect_t *part, const mux_rect_t *to, const int flip,
    const mux_colour_t colour
) {
    mux_rect_t seen;
    if (!area_meet(&seen, to, &painter->clip)) return;
    const float across = (float) mux_rect_width(part) / (float) mux_rect_width(to);
    const float down = (float) mux_rect_height(part) / (float) mux_rect_height(to);
    const float left = (float) (tile->rect.left + part->left), right = (float) (tile->rect.left + part->right + 1);
    const float top = (float) (tile->rect.top + part->top), bottom = (float) (tile->rect.top + part->bottom + 1);
    const float x1 = (float) (seen.left - to->left) * across, x2 = (float) (seen.right + 1 - to->left) * across;
    const float y1 = (float) (seen.top - to->top) * down, y2 = (float) (seen.bottom + 1 - to->top) * down;
    const float across_by = 1.0f / GPU_ATLAS_WIDTH, down_by = 1.0f / atlas_height(tile);
    quad(
        painter, tile->page->texture, MIX_NORMAL, &seen, (flip & FLIP_X ? right - x1 : left + x1) * across_by,
        (flip & FLIP_Y ? bottom - y1 : top + y1) * down_by, (flip & FLIP_X ? right - x2 : left + x2) * across_by,
        (flip & FLIP_Y ? bottom - y2 : top + y2) * down_by, colour
    );
}

SDL_Texture *gpu_atlas_texture(const tile_t *tile) {
    return tile && tile->page ? tile->page->texture : gpu_software ? NULL : atlas[0].texture;
}

void gpu_stretch(
    const mux_painter_t *painter, SDL_Texture *texture, const float w, const float h, const mux_rect_t *part,
    const mux_rect_t *to, const mux_colour_t colour, const mix_t mix
) {
    mux_rect_t seen;
    if (!texture || !area_meet(&seen, to, &painter->clip)) return;
    const float across = (float) mux_rect_width(part) / (float) mux_rect_width(to);
    const float down = (float) mux_rect_height(part) / (float) mux_rect_height(to);
    quad(
        painter, texture, mix, &seen, ((float) part->left + (float) (seen.left - to->left) * across) / w,
        ((float) part->top + (float) (seen.top - to->top) * down) / h,
        ((float) (part->right + 1) - (float) (to->right - seen.right) * across) / w,
        ((float) (part->bottom + 1) - (float) (to->bottom - seen.bottom) * down) / h, colour
    );
}

void gpu_mesh(
    const mux_painter_t *painter, SDL_Texture *texture, const corner_t *corners, const uint32_t count,
    const uint16_t *order_of, const uint32_t order_length, const mix_t mix
) {
    float x1 = 1e9f, y1 = 1e9f, x2 = -1e9f, y2 = -1e9f;
    for (uint32_t i = 0; i < count; i++) {
        x1 = MUX_MIN(x1, corners[i].x);
        y1 = MUX_MIN(y1, corners[i].y);
        x2 = MUX_MAX(x2, corners[i].x);
        y2 = MUX_MAX(y2, corners[i].y);
    }
    const mux_rect_t *clip = &painter->clip;
    if (x2 < (float) clip->left || y2 < (float) clip->top || x1 > (float) (clip->right + 1)
        || y1 > (float) (clip->bottom + 1))
        return;
    const bool inside = x1 >= (float) clip->left && y1 >= (float) clip->top && x2 <= (float) (clip->right + 1)
                        && y2 <= (float) (clip->bottom + 1);
    const mux_rect_t shifted = area_moved(clip, painter->left, painter->top);

    if (!texture && !gpu_software) texture = atlas[0].texture;
    command_t *command =
        take_command(painter->page, texture, mix, false, inside ? NULL : &shifted, count, order_length);
    const uint32_t base = vertex_count - command->vertex;
    SDL_Vertex *out = take_vertices(count);
    for (uint32_t i = 0; i < count; i++) {
        out[i].position = (SDL_FPoint) {corners[i].x + (float) painter->left, corners[i].y + (float) painter->top};
        out[i].tex_coord = (SDL_FPoint) {corners[i].u, corners[i].v};
        out[i].color = mu_vertex_colour(sdl_colour(corners[i].colour, mix));
    }

    if (index_count + order_length > index_room) {
        index_room = MUX_MAX(index_room * 2, index_count + order_length + 4096);
        indices = realloc(indices, index_room * sizeof(*indices));
    }
    for (uint32_t i = 0; i < order_length; i++)
        indices[index_count++] = (int) (base + order_of[i]);
}

void gpu_discard(SDL_Texture *texture) {
    if (!texture) return;
    if (!recording) {
        SDL_DestroyTexture(texture);
        return;
    }
    if (discard_count == discard_room) {
        discard_room = discard_room ? discard_room * 2 : 16;
        discarded = realloc(discarded, discard_room * sizeof(*discarded));
    }
    discarded[discard_count++] = texture;
}

static void upload(page_t *page) {
    if (!page->texture || page->dirty.left > page->dirty.right) return;
    const SDL_Rect rect = {
        page->dirty.left, page->dirty.top, mux_rect_width(&page->dirty), mux_rect_height(&page->dirty)
    };
    SDL_UpdateTexture(
        page->texture, &rect, page->pixels + rect.y * ATLAS_WIDTH + rect.x, ATLAS_WIDTH * (int) sizeof(*page->pixels)
    );
    page->dirty = empty_area();
}

static void fill_quads(const command_t *command) {
    const SDL_Vertex *corner = vertices + command->vertex;
    for (uint32_t i = 0; i < command->vertices; i += 4, corner += 4) {
        const SDL_FRect rect = {
            corner[0].position.x, corner[0].position.y, corner[2].position.x - corner[0].position.x,
            corner[2].position.y - corner[0].position.y
        };
        mu_draw_colour(opened.renderer, corner->color);
        SDL_RenderFillRect(opened.renderer, &rect);
    }
}

static void run(const page_t *page) {
    SDL_Renderer *renderer = opened.renderer;
    bool clipped = false;
    for (uint32_t i = 0; i < page->count; i++) {
        const command_t *command = &page->commands[i];
        if (command->clipped) {
            const SDL_Rect clip = {
                command->clip.left, command->clip.top, mux_rect_width(&command->clip), mux_rect_height(&command->clip)
            };
            SDL_SetRenderClipRect(renderer, &clip);
        } else if (clipped)
            SDL_SetRenderClipRect(renderer, NULL);
        clipped = command->clipped;

        if (command->texture)
            SDL_SetTextureBlendMode(command->texture, mixes[command->mix]);
        else
            SDL_SetRenderDrawBlendMode(renderer, mixes[command->mix]);
        if (gpu_software && command->quads && !command->texture) {
            fill_quads(command);
            continue;
        }
        SDL_RenderGeometry(
            renderer, command->texture, vertices + command->vertex, (int) command->vertices,
            command->quads ? quad_order : indices + command->index,
            (int) (command->quads ? command->vertices / 4 * 6 : command->indices)
        );
    }
    if (clipped) SDL_SetRenderClipRect(renderer, NULL);
}

static void wipe(const page_t *page) {
    const SDL_FRect used = {0.0f, 0.0f, (float) page->w, (float) (page->shelf.y + page->shelf.row)};
    SDL_SetRenderDrawBlendMode(opened.renderer, SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(opened.renderer, 0, 0, 0, 0);
    SDL_RenderFillRect(opened.renderer, &used);
}

void gpu_end(void) {
    for (int i = 0; i < ATLAS_PAGES; i++)
        upload(&atlas[i]);

    SDL_Texture *target = SDL_GetRenderTarget(opened.renderer);
    int deepest = 0;
    for (int i = 0; i < order_count; i++)
        deepest = MUX_MAX(deepest, order[i]->depth);
    for (int depth = deepest; depth > 0; depth--) {
        for (int i = 0; i < order_count; i++) {
            if (order[i]->depth != depth) continue;
            SDL_SetRenderTarget(opened.renderer, order[i]->texture);
            wipe(order[i]);
            run(order[i]);
        }
    }
    if (order_count) SDL_SetRenderTarget(opened.renderer, target);
    run(&canvas);
    SDL_SetRenderDrawBlendMode(opened.renderer, SDL_BLENDMODE_BLEND);

    recording = false;
    if (discard_count) SDL_FlushRenderer(opened.renderer);
    while (discard_count)
        SDL_DestroyTexture(discarded[--discard_count]);
}
