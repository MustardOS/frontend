#pragma once

#include <mux/mux.h>
#include <common/base/options.h>
#include <common/display/theme_base.h>

enum time_type { time_12_h, time_24_h };

extern struct theme_config theme;
extern struct mux_config config;
extern struct mux_device device;

struct footer_glyph {
    uint32_t glyph;
    int16_t glyph_alpha;
    int16_t glyph_recolour_alpha;
    uint32_t text;
    int16_t text_alpha;
};

struct theme_config {
    struct {
        uint32_t background;
        int16_t background_alpha;
        uint32_t background_gradient_colour;
        int16_t background_gradient_start;
        int16_t background_gradient_stop;
        int16_t background_gradient_direction;
        int16_t background_gradient_dither;
        int16_t background_gradient_blur;
    } system;

    struct {
        int16_t animation_delay;
        int16_t animation_repeat;
        int16_t animation_foreground;
        int16_t animation_position;
        int16_t animation_alpha;
    } animation;

    struct {
        struct {
            int16_t count;
            int16_t height;
            int16_t spacing;
            int16_t panel;
        } item;
    } mux;

    struct {
        int16_t font_list_size;
        int16_t font_header_size;
        int16_t font_footer_size;
        int16_t font_panel_size;
        int16_t header_pad_top;
        int16_t header_pad_bottom;
        int16_t header_icon_pad_top;
        int16_t header_icon_pad_bottom;
        int16_t footer_pad_top;
        int16_t footer_pad_bottom;
        int16_t footer_icon_pad_top;
        int16_t footer_icon_pad_bottom;
        int16_t message_pad_top;
        int16_t message_pad_bottom;
        int16_t message_icon_pad_top;
        int16_t message_icon_pad_bottom;
        int16_t list_pad_top;
        int16_t list_pad_bottom;
        int16_t list_pad_left;
        int16_t list_pad_right;
        int16_t list_icon_pad_top;
        int16_t list_icon_pad_bottom;
    } font;

    struct {
        int16_t align;
        int16_t padding_left;
        int16_t padding_right;
        struct {
            uint32_t normal;
            uint32_t active;
            uint32_t low;
            int16_t normal_alpha;
            int16_t active_alpha;
            int16_t low_alpha;
            int16_t percentage_alpha;
        } battery;
        struct {
            uint32_t normal;
            uint32_t active;
            int16_t normal_alpha;
            int16_t active_alpha;
        } network;
        struct {
            uint32_t normal;
            uint32_t active;
            int16_t normal_alpha;
            int16_t active_alpha;
        } bluetooth;
    } status;

    struct {
        uint32_t text;
        int16_t alpha;
        int16_t align;
        int16_t padding_left;
        int16_t padding_right;
        int16_t status_position;
    } datetime;

    struct {
        int16_t height;
        uint32_t background;
        uint16_t background_alpha;
        uint32_t text;
        int16_t text_alpha;
    } footer;

    struct {
        int16_t height;
        uint32_t background;
        uint16_t background_alpha;
        uint32_t text;
        int16_t text_alpha;
        int16_t text_align;
        int16_t padding_left;
        int16_t padding_right;
    } header;

    struct {
        uint32_t background;
        int16_t background_alpha;
        uint32_t border;
        int16_t border_alpha;
        uint32_t content;
        uint32_t title;
        int16_t radius;
    } help;

    struct {
        uint32_t background;
        int16_t background_alpha;
        uint32_t border;
        int16_t border_alpha;
        uint32_t title;
        uint32_t content;
        uint32_t option;
        int16_t dim_alpha;
        uint32_t selection;
        int16_t selection_alpha;
        struct {
            int16_t main;
            int16_t selected;
        } radius;
        uint32_t shadow_colour;
        int16_t shadow_alpha;
        int16_t shadow_x_offset;
        int16_t shadow_y_offset;
        uint32_t shadow_colour_focus;
        int16_t shadow_alpha_focus;
        int16_t shadow_x_offset_focus;
        int16_t shadow_y_offset_focus;
    } dialogue;

    struct {
        uint16_t alignment;
        uint16_t spacing;
        struct footer_glyph lr;
        struct footer_glyph ud;
        struct footer_glyph a;
        struct footer_glyph b;
        struct footer_glyph c;
        struct footer_glyph x;
        struct footer_glyph y;
        struct footer_glyph z;
        struct footer_glyph menu;
    } nav;

