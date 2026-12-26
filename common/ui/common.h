#pragma once

#include <mux/mux.h>
#include <common/content/collection/common.h>

extern const mux_bitmap_t ui_img_blank;

extern mux_timer_t *toast_timer;
extern mux_timer_t *counter_timer;

struct theme_config;
struct mux_device;
struct mux_lang;

struct help_msg {
    char *key;
    char *message;
};

void apply_gradient_to_ui_screen(
    mux_item_t *ui_screen, const struct theme_config *theme, const struct mux_device *device
);

void refresh_screen_gradient(const struct theme_config *theme, const struct mux_device *device);

void set_gradient_visible(int visible);

void set_video_wallpaper_background(int playing);

void ui_common_get_gradient_buffer(void **buf, int *w, int *h);

void fade_reset(void);

void ui_screen_teardown(void);

int fade_level(uint32_t started, int from, int to, int *done);

void fade_in_screen(void);

void fade_in_instant(void);

void fade_out_screen(void);

void fade_out_screen_forced(void);

void init_ui_common_screen(
    const struct theme_config *theme, const struct mux_device *device, const struct mux_lang *lang, const char *title
);

void apply_counter_shadow(mux_item_t *counter, const struct theme_config *theme);

void init_ui_item_counter(const struct theme_config *theme);

void ui_common_handle_bright_up(void);

void ui_common_handle_bright_down(void);

void ui_common_handle_volume_up(void);

void ui_common_handle_volume_down(void);

void ui_common_handle_idle(void);

int ui_common_progress_tick(void);

void ui_common_progress_fade_out(mux_item_t *target);

mux_item_t *create_header_glyph(mux_item_t *parent, const struct theme_config *theme);

void apply_content_alignment(const struct theme_config *theme, mux_item_t *panel);

int load_glyph_icon(
    const char *mux_dim, const char *glyph_folder, const char *glyph_name, char *image_path, size_t image_size
);

int generate_image_embed(
    const char *dimension, const char *glyph_folder, const char *glyph_name, char *image_path, size_t path_size,
    char *image_embed, size_t embed_size
);

void update_glyph(mux_item_t *ui_img, const char *glyph_folder, const char *glyph_name);

void update_header_extras(const struct theme_config *theme, const char *tag, const char *order);

void update_battery_capacity(mux_item_t *ui_sta_capacity, const struct theme_config *theme);

void update_battery_percent_label(mux_item_t *ui_label, const struct theme_config *theme);

void update_bluetooth_status(mux_item_t *ui_sta_bluetooth, const struct theme_config *theme);

void update_network_status(mux_item_t *ui_sta_network, const struct theme_config *theme, int force_glyph);

void toast_message(const char *msg, uint32_t delay);

void toast_present(const char *msg, uint32_t delay, uint32_t border);

mux_item_t *
build_message_panel(const struct theme_config *theme, const struct mux_device *device, mux_item_t **label_out);

void counter_message(mux_item_t *ui_lbl_counter, const char *msg, uint32_t delay);

void adjust_panel_priority(mux_item_t *panels[]);

int adjust_wallpaper_element(mux_focus_list_t *ui_group, int starter_image, int wall_type);

void create_grid_panel(const struct theme_config *theme, int item_count);

void create_grid_item(
    const struct theme_config *theme, mux_item_t *cell_pnl, mux_item_t *cell_label, mux_item_t *cell_image, int16_t col,
    int16_t row, const char *item_image_path, const char *item_image_focused_path, const char *item_text
);

void scroll_help_content(int direction, int page_down);

void gen_help(
    int current_index, const struct help_msg *help_messages, size_t msg_count, const mux_focus_list_t *group,
    const content_item *items
);

void mu_img_no_shadow(mux_item_t *img);

extern mux_item_t *ui_screen_container;
extern mux_item_t *ui_screen_temp;
extern mux_item_t *ui_screen;
extern mux_item_t *ui_pnl_wall;
extern mux_item_t *ui_img_wall;
extern mux_item_t *ui_pnl_content;
extern mux_item_t *ui_pnl_grid;
extern mux_item_t *ui_pnl_box;
extern mux_item_t *ui_img_box;
extern mux_item_t *ui_pnl_header;
extern mux_item_t *ui_lbl_datetime;
extern mux_item_t *ui_lbl_title;
extern mux_item_t *ui_con_tag;
extern mux_item_t *ui_sta_tag;
extern mux_item_t *ui_sta_order;
extern mux_item_t *ui_con_glyphs;
extern mux_item_t *ui_sta_bluetooth;
extern mux_item_t *ui_sta_network;
extern mux_item_t *ui_lbl_battery_percent;
extern mux_item_t *ui_pnl_footer;
extern mux_item_t *ui_pnl_grid_current_item;
extern mux_item_t *ui_lbl_grid_current_item;
extern mux_item_t *ui_lbl_screen_message;
extern mux_item_t *ui_pnl_help;
extern mux_item_t *ui_pnl_help_message;
extern mux_item_t *ui_lbl_help_header;
extern mux_item_t *ui_pnl_help_content;
extern mux_item_t *ui_lbl_help_content;
extern mux_item_t *ui_pnl_help_extra;
extern mux_item_t *ui_lbl_help_nav_ud_glyph;
extern mux_item_t *ui_lbl_help_nav_ud;
extern mux_item_t *ui_lbl_help_nav_b_glyph;
extern mux_item_t *ui_lbl_help_nav_b;
extern mux_item_t *ui_lbl_help_nav_x_glyph;
extern mux_item_t *ui_lbl_help_nav_x;
extern mux_item_t *ui_lbl_preview_header_glyph;
extern mux_item_t *ui_lbl_preview_header;
extern mux_item_t *ui_pnl_help_preview;
extern mux_item_t *ui_lbl_help_preview_header;
extern mux_item_t *ui_pnl_help_preview_image;
extern mux_item_t *ui_img_help_preview_image;
extern mux_item_t *ui_pnl_help_preview_info;
extern mux_item_t *ui_lbl_help_preview_info_glyph;
extern mux_item_t *ui_lbl_help_preview_info_message;
extern mux_item_t *ui_lbl_help_preview_nav_b_glyph;
extern mux_item_t *ui_lbl_help_preview_nav_b;
extern mux_item_t *ui_pnl_progress_brightness;
extern mux_item_t *ui_ico_progress_brightness;
extern mux_item_t *ui_bar_progress_brightness;
extern mux_item_t *ui_pnl_progress_volume;
extern mux_item_t *ui_ico_progress_volume;
extern mux_item_t *ui_bar_progress_volume;
extern mux_item_t *ui_pnl_progress;
extern mux_item_t *ui_bar_progress;
extern mux_item_t *ui_lbl_progress;
extern mux_item_t *ui_lbl_counter_explore;
