#include "picture.h"

#include <math.h>

#define FINE        8
#define TILE_IMAGE  96
#define RADIUS_MOST 256
#define ZONES       64
#define MESH_STEP   24
#define MESH_WIDE   64
#define MESH_TALL   16
#define MIRROR_ROWS 8
#define ZOOM_SPILL  2

typedef struct {
    mux_shadow_t normal, focused;
} shade_t;

typedef struct {
    const mux_item_t *container;
    shade_t shade;
} zone_t;

typedef struct {
    float cos_x, sin_x, cos_y, sin_y, cos_z, sin_z;
    float middle_x, middle_y, back, focal, zoom;
    float shift_x, shift_y;
    float half_width, fold;
} camera_t;

static shade_t text_shade, image_shade;
static bool text_shades = true;
static zone_t zones[ZONES];
static int zone_count;

static mux_alpha_t seen_alpha(const mux_alpha_t alpha, const mux_alpha_t by) {
    const mux_alpha_t mixed = ALPHA_MIX(alpha, by);
    return mixed <= MUX_ALPHA_FAINT ? 0 : mixed;
}

mux_colour_t mux_colour_mix(const mux_colour_t top, const mux_colour_t under, const uint8_t share) {
    const uint32_t rest = 255u - share;
    return (mux_colour_t) {
        .red = (uint8_t) ((top.red * share + under.red * rest + 127) / 255),
        .green = (uint8_t) ((top.green * share + under.green * rest + 127) / 255),
        .blue = (uint8_t) ((top.blue * share + under.blue * rest + 127) / 255),
        .alpha = 255,
    };
}

bool paint_narrow(mux_painter_t *painter, const mux_rect_t *to, mux_rect_t *previous) {
    *previous = painter->clip;
    if (area_meet(&painter->clip, previous, to)) return true;
    painter->clip = *previous;
    return false;
}

void paint_restore(mux_painter_t *painter, const mux_rect_t *previous) {
    painter->clip = *previous;
}

static float disc_cover(const int x, const int y, const float centre, const float radius) {
    float cover = 0.0f;
    if (radius <= 0.0f) return 0.0f;
    for (int i = 0; i < FINE; i++) {
        const float down = centre - ((float) y + ((float) i + 0.5f) / FINE);
        if (fabsf(down) >= radius) continue;
        const float edge = centre - sqrtf(radius * radius - down * down);
        cover += MUX_LIMIT((float) (x + 1) - edge, 0.0f, 1.0f);
    }
    return cover / FINE;
}

static uint32_t white_with(const float cover) {
    return (uint32_t) (cover * 255.0f + 0.5f) << 24 | 0xFFFFFFu;
}

static uint32_t edge_white(const float cover) {
    return white_with(gpu_display->antialias ? cover : cover >= 0.5f);
}

static const tile_t *corner_tile(const mux_px_t radius, const mux_px_t width) {
    const uint64_t kind = width ? ATLAS_RING : ATLAS_CORNER, key = (uint64_t) radius << 32 | (uint32_t) width;
    const tile_t *tile = atlas_find(kind, key);
    if (tile) return tile;
    uint32_t pitch;
    uint32_t *out = atlas_add(kind, key, radius, radius, &pitch, &tile);
    const float centre = (float) radius;
    for (int y = 0; out && y < radius; y++, out += pitch) {
        for (int x = 0; x < radius; x++) {
            float cover = disc_cover(x, y, centre, centre);
            if (width) cover -= disc_cover(x, y, centre, (float) (radius - width));
            out[x] = edge_white(cover);
        }
    }
    return tile;
}

static mux_px_t fitted(const mux_px_t radius, const mux_rect_t *area) {
    const mux_px_t most = MUX_MIN(mux_rect_width(area), mux_rect_height(area)) / 2;
    return MUX_LIMIT(radius, 0, MUX_MIN(most, RADIUS_MOST));
}

static void four_corners(
    const mux_painter_t *painter, const tile_t *tile, const mux_rect_t *area, const mux_colour_t colour, const mix_t mix
) {
    const mux_px_t right = area->right - mux_rect_width(&tile->rect) + 1;
    const mux_px_t bottom = area->bottom - mux_rect_height(&tile->rect) + 1;
    gpu_tile(painter, tile, NULL, area->left, area->top, FLIP_NONE, colour, mix);
    gpu_tile(painter, tile, NULL, right, area->top, FLIP_X, colour, mix);
    gpu_tile(painter, tile, NULL, area->left, bottom, FLIP_Y, colour, mix);
    gpu_tile(painter, tile, NULL, right, bottom, FLIP_X | FLIP_Y, colour, mix);
}

static void
round_fill(const mux_painter_t *painter, const mux_rect_t *area, const mux_px_t radius, const mux_colour_t colour) {
    if (!colour.alpha) return;
    if (!radius) {
        gpu_fill(painter, area, colour);
        return;
    }
    four_corners(painter, corner_tile(radius, 0), area, colour, MIX_NORMAL);
    gpu_fill(
        painter, &(mux_rect_t) {area->left + radius, area->top, area->right - radius, area->top + radius - 1}, colour
    );
    gpu_fill(painter, &(mux_rect_t) {area->left, area->top + radius, area->right, area->bottom - radius}, colour);
    gpu_fill(
        painter, &(mux_rect_t) {area->left + radius, area->bottom - radius + 1, area->right - radius, area->bottom},
        colour
    );
}

static mux_colour_t ramp(const mux_box_look_t *spec, const float at, const float first, const float last) {
    const float share = last > first ? MUX_LIMIT((at - first) / (last - first), 0.0f, 1.0f) : at > first;
    mux_colour_t colour = mux_colour_mix(spec->back_blend, spec->back_colour, (uint8_t) (share * 255.0f + 0.5f));
    colour.alpha = spec->back_alpha;
    return colour;
}

static void ramp_strips(
    const mux_painter_t *painter, const mux_rect_t *area, const mux_px_t radius, const mux_box_look_t *spec,
    const mux_px_t length, const mux_px_t first, const mux_px_t last
) {
    const bool down = spec->back_blend_way == MUX_BLEND_DOWN;
    mux_painter_t strip = *painter;
    for (mux_px_t from = 0, to = 1; from < length; from = to++) {
        const mux_colour_t colour = ramp(spec, (float) from + 0.5f, (float) first, (float) last);
        while (to < length && ramp(spec, (float) to + 0.5f, (float) first, (float) last).full == colour.full)
            to++;
        mux_rect_t band = *area;
        if (down) {
            band.top = area->top + from;
            band.bottom = area->top + to - 1;
        } else {
            band.left = area->left + from;
            band.right = area->left + to - 1;
        }
        if (area_meet(&strip.clip, &painter->clip, &band)) round_fill(&strip, area, radius, colour);
    }
}