    struct {
        int16_t radius;
        uint32_t background;
        uint32_t background_gradient;
        int16_t background_alpha;
        int16_t gradient_start;
        int16_t gradient_stop;
        int16_t gradient_direction;
        int16_t border_width;
        int16_t border_side;
        uint32_t indicator;
        int16_t indicator_alpha;
        uint32_t text;
        int16_t text_alpha;
        int16_t glyph_padding_left;
        int16_t glyph_padding_right;
        int16_t glyph_alpha;
        uint32_t glyph_recolour;
        int16_t glyph_recolour_alpha;
        int16_t label_long_mode;
        uint32_t shadow_colour;
        int16_t shadow_alpha;
        int16_t shadow_x_offset;
        int16_t shadow_y_offset;
    } list_default;

    struct {
        uint32_t background;
        uint32_t background_gradient;
        int16_t background_alpha;
        int16_t gradient_start;
        int16_t gradient_stop;
        int16_t gradient_direction;
        int16_t border_width;
        int16_t border_side;
        uint32_t indicator;
        int16_t indicator_alpha;
        uint32_t text;
        int16_t text_alpha;
        int16_t glyph_alpha;
        uint32_t glyph_recolour;
        int16_t glyph_recolour_alpha;
        uint32_t shadow_colour;
        int16_t shadow_alpha;
        int16_t shadow_x_offset;
        int16_t shadow_y_offset;
    } list_focus;

    struct {
        uint32_t text;
        int16_t text_alpha;
    } list_disabled;

    struct {
        int16_t rotate_x;
        int16_t rotate_y;
        int16_t perspective;
        int16_t fade;
    } list_3d;

    struct {
        int16_t navigation_type;
        int enabled;
        int16_t alignment;
        int16_t alignment_x_offset;
        int16_t alignment_y_offset;
        uint32_t background;
        int16_t background_alpha;
        int16_t location_x;
        int16_t location_y;
        int16_t column_count;
        int16_t column_width;
        int16_t column_padding;
        int16_t row_count;
        int16_t row_height;
        int16_t row_padding;
        int16_t carousel_fade;
        int16_t layout_slot_gap;
        int16_t animation_time;
        struct {
            int16_t alignment;
            int16_t width;
            int16_t height;
            int16_t offset_x;
            int16_t offset_y;
            int16_t radius;
            int16_t border_width;
            uint32_t border;
            int16_t border_alpha;
            uint32_t background;
            int16_t background_alpha;
            uint32_t background_gradient_colour;
            int16_t background_gradient_start;
            int16_t background_gradient_stop;
            int16_t background_gradient_direction;
            uint32_t shadow;
            int16_t shadow_width;
            int16_t shadow_x_offset;
            int16_t shadow_y_offset;
            int16_t label_long_mode;
            uint32_t text;
            int16_t text_alpha;
            int16_t text_alignment;
            int16_t text_line_spacing;
            int16_t text_padding_left;
            int16_t text_padding_top;
            int16_t text_padding_right;
            int16_t text_padding_bottom;
        } current_item_label;
        struct {
            int16_t column_align;
            int16_t row_align;
            int16_t width;
            int16_t height;
            int16_t radius;
            int16_t clip_corner;
            int16_t border_width;
            int16_t image_padding_top;
            uint32_t shadow;
            int16_t shadow_width;
            int16_t shadow_x_offset;
            int16_t shadow_y_offset;
            int16_t text_padding_side;
            int16_t text_padding_bottom;
            int16_t text_line_spacing;
            int16_t label_long_mode;
        } cell;
        struct {
            uint32_t background;
            int16_t background_alpha;
            uint32_t background_gradient_colour;
            int16_t background_gradient_start;
            int16_t background_gradient_stop;
            int16_t background_gradient_direction;
            uint32_t border;
            int16_t border_alpha;
            uint32_t text;
            int16_t text_alpha;
            int16_t image_alpha;
            uint32_t image_recolour;
            int16_t image_recolour_alpha;
        } cell_default;
        struct {
            uint32_t background;
            int16_t background_alpha;
            uint32_t background_gradient_colour;
            int16_t background_gradient_start;
            int16_t background_gradient_stop;
            int16_t background_gradient_direction;
            uint32_t border;
            int16_t border_alpha;
            uint32_t text;
            int16_t text_alpha;
            int16_t image_alpha;
            uint32_t image_recolour;
            int16_t image_recolour_alpha;
            uint32_t glow;
            int16_t glow_width;
            int16_t glow_pulse;
        } cell_focus;
    } grid;

    struct {
        int16_t alpha;
        int16_t radius;
        uint32_t recolour;
        int16_t recolour_alpha;
        int16_t pad_top;
        int16_t pad_bottom;
        int16_t pad_left;
        int16_t pad_right;
    } image_list;

