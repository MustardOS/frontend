#pragma once

#include <mux/mux.h>

struct footer_glyph;
struct theme_config;

typedef enum {
    nav_btn_end = 0,
    nav_btn_ud,
    nav_btn_lr,
    nav_btn_a,
    nav_btn_b,
    nav_btn_c,
    nav_btn_x,
    nav_btn_y,
    nav_btn_z,
    nav_btn_menu,
    nav_btn_start,
    nav_btn_total,
} nav_button;

struct nav_bar {
    nav_button button;
    const char *text;
    int needs_items;
};

void footer_reset(void);

void footer_recolour(void);

void footer_reload_glyphs(void);

void footer_force_visible(void);

void footer_check_scroll(void);

void footer_reset_scroll(void);

void setup_nav(const struct nav_bar *buttons);

void nav_show(nav_button button, int show);

void nav_show_text(nav_button button, const char *text);

int nav_shown(nav_button button);

const char *button_letter(nav_button button);

void nav_hide_all(void);

mux_item_t *
create_footer_glyph(mux_item_t *parent, const char *glyph_name, const struct footer_glyph *look, int add_hide_flag);

mux_item_t *create_footer_text(mux_item_t *parent, const struct footer_glyph *look, int add_hide_flag);

mux_item_t *create_button_glyph(mux_item_t *parent, nav_button button);

mux_item_t *create_button_text(mux_item_t *parent, nav_button button, const char *text);

void create_button_hint(mux_item_t *parent, nav_button button, const char *text);

void set_button_glyph(mux_item_t *glyph, nav_button button);
