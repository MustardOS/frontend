#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <common/compat/sdl.h>
#include <common/compat/sdl_image.h>
#include "picture.h"

int picture_is_webp(const unsigned char *data, const size_t size) {
    return size > 12 && memcmp(data, "RIFF", 4) == 0 && memcmp(data + 8, "WEBP", 4) == 0;
}

unsigned char *picture_from_webp(const unsigned char *data, const size_t size, size_t *converted) {
    *converted = 0;
    SDL_IOStream *stream = SDL_IOFromConstMem(data, size);
    if (!stream) return NULL;

    SDL_Surface *loaded = IMG_Load_IO(stream, true);
    if (!loaded) return NULL;
    SDL_Surface *surface = SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGB24);
    SDL_DestroySurface(loaded);
    if (!surface) return NULL;

    char header[64];
    const int header_size = snprintf(header, sizeof(header), "P6\n%d %d\n255\n", surface->w, surface->h);
    const size_t row_bytes = (size_t) surface->w * 3;
    unsigned char *image = malloc((size_t) header_size + row_bytes * (size_t) surface->h);
    if (image) {
        memcpy(image, header, (size_t) header_size);
        for (int y = 0; y < surface->h; y++)
            memcpy(
                image + header_size + (size_t) y * row_bytes,
                (const unsigned char *) surface->pixels + (size_t) y * (size_t) surface->pitch, row_bytes
            );
        *converted = (size_t) header_size + row_bytes * (size_t) surface->h;
    }

    SDL_DestroySurface(surface);
    return image;
}