    struct {
        int16_t alpha;
        int16_t radius;
        uint32_t recolour;
        int16_t recolour_alpha;
    } image_preview;

    struct {
        uint32_t background;
        int16_t background_alpha;
        uint32_t text;
        int16_t text_alpha;
        int16_t y_pos;
    } charger;

    struct {
        uint32_t background;
        int16_t background_alpha;
        uint32_t text;
        int16_t text_alpha;
        int16_t y_pos;
    } verbose_boot;

    struct {
        uint32_t background;
        int16_t background_alpha;
        uint32_t border;
        int16_t border_alpha;
        int16_t radius;
        uint32_t text;
        int16_t text_alpha;
        uint32_t text_focus;
        int16_t text_focus_alpha;
        struct {
            uint32_t background;
            int16_t background_alpha;
            uint32_t background_focus;
            int16_t background_focus_alpha;
            uint32_t border;
            int16_t border_alpha;
            uint32_t border_focus;
            int16_t border_focus_alpha;
            int16_t radius;
            uint32_t shadow_colour;
            int16_t shadow_alpha;
            int16_t shadow_x_offset;
            int16_t shadow_y_offset;
            uint32_t shadow_colour_focus;
            int16_t shadow_alpha_focus;
            int16_t shadow_x_offset_focus;
            int16_t shadow_y_offset_focus;
        } item;
    } osk;

    struct {
        uint32_t background;
        int16_t background_alpha;
        uint32_t border;
        int16_t border_alpha;
        int16_t radius;
        uint32_t text;
        int16_t text_alpha;
        uint32_t level_success;
        uint32_t level_warning;
        uint32_t level_error;
    } message;

    struct {
        int16_t panel_width;
        int16_t panel_height;
        uint32_t panel_background;
        int16_t panel_background_alpha;
        uint32_t panel_border;
        int16_t panel_border_alpha;
        int16_t panel_border_radius;
        int16_t progress_width;
        int16_t progress_height;
        uint32_t progress_main_background;
        int16_t progress_main_background_alpha;
        uint32_t progress_active_background;
        int16_t progress_active_background_alpha;
        int16_t progress_radius;
        uint32_t icon;
        int16_t icon_alpha;
        int16_t y_pos;
    } bar;

    struct {
        uint32_t text;
        int16_t text_alpha;
        uint32_t background;
        int16_t background_alpha;
        int16_t radius;
        uint32_t select_text;
        int16_t select_text_alpha;
        uint32_t select_background;
        int16_t select_background_alpha;
        int16_t select_radius;
        uint32_t border_colour;
        int16_t border_alpha;
        int16_t border_radius;
    } roll;

    struct {
        uint16_t alignment;
        int16_t padding_around;
        int16_t padding_side;
        int16_t padding_top;
        uint32_t border_colour;
        int16_t border_alpha;
        int16_t border_width;
        int16_t radius;
        uint32_t background;
        uint32_t background_gradient;
        int16_t background_alpha;
        uint32_t text;
        int16_t text_alpha;
        int16_t text_fade_time;
        char text_separator[MAX_BUFFER_SIZE];
        uint32_t shadow_colour;
        int16_t shadow_alpha;
        int16_t shadow_x_offset;
        int16_t shadow_y_offset;
    } counter;

    struct {
        int16_t static_alignment;
        int16_t animated_background;
        int16_t random_background;
        int16_t image_overlay;
        int16_t navigation_type;
        struct {
            int16_t size_to_content;
            int16_t alignment;
            int16_t padding_left;
            int16_t padding_top;
            int16_t height;
            int16_t width;
        } content;
        int16_t antialiasing;
        int16_t label_width;
        int16_t peek_opacity;
        int16_t menu_style;
        char menu_style_name[MAX_BUFFER_SIZE];
    } misc;

    struct {
        int16_t list;
        int16_t footer;
        int16_t header;
        int16_t grid;
    } glyph;

    struct {
        char font_size[MAX_BUFFER_SIZE];
        char font_hint[MAX_BUFFER_SIZE];
        char foreground[MAX_BUFFER_SIZE];
        char background[MAX_BUFFER_SIZE];
    } terminal;

    struct {
        int16_t texture_blend_mode;
        int16_t draw_blend_mode;
        struct {
            float offset_x;
            float offset_y;
        } render;
        struct {
            int16_t r;
            int16_t g;
            int16_t b;
        } solid;
    } sdl;
};

int load_scheme(const char *theme_base, const char *mux_dim, const char *file_name, char *scheme, size_t scheme_size);

int get_active_alternate(char *name, size_t name_size);

#define CUSTOM_COLOUR_AUTO "auto"
#define CUSTOM_COLOUR_NONE "none"

