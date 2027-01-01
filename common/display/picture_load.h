#pragma once

#include <stdint.h>
#include <common/compat/sdl.h>

typedef int (*picture_wanted_t)(void *user);

void picture_size(const char *path, int *w, int *h);
int picture_size_allowed(int w, int h);

int picture_scale(const char *path, int w, int h, uint8_t *bgra, picture_wanted_t wanted, void *user);
SDL_Surface *picture_within(const char *path, int max_w, int max_h);
