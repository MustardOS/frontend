#pragma once

#include <stddef.h>
#include <stdint.h>

typedef struct {
    const char *name;
    int16_t width;
    int16_t height;
} theme_resolution_t;

extern const theme_resolution_t theme_resolutions[];

extern const size_t theme_resolution_count;

const theme_resolution_t *theme_resolution_find(const char *name);
