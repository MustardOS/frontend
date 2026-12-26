#pragma once

#include <mux/mux.h>

#define DEFAULT_FONT_NAME "Noto Sans"

void font_cache_clear(void);

int get_font_size(void);

void load_font_text(mux_item_t *screen);

void load_font_section(const char *section, mux_item_t *element);

void load_font_section_scaled(const char *section, mux_item_t *element, int percent);

mux_font_t *load_font_pass_roller(void);

mux_font_t *load_font_notice(void);

mux_font_t *font_style_variant(const mux_font_t *base, int bold, int italic);

int font_context_changed(void);

void font_context_bump(void);

int theme_has_font(void);

int theme_font_is_scalable(void);

int theme_font_is_compiled(void);

int theme_path_has_font(const char *path);

int user_font_path(const char *name, char *out, size_t out_size);

int user_font_count(void);

int font_custom_file(char *out, size_t out_size);