#define READABLE_CONTRAST 4.5
#define HIDDEN_CONTRAST   2.0

enum colour_role {
    colour_role_highlight = 0,
    colour_role_highlight_text,
    colour_role_highlight_shadow,
    colour_role_background,
    colour_role_text,
    colour_role_text_shadow,
    colour_role_glyphs,
    colour_role_border,
    colour_role_header_background,
    colour_role_header_text,
    colour_role_status_icons,
    colour_role_footer_background,
    colour_role_footer_text,
    colour_role_dialogue_background,
    colour_role_dialogue_text,
    colour_role_help_background,
    colour_role_help_text,
    colour_role_keyboard_background,
    colour_role_keyboard_text,
    colour_role_progress_bar,
    colour_role_count
};

extern const char *const colour_role_keys[colour_role_count];

double colour_contrast(uint32_t a, uint32_t b);

uint32_t theme_role_colour(int role);

uint32_t theme_background_gradient(void);

void colour_to_hsl(uint32_t colour, double *hue, double *saturation, double *light);

uint32_t colour_from_hsl(double hue, double saturation, double light);

uint32_t readable_text_colour(uint32_t background);

uint32_t readable_text_colour_between(uint32_t top, uint32_t bottom);

uint32_t overlay_colour_for(uint32_t text, uint32_t background);

uint32_t menu_overlay_colour(const struct theme_config *theme);

uint32_t shadow_colour_for(uint32_t text, uint32_t background);

int custom_colour_value(const char *value, uint32_t *colour);

int custom_gradient_value(const char *value, uint32_t *top, uint32_t *bottom);

void preview_custom_colours(struct theme_config *theme);

void reset_active_alternate(void);

int get_alt_base_path(char *alt_base, size_t alt_base_size);

void load_theme(struct theme_config *theme, const struct mux_config *config, struct mux_device *device);

void set_label_long_mode(const struct theme_config *theme, mux_item_t *ui_lbl_item, int scroll_mode);

void set_label_scroll_always(mux_item_t *ui_lbl_item);

void apply_text_long_dot(const struct theme_config *theme, mux_item_t *ui_lbl_item);

void apply_size_to_content(
    const struct theme_config *c_theme, const mux_item_t *ui_pnl_content, mux_item_t *ui_lbl_item,
    mux_item_t *ui_lbl_item_glyph, const char *item_text
);

void apply_theme_list_panel(mux_item_t *ui_pnl_list);

void apply_theme_list_item(const struct theme_config *theme, mux_item_t *ui_lbl_item, const char *item_text);

void apply_theme_option_item_label(
    const struct theme_config *theme, mux_item_t *ui_lbl_item, const char *item_text, int has_value
);

void apply_option_label_long_dot(mux_item_t *ui_lbl_item);

void set_option_label_scroll_mode(mux_item_t *ui_lbl_item);

void apply_option_value_long_dot(mux_item_t *ui_value_item);

void set_option_value_scroll_mode(mux_item_t *ui_value_item);

void apply_theme_list_value(const struct theme_config *mux_theme, mux_item_t *ui_lbl_item_value, const char *item_text);

void apply_theme_list_drop_down(
    const struct theme_config *d_theme, mux_item_t *ui_lbl_item, mux_item_t *ui_lbl_item_value, const char *options
);

void apply_theme_list_glyph(
    const struct theme_config *theme, mux_item_t *ui_lbl_item_glyph, const char *screen_name, const char *item_glyph
);

void apply_pass_theme(mux_item_t *roller);

void init_panel_style(const struct theme_config *theme);

void init_item_animation(void);

void init_item_style(struct theme_config *theme);

void init_glyph_style(const struct theme_config *theme);

int get_theme_preview_path(
    char *base_path, char *base_file_name, char *image_path, size_t image_path_size, int preview_index
);

struct theme_field_info {
    const char *section;
    const char *key;
    const char *type;
    int has_min;
    int min;
    int has_max;
    int max;
};

int theme_field_count(void);

int theme_field_find(const char *section, const char *key);

void theme_field_info(int index, struct theme_field_info *info);

void theme_field_snapshot(const char *module, const struct mux_device *device);

size_t theme_field_value(int index, char *out, size_t size);

size_t theme_scheme_diff(const struct theme_config *from, const struct theme_config *to, char *out, size_t size);

void theme_scheme_overlay(struct theme_config *target, const struct theme_config *from, const struct theme_config *to);

void theme_alternate_disable(int disabled);

void theme_export_colours(void);

int theme_variant_file(const char *filename, char *name, size_t size);
