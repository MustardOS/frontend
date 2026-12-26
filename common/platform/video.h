#pragma once

#include <common/compat/sdl.h>
#include <mux/mux.h>

void video_wallpaper_play(const char *path);

void video_wallpaper_play_still(const char *path, int still);

void video_wallpaper_stop(void);

void video_wallpaper_rest(void);

void video_wallpaper_forget(void);

int video_wallpaper_active(void);

void video_wallpaper_freeze(int frozen);

int video_playing(void);

typedef int (*video_size_cb)(int width, int height, int *target_w, int *target_h);

void video_preview_arm(const char *path, int delay_ms, const mux_item_t *container, const mux_item_t *box_img);

void video_preview_arm_image(const char *path, mux_item_t *image, video_size_cb size);

void video_preview_arm_image_delay(const char *path, mux_item_t *image, video_size_cb size, int delay_ms);

int video_preview_matches(const char *path);

int video_preview_active(void);

void video_preview_cancel(void);

void video_preview_destroy(void);

void video_wallpaper_render_frame(SDL_Renderer *r);

const char *video_wallpaper_path(void);