static void
ramp_fill(const mux_painter_t *painter, const mux_rect_t *area, const mux_px_t radius, const mux_box_look_t *spec) {
    const bool down = spec->back_blend_way == MUX_BLEND_DOWN;
    const mux_px_t length = down ? mux_rect_height(area) : mux_rect_width(area);
    const mux_px_t across = down ? mux_rect_width(area) : mux_rect_height(area);
    const mux_px_t first = spec->back_blend_from * length >> 8, last = spec->back_blend_to * length >> 8;
    if (gpu_software) {
        ramp_strips(painter, area, radius, spec, length, first, last);
        return;
    }
    const mux_px_t marks[] = {radius, length - radius, first, last, length};

    mux_px_t cuts[6] = {0};
    int count = 1;
    while (cuts[count - 1] < length) {
        mux_px_t next = length;
        for (size_t i = 0; i < sizeof(marks) / sizeof(marks[0]); i++)
            if (marks[i] > cuts[count - 1]) next = MUX_MIN(next, marks[i]);
        cuts[count++] = next;
    }

    const tile_t *tile = radius ? corner_tile(radius, 0) : NULL;
    if (radius && (!tile || !tile->page)) return;
    corner_t middle;
    atlas_solid(&middle, tile);

    corner_t corners[5 * 3 * 4];
    uint16_t order[5 * 3 * 6];
    uint32_t used = 0, ordered = 0;
    for (int band = 0; band + 1 < count; band++) {
        const mux_px_t from = cuts[band], to = cuts[band + 1];
        const mux_colour_t start = ramp(spec, (float) from, (float) first, (float) last);
        const mux_colour_t end = ramp(spec, (float) to, (float) first, (float) last);
        const bool curved = radius && (to <= radius || from >= length - radius);
        const mux_px_t sides[] = {0, curved ? radius : across, curved ? across - radius : across, across};

        for (int part = 0; part < 3; part++) {
            if (sides[part] >= sides[part + 1]) continue;
            for (int k = 0; k < 4; k++) {
                const bool far_side = k == 1 || k == 2, later = k >= 2;
                const mux_px_t side = far_side ? sides[part + 1] : sides[part], at = later ? to : from;
                corner_t *corner = &corners[used + (uint32_t) k];
                *corner = middle;
                corner->x = (float) (area->left + (down ? side : at));
                corner->y = (float) (area->top + (down ? at : side));
                corner->colour = later ? end : start;
                if (!curved || part == 1) continue;
                const mux_px_t u = part ? across - side : side, v = from >= length - radius ? length - at : at;
                corner->u = (float) (tile->rect.left + (down ? u : v)) / GPU_ATLAS_WIDTH;
                corner->v = (float) (tile->rect.top + (down ? v : u)) / atlas_height(tile);
            }
            const uint32_t quad[] = {0, 1, 2, 0, 2, 3};
            for (int k = 0; k < 6; k++)
                order[ordered++] = (uint16_t) (used + quad[k]);
            used += 4;
        }
    }
    SDL_Texture *texture = gpu_atlas_texture(tile);
    gpu_mesh(painter, texture, corners, used, order, ordered, MIX_NORMAL);
}

static void border_corner(
    const mux_painter_t *painter, const mux_box_look_t *spec, const mux_rect_t *area, const mux_px_t radius,
    const int flip, const mux_colour_t colour
) {
    const bool across = spec->border_edges & (flip & FLIP_Y ? MUX_EDGE_BOTTOM : MUX_EDGE_TOP);
    const bool along = spec->border_edges & (flip & FLIP_X ? MUX_EDGE_RIGHT : MUX_EDGE_LEFT);
    if (!across && !along) return;
    const bool ring = across && along && spec->border_width < radius;
    const mux_px_t w = across ? radius : MUX_MIN(radius, spec->border_width);
    const mux_px_t h = along ? radius : MUX_MIN(radius, spec->border_width);
    const mux_rect_t part = {0, 0, w - 1, h - 1};
    gpu_tile(
        painter, corner_tile(radius, ring ? spec->border_width : 0), &part,
        flip & FLIP_X ? area->right - w + 1 : area->left, flip & FLIP_Y ? area->bottom - h + 1 : area->top, flip,
        colour, MIX_NORMAL
    );
}

static void border(const mux_painter_t *painter, const mux_box_look_t *spec, const mux_rect_t *area, const mux_px_t r) {
    const mux_colour_t colour = faded(spec->border_colour, spec->border_alpha);
    const mux_px_t most = (MUX_MIN(mux_rect_width(area), mux_rect_height(area)) + 1) / 2;
    const mux_px_t width = MUX_MIN(spec->border_width, most), side = spec->border_edges;
    const bool top = side & MUX_EDGE_TOP, bottom = side & MUX_EDGE_BOTTOM;
    if (r)
        for (int flip = 0; flip < 4; flip++)
            border_corner(painter, spec, area, r, flip, colour);

    const mux_px_t thin = MUX_MIN(width, r);
    if (top)
        gpu_fill(
            painter, &(mux_rect_t) {area->left + r, area->top, area->right - r, area->top + (r ? thin : width) - 1},
            colour
        );
    if (bottom)
        gpu_fill(
            painter,
            &(mux_rect_t) {area->left + r, area->bottom - (r ? thin : width) + 1, area->right - r, area->bottom}, colour
        );
    if (r && width > r) {
        if (top)
            gpu_fill(painter, &(mux_rect_t) {area->left, area->top + r, area->right, area->top + width - 1}, colour);
        if (bottom)
            gpu_fill(
                painter, &(mux_rect_t) {area->left, area->bottom - width + 1, area->right, area->bottom - r}, colour
            );
    }

    const mux_px_t above = area->top + (top ? MUX_MAX(r, width) : r);
    const mux_px_t below = area->bottom - (bottom ? MUX_MAX(r, width) : r);
    if (side & MUX_EDGE_LEFT)
        gpu_fill(painter, &(mux_rect_t) {area->left, above, area->left + width - 1, below}, colour);
    if (side & MUX_EDGE_RIGHT)
        gpu_fill(painter, &(mux_rect_t) {area->right - width + 1, above, area->right, below}, colour);
}

static void blur(float *line, float *spare, const int count, const int stride, const int reach) {
    const float scale = 1.0f / (float) ((reach + 1) * (reach + 1));
    for (int i = 0; i < count; i++)
        spare[i] = line[i * stride];
    float sum = 0.0f, falling = 0.0f, rising = 0.0f;
    for (int k = -reach; k <= reach; k++) {
        const float value = spare[MUX_LIMIT(k, 0, count - 1)];
        sum += value * (float) (reach + 1 - abs(k));
        if (k <= 0)
            falling += value;
        else
            rising += value;
    }
    for (int i = 0; i < count; i++) {
        line[i * stride] = sum * scale;
        const float next = spare[MUX_MIN(i + reach + 1, count - 1)];
        rising += next;
        sum += rising - falling;
        const float centre = spare[MUX_MIN(i + 1, count - 1)];
        falling += centre - spare[MUX_MAX(i - reach, 0)];
        rising -= centre;
    }
}

