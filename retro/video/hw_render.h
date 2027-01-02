#pragma once

#include <stdint.h>
#include <common/compat/sdl.h>
#include "../core/libretro.h"

int hw_render_bridge_negotiate(struct retro_hw_render_callback *cb);

int hw_render_bridge_active(void);

int hw_render_bridge_direct_active(void);

int hw_render_bridge_preferred(unsigned *context_type);

int hw_render_bridge_owns_context(void);

int hw_render_bridge_buffer_count(void);

int hw_render_bridge_set_negotiation_interface(const struct retro_hw_render_context_negotiation_interface *iface);

int hw_render_bridge_get_interface(const struct retro_hw_render_interface **iface);

void hw_render_bridge_notify_dropped_frame(void);

int hw_render_bridge_present_straight(void);

const char *hw_render_bridge_description(void);

void hw_render_bridge_flush_core_commands(void);

void hw_render_bridge_configure(unsigned max_width, unsigned max_height);

void hw_render_bridge_apply_filter(void);

uintptr_t hw_render_bridge_get_current_framebuffer(void);

retro_proc_address_t hw_render_bridge_get_proc_address(const char *sym);

void hw_render_bridge_notify_frame(unsigned width, unsigned height);

void hw_render_bridge_context_save(void);

void hw_render_bridge_context_restore(void);

void hw_render_bridge_enter_core_call(void);

void hw_render_bridge_exit_core_call(void);

int hw_render_bridge_threadable(void);

void hw_render_bridge_worker_begin(void);

void hw_render_bridge_worker_end(void);

void hw_render_bridge_before_present(void);

void hw_render_bridge_threaded_prepare(void);

void hw_render_bridge_worker_suspend(void);

void hw_render_bridge_worker_resume(void);

void hw_render_bridge_prepare_core_unload(void);

void hw_render_bridge_draw(SDL_Renderer *renderer, const SDL_Rect *dest_rect, const SDL_Rect *src_rect);

void hw_render_bridge_shutdown(void);
