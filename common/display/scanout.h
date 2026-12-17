#pragma once

#include <stddef.h>
#include <stdint.h>
#include <common/compat/sdl.h>

int scanout_take_frame(
    const void *data, int width, int height, size_t pitch, uint32_t drm_format, unsigned bytes_per_pixel,
    const SDL_Rect *source, const SDL_Rect *output
);

int scanout_take_planes(
    const uint8_t *const planes[3], const int pitches[3], int width, int height, uint32_t drm_format,
    const SDL_Rect *source, const SDL_Rect *output
);

int scanout_present(void);
int scanout_frame_ready(void);
int scanout_lend(int width, int height, uint32_t drm_format, void **data, size_t *pitch);

int scanout_active(void);

int scanout_leave(const void **pixels, int *width, int *height, size_t *pitch);

void scanout_shutdown(void);