static const tile_t *shadow_tile(const mux_px_t radius, const mux_px_t core, const mux_px_t width) {
    const uint64_t key = (uint64_t) radius << 42 | (uint64_t) core << 21 | (uint64_t) width;
    const tile_t *tile = atlas_find(ATLAS_SHADOW, key);
    if (tile) return tile;

    const int grown = width / 2 + 1, size = core + grown, whole = size * 2;
    uint32_t pitch;
    uint32_t *out = atlas_add(ATLAS_SHADOW, key, size, size, &pitch, &tile);
    if (!out) return tile;

    float *shape = calloc((size_t) whole * (size_t) whole, sizeof(*shape));
    float *spare = malloc((size_t) whole * sizeof(*spare));
    const mux_px_t r = MUX_MIN(radius, core);
    for (int y = 0; y < core * 2; y++) {
        for (int x = 0; x < core * 2; x++) {
            const int across = MUX_MIN(x, core * 2 - 1 - x), down = MUX_MIN(y, core * 2 - 1 - y);
            shape[(y + grown) * whole + x + grown] =
                across < r && down < r ? disc_cover(across, down, (float) r, (float) r) : 1.0f;
        }
    }
    const int reach = width > 2 ? width / 2 + width % 2 : 0;
    for (int i = 0; i < whole; i++)
        blur(shape + i * whole, spare, whole, 1, reach);
    for (int i = 0; i < size; i++)
        blur(shape + i, spare, whole, whole, reach);
    for (int y = 0; y < size; y++, out += pitch)
        for (int x = 0; x < size; x++)
            out[x] = white_with(MUX_LIMIT(shape[y * whole + x], 0.0f, 1.0f));
    free(shape);
    free(spare);
    return tile;
}

static void shadow(const mux_painter_t *painter, const mux_box_look_t *spec, const mux_rect_t *area) {
    const mux_px_t width = MUX_MIN(spec->shadow_blur, RADIUS_MOST), grown = width / 2 + 1;
    if (width == 1 && spec->shadow_spread <= 0 && !spec->shadow_x && !spec->shadow_y) return;
    mux_rect_t core = area_moved(area, spec->shadow_x, spec->shadow_y);
    core = area_grown(&core, spec->shadow_spread);
    const mux_rect_t whole = area_grown(&core, grown);
    if (!area_touches(&whole, &painter->clip)) return;

    const mux_px_t half = MUX_MIN(mux_rect_width(&core), mux_rect_height(&core)) / 2;
    const mux_px_t radius = MUX_MIN(spec->corner, RADIUS_MOST);
    const mux_px_t corner = MUX_MIN(half, MUX_MAX(width / 2, radius)), size = corner + grown, end = size - 1;
    if (!corner) return;
    const tile_t *tile = shadow_tile(radius, corner, width);
    if (!tile || !tile->page) return;

    const mux_colour_t colour = faded(spec->shadow_colour, spec->shadow_alpha);
    const mux_px_t x1 = whole.left + size, x2 = whole.right - size, y1 = whole.top + size, y2 = whole.bottom - size;
    four_corners(painter, tile, &whole, colour, MIX_NORMAL);
    if (x1 <= x2) {
        const mux_rect_t slice = {end, 0, end, end};
        gpu_pull(painter, tile, &slice, &(mux_rect_t) {x1, whole.top, x2, y1 - 1}, FLIP_NONE, colour);
        gpu_pull(painter, tile, &slice, &(mux_rect_t) {x1, y2 + 1, x2, whole.bottom}, FLIP_Y, colour);
    }
    if (y1 <= y2) {
        const mux_rect_t slice = {0, end, end, end};
        gpu_pull(painter, tile, &slice, &(mux_rect_t) {whole.left, y1, x1 - 1, y2}, FLIP_NONE, colour);
        gpu_pull(painter, tile, &slice, &(mux_rect_t) {x2 + 1, y1, whole.right, y2}, FLIP_X, colour);
    }
    if (x1 <= x2 && y1 <= y2)
        gpu_pull(painter, tile, &(mux_rect_t) {end, end, end, end}, &(mux_rect_t) {x1, y1, x2, y2}, FLIP_NONE, colour);
}

static void outline(const mux_painter_t *painter, const mux_box_look_t *spec, const mux_rect_t *area) {
    const mux_rect_t inside = area_grown(area, spec->outline_gap - 1),
                     outside = area_grown(&inside, spec->outline_width);
    const mux_px_t inner = fitted(spec->corner, &inside);
    const mux_box_look_t ring = {
        .border_colour = spec->outline_colour,
        .border_alpha = spec->outline_alpha,
        .border_width = spec->outline_width,
        .border_edges = MUX_EDGE_ALL
    };
    border(painter, &ring, &outside, MUX_MIN(inner + spec->outline_width, RADIUS_MOST));
}

static void backdrop(mux_painter_t *painter, const mux_box_look_t *spec, const mux_rect_t *area) {
    mux_rect_t previous;
    const mux_image_look_t image = {.alpha = spec->back_image_alpha, .zoom = MUX_FULL_SIZE};
    const picture_t *picture = picture_find(spec->back_image, false);
    if (!picture || !paint_narrow(painter, area, &previous)) return;
    const mux_px_t w = picture->w, h = picture->h;
    if (spec->back_image_tiled) {
        for (mux_px_t y = area->top; y <= painter->clip.bottom; y += h)
            for (mux_px_t x = area->left; x <= painter->clip.right; x += w)
                mux_draw_image(painter, &image, &(mux_rect_t) {x, y, x + w - 1, y + h - 1}, spec->back_image);
    } else {
        const mux_px_t x = area->left + mux_rect_width(area) / 2 - w / 2;
        const mux_px_t y = area->top + mux_rect_height(area) / 2 - h / 2;
        mux_draw_image(painter, &image, &(mux_rect_t) {x, y, x + w - 1, y + h - 1}, spec->back_image);
    }
    painter->clip = previous;
}

void mux_box_look_init(mux_box_look_t *spec) {
    *spec = (mux_box_look_t) {.back_colour = mux_hex(0xFFFFFF),
                              .back_blend_to = 255,
                              .border_edges = MUX_EDGE_ALL,
                              .back_alpha = 255,
                              .border_alpha = 255,
                              .outline_alpha = 255,
                              .shadow_alpha = 255,
                              .back_image_alpha = 255};
}

