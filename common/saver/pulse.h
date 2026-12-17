#pragma once

#include <common/compat/sdl.h>

int pulse_init(const SDL_Renderer *renderer, int screen_w, int screen_h);

void pulse_update(void);

void pulse_render(SDL_Renderer *renderer);

int pulse_active(void);

void pulse_stop(void);

void pulse_shutdown(void);
