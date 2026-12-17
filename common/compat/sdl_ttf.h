#pragma once

#include "sdl.h"

#if MU_SDL_MAJOR == 3
#include <SDL3_ttf/SDL_ttf.h>

static inline TTF_Font *mu_ttf_open_font_index(const char *file, float size, long face) {
    const SDL_PropertiesID props = SDL_CreateProperties();
    if (!props) return NULL;
    SDL_SetStringProperty(props, TTF_PROP_FONT_CREATE_FILENAME_STRING, file);
    SDL_SetFloatProperty(props, TTF_PROP_FONT_CREATE_SIZE_FLOAT, size);
    SDL_SetNumberProperty(props, TTF_PROP_FONT_CREATE_FACE_NUMBER, face);
    TTF_Font *font = TTF_OpenFontWithProperties(props);
    SDL_DestroyProperties(props);
    return font;
}
#else
#include <SDL2/SDL_ttf.h>
#include "sdl2_ttf.h"
#endif