void mux_draw_box(mux_painter_t *painter, const mux_box_look_t *spec, const mux_rect_t *area) {
    if (area->left > area->right || area->top > area->bottom) return;
    const mux_px_t radius = fitted(spec->corner, area);
    if (spec->shadow_blur > 0 && spec->shadow_alpha > MUX_ALPHA_FAINT) shadow(painter, spec, area);
    if (area_touches(area, &painter->clip)) {
        if (spec->back_alpha > MUX_ALPHA_FAINT) {
            if (spec->back_blend_way)
                ramp_fill(painter, area, radius, spec);
            else
                round_fill(painter, area, radius, faded(spec->back_colour, spec->back_alpha));
        }
        if (spec->back_image && spec->back_image_alpha > MUX_ALPHA_FAINT) backdrop(painter, spec, area);
        if (spec->border_width > 0 && spec->border_alpha > MUX_ALPHA_FAINT && spec->border_edges)
            border(painter, spec, area, radius);
    }
    if (spec->outline_width > 0 && spec->outline_alpha > MUX_ALPHA_FAINT) outline(painter, spec, area);
}

static mux_box_look_t box_look(const look_t *look, const mux_alpha_t alpha) {
    return (mux_box_look_t) {
        .back_colour = LOOK_COLOUR(look, BACK_COLOUR),
        .back_blend = LOOK_COLOUR(look, BACK_BLEND),
        .border_colour = LOOK_COLOUR(look, BORDER_COLOUR),
        .outline_colour = LOOK_COLOUR(look, OUTLINE_COLOUR),
        .shadow_colour = LOOK_COLOUR(look, SHADOW_COLOUR),
        .back_image = LOOK_PTR(look, BACK_IMAGE),
        .corner = LOOK_NUM(look, CORNER),
        .border_width = LOOK_NUM(look, BORDER_WIDTH),
        .outline_width = LOOK_NUM(look, OUTLINE_WIDTH),
        .outline_gap = LOOK_NUM(look, OUTLINE_GAP),
        .back_blend_from = LOOK_NUM(look, BACK_BLEND_FROM),
        .back_blend_to = LOOK_NUM(look, BACK_BLEND_TO),
        .shadow_blur = LOOK_NUM(look, SHADOW_BLUR),
        .shadow_x = LOOK_NUM(look, SHADOW_X),
        .shadow_y = LOOK_NUM(look, SHADOW_Y),
        .shadow_spread = LOOK_NUM(look, SHADOW_SPREAD),
        .border_edges = (uint8_t) LOOK_NUM(look, BORDER_EDGES),
        .back_blend_way = (uint8_t) LOOK_NUM(look, BACK_BLEND_WAY),
        .back_alpha = seen_alpha((mux_alpha_t) LOOK_NUM(look, BACK_ALPHA), alpha),
        .border_alpha = seen_alpha((mux_alpha_t) LOOK_NUM(look, BORDER_ALPHA), alpha),
        .outline_alpha = seen_alpha((mux_alpha_t) LOOK_NUM(look, OUTLINE_ALPHA), alpha),
        .shadow_alpha = seen_alpha((mux_alpha_t) LOOK_NUM(look, SHADOW_ALPHA), alpha),
        .back_image_alpha = seen_alpha((mux_alpha_t) LOOK_NUM(look, BACK_IMAGE_ALPHA), alpha),
        .back_image_tiled = LOOK_NUM(look, BACK_IMAGE_TILED) != 0,
    };
}

void paint_box(
    mux_painter_t *painter, const mux_item_t *item, const uint32_t part, const mux_rect_t *area, mux_alpha_t alpha
) {
    const look_t *look = look_of(item, part);
    if (!LOOK_NUM(look, BACK_ALPHA) && !LOOK_NUM(look, BORDER_WIDTH) && !LOOK_NUM(look, OUTLINE_WIDTH)
        && !LOOK_NUM(look, SHADOW_BLUR) && !LOOK_PTR(look, BACK_IMAGE))
        return;
    if (part) alpha = seen_alpha(alpha, (mux_alpha_t) LOOK_NUM(look, ALPHA));
    if (!alpha) return;
    mux_box_look_t spec = box_look(look, alpha);
    if (LOOK_NUM(look, CLIP_CORNERS) && !part && spec.corner) spec.back_image = NULL;
    mux_draw_box(painter, &spec, area);
}

static mux_shadow_t effect(const mux_colour_t colour, const mux_alpha_t alpha, const mux_px_t x, const mux_px_t y) {
    return (mux_shadow_t) {colour, x, y, alpha, alpha > MUX_ALPHA_FAINT};
}

void mux_set_text_shadow(
    const int enabled, const mux_colour_t colour, const mux_alpha_t alpha, const int16_t x, const int16_t y,
    const mux_colour_t focus_colour, const mux_alpha_t focus_alpha, const int16_t focus_x, const int16_t focus_y
) {
    text_shades = enabled != 0;
    text_shade = (shade_t) {effect(colour, enabled ? alpha : 0, x, y),
                            effect(focus_colour, enabled ? focus_alpha : 0, focus_x, focus_y)};
}

void mux_set_image_shadow(
    const int enabled, const mux_colour_t colour, const mux_alpha_t alpha, const int16_t x, const int16_t y,
    const mux_colour_t focus_colour, const mux_alpha_t focus_alpha, const int16_t focus_x, const int16_t focus_y
) {
    image_shade = (shade_t) {effect(colour, enabled ? alpha : 0, x, y),
                             effect(focus_colour, enabled ? focus_alpha : 0, focus_x, focus_y)};
}

void mux_shadow_zone_remove(const mux_item_t *container) {
    for (int i = 0; i < zone_count; i++)
        if (zones[i].container == container) zones[i--] = zones[--zone_count];
}

static void zone_gone(mux_signal_t *signal) {
    mux_shadow_zone_remove(signal->item);
}

void mux_shadow_zone_add(
    mux_item_t *container, const mux_colour_t colour, const mux_alpha_t alpha, const int8_t x, const int8_t y,
    const mux_colour_t focus_colour, const mux_alpha_t focus_alpha, const int8_t focus_x, const int8_t focus_y
) {
    int at = 0;
    while (at < zone_count && zones[at].container != container)
        at++;
    if (at == ZONES) return;
    if (at == zone_count) {
        zone_count++;
        mux_listen(container, MUX_ON_REMOVE, zone_gone, NULL);
    }
    zones[at] =
        (zone_t) {container, {effect(colour, alpha, x, y), effect(focus_colour, focus_alpha, focus_x, focus_y)}};
}

static mux_shadow_t text_effect(const mux_item_t *item, const uint16_t state) {
    if (!text_shades || item->traits & MUX_SHADOWLESS) return (mux_shadow_t) {0};
    for (const mux_item_t *up = zone_count ? item : NULL; up; up = up->parent)
        for (int i = 0; i < zone_count; i++)
            if (zones[i].container == up) return state & MUX_CHECKED ? zones[i].shade.focused : zones[i].shade.normal;
    if (!text_shade.normal.enabled && !text_shade.focused.enabled) return (mux_shadow_t) {0};
    for (const mux_item_t *up = item; up; up = up->parent)
        if (up->state & MUX_FOCUSED) return text_shade.focused;
    return text_shade.normal;
}

