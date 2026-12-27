#pragma once

#include <stddef.h>

int picture_is_webp(const unsigned char *data, size_t size);

unsigned char *picture_from_webp(const unsigned char *data, size_t size, size_t *converted);
