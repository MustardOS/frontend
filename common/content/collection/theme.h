#pragma once
#include <stddef.h>

enum theme_state { theme_absent = 0, theme_installed, theme_outdated };

typedef struct {
    char *name;
    char *url;
    char *revision;
    int state;
    int grid_enabled;
    int hdmi_enabled;
    int language_enabled;
    int resolution640_x480;
    int resolution720_x480;
    int resolution720_x720;
    int resolution1024_x768;
    int resolution1280_x720;
    int resolution1920_x1080;
} theme_item;

theme_item *add_theme_item(
    theme_item **theme_items, size_t *count, const char *name, const char *url, int grid_enabled, int hdmi_enabled,
    int language_enabled, int resolution640_x480, int resolution720_x480, int resolution720_x720,
    int resolution1024_x768, int resolution1280_x720, int resolution1920_x1080, const char *revision, int state
);

void sort_theme_items(theme_item *theme_items, size_t count);

void free_theme_items(theme_item **theme_items, size_t *count);