mux_shadow_t mux_get_image_shadow(const mux_item_t *item) {
    if (item->traits & MUX_SHADOWLESS) return (mux_shadow_t) {0};
    const bool focused = (item->state | (item->parent ? item->parent->state : 0)) & MUX_FOCUSED;
    return focused ? image_shade.focused : image_shade.normal;
}

mux_px_t paint_text_extent(mux_item_t *item) {
    const mux_font_t *font = LOOK_PTR(look_of(item, MUX_BODY), FONT);
    const mux_shadow_t shade = text_effect(item, item->state);
    const mux_px_t reach = MUX_MAX(abs(shade.x), abs(shade.y));
    return font->height / 4 + (shade.enabled ? reach : 0);
}

static text_paint_t
text_paint(const mux_item_t *item, const look_t *look, const uint32_t part, const uint16_t state, mux_alpha_t alpha) {
    if (part) alpha = seen_alpha(alpha, (mux_alpha_t) LOOK_NUM(look, ALPHA));
    return (text_paint_t) {
        .shape = look_text(look),
        .colour = LOOK_COLOUR(look, TEXT_COLOUR),
        .shadow = text_effect(item, state),
        .alpha = seen_alpha((mux_alpha_t) LOOK_NUM(look, TEXT_ALPHA), alpha),
        .line = (uint8_t) LOOK_NUM(look, TEXT_LINE),
    };
}

text_paint_t paint_text_look(const mux_item_t *item, const uint32_t part, const mux_alpha_t alpha) {
    return text_paint(item, look_of(item, part), part, item->state, alpha);
}

text_paint_t paint_text_as(const mux_item_t *item, const uint32_t part, const uint16_t state, const mux_alpha_t alpha) {
    return text_paint(item, look_as(item, part, state), part, state, alpha);
}

mux_box_look_t
paint_box_as(const mux_item_t *item, const uint32_t part, const uint16_t state, const mux_alpha_t alpha) {
    const look_t *look = look_as(item, part, state);
    return box_look(look, seen_alpha(alpha, (mux_alpha_t) LOOK_NUM(look, ALPHA)));
}

static const tile_t *letter_tile(const mux_font_t *font, const uint32_t letter, mux_letter_t *box) {
    const uint64_t face = (uint64_t) (uintptr_t) font, key = (uint64_t) font->serial << 32 | letter;
    const tile_t *tile = atlas_find(face, key);
    if (!font->get_letter(font, box, letter, 0)) return NULL;
    if (tile) return tile;

    const uint8_t *in = box->width && box->height ? font->get_pixels(font, letter) : NULL;
    uint32_t pitch;
    uint32_t *out = atlas_add(face, key, in ? box->width : 0, in ? box->height : 0, &pitch, &tile);
    for (int y = 0; out && y < box->height; y++, out += pitch, in += box->width)
        for (int x = 0; x < box->width; x++)
            out[x] = (uint32_t) in[x] << 24 | 0xFFFFFFu;
    return tile;
}

void paint_forget_font(const mux_font_t *font) {
    (void) font;
}

static void line_across(
    const mux_painter_t *painter, const text_paint_t *paint, const mux_px_t x, const mux_px_t y, const mux_px_t width
) {
    const mux_px_t thick = MUX_MAX(1, paint->shape.font->underline_thickness);
    gpu_fill(
        painter, &(mux_rect_t) {x, y - thick / 2, x + width - 1, y - thick / 2 + thick - 1},
        faded(paint->colour, paint->alpha)
    );
}

void paint_run(
    mux_painter_t *painter, const text_paint_t *paint, const text_run_t *run, const mux_px_t x, const mux_px_t y
) {
    const mux_font_t *font = paint->shape.font;
    if (!paint->alpha || y > painter->clip.bottom + font->height || y + font->height * 2 < painter->clip.top) return;
    const mux_colour_t colour = faded(paint->colour, paint->alpha);
    const mux_alpha_t depth = paint->shadow.enabled ? seen_alpha(paint->shadow.alpha, paint->alpha) : 0;
    const mux_colour_t shade = faded(paint->shadow.colour, depth);
    const mux_px_t baseline = y + font->height - font->baseline;

    for (uint32_t i = 0; i < run->count; i++) {
        const text_glyph_t *glyph = &run->glyphs[i];
        const mux_px_t left = x + glyph->x;
        if (left - font->height > painter->clip.right) break;
        if (left + glyph->advance + font->height < painter->clip.left || !glyph->advance) continue;
        if (!glyph->font) {
            const mux_box_look_t box = {
                .border_colour = paint->colour,
                .border_alpha = paint->alpha,
                .border_width = 1,
                .border_edges = MUX_EDGE_ALL
            };
            mux_draw_box(painter, &box, &(mux_rect_t) {left, y, left + glyph->advance - 2, y + font->height});
            continue;
        }
        mux_letter_t box = {0};
        const tile_t *tile = letter_tile(glyph->font, glyph->letter, &box);
        const mux_px_t top = baseline - box.height - box.offset_y;
        if (depth)
            gpu_tile(
                painter, tile, NULL, left + box.offset_x + paint->shadow.x, top + paint->shadow.y, FLIP_NONE, shade,
                MIX_NORMAL
            );
        gpu_tile(painter, tile, NULL, left + box.offset_x, top, FLIP_NONE, colour, MIX_NORMAL);
    }

    if (paint->line & MUX_LINE_THROUGH)
        line_across(
            painter, paint, x,
            y + font->height * 2 / 3 + (font->underline_thickness ? font->underline_thickness : 1) / 2, run->width
        );
    if (paint->line & MUX_LINE_UNDER) line_across(painter, paint, x, baseline - font->underline_position, run->width);
}

void paint_block(
    mux_painter_t *painter, const text_paint_t *paint, const mux_rect_t *area, const char *text,
    const text_block_t *block
) {
    if (!paint->alpha) return;
    static text_run_t run;
    const mux_font_t *font = paint->shape.font;
    const mux_px_t step = font->height + paint->shape.line_gap, room = mux_rect_width(area);
    for (uint32_t i = 0; i < block->count; i++) {
        const mux_px_t y = area->top + (mux_px_t) i * step;
        if (y > painter->clip.bottom + font->height) break;
        if (y + font->height * 2 < painter->clip.top) continue;
        const text_line_t *line = &block->lines[i];
        text_run_shape(&run, text + line->start, line->length, &paint->shape);
        paint_run(painter, paint, &run, area->left + text_shift(paint->shape.side, room - line->width), y);
    }
}

