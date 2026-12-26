#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <common/compat/sdl.h>
#include <common/compat/sdl_image.h>
#include <common/base/options.h>
#include <common/display/theme.h>
#include <common/runtime/init.h>
#include <common/ui/image.h>
#include <common/ui/nav/cell_art.h>
#include <common/ui/nav/menu_style.h>

#define CELL_ART_PANELS  16
#define CELL_ART_SOURCES 12

typedef struct {
    char item[64];
    int height;
    int found;
    mux_bitmap_t image;
} art_source;

typedef struct {
    mux_item_t *panel;
    char item[64];
    int w, h, slant, focused, native;
    char normal_path[MAX_BUFFER_SIZE];
    char focused_path[MAX_BUFFER_SIZE];
} art_panel;

static art_source sources[CELL_ART_SOURCES];
static art_panel panels[CELL_ART_PANELS];

static int find_art_path(const char *item, char *path, const size_t size) {
    const char *types[] = {"menu", "wall"};
    const int walls = theme.misc.menu_style_name[0] && !menu_style_card_art();
    const size_t count = walls ? sizeof(types) / sizeof(types[0]) : 1;
    for (size_t i = 0; i < count; i++) {
        if (load_element_image_specifics(mux_dim, mux_module, types[i], item, item, "png", path, size)) return 1;
    }
    return 0;
}

static const art_source *source_for(const char *item, const int height) {
    art_source *free_slot = NULL;
    for (int i = 0; i < CELL_ART_SOURCES; i++) {
        art_source *source = &sources[i];
        if (!source->item[0]) {
            if (!free_slot) free_slot = source;
            continue;
        }
        if (source->height == height && strcmp(source->item, item) == 0) return source;
    }

    art_source *source = free_slot ? free_slot : &sources[0];
    mux_image_forget(&source->image);
    free((void *) source->image.data);
    memset(source, 0, sizeof(*source));
    snprintf(source->item, sizeof(source->item), "%s", item);
    source->height = height;

    char path[MAX_BUFFER_SIZE];
    if (!find_art_path(item, path, sizeof(path))) return source;

    SDL_Surface *loaded = IMG_Load(path);
    SDL_Surface *argb = loaded ? SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_ARGB8888) : NULL;
    SDL_DestroySurface(loaded);
    if (!argb || argb->h <= 0) {
        SDL_DestroySurface(argb);
        return source;
    }

    const int width = argb->w * height / argb->h;
    SDL_Surface *scaled = width > 0 ? SDL_CreateSurface(width, height, SDL_PIXELFORMAT_ARGB8888) : NULL;
    if (scaled) {
        SDL_SetSurfaceBlendMode(argb, SDL_BLENDMODE_NONE);
        SDL_BlitSurfaceScaled(argb, NULL, scaled, NULL, SDL_SCALEMODE_NEAREST);
        const size_t size = (size_t) width * height * sizeof(uint32_t);
        uint32_t *pixels = malloc(size);
        if (pixels) {
            for (int y = 0; y < height; y++) {
                memcpy(
                    pixels + (size_t) y * width, (uint8_t *) scaled->pixels + (size_t) y * scaled->pitch,
                    (size_t) width * sizeof(uint32_t)
                );
            }
            source->image = (mux_bitmap_t) {.info = {MUX_PIXELS_ALPHA, (uint32_t) width, (uint32_t) height},
                                            .size = (uint32_t) size,
                                            .data = (const uint8_t *) pixels};
            source->found = 1;
        }
        SDL_DestroySurface(scaled);
    }
    SDL_DestroySurface(argb);
    return source;
}

static void hide_glyphs(mux_item_t *panel, const int hide) {
    for (int child = 0; child <= 2; child += 2) {
        mux_item_t *image = mux_get_child(panel, child);
        if (!image) continue;

        const mux_alpha_t normal = (mux_alpha_t) (child ? 0 : theme.grid.cell_default.image_alpha);
        mux_look_image_alpha(image, hide ? MUX_ALPHA_NONE : normal, MUX_BODY);
        mux_look_image_alpha(
            image, hide ? MUX_ALPHA_NONE : (mux_alpha_t) theme.grid.cell_focus.image_alpha, MUX_BODY | MUX_FOCUSED
        );
    }
}

