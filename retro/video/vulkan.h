#pragma once

#include <common/compat/sdl.h>
#include "../core/libretro.h"

int vk_bridge_available(void);
int vk_bridge_active(void);
int vk_bridge_ready(void);
int vk_bridge_direct_active(void);
int vk_bridge_sync_count(void);
const char *vk_bridge_description(void);

int vk_bridge_negotiate(struct retro_hw_render_callback *cb);
int vk_bridge_set_negotiation_interface(const struct retro_hw_render_context_negotiation_interface *iface);
int vk_bridge_get_interface(const struct retro_hw_render_interface **iface);

void vk_bridge_configure(unsigned max_width, unsigned max_height);
void vk_bridge_apply_filter(void);
void vk_bridge_notify_frame(unsigned width, unsigned height);
void vk_bridge_notify_dropped_frame(void);
void vk_bridge_settle(void);
int vk_bridge_present_straight(void);
void vk_bridge_draw(SDL_Renderer *renderer, const SDL_Rect *dest_rect, const SDL_Rect *src_rect);

void vk_bridge_prepare_core_unload(void);
void vk_bridge_shutdown(void);
