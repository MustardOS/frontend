#include <string.h>
#include <common/base/options.h>
#include <common/config/resolution.h>

const theme_resolution_t theme_resolutions[] = {
    {"640x480", 640, 480},   {"720x480", 720, 480},   {"720x576", 720, 576},     {"720x720", 720, 720},
    {"1024x768", 1024, 768}, {"1280x720", 1280, 720}, {"1920x1080", 1920, 1080}, {"1366x768", 1366, 768},
    {"320x240", 320, 240},   {"480x320", 480, 320},
};

const size_t theme_resolution_count = A_SIZE(theme_resolutions);

const theme_resolution_t *theme_resolution_find(const char *name) {
    for (size_t i = 0; i < theme_resolution_count; i++) {
        if (strcmp(name, theme_resolutions[i].name) == 0) return &theme_resolutions[i];
    }

    return NULL;
}