static void refresh(art_panel *art) {
    const art_source *source = art->item[0] && art->h > 0 ? source_for(art->item, art->h) : NULL;
    hide_glyphs(art->panel, source && source->found);
    mux_repaint(art->panel);
}

static void draw_slice(mux_painter_t *ctx, const art_panel *art, const mux_rect_t *area, const mux_alpha_t alpha) {
    const int w = mux_rect_width(area);
    const int h = mux_rect_height(area);
    if (w <= 0 || h <= 0) return;

    const art_source *source = art->item[0] ? source_for(art->item, art->h) : NULL;
    const int found = source && source->found;

    const uint32_t fill = art->focused ? theme.grid.cell_focus.background : theme.grid.cell_default.background;
    const int fill_alpha =
        art->focused ? theme.grid.cell_focus.background_alpha : theme.grid.cell_default.background_alpha;

    const float s = (float) (abs(art->slant) < w ? abs(art->slant) : w - 1);
    const float top = art->slant > 0 ? s : 0.0f;
    const float bottom = art->slant > 0 ? 0.0f : s;
    const float face = (float) w - s;

    const float span = found ? (float) source->image.info.width : 1.0f;
    const float crop = found ? (span - (float) w) / 2.0f : 0.0f;
    const float xs[] = {top, top + face, bottom + face, bottom};
    const float ys[] = {0.0f, 0.0f, (float) h, (float) h};
    mux_corner_t corners[4];
    for (int i = 0; i < 4; i++) {
        const float u = (crop + xs[i]) / span;
        corners[i] = (mux_corner_t) {(float) area->left + xs[i], (float) area->top + ys[i],
                                     u < 0.0f   ? 0.0f
                                     : u > 1.0f ? 1.0f
                                                : u,
                                     ys[i] / (float) h};
    }

    mux_draw_quad(
        ctx, found ? &source->image : NULL, corners, found ? mux_hex(0xFFFFFF) : mux_hex(fill),
        found ? alpha : (mux_alpha_t) (fill_alpha * alpha / 255)
    );
}

static void art_draw_cb(mux_signal_t *e) {
    const art_panel *art = e->data;
    if (!art || art->panel != e->item) return;

    mux_rect_t area;
    mux_get_rect(art->panel, &area);

    const mux_alpha_t alpha = mux_get_shown_alpha(art->panel, MUX_BODY);
    if (alpha <= MUX_ALPHA_FAINT) return;

    mux_image_look_t look;
    mux_image_look_init(&look);
    look.alpha = alpha;
    if (art->native) {
        const int focused = mux_has_state(art->panel, MUX_FOCUSED) && art->focused_path[0];
        const char *src = focused ? art->focused_path : art->normal_path;
        if (src[0]) mux_draw_image(mux_signal_painter(e), &look, &area, src);
        return;
    }

    draw_slice(mux_signal_painter(e), art, &area, alpha);
}

static int native_path(const char *element, char *embed) {
    char path[MAX_BUFFER_SIZE];
    if (!element[0]
        || !load_element_image_specifics(mux_dim, mux_module, "menu", element, element, "png", path, sizeof(path))) {
        embed[0] = '\0';
        return 0;
    }
    snprintf(embed, MAX_BUFFER_SIZE, "%s", path);
    return 1;
}

static int native_paths(art_panel *art) {
    char focused[MAX_BUFFER_SIZE];
    snprintf(focused, sizeof(focused), "%s_focused", art->item);
    native_path(focused, art->focused_path);
    return native_path(art->item, art->normal_path);
}

