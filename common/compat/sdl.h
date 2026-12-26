#pragma once

#ifndef MU_SDL_MAJOR
#error "MU_SDL_MAJOR must be 2 or 3; the build sets it from SDL_MAJOR"
#endif

typedef void (*mu_gl_bind_fn)(unsigned int target, unsigned int texture);

#define MU_GL_TEXTURE_2D 0x0DE1

#if MU_SDL_MAJOR == 3
#include <SDL3/SDL.h>
#elif MU_SDL_MAJOR == 2
#include <SDL2/SDL.h>
#include "sdl2_core.h"
#else
#error "MU_SDL_MAJOR must be 2 or 3"
#endif

#if MU_SDL_MAJOR == 3
#define MU_JOYSTICK_NONE                     0
#define MU_WINDOW_FULLSCREEN_DESKTOP         SDL_WINDOW_FULLSCREEN
#define MU_RENDER_TARGET_SUPPORTED(renderer) ((void) (renderer), 1)
#define mu_draw_colour(renderer, colour)                                                                               \
    SDL_SetRenderDrawColorFloat(renderer, (colour).r, (colour).g, (colour).b, (colour).a)

static inline SDL_BlendMode mu_premultiplied_blend(void) {
    return SDL_BLENDMODE_BLEND_PREMULTIPLIED;
}

static inline SDL_FColor mu_vertex_colour(const SDL_Color colour) {
    return (SDL_FColor) {colour.r / 255.0f, colour.g / 255.0f, colour.b / 255.0f, colour.a / 255.0f};
}

static inline bool mu_render_read_pixels(
    SDL_Renderer *renderer, const SDL_Rect *rect, const SDL_PixelFormat format, void *pixels, const int pitch
) {
    SDL_Surface *captured = SDL_RenderReadPixels(renderer, rect);
    if (!captured) return false;

    SDL_Surface *converted = captured->format == format ? captured : SDL_ConvertSurface(captured, format);
    bool ok = converted != NULL;
    if (ok) {
        const int row = converted->w * SDL_BYTESPERPIXEL(format);
        for (int y = 0; y < converted->h; y++) {
            SDL_memcpy(
                (Uint8 *) pixels + (size_t) y * (size_t) pitch,
                (const Uint8 *) converted->pixels + (size_t) y * (size_t) converted->pitch, (size_t) row
            );
        }
    }

    if (converted && converted != captured) SDL_DestroySurface(converted);
    SDL_DestroySurface(captured);
    return ok;
}

static inline int mu_window_drm_fd(SDL_Window *window) {
    const char *driver = SDL_GetCurrentVideoDriver();
    if (!driver || SDL_strcmp(driver, "kmsdrm") != 0) return -1;
    return (int) SDL_GetNumberProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_KMSDRM_DRM_FD_NUMBER, -1);
}

static inline int mu_joystick_count(void) {
    int count = 0;
    SDL_free(SDL_GetJoysticks(&count));
    return count;
}

static inline int mu_renderer_max_texture_size(SDL_Renderer *renderer) {
    return (int) SDL_GetNumberProperty(
        SDL_GetRendererProperties(renderer), SDL_PROP_RENDERER_MAX_TEXTURE_SIZE_NUMBER, 0
    );
}

static inline bool mu_renderer_has_format(SDL_Renderer *renderer, const Uint32 format) {
    const SDL_PixelFormat *formats =
        SDL_GetPointerProperty(SDL_GetRendererProperties(renderer), SDL_PROP_RENDERER_TEXTURE_FORMATS_POINTER, NULL);
    for (; formats && *formats != SDL_PIXELFORMAT_UNKNOWN; formats++)
        if ((Uint32) *formats == format) return true;
    return false;
}

static inline bool mu_texture_query(SDL_Texture *texture, Uint32 *format, int *access, int *w, int *h) {
    if (!texture) return false;
    if (format) *format = (Uint32) texture->format;
    if (access) {
        *access = (int) SDL_GetNumberProperty(SDL_GetTextureProperties(texture), SDL_PROP_TEXTURE_ACCESS_NUMBER, 0);
    }
    if (w) *w = texture->w;
    if (h) *h = texture->h;
    return true;
}

static inline bool mu_gl_bind_texture(SDL_Texture *texture, mu_gl_bind_fn bind, float *texw, float *texh) {
    SDL_Renderer *renderer = SDL_GetRendererFromTexture(texture);
    if (!renderer || !SDL_FlushRenderer(renderer)) return false;
    const Sint64 name =
        SDL_GetNumberProperty(SDL_GetTextureProperties(texture), SDL_PROP_TEXTURE_OPENGLES2_TEXTURE_NUMBER, 0);
    if (name <= 0) return false;
    bind(MU_GL_TEXTURE_2D, (unsigned int) name);
    if (texw) *texw = 1.0f;
    if (texh) *texh = 1.0f;
    return true;
}

static inline void mu_gl_unbind_texture(SDL_Texture *texture, mu_gl_bind_fn bind) {
    (void) texture;
    bind(MU_GL_TEXTURE_2D, 0);
}
#define MU_KEY_SCANCODE(event) ((event)->scancode)
#define MU_KEY_SYM(event)      ((event)->key)
#define MU_KEY_MOD(event)      ((event)->mod)
#endif

#define MU_TICKS_PASSED(now, deadline) ((Sint32) ((Uint32) (deadline) - (Uint32) (now)) <= 0)

static inline const SDL_FRect *mu_frect(const SDL_Rect *rect, SDL_FRect *out) {
    if (!rect) return NULL;
    *out = (SDL_FRect) {(float) rect->x, (float) rect->y, (float) rect->w, (float) rect->h};
    return out;
}

static inline const SDL_FPoint *mu_fpoint(const SDL_Point *point, SDL_FPoint *out) {
    if (!point) return NULL;
    *out = (SDL_FPoint) {(float) point->x, (float) point->y};
    return out;
}

#define MU_FRECT(rect)   mu_frect((rect), &(SDL_FRect) {0})
#define MU_FPOINT(point) mu_fpoint((point), &(SDL_FPoint) {0})
