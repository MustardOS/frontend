#pragma once

#include <stddef.h>
#include <stdint.h>
#include <common/base/options.h>
#include <common/runtime/init.h>

extern char current_wall[MAX_BUFFER_SIZE];

void wallpaper_forget(const char *path);

void image_caches_reset(void);

enum wall_type { wall_application, wall_archive, wall_general, wall_task };

struct image_settings {
    const char *image_path;
    int16_t align;
    int16_t max_width;
    int16_t max_height;
    int16_t pad_left;
    int16_t pad_right;
    int16_t pad_top;
    int16_t pad_bottom;
};

int load_element_image_specifics(
    const char *mux_dim, const char *program, const char *image_type, const char *element, const char *element_fallback,
    const char *image_extension, char *image_path, size_t path_size
);

int load_image_specifics(
    const char *mux_dim, const char *program, const char *image_type, const char *image_extension, char *image_path,
    size_t path_size
);

char *get_wallpaper_path(mux_item_t *ui_screen, mux_focus_list_t *ui_group, int wall_type);

void load_wallpaper(mux_item_t *ui_screen, mux_focus_list_t *ui_group, mux_item_t *ui_img_wall, int wall_type);

char *load_static_image(mux_item_t *ui_screen, mux_focus_list_t *ui_group, int wall_type);

void load_overlay_image(mux_item_t *ui_screen, mux_item_t *overlay_image);

void load_overlay_image_sdl(void);

int resolve_overlay_pattern_image(int value, char *path, size_t path_size);

void load_kiosk_image(mux_item_t *ui_screen, mux_item_t *kiosk_image);

int load_terminal_resource(const char *resource, const char *extension, char *buffer, size_t size);

void unload_image_animation(void);

void clear_image(mux_item_t *ui_img_item);

void image_take_raster(mux_item_t *from, mux_item_t *to);

void image_release_raster(mux_item_t *ui_img_item);

mux_item_t *canvas_create(mux_item_t *parent);

void canvas_set_pixels(mux_item_t *canvas, const void *pixels, int width, int height, mux_pixels_t format);

void canvas_changed(mux_item_t *canvas);

void update_image(mux_item_t *ui_img_item, struct image_settings image_settings);
void image_async_tick(void);

void image_async_shutdown(void);
