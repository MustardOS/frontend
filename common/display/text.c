#include <stdlib.h>
#include <common/display/text.h>
#include <common/runtime/init.h>
#include <common/runtime/log.h>

#define TXT_SHADOW_ALPHA 160

void sdl_text_die(const char *msg) {
    LOG_ERROR(mux_module, "%s: %s", msg, SDL_GetError());
    exit(1);
}

float sdl_smoothstep01(const float t) {
    if (t <= 0.0f) return 0.0f;
    if (t >= 1.0f) return 1.0f;

    return t * t * (3.0f - 2.0f * t);
}

static SDL_Surface *add_shadow(SDL_Surface *text, const int shadow_offset) {
    if (!text) return NULL;

    SDL_Surface *out = SDL_CreateSurface(text->w + shadow_offset, text->h + shadow_offset, SDL_PIXELFORMAT_RGBA32);
    if (out) {
        for (int y = 0; y < text->h; y++) {
            const Uint32 *from = (const Uint32 *) ((const Uint8 *) text->pixels + (size_t) y * (size_t) text->pitch);
            Uint32 *to = (Uint32 *) ((Uint8 *) out->pixels + (size_t) (y + shadow_offset) * (size_t) out->pitch);

            for (int x = 0; x < text->w; x++)
                to[x + shadow_offset] = (from[x] >> 24) * TXT_SHADOW_ALPHA / 255 << 24;
        }

        SDL_SetSurfaceBlendMode(text, SDL_BLENDMODE_BLEND);
        SDL_BlitSurface(text, NULL, out, NULL);
    }

    SDL_DestroySurface(text);
    return out;
}

SDL_Surface *sdl_render_text_surface(TTF_Font *font, const char *text, const SDL_Color col, const int shadow_offset) {
    if (!text || !*text) return NULL;

    return add_shadow(TTF_RenderText_Blended(font, text, 0, col), shadow_offset);
}

SDL_Surface *sdl_render_text_wrapped_surface(
    TTF_Font *font, const char *text, const SDL_Color col, const int wrap_w, const int shadow_offset
) {
    if (!text || !*text) return NULL;

    TTF_SetFontWrapAlignment(font, TTF_HORIZONTAL_ALIGN_CENTER);

    return add_shadow(TTF_RenderText_Blended_Wrapped(font, text, 0, col, wrap_w), shadow_offset);
}

SDL_Texture *sdl_render_text(
    SDL_Renderer *renderer, TTF_Font *font, const char *text, const SDL_Color col, const int shadow_offset, int *out_w,
    int *out_h
) {
    SDL_Surface *surf = sdl_render_text_surface(font, text, col, shadow_offset);
    if (!surf) return NULL;

    SDL_Texture *t = SDL_CreateTextureFromSurface(renderer, surf);
    *out_w = surf->w;
    *out_h = surf->h;

    SDL_DestroySurface(surf);

    return t;
}

SDL_Texture *sdl_render_text_wrapped(
    SDL_Renderer *renderer, TTF_Font *font, const char *text, const SDL_Color col, const int wrap_w,
    const int shadow_offset, int *out_w, int *out_h
) {
    SDL_Surface *surf = sdl_render_text_wrapped_surface(font, text, col, wrap_w, shadow_offset);
    if (!surf) return NULL;

    SDL_Texture *t = SDL_CreateTextureFromSurface(renderer, surf);
    *out_w = surf->w;
    *out_h = surf->h;

    SDL_DestroySurface(surf);

    return t;
}