void mux_image_look_init(mux_image_look_t *spec) {
    *spec = (mux_image_look_t) {.alpha = MUX_ALPHA_FULL, .zoom = MUX_FULL_SIZE};
}

mux_rect_t paint_zoomed(const mux_px_t w, const mux_px_t h, const mux_px_t zoom, const mux_xy_t pivot) {
    if (zoom == MUX_FULL_SIZE) return (mux_rect_t) {0, 0, w - 1, h - 1};
    return (mux_rect_t) {pivot.x + (-pivot.x * zoom >> 8) - ZOOM_SPILL, pivot.y + (-pivot.y * zoom >> 8) - ZOOM_SPILL,
                         pivot.x + ((w - pivot.x) * zoom >> 8) + ZOOM_SPILL,
                         pivot.y + ((h - pivot.y) * zoom >> 8) + ZOOM_SPILL};
}

static void place_picture(
    mux_painter_t *painter, const mux_image_look_t *spec, const mux_rect_t *area, const void *src, const bool mask,
    const mux_colour_t colour
) {
    picture_t *picture = picture_find(src, mask);
    if (!picture) return;

    const mux_rect_t whole = {0, 0, picture->w - 1, picture->h - 1};
    if (spec->zoom == MUX_FULL_SIZE && picture->w <= TILE_IMAGE && picture->h <= TILE_IMAGE) {
        const tile_t *tile = picture_tile(picture);
        if (tile) {
            gpu_tile(painter, tile, NULL, area->left, area->top, FLIP_NONE, colour, MIX_NORMAL);
            return;
        }
    }

    SDL_Texture *texture = picture_texture(picture);
    if (!texture) return;
    const mux_rect_t to = paint_zoomed(picture->w, picture->h, spec->zoom, spec->pivot);
    const mux_rect_t placed = area_moved(&to, area->left, area->top);
    gpu_stretch(painter, texture, (float) picture->w, (float) picture->h, &whole, &placed, colour, MIX_NORMAL);
}

void mux_draw_image(mux_painter_t *painter, const mux_image_look_t *spec, const mux_rect_t *area, const void *src) {
    if (!src || spec->alpha <= MUX_ALPHA_FAINT) return;
    if (spec->shadow.enabled) {
        const mux_rect_t moved = area_moved(area, spec->shadow.x, spec->shadow.y);
        place_picture(
            painter, spec, &moved, src, true, faded(spec->shadow.colour, seen_alpha(spec->shadow.alpha, spec->alpha))
        );
    }
    const bool tinted = spec->tint_alpha > MUX_ALPHA_FAINT;
    const mux_colour_t colour = mux_colour_mix(spec->tint, mux_hex(0xFFFFFF), tinted ? spec->tint_alpha : 0);
    place_picture(painter, spec, area, src, tinted && !spec->keep_colours, faded(colour, spec->alpha));
}

void mux_draw_quad(
    mux_painter_t *painter, const void *src, const mux_corner_t corners[4], const mux_colour_t colour,
    const mux_alpha_t alpha
) {
    picture_t *picture = src ? picture_find(src, false) : NULL;
    SDL_Texture *texture = picture ? picture_texture(picture) : NULL;
    if (src && !texture) return;
    corner_t out[4];
    for (int i = 0; i < 4; i++) {
        out[i] = (corner_t) {corners[i].x, corners[i].y, corners[i].u, corners[i].v, faded(colour, alpha)};
        if (!src) atlas_solid(&out[i], NULL);
    }
    gpu_mesh(
        painter, texture ? texture : gpu_atlas_texture(NULL), out, 4, (const uint16_t[]) {0, 1, 2, 0, 2, 3}, 6,
        MIX_NORMAL
    );
}

static float depth_at(const camera_t *camera, const float x, const float y) {
    const float px = x - camera->middle_x, py = y - camera->middle_y;
    const float across = px * camera->cos_z - py * camera->sin_z, down = px * camera->sin_z + py * camera->cos_z;
    return across * camera->sin_y * camera->cos_x - down * camera->sin_x;
}

static void projected(const camera_t *camera, const float x, const float y, const float side, corner_t *out) {
    const float px = x - camera->middle_x, py = y - camera->middle_y;
    const float across = px * camera->cos_z - py * camera->sin_z, down = px * camera->sin_z + py * camera->cos_z;
    float at_x, at_y, away;
    if (camera->half_width > 0.0f) {
        const float from_edge = side < 0.0f ? across + camera->half_width : camera->half_width - across;
        at_x = side * (camera->half_width - from_edge * camera->cos_y);
        at_y = down;
        away = from_edge * camera->fold;
    } else {
        const float turned = across * camera->sin_y;
        at_x = across * camera->cos_y;
        at_y = down * camera->cos_x + turned * camera->sin_x;
        away = turned * camera->cos_x - down * camera->sin_x;
    }
    const float scale = camera->focal / MUX_MAX(1.0f, camera->focal + away + camera->back) * camera->zoom;
    out->x = camera->middle_x + camera->shift_x + at_x * scale;
    out->y = camera->middle_y + camera->shift_y + at_y * scale;
}

typedef struct {
    float left, right, from1, from2, to1, to2;
    int columns, rows;
    float alpha1, alpha2, side;
} sheet_t;

static void sheet(const mux_painter_t *painter, const mux_painter_t *layer, const camera_t *camera, sheet_t s) {
    static corner_t corners[(MESH_WIDE + 1) * (MESH_TALL + 1)];
    static uint16_t order[MESH_WIDE * MESH_TALL * 6];
    s.columns = MUX_LIMIT(s.columns, 1, MESH_WIDE);
    s.rows = MUX_LIMIT(s.rows, 1, MESH_TALL);

    float w, h;
    SDL_Texture *texture = gpu_page_texture(layer, &w, &h);
    uint32_t count = 0, ordered = 0;
    for (int row = 0; row <= s.rows; row++) {
        const float down = (float) row / (float) s.rows, from = s.from1 + (s.from2 - s.from1) * down;
        const float to = s.to1 + (s.to2 - s.to1) * down, alpha = s.alpha1 + (s.alpha2 - s.alpha1) * down;
        for (int column = 0; column <= s.columns; column++) {
            const float x = s.left + (s.right - s.left) * (float) column / (float) s.columns;
            corner_t *corner = &corners[count++];
            projected(camera, x, to, s.side, corner);
            corner->u = (x + (float) layer->left) / w;
            corner->v = (from + (float) layer->top) / h;
            float shown = alpha;
            if (camera->half_width > 0.0f)
                shown *= MUX_MIN(1.0f, fabsf(x - camera->middle_x) / (camera->half_width * 0.45f));
            const uint32_t level = (uint32_t) shown;
            corner->colour.full = level * 0x01010101u;
        }
    }
    for (int row = 0; row < s.rows; row++) {
        for (int column = 0; column < s.columns; column++) {
            const int at = row * (s.columns + 1) + column, under = at + s.columns + 1;
            const int quad[] = {at, at + 1, under, at + 1, under + 1, under};
            for (int k = 0; k < 6; k++)
                order[ordered++] = (uint16_t) quad[k];
        }
    }
    gpu_mesh(painter, texture, corners, count, order, ordered, MIX_LAYER);
}

