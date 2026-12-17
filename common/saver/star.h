#pragma once

#include <common/compat/sdl.h>

int star_init(const SDL_Renderer *renderer, int screen_w, int screen_h);

void star_update(void);

void star_render(SDL_Renderer *renderer);

int star_active(void);

void star_stop(void);

void star_shutdown(void);
