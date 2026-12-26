#pragma once

#include "mux.h"

#include <common/compat/sdl.h>

typedef struct {
    SDL_Renderer *renderer;
    mux_px_t width, height;
    bool antialias;
    void (*present)(void);
} mux_display_t;

void mux_display_open(const mux_display_t *display);