static void sheets(const mux_painter_t *painter, const mux_painter_t *layer, const camera_t *camera, sheet_t s) {
    if (camera->half_width <= 0.0f) {
        sheet(painter, layer, camera, s);
        return;
    }
    const float right = s.right;
    s.columns = MUX_MAX(1, s.columns / 2);
    s.right = MUX_LIMIT(camera->middle_x, s.left, right);
    s.side = -1.0f;
    sheet(painter, layer, camera, s);
    s.left = s.right;
    s.right = right;
    s.side = 1.0f;
    sheet(painter, layer, camera, s);
}

static mux_px_t flat_until(const mux_item_t *item) {
    mux_px_t end = MUX_PX_MIN;
    for (uint32_t i = 0; i < item->child_count; i++) {
        const mux_item_t *child = item->children[i];
        if ((child->traits & (MUX_STAYS_FLAT | MUX_HIDDEN)) == MUX_STAYS_FLAT && child->rect.bottom >= item->rect.top)
            end = MUX_MAX(end, child->rect.bottom + 1);
    }
    const mux_px_t limit = end;
    for (uint32_t i = 0; i < item->child_count && limit != MUX_PX_MIN; i++) {
        const mux_item_t *child = item->children[i];
        if (child->traits & (MUX_STAYS_FLAT | MUX_HIDDEN)) continue;
        if (child->rect.top < end && child->rect.bottom >= end) end = child->rect.top;
    }
    return end;
}

static float turn_of(const mux_px_t tenths) {
    return (float) tenths * (float) M_PI / 1800.0f;
}

static void show_tilted(
    mux_painter_t *painter, const mux_painter_t *layer, const mux_item_t *item, const look_t *look,
    const mux_rect_t *area, const mux_alpha_t alpha
) {
    const mux_tilt_t *tilt = item->tilt;
    const float x1 = (float) item->rect.left, x2 = (float) item->rect.right + 1.0f;
    const float y1 = (float) item->rect.top, y2 = (float) item->rect.bottom + 1.0f;
    const float width = x2 - x1, height = y2 - y1;
    const float rx = turn_of(tilt->rotate_x), ry = turn_of(tilt->rotate_y), rz = turn_of(LOOK_NUM(look, TURN));
    const mux_px_t zoom = LOOK_NUM(look, ZOOM);

    camera_t camera = {
        .cos_x = cosf(rx),
        .sin_x = sinf(rx),
        .cos_y = cosf(ry),
        .sin_y = sinf(ry),
        .cos_z = cosf(rz),
        .sin_z = sinf(rz),
        .middle_x = (x1 + x2) / 2.0f,
        .middle_y = (y1 + y2) / 2.0f,
        .focal = tilt->perspective > 0 ? (float) tilt->perspective : 2.0f * MUX_MAX(width, height),
        .zoom = zoom > 0 ? (float) zoom / MUX_FULL_SIZE : 1.0f,
        .back = (float) tilt->depth
    };
    if (tilt->anchor == 2) {
        camera.half_width = width / 2.0f;
        camera.fold = fabsf(camera.sin_y);
    } else {
        const float near_top = MUX_MIN(depth_at(&camera, x1, y1), depth_at(&camera, x2, y1));
        const float near_bottom = MUX_MIN(depth_at(&camera, x1, y2), depth_at(&camera, x2, y2));
        camera.back -= MUX_MIN(near_top, near_bottom);
    }
    if (tilt->anchor == 1) {
        const float held_x = camera.sin_y > 0.0f ? x1 : camera.sin_y < 0.0f ? x2 : camera.middle_x;
        const float held_y = camera.sin_x > 0.0f ? y2 : camera.sin_x < 0.0f ? y1 : camera.middle_y;
        corner_t held;
        projected(&camera, held_x, held_y, 0.0f, &held);
        camera.shift_x = held_x - held.x;
        camera.shift_y = held_y - held.y;
    }

    mux_rect_t previous;
    if (!paint_narrow(painter, area, &previous)) return;
    const float left = (float) area->left, right = (float) area->right + 1.0f, bottom = (float) area->bottom + 1.0f;
    const int columns = (tilt->rotate_y ? (int) ((right - left) / MESH_STEP) : 4) & ~1;
    const int rows = tilt->rotate_x ? MUX_MAX(8, mux_rect_height(area) / MESH_STEP) : 4;

    if (tilt->reflect) {
        const float mirrored = height * 0.4f;
        sheets(
            painter, layer, &camera,
            (sheet_t) {x1, x2, y2, y2 - mirrored, y2, y2 + mirrored, columns, MIRROR_ROWS,
                       (float) ALPHA_MIX(tilt->reflect, alpha), 0.0f, 0.0f}
        );
    }

    const mux_px_t flat = MUX_LIMIT(flat_until(item), area->top, area->bottom + 1);
    if (flat > area->top) {
        float w, h;
        SDL_Texture *texture = gpu_page_texture(layer, &w, &h);
        const mux_rect_t band = {area->left, area->top, area->right, flat - 1};
        const mux_rect_t part = area_moved(&band, layer->left, layer->top);
        gpu_stretch(painter, texture, w, h, &part, &band, (mux_colour_t) {.full = alpha * 0x01010101u}, MIX_LAYER);
    }
    sheets(
        painter, layer, &camera,
        (sheet_t) {left, right, (float) flat, bottom, (float) flat, bottom, columns, rows, alpha, alpha, 0.0f}
    );
    painter->clip = previous;
}

static void show_layer(
    mux_painter_t *painter, const mux_painter_t *layer, const mux_item_t *item, const look_t *look,
    const mux_rect_t *area, const mux_alpha_t alpha
) {
    float w, h;
    SDL_Texture *texture = gpu_page_texture(layer, &w, &h);
    const mux_colour_t colour = {.full = alpha * 0x01010101u};
    const mux_px_t zoom = LOOK_NUM(look, ZOOM), angle = LOOK_NUM(look, TURN);
    if (zoom == MUX_FULL_SIZE && !angle) {
        const mux_rect_t part = area_moved(area, layer->left, layer->top);
        gpu_stretch(painter, texture, w, h, &part, area, colour, MIX_LAYER);
        return;
    }

    const float scale = (float) zoom / MUX_FULL_SIZE, across = cosf(turn_of(angle)) * scale;
    const float down = sinf(turn_of(angle)) * scale;
    const mux_xy_t pivot = transform_pivot(item);
    corner_t corners[4];
    for (int i = 0; i < 4; i++) {
        const mux_px_t x = i == 1 || i == 2 ? area->right + 2 : area->left - 1,
                       y = i >= 2 ? area->bottom + 2 : area->top - 1;
        const float px = (float) (x - pivot.x), py = (float) (y - pivot.y);
        corners[i] = (corner_t) {(float) pivot.x + px * across - py * down, (float) pivot.y + px * down + py * across,
                                 (float) (x + layer->left) / w, (float) (y + layer->top) / h, colour};
    }
    gpu_mesh(painter, texture, corners, 4, (const uint16_t[]) {0, 1, 2, 0, 2, 3}, 6, MIX_LAYER);
}

