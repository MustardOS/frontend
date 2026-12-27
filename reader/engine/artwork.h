#pragma once

#include <stddef.h>

#define ARTWORK_MAX_SIDE 640

typedef enum {
    artwork_paper,
    artwork_ink,
    artwork_accent,
    artwork_half,
    artwork_colours,
} artwork_colour;

unsigned char *artwork_render(int width, int height, const char *commands, int scale, int reversed, size_t *size);
