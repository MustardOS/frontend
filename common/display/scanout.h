#pragma once

#include <stddef.h>
#include <stdint.h>
#include <common/compat/sdl.h>

typedef struct scanout scanout_t;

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

/*
 * scanout_output_new:
 *  - connector_id must be non-zero; NULL is returned when it is 0.
 *  - The connector must already be bound to an active CRTC when first
 *    probed; after a modeset, call scanout_output_shutdown() to re-probe.
 *  - The instance borrows window and SDL's KMS fd; call
 *    scanout_output_free() before destroying window or shutting down
 *    SDL video.
 */
scanout_t *scanout_output_new(SDL_Window *window, uint32_t connector_id);
void scanout_output_free(scanout_t *s);

int scanout_output_take_frame(
    scanout_t *s, const void *data, int width, int height, size_t pitch, uint32_t drm_format, unsigned bytes_per_pixel,
    const SDL_Rect *source, const SDL_Rect *output
);

int scanout_output_take_planes(
    scanout_t *s, const uint8_t *const planes[3], const int pitches[3], int width, int height, uint32_t drm_format,
    const SDL_Rect *source, const SDL_Rect *output
);

int scanout_output_present(scanout_t *s);
int scanout_output_frame_ready(const scanout_t *s);
int scanout_output_lend(scanout_t *s, int width, int height, uint32_t drm_format, void **data, size_t *pitch);

int scanout_output_active(const scanout_t *s);

int scanout_output_leave(scanout_t *s, const void **pixels, int *width, int *height, size_t *pitch);

void scanout_output_shutdown(scanout_t *s);