static void draw_children(mux_painter_t *painter, const mux_item_t *item, const mux_alpha_t alpha) {
    for (uint32_t i = 0; i < item->child_count; i++)
        paint_item(painter, item->children[i], alpha);
}

void paint_rounded(mux_painter_t *painter, const mux_painter_t *layer, const mux_rect_t *shape, mux_px_t radius) {
    radius = fitted(radius, shape);
    if (!gpu_software) four_corners(layer, corner_tile(radius, 0), shape, mux_hex(0xFFFFFF), MIX_MASK);
    float w, h;
    SDL_Texture *texture = gpu_page_texture(layer, &w, &h);
    const mux_rect_t part = area_moved(&painter->clip, layer->left, layer->top);
    gpu_stretch(painter, texture, w, h, &part, &painter->clip, (mux_colour_t) {.full = 0xFFFFFFFFu}, MIX_LAYER);
}

void paint_inside(
    mux_painter_t *painter, const mux_rect_t *shape, const mux_px_t radius, const mux_box_look_t *spec,
    const mux_rect_t *area
) {
    mux_rect_t previous;
    mux_painter_t layer;
    if (!paint_narrow(painter, shape, &previous)) return;
    const mux_px_t curve = fitted(radius, shape);
    if (!curve) {
        mux_draw_box(painter, spec, area);
    } else if (gpu_layer(painter, &layer, &painter->clip)) {
        mux_draw_box(&layer, spec, area);
        paint_rounded(painter, &layer, shape, curve);
    }
    painter->clip = previous;
}

static void
draw_clipped_children(mux_painter_t *painter, const mux_item_t *item, const look_t *look, const mux_alpha_t alpha) {
    const mux_px_t radius = fitted(LOOK_NUM(look, CORNER), &item->rect);
    const void *image = LOOK_PTR(look, BACK_IMAGE);
    mux_box_look_t spec = box_look(look, alpha);
    mux_painter_t layer;
    if ((!item->child_count && !image) || !gpu_layer(painter, &layer, &painter->clip)) return;
    if (image && spec.back_image_alpha) backdrop(&layer, &spec, &item->rect);
    draw_children(&layer, item, alpha);
    paint_rounded(painter, &layer, &item->rect, radius);
}

static void draw_bars(mux_painter_t *painter, const mux_item_t *item, const mux_alpha_t alpha) {
    if (item->scrollbar_mode == MUX_SCROLLBAR_OFF || !(item->traits & MUX_SCROLLS)) return;
    mux_rect_t vertical, horizontal;
    if (!scroll_bars(item, &vertical, &horizontal)) return;
    if (vertical.left <= vertical.right) paint_box(painter, item, MUX_SCROLLBAR, &vertical, alpha);
    if (horizontal.left <= horizontal.right) paint_box(painter, item, MUX_SCROLLBAR, &horizontal, alpha);
}

static void draw_item(mux_painter_t *painter, mux_item_t *item, const mux_alpha_t alpha) {
    const mux_rect_t outer = painter->clip, reach = area_grown(&item->rect, item->overhang);
    const bool open = item->traits & MUX_SPILLS, seen = area_meet(&painter->clip, &outer, &reach);
    if (!seen && !open) {
        painter->clip = outer;
        return;
    }
    const mux_rect_t own = painter->clip;
    const mux_kind_t *type = item->kind;
    while (!type->draw && type->base)
        type = type->base;
    if (seen) {
        type->draw(item, painter, alpha);
        if (item->listeners) mux_send(item, MUX_ON_PAINT, painter);
    }

    const look_t *look = look_of(item, MUX_BODY);
    if (open || area_meet(&painter->clip, &outer, &item->rect)) {
        if (open) painter->clip = outer;
        if (LOOK_NUM(look, CLIP_CORNERS) && LOOK_NUM(look, CORNER) && !open)
            draw_clipped_children(painter, item, look, alpha);
        else
            draw_children(painter, item, alpha);
    }

    if (seen) {
        painter->clip = own;
        for (type = item->kind; type; type = type->base)
            if (type->draw_after) {
                type->draw_after(item, painter, alpha);
                break;
            }
        draw_bars(painter, item, alpha);
        if (item->listeners) mux_send(item, MUX_ON_PAINT_AFTER, painter);
    }
    painter->clip = outer;
}

void paint_item(mux_painter_t *painter, mux_item_t *item, mux_alpha_t alpha) {
    if (item->traits & MUX_HIDDEN) return;
    const mux_rect_t reach = screen_reach(item);
    item->drawn = reach;
    if (!(item->traits & MUX_SPILLS) && !area_touches(&reach, &painter->clip)) return;

    const look_t *look = look_of(item, MUX_BODY);
    alpha = seen_alpha(alpha, (mux_alpha_t) LOOK_NUM(look, ALPHA));
    if (!alpha) return;

    const mux_alpha_t whole = (mux_alpha_t) LOOK_NUM(look, WHOLE_ALPHA);
    const bool tilted = item->tilt && mux_is_tilted(item);
    const bool moved = tilted || LOOK_NUM(look, ZOOM) != MUX_FULL_SIZE || LOOK_NUM(look, TURN);
    if (whole <= MUX_ALPHA_FAINT) return;
    if (whole == MUX_ALPHA_FULL && !moved) {
        draw_item(painter, item, alpha);
        return;
    }

    mux_painter_t layer;
    const mux_rect_t full = area_grown(&item->rect, item->overhang);
    mux_rect_t area = full;
    if (!moved && !area_meet(&area, &full, &painter->clip)) return;
    if (area.left > area.right || area.top > area.bottom || !gpu_layer(painter, &layer, &area)) return;
    draw_item(&layer, item, alpha);
    layer.clip = area;
    if (tilted)
        show_tilted(painter, &layer, item, look, &area, whole);
    else
        show_layer(painter, &layer, item, look, &area, whole);
}

void mux_draw_item(mux_painter_t *painter, mux_item_t *item) {
    const mux_alpha_t alpha = item->parent ? mux_get_shown_alpha(item->parent, MUX_BODY) : MUX_ALPHA_FULL;
    paint_item(painter, item, alpha);
}