static void native_fit(art_panel *art) {
    mux_image_info_t header;
    if (!mux_image_probe(art->normal_path, &header) || !header.width || !header.height) return;

    const mux_px_t left = mux_get_look_x(art->panel, MUX_BODY);
    const mux_px_t top = mux_get_look_y(art->panel, MUX_BODY);
    mux_set_size(art->panel, (mux_px_t) header.width, (mux_px_t) header.height);
    const mux_px_t x = (mux_px_t) (left + (art->w - (int) header.width) / 2);
    mux_set_position(art->panel, x, (mux_px_t) (top + (art->h - (int) header.height) / 2));
    hide_glyphs(art->panel, 1);

    mux_item_t *label = mux_get_child(art->panel, 1);
    mux_item_t *focused_glyph = mux_get_child(art->panel, 2);
    if (label) {
        mux_look_text_alpha(label, MUX_ALPHA_NONE, MUX_BODY);
        mux_look_text_alpha(label, MUX_ALPHA_NONE, MUX_BODY | MUX_FOCUSED);
    }
    if (focused_glyph) mux_hide(focused_glyph);
}

static void art_deleted(mux_signal_t *e) {
    art_panel *art = e->data;
    if (art && art->panel == e->item) memset(art, 0, sizeof(*art));
}

static art_panel *find_panel(const mux_item_t *panel) {
    for (int i = 0; i < CELL_ART_PANELS; i++) {
        if (panels[i].panel == panel) return &panels[i];
    }
    return NULL;
}

void cell_art_apply(
    mux_item_t *panel, const char *item, const int w, const int h, const int slant, const int focused, const int native
) {
    if (native) {
        art_panel probe = {0};
        snprintf(probe.item, sizeof(probe.item), "%s", item ? item : "");
        if (!native_paths(&probe)) return;
    }

    art_panel *art = find_panel(panel);
    for (int i = 0; !art && i < CELL_ART_PANELS; i++) {
        if (!panels[i].panel) art = &panels[i];
    }
    if (!art) return;

    if (art->panel != panel) {
        mux_listen(panel, MUX_ON_PAINT, art_draw_cb, art);
        mux_listen(panel, MUX_ON_REMOVE, art_deleted, art);
    }
    art->panel = panel;
    mux_look_whole_alpha(panel, MUX_ALPHA_FULL, MUX_BODY);
    mux_look_whole_alpha(panel, MUX_ALPHA_FULL, MUX_BODY | MUX_FOCUSED);

    snprintf(art->item, sizeof(art->item), "%s", item ? item : "");
    art->w = w;
    art->h = h;
    art->slant = slant;
    art->focused = focused;
    art->native = native;

    mux_look_corner(panel, 0, MUX_BODY);
    mux_look_border_width(panel, 0, MUX_BODY);
    mux_look_border_width(panel, 0, MUX_BODY | MUX_FOCUSED);
    mux_look_shadow_blur(panel, 0, MUX_BODY);
    mux_look_shadow_blur(panel, 0, MUX_BODY | MUX_FOCUSED);
    mux_look_back_alpha(panel, MUX_ALPHA_NONE, MUX_BODY);
    mux_look_back_alpha(panel, MUX_ALPHA_NONE, MUX_BODY | MUX_FOCUSED);
    mux_look_outline_width(panel, 0, MUX_BODY | MUX_FOCUSED);
    if (native) {
        native_paths(art);
        native_fit(art);
        mux_repaint(panel);
        return;
    }
    refresh(art);
}

void cell_art_item(mux_item_t *panel, const char *item) {
    art_panel *art = find_panel(panel);
    if (!art || strcmp(art->item, item ? item : "") == 0) return;

    snprintf(art->item, sizeof(art->item), "%s", item ? item : "");
    if (art->native) {
        native_paths(art);
        mux_repaint(panel);
        return;
    }
    refresh(art);
}

void cell_art_resize(mux_item_t *panel, const int w, const int h) {
    art_panel *art = find_panel(panel);
    if (!art || art->native || (art->w == w && art->h == h)) return;

    art->w = w;
    art->h = h;
    mux_repaint(panel);
}

mux_alpha_t cell_alpha(const mux_item_t *panel) {
    return mux_get_look_alpha(panel, MUX_BODY);
}

void cell_set_alpha(mux_item_t *panel, const mux_alpha_t alpha) {
    mux_look_alpha(panel, alpha, MUX_BODY);
}

void cell_art_forget(void) {
    memset(panels, 0, sizeof(panels));
}
