#include <math.h>
#include <stdlib.h>
#include <common/ui/rich_text.h>
#include <common/compat/sdl.h>
#include <unistd.h>
#include <common/runtime/exec.h>
#include <common/ui/common.h>
#include <common/ui/footer.h>
#include <module/muxshare.h>
#include <common/ui/notify.h>
#include <common/ui/empty_state.h>
#include <common/ui/list_frame.h>
#include <common/ui/modal.h>
#include <common/ui/osk.h>
#include <common/ui/task_progress.h>
#include <common/ui/task_prompt.h>
#include <common/ui/nav.h>
#include <common/ui/grid.h>
#include <common/ui/glyph.h>
#include <common/ui/image.h>
#include <common/platform/sysinfo.h>
#include <common/display/anim.h>
#include <common/ui/nav/list_nav.h>
#include <common/ui/nav/content_layout.h>
#include <common/base/strutil.h>
#include <common/storage/fileio.h>
#include <common/platform/audio.h>
#include <common/platform/input.h>
#include <common/ui/orientation.h>
#include <common/storage/inotify.h>
#include <common/display/language.h>
#include <common/config/config.h>
#include <common/config/capability.h>
#include <common/display/theme.h>
#include <common/platform/device.h>
#include <common/platform/battery.h>
#include <common/platform/display.h>
#include <common/runtime/log.h>
#include <common/platform/video.h>

const mux_bitmap_t ui_img_blank = {
    .info.width = 1, .info.height = 1, .size = 0, .info.format = MUX_PIXELS_ALPHA, .data = NULL
};

mux_item_t *ui_screen_container;
mux_item_t *ui_screen_temp;
mux_item_t *ui_blank;
mux_item_t *ui_black;
mux_item_t *ui_screen;
mux_item_t *ui_anim_tick;
mux_item_t *ui_pnl_wall;
mux_item_t *ui_img_wall;
mux_item_t *ui_pnl_content;
mux_item_t *ui_pnl_grid;
mux_item_t *ui_pnl_box;
mux_item_t *ui_img_box;
mux_item_t *ui_pnl_header;
mux_item_t *ui_lbl_datetime;
mux_item_t *ui_lbl_title;
mux_item_t *ui_con_tag;
mux_item_t *ui_sta_tag;
mux_item_t *ui_sta_order;
mux_item_t *ui_con_glyphs;
mux_item_t *ui_sta_bluetooth;
mux_item_t *ui_sta_network;
mux_item_t *ui_lbl_battery_percent;
mux_item_t *ui_sta_capacity;
mux_item_t *ui_pnl_footer;
mux_item_t *ui_pnl_grid_current_item;
mux_item_t *ui_lbl_grid_current_item;
mux_item_t *ui_lbl_screen_message;
mux_item_t *ui_pnl_message;
mux_item_t *ui_lbl_message;
mux_item_t *ui_pnl_help;
mux_item_t *ui_pnl_help_message;
mux_item_t *ui_lbl_help_header;
mux_item_t *ui_pnl_help_content;
mux_item_t *ui_lbl_help_content;
mux_item_t *ui_pnl_help_extra;
mux_item_t *ui_lbl_help_nav_ud_glyph;
mux_item_t *ui_lbl_help_nav_ud;
mux_item_t *ui_lbl_help_nav_b_glyph;
mux_item_t *ui_lbl_help_nav_b;
mux_item_t *ui_lbl_help_nav_x_glyph;
mux_item_t *ui_lbl_help_nav_x;
mux_item_t *ui_lbl_preview_header_glyph;
mux_item_t *ui_lbl_preview_header;
mux_item_t *ui_pnl_help_preview;
mux_item_t *ui_lbl_help_preview_header;
mux_item_t *ui_pnl_help_preview_image;
mux_item_t *ui_img_help_preview_image;
mux_item_t *ui_pnl_help_preview_info;
mux_item_t *ui_lbl_help_preview_info_glyph;
mux_item_t *ui_lbl_help_preview_info_message;
mux_item_t *ui_lbl_help_preview_nav_b_glyph;
mux_item_t *ui_lbl_help_preview_nav_b;
mux_item_t *ui_pnl_progress_brightness;
mux_item_t *ui_ico_progress_brightness;
mux_item_t *ui_bar_progress_brightness;
mux_item_t *ui_pnl_progress_volume;
mux_item_t *ui_ico_progress_volume;
mux_item_t *ui_bar_progress_volume;
mux_item_t *ui_pnl_progress;
mux_item_t *ui_bar_progress;
mux_item_t *ui_lbl_progress;
mux_item_t *ui_lbl_counter_explore;

mux_timer_t *toast_timer = NULL;
mux_timer_t *counter_timer = NULL;

int brightness_changed = 0;
int volume_changed = 0;
int last_brightness = -1;
int last_volume = -1;
int fade_in_done = 0;

static int initial_brightness_pending = 1;

static mux_item_t *canvas;

static mux_sheet_t grid_cell_shadow_style;
static int grid_cell_shadow_style_ready = 0;
static mux_sheet_t grid_focus_glow_style;
static int grid_focus_glow_style_ready = 0;

static void grid_focus_glow_pulse_cb(void *var, const int32_t value) {
    mux_sheet_shadow_alpha((mux_sheet_t *) var, (mux_alpha_t) value);

    mux_item_t *focused = ui_group_panel ? mux_get_focused(ui_group_panel) : NULL;
    if (focused && ui_pnl_grid && mux_get_parent(focused) == ui_pnl_grid) mux_repaint(focused);
}

static void grid_focus_glow_stop(void) {
    mux_motion_stop(&grid_focus_glow_style, grid_focus_glow_pulse_cb);
    if (grid_focus_glow_style_ready) mux_sheet_shadow_alpha(&grid_focus_glow_style, MUX_ALPHA_FULL);
}

static void apply_grid_focus_glow(const struct theme_config *theme, mux_item_t *cell_pnl) {
    if (theme->grid.cell_focus.glow_width <= 0) {
        grid_focus_glow_stop();
        return;
    }

    if (!grid_focus_glow_style_ready) {
        mux_sheet_clear(&grid_focus_glow_style);
        grid_focus_glow_style_ready = 1;
    }

    mux_sheet_shadow_colour(&grid_focus_glow_style, mux_hex(theme->grid.cell_focus.glow));
    mux_sheet_shadow_blur(&grid_focus_glow_style, theme->grid.cell_focus.glow_width);
    mux_sheet_shadow_spread(&grid_focus_glow_style, (mux_px_t) (theme->grid.cell_focus.glow_width / 4));
    mux_sheet_shadow_x(&grid_focus_glow_style, 0);
    mux_sheet_shadow_y(&grid_focus_glow_style, 0);
    mux_add_sheet(cell_pnl, &grid_focus_glow_style, MUX_BODY | MUX_FOCUSED);

    const int pulse = theme->grid.cell_focus.glow_pulse;
    if (pulse <= 0 || config.visual.reduce_motion) {
        grid_focus_glow_stop();
        return;
    }

    const mux_motion_t *running = mux_motion_find(&grid_focus_glow_style, grid_focus_glow_pulse_cb);
    if (running && running->time == (int32_t) (pulse / 2)) return;
    if (running) grid_focus_glow_stop();

    mux_motion_start(&(mux_motion_t) {.target = &grid_focus_glow_style,
                                      .apply = grid_focus_glow_pulse_cb,
                                      .from = MUX_ALPHA(30),
                                      .to = MUX_ALPHA_FULL,
                                      .time = (uint32_t) pulse / 2,
                                      .back_time = (uint32_t) pulse / 2,
                                      .times = MUX_FOREVER,
                                      .curve = mux_curve_in_out});
}

static mux_px_t *grid_column_sizes = NULL;
static mux_px_t *grid_row_sizes = NULL;

static int grid_col_alloc = 0;
static int grid_row_alloc = 0;

// Not unused, just likes to complain that it is...
struct gradient_signature {
    int16_t width;
    int16_t height;

    uint32_t background;
    uint32_t gradient_colour;

    int16_t direction;
    int16_t dither;
    int16_t start;
    int16_t stop;
    int16_t blur;
};

// Global buffer for the canvas
static mux_colour_t *canvas_buffer;
static mux_bitmap_t canvas_bitmap;

// 4x4 Bayer Ordered Dithering Matrix (Normalized to 0-16)
static const uint8_t bayer_matrix[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};

// Improved dithering function using Bayer matrix
static mux_colour_t dither_color(const mux_colour_t colour, const int x, const int y) {
    // Get matrix value (normalized to range -4 to +4)
    const int bayer_value = bayer_matrix[((y & 3) << 2) | (x & 3)] - 7;

    int r = colour.red + bayer_value;
    int g = colour.green + bayer_value;
    int b = colour.blue + bayer_value;

    // Clamp values
    r = MUX_LIMIT(r, 0, 255);
    g = MUX_LIMIT(g, 0, 255);
    b = MUX_LIMIT(b, 0, 255);

    return mux_rgb(r, g, b);
}

void blur_gradient(mux_colour_t *buf, const int width, const int height, const int blur_strength) {
    if (!buf || blur_strength <= 0 || width < 3 || height < 3) return;

    const size_t size = (size_t) width * height;
    mux_colour_t *blur_grad = malloc(size * sizeof(mux_colour_t));
    if (!blur_grad) return;

    for (int pass = 0; pass < blur_strength; pass++) {
        memcpy(blur_grad, buf, size * sizeof(mux_colour_t));

        for (int y = 1; y < height - 1; y++) {
            const mux_colour_t *row_up = blur_grad + (y - 1) * width;
            const mux_colour_t *row = blur_grad + y * width;
            const mux_colour_t *row_dn = blur_grad + (y + 1) * width;

            mux_colour_t *dst = buf + y * width + 1;

            for (int x = 1; x < width - 1; x++, dst++) {
                const int r = (row_up[x - 1]).red + row_up[x].red + (row_up[x + 1]).red + (row[x - 1]).red + row[x].red
                              + (row[x + 1]).red + (row_dn[x - 1]).red + row_dn[x].red + (row_dn[x + 1]).red;

                const int g = (row_up[x - 1]).green + row_up[x].green + (row_up[x + 1]).green + (row[x - 1]).green
                              + row[x].green + (row[x + 1]).green + (row_dn[x - 1]).green + row_dn[x].green
                              + (row_dn[x + 1]).green;

                const int b = (row_up[x - 1]).blue + row_up[x].blue + (row_up[x + 1]).blue + (row[x - 1]).blue
                              + row[x].blue + (row[x + 1]).blue + (row_dn[x - 1]).blue + row_dn[x].blue
                              + (row_dn[x + 1]).blue;

                *dst = mux_rgb(r / 9, g / 9, b / 9);
            }
        }
    }

    free(blur_grad);
}

void generate_gradient_with_bayer_dither(
    mux_colour_t *buf, const int width, const int height, const mux_colour_t start_colour,
    const mux_colour_t end_colour, const int apply_dither, const int vertical, const uint8_t main_stop,
    const uint8_t grad_stop
) {
    const int span = vertical ? height : width;

    // Convert gradient stop values (0-255) to pixel positions
    int start_pos = main_stop * span / 255;
    int end_pos = grad_stop * span / 255;

    // Prevent invalid cases where start is beyond end
    if (start_pos < 0) start_pos = 0;
    if (end_pos < 0) end_pos = 0;
    if (start_pos > span) start_pos = span;
    if (end_pos > span) end_pos = span;

    if (start_pos >= end_pos) {
        start_pos = 0;
        end_pos = span;
    }

    int ov_pos = end_pos - start_pos;
    if (ov_pos <= 0) ov_pos = 1;

    // Iterate over each pixel
    const uint8_t sr = start_colour.red;
    const uint8_t sg = start_colour.green;
    const uint8_t sb = start_colour.blue;

    const uint8_t er = end_colour.red;
    const uint8_t eg = end_colour.green;
    const uint8_t eb = end_colour.blue;

    const int dr = (int) er - sr;
    const int dg = (int) eg - sg;
    const int db = (int) eb - sb;

    mux_colour_t *p = buf;

    for (int y = 0; y < height; y++) {
        // Determine pixel position in gradient
        const int pos = vertical ? y : 0;
        int grad = (pos - start_pos) * 255 / ov_pos;

        if (grad < 0) grad = 0;
        if (grad > 255) grad = 255;

        // Compute interpolated color values
        int r = sr + ((dr * grad) >> 8);
        int g = sg + ((dg * grad) >> 8);
        int b = sb + ((db * grad) >> 8);

        const int r_step = vertical ? 0 : (dr * 255 / ov_pos) >> 8;
        const int g_step = vertical ? 0 : (dg * 255 / ov_pos) >> 8;
        const int b_step = vertical ? 0 : (db * 255 / ov_pos) >> 8;

        for (int x = 0; x < width; x++, p++) {
            // Ensure valid mux colour format
            mux_colour_t final_colour = mux_rgb(r, g, b);

            // Apply Bayer dithering if enabled
            if (apply_dither) final_colour = dither_color(final_colour, x, y);

            *p = final_colour;
            if (!vertical) {
                r += r_step;
                g += g_step;
                b += b_step;
            }
        }
    }
}

static int gradient_signature_equal(const struct gradient_signature *a, const struct gradient_signature *b) {
    return a->width == b->width && a->height == b->height && a->background == b->background
           && a->gradient_colour == b->gradient_colour && a->direction == b->direction && a->dither == b->dither
           && a->start == b->start && a->stop == b->stop && a->blur == b->blur;
}

void apply_gradient_to_ui_screen(
    mux_item_t *ui_screen, const struct theme_config *theme, const struct mux_device *device
) {
    if (theme->system.background_gradient_direction == MUX_BLEND_NONE) return;

    const size_t buf_size = (size_t) device->mux.width * (size_t) device->mux.height * sizeof(mux_colour_t);

    static size_t canvas_buf_size = 0;
    static struct gradient_signature last_sig;
    static int have_sig = 0;

    const struct gradient_signature sig = {
        .width = device->mux.width,
        .height = device->mux.height,
        .background = theme->system.background,
        .gradient_colour = theme->system.background_gradient_colour,
        .direction = theme->system.background_gradient_direction,
        .dither = theme->system.background_gradient_dither,
        .start = theme->system.background_gradient_start,
        .stop = theme->system.background_gradient_stop,
        .blur = theme->system.background_gradient_blur,
    };

    const int needs_regen =
        !have_sig || !canvas_buffer || canvas_buf_size != buf_size || !gradient_signature_equal(&sig, &last_sig);

    // Allocate memory for the canvas buffer and reuse
    if (!canvas_buffer || canvas_buf_size != buf_size) {
        free(canvas_buffer);
        canvas_buffer = malloc(buf_size);

        if (!canvas_buffer) {
            LOG_ERROR(mux_module, "Canvas buffer allocation failure!");
            return;
        }

        canvas_buf_size = buf_size;
    }

    if (!canvas_buffer) {
        LOG_ERROR(mux_module, "Failed to allocate memory for canvas buffer!");
        return;
    }

    // Create a canvas
    canvas_bitmap = (mux_bitmap_t) {
        .info = {MUX_PIXELS_SOLID, (uint32_t) device->mux.width, (uint32_t) device->mux.height},
        .size = (uint32_t) buf_size,
        .data = (const uint8_t *) canvas_buffer,
    };
    canvas = mux_image_new(ui_screen);
    mux_image_set(canvas, &canvas_bitmap);

    // Set size and position to cover the full screen
    mux_set_size(canvas, device->mux.width, device->mux.height);
    mux_place(canvas, MUX_AT_CENTRE, 0, 0); // Center on the screen
    mux_clear_trait(canvas, MUX_SCROLLS);
    mux_look_alpha(canvas, theme->system.background_alpha, MUX_BODY);

    if (needs_regen) {
        // Define gradient colors
        const mux_colour_t start_colour = mux_hex(theme->system.background);               // Black
        const mux_colour_t end_colour = mux_hex(theme->system.background_gradient_colour); // Dark Gray

        // Generate the gradient with dithering
        generate_gradient_with_bayer_dither(
            canvas_buffer, device->mux.width, device->mux.height, start_colour, end_colour,
            theme->system.background_gradient_dither == 1,
            theme->system.background_gradient_direction == MUX_BLEND_DOWN, theme->system.background_gradient_start,
            theme->system.background_gradient_stop
        );

        // Refresh the canvas
        if (theme->system.background_gradient_blur > 0)
            blur_gradient(canvas_buffer, device->mux.width, device->mux.height, theme->system.background_gradient_blur);

        last_sig = sig;
        have_sig = 1;
        mux_image_forget(&canvas_bitmap);
        mux_repaint(canvas);
    }
}

void refresh_screen_gradient(const struct theme_config *theme, const struct mux_device *device) {
    if (mux_exists(canvas) && mux_get_parent(canvas) == ui_screen_container) mux_remove(canvas);
    canvas = NULL;

    apply_gradient_to_ui_screen(ui_screen_container, theme, device);
    if (mux_exists(canvas)) mux_set_order(canvas, 0);

    mux_look_back_alpha(
        ui_screen, theme->system.background_gradient_direction == 0 ? theme->system.background_alpha : MUX_ALPHA_NONE,
        MUX_BODY
    );
}

void set_gradient_visible(const int visible) {
    if (!mux_exists(canvas)) return;

    if (visible) {
        mux_show(canvas);
    } else {
        mux_hide(canvas);
    }
}

void set_video_wallpaper_background(const int playing) {
    const mux_alpha_t alpha = playing ? MUX_ALPHA_NONE : (mux_alpha_t) theme.system.background_alpha;

    if (mux_exists(canvas)) mux_look_alpha(canvas, alpha, MUX_BODY);
    if (mux_exists(ui_screen)) {
        mux_look_back_alpha(
            ui_screen, theme.system.background_gradient_direction == 0 ? alpha : MUX_ALPHA_NONE, MUX_BODY
        );
    }
}

void ui_common_get_gradient_buffer(void **buf, int *w, int *h) {
    if (!canvas_buffer || !mux_exists(canvas)) {
        *buf = NULL;

        *w = 0;
        *h = 0;

        return;
    }

    *buf = canvas_buffer;

    *w = mux_get_width(canvas);
    *h = mux_get_height(canvas);
}

// Every module runs in the same process, so anything holding on to a
// screen object has to let go of it before that screen is thrown away!
void ui_screen_teardown(void) {
    grid_focus_glow_stop();
    notify_screen_reset();
    empty_state_reset();
    task_progress_reset();
    task_prompt_reset();
    list_frame_reset();
    nav_screen_reset();
    orientation_reset_pending();
    osk_screen_reset();
    modal_reset();

    canvas = NULL;
    ui_black = NULL;
}

void fade_reset(void) {
    fade_in_done = 0;
    if (ui_black && !mux_exists(ui_black)) ui_black = NULL;
}

static void gen_black(const int opacity) {
    if (!ui_screen_container || !mux_exists(ui_screen_container)) return;

    ui_black = mux_box_new(ui_screen_container);

    mux_set_size(ui_black, device.mux.width, device.mux.height);
    mux_look_corner(ui_black, 0, MUX_BODY);
    mux_look_border_width(ui_black, 0, MUX_BODY);
    mux_look_padding(ui_black, 0, MUX_BODY);
    mux_look_back_colour(ui_black, mux_hex(0x000000), MUX_BODY);
    mux_look_back_alpha(ui_black, opacity, MUX_BODY);

    mux_place_centre(ui_black);
    mux_repaint(ui_black);
}

int fade_level(const uint32_t started, const int from, const int to, int *done) {
    const uint32_t elapsed = SDL_GetTicks() - started;
    *done = elapsed >= FADE_TIME;
    if (*done) return to;

    return from + (to - from) * (int) elapsed / FADE_TIME;
}

static void fade_step(const int start, const int end, const int keep) {
    if (!ui_black || !mux_exists(ui_black)) return;

    const uint32_t started = SDL_GetTicks();
    int done = 0;

    while (!done) {
        if (!ui_black || !mux_exists(ui_black)) return;

        const mux_alpha_t alpha = (mux_alpha_t) fade_level(started, start, end, &done);
        mux_look_back_alpha(ui_black, alpha, MUX_BODY);

        mux_repaint(ui_black);
        mux_draw_now();
    }

    if (!keep && ui_black && mux_exists(ui_black)) {
        mux_remove(ui_black);
        ui_black = NULL;
    }
}

void fade_in_screen(void) {
    if (display_startup_transition_active()) {
        fade_in_done = 1;

        if (ui_black && mux_exists(ui_black)) {
            mux_remove(ui_black);
            ui_black = NULL;
        }

        display_set_fade_alpha(0);
        mux_repaint(ui_screen);
        mux_draw_now();
        display_finish_startup_transition();
        return;
    }

    if (!config.visual.blackfade || fade_in_done) return;
    if (!ui_black || !mux_exists(ui_black)) {
        ui_black = NULL;
        display_set_fade_alpha(0);
        return;
    }

    anim_process();

    if (anim_is_active()) {
        display_set_fade_alpha(255);
        mux_remove(ui_black);
        ui_black = NULL;

        mux_repaint(ui_screen);
        mux_draw_now();

        const uint32_t deadline = SDL_GetTicks() + 2000;
        while (anim_frames_ready() == 0 && SDL_GetTicks() < deadline) {
            mux_repaint(ui_screen);
            mux_draw_now();
        }

        fade_in_done = 1;

        const uint32_t started = SDL_GetTicks();
        int done = 0;

        while (!done) {
            display_set_fade_alpha((uint8_t) fade_level(started, 255, 0, &done));
            mux_repaint(ui_screen);
            mux_draw_now();
        }

        display_set_fade_alpha(0);
    } else {
        fade_in_done = 1;
        mux_to_front(ui_black);
        mux_draw_now();
        display_set_fade_alpha(0);
        fade_step(MUX_ALPHA_FULL, MUX_ALPHA_NONE, 0);
    }
}

void fade_in_instant(void) {
    if (fade_in_done) return;
    fade_in_done = 1;

    if (ui_black && mux_exists(ui_black)) {
        mux_remove(ui_black);
        ui_black = NULL;
    }

    display_set_fade_alpha(0);
}

static void fade_out_compositor(void) {
    const uint32_t started = SDL_GetTicks();
    int done = 0;

    while (!done) {
        display_set_fade_alpha((uint8_t) fade_level(started, 0, 255, &done));
        display_composite_frame();
    }
}

static void fade_out_screen_internal(const int forced) {
    if (!forced && !config.visual.blackfade) {
        unload_image_animation();
        return;
    }

    const int no_objects =
        (forced && display_ui_is_hidden()) || !ui_screen_container || !mux_exists(ui_screen_container);

    if (no_objects) {
        unload_image_animation();
        if (forced) fade_out_compositor();
    } else {
        if (ui_black && mux_exists(ui_black)) {
            mux_remove(ui_black);
            ui_black = NULL;
        }

        if (anim_is_active()) {
            const uint32_t started = SDL_GetTicks();
            int done = 0;

            while (!done) {
                display_set_fade_alpha((uint8_t) fade_level(started, 0, 255, &done));
                mux_repaint(ui_screen);
                mux_draw_now();
            }

            unload_image_animation();
            gen_black(MUX_ALPHA_FULL);

            if (ui_black && mux_exists(ui_black)) mux_to_front(ui_black);
        } else {
            unload_image_animation();
            gen_black(MUX_ALPHA_NONE);

            if (ui_black && mux_exists(ui_black)) {
                mux_to_front(ui_black);
                mux_draw_now();

                fade_step(MUX_ALPHA_NONE, MUX_ALPHA_FULL, 1);
            }
        }

        for (int i = 0; i < 3; i++) {
            if (ui_black && mux_exists(ui_black)) mux_repaint(ui_black);
            mux_draw_now();
        }
    }

    if (!forced) return;
    display_set_fade_alpha(255);

    for (int i = 0; i < 3; i++)
        display_composite_frame();
}

void fade_out_screen(void) {
    fade_out_screen_internal(0);
}

void fade_out_screen_forced(void) {
    fade_out_screen_internal(1);
}

mux_item_t *
build_message_panel(const struct theme_config *theme, const struct mux_device *device, mux_item_t **label_out) {
    mux_item_t *panel = mux_box_new(ui_screen);
    mux_set_width(panel, device->mux.width - 25);
    mux_set_height(panel, MUX_HUG);
    mux_set_x(panel, 0);
    mux_set_y(panel, -theme->footer.height - 5);
    mux_set_anchor(panel, MUX_AT_BOTTOM);
    mux_set_flow(panel, MUX_FLOW_ACROSS);
    mux_set_pack(panel, MUX_PACK_CENTRE, MUX_PACK_CENTRE, MUX_PACK_CENTRE);
    mux_hide(panel);
    mux_clear_trait(panel, MUX_SCROLLS);
    mux_look_corner(panel, theme->message.radius, MUX_BODY);
    mux_look_back_colour(panel, mux_hex(theme->message.background), MUX_BODY);
    mux_look_back_alpha(panel, theme->message.background_alpha, MUX_BODY);
    mux_look_border_colour(panel, mux_hex(theme->message.border), MUX_BODY);
    mux_look_border_alpha(panel, theme->message.border_alpha, MUX_BODY);
    mux_look_border_width(panel, 2, MUX_BODY);
    mux_look_border_edges(panel, MUX_EDGE_ALL, MUX_BODY);

    mux_item_t *label = mux_text_new(panel);
    mux_set_width(label, device->mux.width - 50);
    mux_set_height(label, MUX_HUG);
    mux_set_anchor(label, MUX_AT_CENTRE);
    mux_text_set(label, "");
    mux_look_text_colour(label, mux_hex(theme->message.text), MUX_BODY);
    mux_look_text_alpha(label, theme->message.text_alpha, MUX_BODY);
    mux_look_padding_left(label, 4, MUX_BODY);
    mux_look_padding_right(label, 4, MUX_BODY);
    mux_look_padding_top(label, theme->font.message_pad_top, MUX_BODY);
    mux_look_padding_bottom(label, theme->font.message_pad_bottom, MUX_BODY);

    if (label_out) *label_out = label;

    return panel;
}

void init_ui_common_screen(
    const struct theme_config *theme, const struct mux_device *device, const struct mux_lang *lang, const char *title
) {
    ui_screen_container = mux_box_new(NULL);
    mux_look_border_width(ui_screen_container, 0, MUX_BODY);
    mux_look_padding(ui_screen_container, 0, MUX_BODY);

    if (ui_screen_temp == NULL) ui_screen_temp = mux_box_new(NULL);
    mux_clear_trait(ui_screen_container, MUX_SCROLLS);

    apply_gradient_to_ui_screen(ui_screen_container, theme, device);
    mux_look_back_alpha(ui_screen_container, MUX_ALPHA_NONE, MUX_BODY);

    ui_blank = mux_box_new(ui_screen_container);
    mux_set_width(ui_blank, device->mux.width);
    mux_set_height(ui_blank, device->mux.height);

    mux_set_anchor(ui_blank, MUX_AT_CENTRE);
    mux_look_back_colour(ui_blank, mux_hex(0x000000), MUX_BODY);
    mux_look_back_alpha(ui_blank, MUX_ALPHA_NONE, MUX_BODY);

    ui_screen = mux_box_new(ui_screen_container);
    mux_clear_trait(ui_screen, MUX_SCROLLS);
    mux_look_border_width(ui_screen, 0, MUX_BODY);
    mux_look_padding(ui_screen, 0, MUX_BODY);
    mux_look_back_colour(ui_screen, mux_hex(theme->system.background), MUX_BODY);
    mux_look_back_alpha(
        ui_screen, theme->system.background_gradient_direction == 0 ? theme->system.background_alpha : MUX_ALPHA_NONE,
        MUX_BODY
    );

    mux_set_width(ui_screen, device->mux.width);
    mux_set_height(ui_screen, device->mux.height);
    mux_set_anchor(ui_screen, MUX_AT_CENTRE);

    ui_anim_tick = mux_box_new(ui_screen);
    mux_set_size(ui_anim_tick, 1, 1);
    mux_set_position(ui_anim_tick, 0, 0);
    mux_look_back_alpha(ui_anim_tick, MUX_ALPHA_NONE, MUX_BODY);
    mux_look_border_width(ui_anim_tick, 0, MUX_BODY);
    mux_look_padding(ui_anim_tick, 0, MUX_BODY);
    mux_clear_trait(ui_anim_tick, MUX_SCROLLS);

    ui_pnl_wall = mux_box_new(ui_screen);
    mux_set_width(ui_pnl_wall, device->mux.width);
    mux_set_height(ui_pnl_wall, device->mux.height);
    mux_set_anchor(ui_pnl_wall, MUX_AT_CENTRE);

    mux_set_scrollbar(ui_pnl_wall, MUX_SCROLLBAR_ON);
    mux_set_scroll_axis(ui_pnl_wall, MUX_VERTICAL);

    mux_look_back_colour(ui_pnl_wall, mux_hex(0x000000), MUX_BODY);
    mux_look_back_alpha(ui_pnl_wall, MUX_ALPHA_NONE, MUX_BODY);

    mux_look_border_width(ui_pnl_wall, 0, MUX_BODY);

    mux_look_padding_left(ui_pnl_wall, 0, MUX_BODY);
    mux_look_padding_right(ui_pnl_wall, 0, MUX_BODY);
    mux_look_padding_top(ui_pnl_wall, 0, MUX_BODY);
    mux_look_padding_bottom(ui_pnl_wall, 0, MUX_BODY);

    mux_look_back_colour(ui_pnl_wall, mux_hex(0x000000), MUX_SCROLLBAR);
    mux_look_back_alpha(ui_pnl_wall, MUX_ALPHA_NONE, MUX_SCROLLBAR);

    ui_img_wall = mux_image_new(ui_pnl_wall);
    mux_image_set(ui_img_wall, &ui_img_blank);
    mux_set_width(ui_img_wall, MUX_HUG);
    mux_set_height(ui_img_wall, MUX_HUG);

    mux_set_anchor(ui_img_wall, MUX_AT_CENTRE);
    mux_clear_trait(ui_img_wall, MUX_SCROLLS);

    mu_img_no_shadow(ui_img_wall);

    ui_pnl_grid = mux_box_new(ui_screen);

    ui_pnl_grid_current_item = mux_box_new(ui_screen);
    mux_clear_looks(ui_pnl_grid_current_item);
    mux_clear_trait(ui_pnl_grid_current_item, MUX_SCROLLS);
    mux_hide(ui_pnl_grid_current_item);

    ui_lbl_grid_current_item = mux_text_new(ui_pnl_grid_current_item);
    mux_text_set(ui_lbl_grid_current_item, "");
    mux_look_back_alpha(ui_lbl_grid_current_item, MUX_ALPHA_NONE, MUX_BODY);
    mux_look_border_width(ui_lbl_grid_current_item, 0, MUX_BODY);

    ui_pnl_content = mux_box_new(ui_screen);
    mux_set_width(ui_pnl_content, device->mux.width);
    mux_set_height(ui_pnl_content, theme->misc.content.height);

    mux_set_x(ui_pnl_content, 0);
    mux_set_y(ui_pnl_content, theme->header.height + 2 + theme->misc.content.padding_top);

    mux_set_flow(ui_pnl_content, MUX_FLOW_DOWN);

    apply_content_alignment(theme, ui_pnl_content);

    mux_set_scrollbar(ui_pnl_content, MUX_SCROLLBAR_ON);
    mux_set_scroll_axis(ui_pnl_content, MUX_VERTICAL);

    nav_watch_list_overflow(ui_pnl_content);

    mux_look_back_colour(ui_pnl_content, mux_hex(0x0D0803), MUX_BODY);
    mux_look_back_alpha(ui_pnl_content, MUX_ALPHA_NONE, MUX_BODY);

    mux_set_tilt(
        ui_pnl_content, (int16_t) (theme->list_3d.rotate_x * 10), (int16_t) (theme->list_3d.rotate_y * 10), 0,
        theme->list_3d.perspective < 0 ? 0 : theme->list_3d.perspective, 0
    );
    mux_set_tilt_anchor(ui_pnl_content, 1);

    mux_look_border_width(ui_pnl_content, 0, MUX_BODY);

    mux_look_padding_top(ui_pnl_content, 0, MUX_BODY);
    mux_look_padding_bottom(ui_pnl_content, 0, MUX_BODY);
    mux_look_row_gap(ui_pnl_content, theme->mux.item.spacing, MUX_BODY);
    mux_look_column_gap(ui_pnl_content, 0, MUX_BODY);

    mux_look_back_colour(ui_pnl_content, mux_hex(0x000000), MUX_SCROLLBAR);
    mux_look_back_alpha(ui_pnl_content, MUX_ALPHA_NONE, MUX_SCROLLBAR);
    mux_look_back_colour(ui_pnl_content, mux_hex(0xFFFFFF), MUX_SCROLLBAR | MUX_SCROLLED);
    mux_look_back_alpha(ui_pnl_content, MUX_ALPHA_NONE, MUX_SCROLLBAR | MUX_SCROLLED);

    ui_pnl_box = mux_box_new(ui_screen);
    mux_set_width(ui_pnl_box, device->mux.width);
    mux_set_height(ui_pnl_box, device->mux.height - theme->header.height - theme->footer.height - 4);

    mux_set_x(ui_pnl_box, 0);
    mux_set_y(ui_pnl_box, theme->header.height + 2);

    mux_set_anchor(ui_pnl_box, MUX_AT_TOP);
    mux_set_scrollbar(ui_pnl_box, MUX_SCROLLBAR_ON);
    mux_set_scroll_axis(ui_pnl_box, MUX_VERTICAL);

    mux_look_back_colour(ui_pnl_box, mux_hex(0x0D0803), MUX_BODY);
    mux_look_back_alpha(ui_pnl_box, MUX_ALPHA_NONE, MUX_BODY);
    mux_look_border_width(ui_pnl_box, 0, MUX_BODY);

    mux_look_padding_left(ui_pnl_box, 0, MUX_BODY);
    mux_look_padding_right(ui_pnl_box, 0, MUX_BODY);
    mux_look_padding_top(ui_pnl_box, 0, MUX_BODY);
    mux_look_padding_bottom(ui_pnl_box, 0, MUX_BODY);
    mux_look_row_gap(ui_pnl_box, 0, MUX_BODY);
    mux_look_column_gap(ui_pnl_box, 0, MUX_BODY);

    mux_look_back_colour(ui_pnl_box, mux_hex(0x000000), MUX_SCROLLBAR);
    mux_look_back_alpha(ui_pnl_box, MUX_ALPHA_NONE, MUX_SCROLLBAR);

    ui_img_box = mux_image_new(ui_pnl_box);
    mux_image_set(ui_img_box, &ui_img_blank);

    mux_set_width(ui_img_box, MUX_HUG);
    mux_set_height(ui_img_box, MUX_HUG);
    mux_set_anchor(ui_img_box, MUX_AT_TOP_RIGHT);

    mux_clear_trait(ui_img_box, MUX_SCROLLS);
    mux_look_clip_corners(ui_img_box, 1, MUX_BODY);
    mux_look_corner(ui_img_box, theme->image_list.radius, MUX_BODY);

    mux_look_image_alpha(ui_img_box, theme->image_list.alpha, MUX_BODY);
    mux_look_image_tint(ui_img_box, mux_hex(theme->image_list.recolour), MUX_BODY);
    mux_look_image_tint_alpha(ui_img_box, theme->image_list.recolour_alpha, MUX_BODY);

    mux_look_padding_left(ui_img_box, theme->image_list.pad_left, MUX_BODY);
    mux_look_padding_right(ui_img_box, theme->image_list.pad_right, MUX_BODY);
    mux_look_padding_top(ui_img_box, theme->image_list.pad_top, MUX_BODY);
    mux_look_padding_bottom(ui_img_box, theme->image_list.pad_bottom, MUX_BODY);

    ui_pnl_header = mux_box_new(ui_screen);
    mux_set_width(ui_pnl_header, device->mux.width);
    mux_set_height(ui_pnl_header, theme->header.height);

    mux_set_anchor(ui_pnl_header, MUX_AT_TOP);
    mux_set_flow(ui_pnl_header, MUX_FLOW_ACROSS);
    mux_set_pack(ui_pnl_header, MUX_PACK_BETWEEN, MUX_PACK_CENTRE, MUX_PACK_CENTRE);
    mux_clear_trait(ui_pnl_header, MUX_SCROLLS);

    mux_look_corner(ui_pnl_header, 0, MUX_BODY);
    mux_look_back_colour(ui_pnl_header, mux_hex(theme->header.background), MUX_BODY);
    mux_look_back_alpha(ui_pnl_header, theme->header.background_alpha, MUX_BODY);

    mux_look_border_width(ui_pnl_header, 0, MUX_BODY);

    mux_look_padding_left(ui_pnl_header, 0, MUX_BODY);
    mux_look_padding_right(ui_pnl_header, 0, MUX_BODY);
    mux_look_padding_top(ui_pnl_header, 0, MUX_BODY);
    mux_look_padding_bottom(ui_pnl_header, 0, MUX_BODY);

    ui_lbl_title = mux_text_new(ui_pnl_header);
    mux_set_width(ui_lbl_title, device->mux.width);
    mux_set_height(ui_lbl_title, MUX_HUG);
    mux_set_anchor(ui_lbl_title, MUX_AT_TOP);

    mux_text_set_fit(ui_lbl_title, MUX_FIT_DOTS);
    mux_text_set(ui_lbl_title, title);
    if (!config.visual.header_title) mux_hide(ui_lbl_title);
    mux_look_text_colour(ui_lbl_title, mux_hex(theme->header.text), MUX_BODY);
    mux_look_text_alpha(ui_lbl_title, theme->header.text_alpha, MUX_BODY);
    mux_look_text_side(ui_lbl_title, theme->header.text_align, MUX_BODY);

    mux_look_padding_left(ui_lbl_title, theme->header.padding_left, MUX_BODY);
    mux_look_padding_right(ui_lbl_title, theme->header.padding_right, MUX_BODY);
    mux_look_padding_top(ui_lbl_title, theme->font.header_pad_top * 2, MUX_BODY);
    mux_look_padding_bottom(ui_lbl_title, theme->font.header_pad_bottom * 2, MUX_BODY);

    ui_con_tag = mux_box_new(ui_pnl_header);
    mux_set_width(ui_con_tag, device->mux.width);
    mux_set_height(ui_con_tag, MUX_HUG);
    mux_set_anchor(ui_con_tag, MUX_AT_TOP);

    mux_set_flow(ui_con_tag, MUX_FLOW_ACROSS);
    mux_set_pack(ui_con_tag, MUX_PACK_START, MUX_PACK_CENTRE, MUX_PACK_CENTRE);
    mux_clear_trait(ui_con_tag, MUX_SCROLLS);

    mux_look_padding_left(ui_con_tag, theme->datetime.padding_left, MUX_BODY);
    mux_look_padding_right(ui_con_tag, 0, MUX_BODY);
    mux_look_padding_top(ui_con_tag, theme->font.header_icon_pad_top * 2, MUX_BODY);
    mux_look_padding_bottom(ui_con_tag, theme->font.header_pad_bottom * 2, MUX_BODY);

    ui_sta_tag = create_header_glyph(ui_con_tag, theme);
    mux_look_padding_left(ui_sta_tag, 0, MUX_BODY);
    mux_hide(ui_sta_tag);

    ui_sta_order = create_header_glyph(ui_con_tag, theme);
    mux_look_padding_left(ui_sta_order, 0, MUX_BODY);
    mux_hide(ui_sta_order);

    mux_look_column_gap(ui_con_tag, 6, MUX_BODY);

    ui_con_glyphs = mux_box_new(ui_pnl_header);
    mux_set_width(ui_con_glyphs, device->mux.width);
    mux_set_height(ui_con_glyphs, MUX_HUG);
    mux_set_anchor(ui_con_glyphs, MUX_AT_TOP);

    mux_set_flow(ui_con_glyphs, MUX_FLOW_ACROSS);
    mux_set_pack(ui_con_glyphs, theme->status.align, MUX_PACK_CENTRE, MUX_PACK_CENTRE);
    mux_clear_trait(ui_con_glyphs, MUX_SCROLLS);

    mux_look_padding_left(ui_con_glyphs, theme->status.padding_left, MUX_BODY);
    mux_look_padding_right(ui_con_glyphs, theme->status.padding_right, MUX_BODY);
    mux_look_padding_top(ui_con_glyphs, theme->font.header_icon_pad_top * 2, MUX_BODY);
    mux_look_padding_bottom(ui_con_glyphs, theme->font.header_pad_bottom * 2, MUX_BODY);

    ui_sta_bluetooth = create_header_glyph(ui_con_glyphs, theme);
    update_bluetooth_status(ui_sta_bluetooth, theme);
    if (!config.visual.bluetooth) mux_hide(ui_sta_bluetooth);

    ui_sta_network = create_header_glyph(ui_con_glyphs, theme);
    update_network_status(ui_sta_network, theme, 0);
    if (!config.visual.network) mux_hide(ui_sta_network);

    ui_lbl_battery_percent = mux_text_new(ui_con_glyphs);
    mux_set_width(ui_lbl_battery_percent, MUX_HUG);
    mux_set_height(ui_lbl_battery_percent, MUX_HUG);
    mux_text_set(ui_lbl_battery_percent, "");
    mux_look_text_colour(ui_lbl_battery_percent, mux_hex(theme->status.battery.normal), MUX_BODY);
    mux_look_text_alpha(ui_lbl_battery_percent, theme->status.battery.percentage_alpha, MUX_BODY);
    mux_look_padding_left(ui_lbl_battery_percent, 4, MUX_BODY);
    mux_look_padding_right(ui_lbl_battery_percent, 2, MUX_BODY);
    mux_hide(ui_lbl_battery_percent);

    ui_sta_capacity = create_header_glyph(ui_con_glyphs, theme);
    if (!battery_is_available()) {
        mux_hide(ui_sta_capacity);
        mux_hide(ui_lbl_battery_percent);
    } else {
        battery_update();
        update_battery_capacity(ui_sta_capacity, theme);
        update_battery_percent_label(ui_lbl_battery_percent, theme);
        if (config.visual.battery == 1) {
            mux_hide(ui_sta_capacity);
            mux_show(ui_lbl_battery_percent);
        } else if (config.visual.battery == 3) {
            mux_hide(ui_sta_capacity);
        }
    }

    if (theme->datetime.status_position > -1) {
        ui_lbl_datetime = mux_text_new(ui_con_glyphs);
        mux_set_width(ui_lbl_datetime, MUX_HUG);
        uint32_t child_count = mux_get_child_count(ui_con_glyphs);
        mux_set_order(ui_lbl_datetime, MUX_MIN(theme->datetime.status_position, child_count - 1));
    } else {
        ui_lbl_datetime = mux_text_new(ui_pnl_header);
        mux_set_width(ui_lbl_datetime, device->mux.width);
        mux_look_padding_top(ui_lbl_datetime, theme->font.header_pad_top * 2, MUX_BODY);
        mux_look_padding_bottom(ui_lbl_datetime, theme->font.header_pad_bottom * 2, MUX_BODY);
    }

    mux_set_height(ui_lbl_datetime, MUX_HUG);

    mux_text_set_fit(ui_lbl_datetime, MUX_FIT_DOTS);
    mux_text_set(ui_lbl_datetime, "");
    mux_clear_trait(ui_lbl_datetime, MUX_SCROLLS);
    if (!config.visual.clock) mux_hide(ui_lbl_datetime);

    mux_look_text_side(ui_lbl_datetime, theme->datetime.align, MUX_BODY);
    mux_look_text_colour(ui_lbl_datetime, mux_hex(theme->datetime.text), MUX_BODY);
    mux_look_text_alpha(ui_lbl_datetime, theme->datetime.alpha, MUX_BODY);

    mux_look_border_width(ui_lbl_datetime, 0, MUX_BODY);

    mux_look_padding_left(ui_lbl_datetime, theme->datetime.padding_left, MUX_BODY);
    mux_look_padding_right(ui_lbl_datetime, theme->datetime.padding_right, MUX_BODY);

    ui_pnl_footer = mux_box_new(ui_screen);

    mux_set_width(ui_pnl_footer, device->mux.width);
    mux_set_height(ui_pnl_footer, theme->footer.height);
    mux_set_anchor(ui_pnl_footer, MUX_AT_BOTTOM);

    mux_set_flow(ui_pnl_footer, MUX_FLOW_ACROSS);
    mux_set_pack(ui_pnl_footer, MUX_PACK_START, MUX_PACK_CENTRE, MUX_PACK_CENTRE);
    mux_clear_trait(ui_pnl_footer, MUX_SCROLLS);

    mux_look_corner(ui_pnl_footer, 0, MUX_BODY);
    mux_look_back_colour(ui_pnl_footer, mux_hex(theme->footer.background), MUX_BODY);
    mux_look_back_alpha(ui_pnl_footer, theme->footer.background_alpha, MUX_BODY);
    mux_look_border_width(ui_pnl_footer, 0, MUX_BODY);

    mux_look_padding_left(ui_pnl_footer, 0, MUX_BODY);
    mux_look_padding_right(ui_pnl_footer, 0, MUX_BODY);
    mux_look_padding_top(ui_pnl_footer, 0, MUX_BODY);
    mux_look_padding_bottom(ui_pnl_footer, 0, MUX_BODY);
    mux_look_row_gap(ui_pnl_footer, 0, MUX_BODY);
    mux_look_column_gap(ui_pnl_footer, 0, MUX_BODY);

    mux_pack_t e_align;
    switch (theme->nav.alignment) {
        case 1:
            e_align = MUX_PACK_CENTRE;
            break;
        case 2:
            mux_look_padding_right(ui_pnl_footer, 12, MUX_BODY);
            e_align = MUX_PACK_END;
            break;
        case 3:
            e_align = MUX_PACK_AROUND;
            break;
        case 4:
            e_align = MUX_PACK_BETWEEN;
            break;
        case 5:
            e_align = MUX_PACK_EVENLY;
            break;
        default:
            mux_look_padding_left(ui_pnl_footer, 12, MUX_BODY);
            e_align = MUX_PACK_START;
            break;
    }
    mux_look_pack_along(ui_pnl_footer, e_align, MUX_BODY);

    footer_reset();

    ui_lbl_screen_message = mux_text_new(ui_screen);
    mux_text_set(ui_lbl_screen_message, "");
    mux_set_width(ui_lbl_screen_message, device->mux.width);
    mux_set_height(ui_lbl_screen_message, MUX_HUG);
    mux_set_anchor(ui_lbl_screen_message, MUX_AT_LEFT);
    mux_set_trait(ui_lbl_screen_message, MUX_FLOATS);
    mux_set_scroll_axis(ui_lbl_screen_message, MUX_HORIZONTAL);
    mux_look_text_colour(ui_lbl_screen_message, mux_hex(theme->list_default.text), MUX_BODY);
    mux_look_text_alpha(ui_lbl_screen_message, theme->list_default.text_alpha, MUX_BODY);
    mux_look_text_side(ui_lbl_screen_message, MUX_TEXT_CENTRE, MUX_BODY);
    mux_look_back_colour(ui_lbl_screen_message, mux_hex(0xA5B2B5), MUX_BODY);
    mux_look_back_alpha(ui_lbl_screen_message, MUX_ALPHA_NONE, MUX_BODY);
    mux_look_back_blend(ui_lbl_screen_message, mux_hex(0x100808), MUX_BODY);
    mux_look_back_blend_from(ui_lbl_screen_message, 0, MUX_BODY);
    mux_look_back_blend_to(ui_lbl_screen_message, 200, MUX_BODY);
    mux_look_back_blend_way(ui_lbl_screen_message, MUX_BLEND_ACROSS, MUX_BODY);
    mux_look_border_colour(ui_lbl_screen_message, mux_hex(0xA5B2B5), MUX_BODY);
    mux_look_border_alpha(ui_lbl_screen_message, MUX_ALPHA_NONE, MUX_BODY);
    mux_look_border_width(ui_lbl_screen_message, 5, MUX_BODY);
    mux_look_border_edges(ui_lbl_screen_message, MUX_EDGE_LEFT, MUX_BODY);
    mux_look_padding_left(ui_lbl_screen_message, 0, MUX_BODY);
    mux_look_padding_right(ui_lbl_screen_message, 0, MUX_BODY);
    mux_look_padding_top(ui_lbl_screen_message, theme->font.list_pad_top, MUX_BODY);
    mux_look_padding_bottom(ui_lbl_screen_message, theme->font.list_pad_bottom, MUX_BODY);
    mux_look_text_colour(ui_lbl_screen_message, mux_hex(0xF8E008), MUX_BODY | MUX_FOCUSED);
    mux_look_text_alpha(ui_lbl_screen_message, MUX_ALPHA_FULL, MUX_BODY | MUX_FOCUSED);

    ui_pnl_message = build_message_panel(theme, device, &ui_lbl_message);

    ui_pnl_help = mux_box_new(ui_screen);
    mux_set_width(ui_pnl_help, device->mux.width);
    mux_set_height(ui_pnl_help, device->mux.height);
    mux_set_anchor(ui_pnl_help, MUX_AT_CENTRE);
    mux_hide(ui_pnl_help);
    mux_clear_trait(ui_pnl_help, MUX_SCROLLS);
    mux_look_corner(ui_pnl_help, 0, MUX_BODY);
    mux_look_back_colour(ui_pnl_help, mux_hex(0x000000), MUX_BODY);
    mux_look_back_alpha(ui_pnl_help, 155, MUX_BODY);
    mux_look_border_colour(ui_pnl_help, mux_hex(0x000000), MUX_BODY);
    mux_look_border_alpha(ui_pnl_help, 155, MUX_BODY);
    mux_look_border_width(ui_pnl_help, 1, MUX_BODY);

    ui_pnl_help_message = mux_box_new(ui_pnl_help);
    mux_set_width(ui_pnl_help_message, (int) round(device->mux.width * .9));
    mux_set_height(ui_pnl_help_message, (int) round(device->mux.height * .9));
    mux_set_anchor(ui_pnl_help_message, MUX_AT_CENTRE);
    mux_clear_trait(ui_pnl_help_message, MUX_SCROLLS);
    mux_look_corner(ui_pnl_help_message, theme->help.radius, MUX_BODY);
    mux_look_back_colour(ui_pnl_help_message, mux_hex(theme->help.background), MUX_BODY);
    mux_look_back_alpha(ui_pnl_help_message, theme->help.background_alpha, MUX_BODY);
    mux_look_border_colour(ui_pnl_help_message, mux_hex(theme->help.border), MUX_BODY);
    mux_look_border_alpha(ui_pnl_help_message, theme->help.border_alpha, MUX_BODY);
    mux_look_border_width(ui_pnl_help_message, 2, MUX_BODY);
    mux_look_border_edges(ui_pnl_help_message, MUX_EDGE_ALL, MUX_BODY);
    mux_set_layout(ui_pnl_help_message, MUX_AS_FLOW);
    mux_set_flow(ui_pnl_help_message, MUX_FLOW_DOWN);
    mux_look_row_gap(ui_pnl_help_message, (int32_t) round(device->mux.height * .03), 0);

    mux_look_padding_x(ui_pnl_help_message, (int32_t) round(device->mux.width * .025), MUX_BODY);
    mux_look_padding_y(ui_pnl_help_message, 0, MUX_BODY);

    ui_lbl_help_header = mux_text_new(ui_pnl_help_message);
    mux_set_width(ui_lbl_help_header, MUX_PERCENT(100));
    mux_set_height(ui_lbl_help_header, MUX_HUG);
    mux_text_set_fit(ui_lbl_help_header, MUX_FIT_DOTS);
    mux_text_set(ui_lbl_help_header, "");
    mux_look_text_colour(ui_lbl_help_header, mux_hex(theme->help.title), MUX_BODY);
    mux_look_text_alpha(ui_lbl_help_header, MUX_ALPHA_FULL, MUX_BODY);
    mux_look_text_side(ui_lbl_help_header, MUX_TEXT_CENTRE, MUX_BODY);
    mux_look_padding_top(ui_lbl_help_header, 8, MUX_BODY);
    mux_look_padding_bottom(ui_lbl_help_header, 8, MUX_BODY);
    mux_look_border_edges(ui_lbl_help_header, MUX_EDGE_BOTTOM, MUX_BODY);
    mux_look_border_colour(ui_lbl_help_header, mux_hex(theme->help.border), MUX_BODY);
    mux_look_border_alpha(ui_lbl_help_header, theme->help.border_alpha, MUX_BODY);
    mux_look_border_width(ui_lbl_help_header, 1, MUX_BODY);

    ui_pnl_help_content = mux_box_new(ui_pnl_help_message);
    mux_set_anchor(ui_pnl_help_content, MUX_AT_CENTRE);
    mux_set_width(ui_pnl_help_content, MUX_PERCENT(100));
    mux_set_grow(ui_pnl_help_content, 1);
    mux_clear_trait(ui_pnl_help_content, MUX_SCROLLS);
    mux_set_scroll_axis(ui_pnl_help_content, MUX_VERTICAL);
    mux_set_snap(ui_pnl_help_content, MUX_SNAP_NONE);

    ui_lbl_help_content = mux_text_new(ui_pnl_help_content);
    mux_set_width(ui_lbl_help_content, MUX_PERCENT(100));
    mux_set_height(ui_lbl_help_content, MUX_HUG);
    mux_set_anchor(ui_lbl_help_content, MUX_AT_TOP_LEFT);
    mux_text_set_fit(ui_lbl_help_content, MUX_FIT_WRAP);
    mux_text_set(ui_lbl_help_content, "");
    mux_look_text_colour(ui_lbl_help_content, mux_hex(theme->help.content), MUX_BODY);
    mux_look_text_alpha(ui_lbl_help_content, MUX_ALPHA_FULL, MUX_BODY);
    mux_look_letter_gap(ui_lbl_help_content, 0, MUX_BODY);
    mux_look_line_gap(ui_lbl_help_content, 5, MUX_BODY);

    ui_pnl_help_extra = mux_box_new(ui_pnl_help_message);
    mux_set_width(ui_pnl_help_extra, MUX_PERCENT(100));
    mux_set_height(ui_pnl_help_extra, MUX_HUG);
    mux_place(ui_pnl_help_extra, MUX_AT_BOTTOM_LEFT, 15, 0);
    mux_set_flow(ui_pnl_help_extra, MUX_FLOW_ACROSS);
    mux_set_pack(ui_pnl_help_extra, MUX_PACK_CENTRE, MUX_PACK_CENTRE, MUX_PACK_CENTRE);
    mux_clear_trait(ui_pnl_help_extra, MUX_SNAPS | MUX_SCROLLS);
    mux_look_corner(ui_pnl_help_extra, 0, MUX_BODY);
    mux_look_back_colour(ui_pnl_help_extra, mux_hex(0xFFFFFF), MUX_BODY);
    mux_look_back_alpha(ui_pnl_help_extra, MUX_ALPHA_NONE, MUX_BODY);
    mux_look_border_edges(ui_pnl_help_extra, MUX_EDGE_TOP, MUX_BODY);
    mux_look_border_colour(ui_pnl_help_extra, mux_hex(theme->help.border), MUX_BODY);
    mux_look_border_alpha(ui_pnl_help_extra, theme->help.border_alpha, MUX_BODY);
    mux_look_border_width(ui_pnl_help_extra, 1, MUX_BODY);
    mux_look_padding(ui_pnl_help_extra, 0, MUX_BODY);
    mux_look_padding_top(ui_pnl_help_extra, 8, MUX_BODY);
    mux_look_padding_bottom(ui_pnl_help_extra, 8, MUX_BODY);

    ui_lbl_help_nav_ud_glyph = create_button_glyph(ui_pnl_help_extra, nav_btn_ud);
    ui_lbl_help_nav_ud = create_button_text(ui_pnl_help_extra, nav_btn_ud, lang->generic.scroll);

    ui_lbl_preview_header_glyph = create_button_glyph(ui_pnl_help_extra, nav_btn_a);

    ui_lbl_preview_header = create_button_text(ui_pnl_help_extra, nav_btn_a, lang->generic.switch_image);

    ui_lbl_help_nav_b_glyph = create_button_glyph(ui_pnl_help_extra, nav_btn_b);

    ui_lbl_help_nav_b = create_button_text(ui_pnl_help_extra, nav_btn_b, lang->generic.close);

    ui_lbl_help_nav_x_glyph = create_button_glyph(ui_pnl_help_extra, nav_btn_x);
    ui_lbl_help_nav_x = create_button_text(ui_pnl_help_extra, nav_btn_x, lang->generic.skip_tour);

    mux_hide(ui_lbl_help_nav_x_glyph);
    mux_hide(ui_lbl_help_nav_x);

    ui_pnl_help_preview = mux_box_new(ui_pnl_help);
    mux_set_width(ui_pnl_help_preview, (int) round(device->mux.width * .9));
    mux_set_height(ui_pnl_help_preview, (int) round(device->mux.height * .9));
    mux_set_anchor(ui_pnl_help_preview, MUX_AT_CENTRE);
    mux_hide(ui_pnl_help_preview);
    mux_clear_trait(ui_pnl_help_preview, MUX_SCROLLS);
    mux_look_corner(ui_pnl_help_preview, theme->help.radius, MUX_BODY);
    mux_look_back_colour(ui_pnl_help_preview, mux_hex(theme->help.background), MUX_BODY);
    mux_look_back_alpha(ui_pnl_help_preview, theme->help.background_alpha, MUX_BODY);
    mux_look_border_colour(ui_pnl_help_preview, mux_hex(theme->help.border), MUX_BODY);
    mux_look_border_alpha(ui_pnl_help_preview, theme->help.border_alpha, MUX_BODY);
    mux_look_border_width(ui_pnl_help_preview, 2, MUX_BODY);
    mux_look_border_edges(ui_pnl_help_preview, MUX_EDGE_ALL, MUX_BODY);

    mux_look_padding_x(ui_pnl_help_preview, (int32_t) round(device->mux.width * .025), MUX_BODY);
    mux_look_padding_y(ui_pnl_help_preview, 0, MUX_BODY);

    ui_lbl_help_preview_header = mux_text_new(ui_pnl_help_preview);
    mux_set_width(ui_lbl_help_preview_header, MUX_PERCENT(100));
    mux_set_height(ui_lbl_help_preview_header, MUX_HUG);
    mux_place(ui_lbl_help_preview_header, MUX_AT_TOP_LEFT, 0, 0);
    mux_text_set_fit(ui_lbl_help_preview_header, MUX_FIT_DOTS);
    mux_text_set(ui_lbl_help_preview_header, "");
    mux_look_text_colour(ui_lbl_help_preview_header, mux_hex(theme->help.title), MUX_BODY);
    mux_look_text_alpha(ui_lbl_help_preview_header, MUX_ALPHA_FULL, MUX_BODY);
    mux_look_text_side(ui_lbl_help_preview_header, MUX_TEXT_CENTRE, MUX_BODY);
    mux_look_padding_top(ui_lbl_help_preview_header, 8, MUX_BODY);
    mux_look_padding_bottom(ui_lbl_help_preview_header, 8, MUX_BODY);
    mux_look_border_edges(ui_lbl_help_preview_header, MUX_EDGE_BOTTOM, MUX_BODY);
    mux_look_border_colour(ui_lbl_help_preview_header, mux_hex(theme->help.border), MUX_BODY);
    mux_look_border_alpha(ui_lbl_help_preview_header, theme->help.border_alpha, MUX_BODY);
    mux_look_border_width(ui_lbl_help_preview_header, 1, MUX_BODY);

    ui_pnl_help_preview_image = mux_box_new(ui_pnl_help_preview);
    mux_set_width(ui_pnl_help_preview_image, MUX_PERCENT(100));
    mux_set_height(ui_pnl_help_preview_image, (int) round(device->mux.height * .9) - 120);
    mux_set_anchor(ui_pnl_help_preview_image, MUX_AT_CENTRE);
    mux_clear_trait(ui_pnl_help_preview_image, MUX_SCROLLS);
    mux_look_corner(ui_pnl_help_preview_image, 0, MUX_BODY);
    mux_look_back_colour(ui_pnl_help_preview_image, mux_hex(0x000000), MUX_BODY);
    mux_look_back_alpha(ui_pnl_help_preview_image, MUX_ALPHA_NONE, MUX_BODY);
    mux_look_border_width(ui_pnl_help_preview_image, 0, MUX_BODY);

    ui_img_help_preview_image = mux_image_new(ui_pnl_help_preview_image);
    mux_image_set(ui_img_help_preview_image, &ui_img_blank);
    mux_set_width(ui_img_help_preview_image, MUX_HUG);
    mux_set_height(ui_img_help_preview_image, MUX_HUG);
    mux_set_anchor(ui_img_help_preview_image, MUX_AT_CENTRE);
    mux_clear_trait(ui_img_help_preview_image, MUX_SCROLLS);
    mux_look_corner(ui_img_help_preview_image, theme->image_preview.radius, MUX_BODY);
    mux_look_back_colour(ui_img_help_preview_image, mux_hex(0xFFFFFF), MUX_BODY);
    mux_look_back_alpha(ui_img_help_preview_image, MUX_ALPHA_NONE, MUX_BODY);
    mux_look_clip_corners(ui_img_help_preview_image, 1, MUX_BODY);
    mux_look_image_alpha(ui_img_help_preview_image, theme->image_preview.alpha, MUX_BODY);
    mux_look_image_tint(ui_img_help_preview_image, mux_hex(theme->image_preview.recolour), MUX_BODY);
    mux_look_image_tint_alpha(ui_img_help_preview_image, theme->image_preview.recolour_alpha, MUX_BODY);

    ui_pnl_help_preview_info = mux_box_new(ui_pnl_help_preview);
    mux_set_width(ui_pnl_help_preview_info, MUX_PERCENT(100));
    mux_set_height(ui_pnl_help_preview_info, MUX_HUG);
    mux_place(ui_pnl_help_preview_info, MUX_AT_BOTTOM_LEFT, 0, 0);
    mux_set_flow(ui_pnl_help_preview_info, MUX_FLOW_ACROSS);
    mux_set_pack(ui_pnl_help_preview_info, MUX_PACK_CENTRE, MUX_PACK_CENTRE, MUX_PACK_CENTRE);
    mux_clear_trait(ui_pnl_help_preview_info, MUX_SCROLLS);
    mux_look_corner(ui_pnl_help_preview_info, 0, MUX_BODY);
    mux_look_back_colour(ui_pnl_help_preview_info, mux_hex(0xFFFFFF), MUX_BODY);
    mux_look_back_alpha(ui_pnl_help_preview_info, MUX_ALPHA_NONE, MUX_BODY);
    mux_look_border_edges(ui_pnl_help_preview_info, MUX_EDGE_TOP, MUX_BODY);
    mux_look_border_colour(ui_pnl_help_preview_info, mux_hex(theme->help.border), MUX_BODY);
    mux_look_border_alpha(ui_pnl_help_preview_info, theme->help.border_alpha, MUX_BODY);
    mux_look_border_width(ui_pnl_help_preview_info, 1, MUX_BODY);
    mux_look_padding(ui_pnl_help_preview_info, 0, MUX_BODY);
    mux_look_padding_top(ui_pnl_help_preview_info, 8, MUX_BODY);
    mux_look_padding_bottom(ui_pnl_help_preview_info, 8, MUX_BODY);

    ui_lbl_help_preview_info_glyph = create_button_glyph(ui_pnl_help_preview_info, nav_btn_a);

    ui_lbl_help_preview_info_message =
        create_button_text(ui_pnl_help_preview_info, nav_btn_a, lang->generic.switch_info);

    ui_lbl_help_preview_nav_b_glyph = create_button_glyph(ui_pnl_help_preview_info, nav_btn_b);

    ui_lbl_help_preview_nav_b = create_button_text(ui_pnl_help_preview_info, nav_btn_b, lang->generic.close);

    ui_pnl_progress_brightness = mux_box_new(ui_screen);
    mux_set_width(ui_pnl_progress_brightness, theme->bar.panel_width);
    mux_set_height(ui_pnl_progress_brightness, theme->bar.panel_height);
    mux_set_x(ui_pnl_progress_brightness, 0);
    mux_set_y(ui_pnl_progress_brightness, theme->bar.y_pos);
    mux_set_anchor(ui_pnl_progress_brightness, MUX_AT_TOP);
    mux_set_flow(ui_pnl_progress_brightness, MUX_FLOW_ACROSS);
    mux_set_pack(ui_pnl_progress_brightness, MUX_PACK_EVENLY, MUX_PACK_CENTRE, MUX_PACK_CENTRE);
    mux_hide(ui_pnl_progress_brightness);
    mux_clear_trait(ui_pnl_progress_brightness, MUX_SCROLLS);
    mux_look_corner(ui_pnl_progress_brightness, theme->bar.panel_border_radius, MUX_BODY);
    mux_look_back_colour(ui_pnl_progress_brightness, mux_hex(theme->bar.panel_background), MUX_BODY);
    mux_look_back_alpha(ui_pnl_progress_brightness, theme->bar.panel_background_alpha, MUX_BODY);
    mux_look_border_colour(ui_pnl_progress_brightness, mux_hex(theme->bar.panel_border), MUX_BODY);
    mux_look_border_alpha(ui_pnl_progress_brightness, theme->bar.panel_border_alpha, MUX_BODY);
    mux_look_border_width(ui_pnl_progress_brightness, 2, MUX_BODY);
    mux_look_border_edges(ui_pnl_progress_brightness, MUX_EDGE_ALL, MUX_BODY);

    ui_ico_progress_brightness = mux_image_new(ui_pnl_progress_brightness);
    mux_set_anchor(ui_ico_progress_brightness, MUX_AT_CENTRE);
    mux_look_image_tint(ui_ico_progress_brightness, mux_hex(theme->bar.icon), MUX_BODY);
    mux_look_image_tint_alpha(ui_ico_progress_brightness, theme->bar.icon_alpha, MUX_BODY);
    update_glyph(ui_ico_progress_brightness, "bar", "bright_0");

    current_brightness = config.settings.general.brightness;

    ui_bar_progress_brightness = mux_bar_new(ui_pnl_progress_brightness);
    mux_bar_set(ui_bar_progress_brightness, brightness_to_percent(config.settings.general.brightness));
    mux_bar_set_start(ui_bar_progress_brightness, 0);
    mux_bar_set_limits(ui_bar_progress_brightness, 0, 100);
    mux_set_width(ui_bar_progress_brightness, theme->bar.progress_width);
    mux_set_height(ui_bar_progress_brightness, theme->bar.progress_height);
    mux_set_anchor(ui_bar_progress_brightness, MUX_AT_CENTRE);
    mux_look_corner(ui_bar_progress_brightness, theme->bar.progress_radius, MUX_BODY);
    mux_look_back_colour(ui_bar_progress_brightness, mux_hex(theme->bar.progress_main_background), MUX_BODY);
    mux_look_back_alpha(ui_bar_progress_brightness, theme->bar.progress_main_background_alpha, MUX_BODY);
    mux_look_corner(ui_bar_progress_brightness, theme->bar.progress_radius, MUX_FILL);
    mux_look_back_colour(ui_bar_progress_brightness, mux_hex(theme->bar.progress_active_background), MUX_FILL);
    mux_look_back_alpha(ui_bar_progress_brightness, theme->bar.progress_active_background_alpha, MUX_FILL);

    ui_pnl_progress_volume = mux_box_new(ui_screen);
    mux_set_width(ui_pnl_progress_volume, theme->bar.panel_width);
    mux_set_height(ui_pnl_progress_volume, theme->bar.panel_height);
    mux_set_x(ui_pnl_progress_volume, 0);
    mux_set_y(ui_pnl_progress_volume, theme->bar.y_pos);
    mux_set_anchor(ui_pnl_progress_volume, MUX_AT_TOP);
    mux_set_flow(ui_pnl_progress_volume, MUX_FLOW_ACROSS);
    mux_set_pack(ui_pnl_progress_volume, MUX_PACK_EVENLY, MUX_PACK_CENTRE, MUX_PACK_CENTRE);
    mux_hide(ui_pnl_progress_volume);
    mux_clear_trait(ui_pnl_progress_volume, MUX_SCROLLS);
    mux_look_corner(ui_pnl_progress_volume, theme->bar.panel_border_radius, MUX_BODY);
    mux_look_back_colour(ui_pnl_progress_volume, mux_hex(theme->bar.panel_background), MUX_BODY);
    mux_look_back_alpha(ui_pnl_progress_volume, theme->bar.panel_background_alpha, MUX_BODY);
    mux_look_border_colour(ui_pnl_progress_volume, mux_hex(theme->bar.panel_border), MUX_BODY);
    mux_look_border_alpha(ui_pnl_progress_volume, theme->bar.panel_border_alpha, MUX_BODY);
    mux_look_border_width(ui_pnl_progress_volume, 2, MUX_BODY);
    mux_look_border_edges(ui_pnl_progress_volume, MUX_EDGE_ALL, MUX_BODY);

    ui_ico_progress_volume = mux_image_new(ui_pnl_progress_volume);
    mux_set_anchor(ui_ico_progress_volume, MUX_AT_CENTRE);
    mux_look_image_tint(ui_ico_progress_volume, mux_hex(theme->bar.icon), MUX_BODY);
    mux_look_image_tint_alpha(ui_ico_progress_volume, theme->bar.icon_alpha, MUX_BODY);
    update_glyph(ui_ico_progress_volume, "bar", "volume_0");

    current_volume = audio_sink_volume_load(audio_sink_active_index(), config.settings.general.volume);
    audio_sink_volume_seed(audio_sink_active_index(), current_volume);

    ui_bar_progress_volume = mux_bar_new(ui_pnl_progress_volume);
    mux_bar_set(ui_bar_progress_volume, volume_to_percent(current_volume));
    mux_bar_set_start(ui_bar_progress_volume, 0);
    mux_bar_set_limits(ui_bar_progress_volume, 0, 100);
    mux_set_width(ui_bar_progress_volume, theme->bar.progress_width);
    mux_set_height(ui_bar_progress_volume, theme->bar.progress_height);
    mux_set_anchor(ui_bar_progress_volume, MUX_AT_CENTRE);
    mux_look_corner(ui_bar_progress_volume, theme->bar.progress_radius, MUX_BODY);
    mux_look_back_colour(ui_bar_progress_volume, mux_hex(theme->bar.progress_main_background), MUX_BODY);
    mux_look_back_alpha(ui_bar_progress_volume, theme->bar.progress_main_background_alpha, MUX_BODY);
    mux_look_corner(ui_bar_progress_volume, theme->bar.progress_radius, MUX_FILL);
    mux_look_back_colour(ui_bar_progress_volume, mux_hex(theme->bar.progress_active_background), MUX_FILL);
    mux_look_back_alpha(ui_bar_progress_volume, theme->bar.progress_active_background_alpha, MUX_FILL);

    ui_pnl_progress = mux_box_new(ui_screen);
    mux_set_width(ui_pnl_progress, device->mux.width);
    mux_set_height(ui_pnl_progress, device->mux.height);
    mux_set_flow(ui_pnl_progress, MUX_FLOW_DOWN);
    mux_set_pack(ui_pnl_progress, MUX_PACK_CENTRE, MUX_PACK_CENTRE, MUX_PACK_CENTRE);
    mux_look_row_gap(ui_pnl_progress, 10, MUX_BODY);
    mux_look_back_colour(ui_pnl_progress, mux_hex(0x000000), MUX_BODY);
    mux_look_back_alpha(ui_pnl_progress, 230, MUX_BODY);
    mux_hide(ui_pnl_progress);

    ui_bar_progress = mux_bar_new(ui_pnl_progress);
    mux_set_size(ui_bar_progress, 400, 40);
    mux_look_corner(ui_bar_progress, theme->bar.progress_radius, MUX_BODY);
    mux_look_back_colour(ui_bar_progress, mux_hex(theme->bar.progress_main_background), MUX_BODY);
    mux_look_back_alpha(ui_bar_progress, theme->bar.progress_main_background_alpha, MUX_BODY);
    mux_look_corner(ui_bar_progress, 0, MUX_FILL);
    mux_look_back_colour(ui_bar_progress, mux_hex(theme->bar.progress_active_background), MUX_FILL);
    mux_look_back_alpha(ui_bar_progress, theme->bar.progress_active_background_alpha, MUX_FILL);
    mux_bar_set(ui_bar_progress, 0);

    ui_lbl_progress = mux_text_new(ui_pnl_progress);
    mux_text_set(ui_lbl_progress, "");
    mux_set_width(ui_lbl_progress, MUX_HUG);
    mux_set_height(ui_lbl_progress, MUX_HUG);
    mux_look_text_colour(ui_lbl_progress, mux_hex(theme->message.text), MUX_BODY);
    mux_look_text_alpha(ui_lbl_progress, theme->message.text_alpha, MUX_BODY);

    empty_state_init((struct theme_config *) theme, (struct mux_device *) device, ui_screen);
    mux_show_screen(ui_screen_container);

    if (config.visual.blackfade && !fade_in_done) {
        gen_black(MUX_ALPHA_FULL);
        display_set_fade_alpha(255);
    }
}

int ui_common_check(const int mode) {
    if ((config.boot.device_mode && mode == 0) || config.boot.factory_reset) return 0;

    progress_onscreen = 1;
    return 1;
}

void apply_counter_shadow(mux_item_t *counter, const struct theme_config *theme) {
    if (!theme->counter.shadow_override) return;

    const mux_colour_t colour = mux_hex(theme->counter.shadow_colour);
    const mux_alpha_t alpha = (mux_alpha_t) theme->list_focus.shadow_alpha;
    const int8_t x = (int8_t) theme->list_focus.shadow_x_offset;
    const int8_t y = (int8_t) theme->list_focus.shadow_y_offset;
    mux_shadow_zone_add(counter, colour, alpha, x, y, colour, alpha, x, y);
}

void init_ui_item_counter(const struct theme_config *theme) {
    ui_lbl_counter_explore = mux_text_new(ui_screen);
    mux_text_set(ui_lbl_counter_explore, "");

    mux_set_width(ui_lbl_counter_explore, MUX_HUG);
    mux_set_height(ui_lbl_counter_explore, MUX_HUG);
    mux_set_anchor(ui_lbl_counter_explore, MUX_AT_CENTRE);

    mux_text_set(ui_lbl_counter_explore, "");
    mux_hide(ui_lbl_counter_explore);
    mux_clear_trait(ui_lbl_counter_explore, MUX_SCROLLS);

    mux_look_text_colour(ui_lbl_counter_explore, mux_hex(theme->counter.text), MUX_BODY);
    mux_look_text_alpha(ui_lbl_counter_explore, theme->counter.text_alpha, MUX_BODY);
    mux_look_text_side(ui_lbl_counter_explore, MUX_TEXT_CENTRE, MUX_BODY);

    mux_look_back_colour(ui_lbl_counter_explore, mux_hex(theme->counter.background), MUX_BODY);
    mux_look_back_alpha(ui_lbl_counter_explore, theme->counter.background_alpha, MUX_BODY);

    mux_look_border_colour(ui_lbl_counter_explore, mux_hex(theme->counter.border_colour), MUX_BODY);
    mux_look_border_alpha(ui_lbl_counter_explore, theme->counter.border_alpha, MUX_BODY);
    mux_look_border_width(ui_lbl_counter_explore, theme->counter.border_width, MUX_BODY);

    mux_look_padding_left(ui_lbl_counter_explore, theme->counter.padding_around, MUX_BODY);
    mux_look_padding_right(ui_lbl_counter_explore, theme->counter.padding_around, MUX_BODY);
    mux_look_padding_top(ui_lbl_counter_explore, theme->counter.padding_around, MUX_BODY);
    mux_look_padding_bottom(ui_lbl_counter_explore, theme->counter.padding_around, MUX_BODY);

    mux_look_corner(ui_lbl_counter_explore, theme->counter.radius, MUX_BODY);
    mux_set_y(ui_lbl_counter_explore, theme->counter.padding_top);
    apply_counter_shadow(ui_lbl_counter_explore, theme);

    switch (theme->counter.alignment) {
        case 1:
            mux_set_anchor(ui_lbl_counter_explore, MUX_AT_TOP);
            break;
        case 2:
            mux_set_anchor(ui_lbl_counter_explore, MUX_AT_TOP_RIGHT);
            mux_set_x(ui_lbl_counter_explore, -theme->counter.padding_side);
            break;
        default:
            mux_set_anchor(ui_lbl_counter_explore, MUX_AT_TOP_LEFT);
            mux_set_x(ui_lbl_counter_explore, theme->counter.padding_side);
            break;
    }
}

static int blank_check(void) {
    if (file_exist(MUX_BLANK)) {
        is_blank = 1;

        mux_look_back_alpha(ui_blank, MUX_ALPHA_FULL, MUX_BODY);
        mux_to_front(ui_blank);
    } else {
        is_blank = 0;

        mux_look_back_alpha(ui_blank, MUX_ALPHA_NONE, MUX_BODY);
        mux_to_back(ui_blank);
    }

    return is_blank;
}

#define PROGRESS_FADE_TIME 200

static void progress_fade_exec_cb(void *var, const int32_t value) {
    mux_look_alpha(var, (mux_alpha_t) value, MUX_BODY);
}

static void progress_fade_ready_cb(mux_motion_t *a) {
    mux_item_t *item = a->target;
    mux_hide(item);
    mux_look_alpha(item, MUX_ALPHA_FULL, MUX_BODY);
}

void ui_common_progress_fade_out(mux_item_t *item) {
    if (!item || !mux_exists(item)) return;
    if (mux_is_hidden(item)) return;
    if (mux_motion_find(item, progress_fade_exec_cb)) return;

    mux_motion_start(&(mux_motion_t) {.target = item,
                                      .apply = progress_fade_exec_cb,
                                      .from = MUX_ALPHA_FULL,
                                      .to = MUX_ALPHA_NONE,
                                      .time = PROGRESS_FADE_TIME,
                                      .done = progress_fade_ready_cb});
}

static int content_player(void) {
    return strcmp(mux_module, "muxretro") == 0 || strcmp(mux_module, "muxmedia") == 0
           || strcmp(mux_module, "muxreader") == 0;
}

static void progress_show(mux_item_t *show, mux_item_t *hide) {
    mux_hide(hide);
    mux_motion_stop(show, progress_fade_exec_cb);
    mux_look_alpha(show, MUX_ALPHA_FULL, MUX_BODY);
    mux_show(show);
    mux_to_front(show);
}

static void show_brightness_progress(void) {
    if (!ui_common_check(0) || !progress_onscreen) return;
    if (!capable(cap_level_bar) && content_player()) return;

    progress_show(ui_pnl_progress_brightness, ui_pnl_progress_volume);
}

static void show_volume_progress(void) {
    if (!ui_common_check(0) || !progress_onscreen) return;
    if (!capable(cap_level_bar) && content_player()) return;

    progress_show(ui_pnl_progress_volume, ui_pnl_progress_brightness);
}

static const char *progress_glyph(const char *prefix, const int percent) {
    static char glyph[32];

    int level = 0;
    if (percent > 70) {
        level = 3;
    } else if (percent > 35) {
        level = 2;
    } else if (percent > 0) {
        level = 1;
    }

    snprintf(glyph, sizeof(glyph), "%s_%d", prefix, level);
    return glyph;
}

void ui_common_handle_bright_up(void) {
    show_brightness_progress();
}

void ui_common_handle_bright_down(void) {
    show_brightness_progress();
}

void ui_common_handle_volume_up(void) {
    show_volume_progress();
}

void ui_common_handle_volume_down(void) {
    show_volume_progress();
}

static int woke_recently(void) {
    return access(RUN_PATH "recent_wake", F_OK) == 0;
}

int ui_common_progress_tick(void) {
    int need_update = 0;

    static unsigned brightness_changes_seen = 1;
    if (brightness_config_changes != brightness_changes_seen) {
        brightness_changes_seen = brightness_config_changes;

        const int saved_brightness = read_line_int_from(CONF_CONFIG_PATH "settings/general/brightness", 1);
        if (saved_brightness >= 0 && saved_brightness <= device.screen.bright) {
            const int value_changed = saved_brightness != current_brightness;
            current_brightness = saved_brightness;
            if (value_changed) {
                brightness_changed = 1;
                if (!woke_recently()) show_brightness_progress();
            }
        }
    }

    static unsigned volume_changes_seen = 1;
    if (volume_config_changes != volume_changes_seen) {
        volume_changes_seen = volume_config_changes;

        const int saved_volume = read_line_int_from(CONF_CONFIG_PATH "settings/general/volume", 1);
        if (saved_volume >= 0 && saved_volume <= device.audio.max) {
            const int value_changed = saved_volume != current_volume;
            current_volume = saved_volume;
            if (value_changed) {
                volume_changed = 1;
                if (!woke_recently()) show_volume_progress();
            }
        }
    }

    if (brightness_changed || last_brightness != current_brightness) {
        const int percent = brightness_to_percent(current_brightness);
        mux_bar_set(ui_bar_progress_brightness, percent);
        update_glyph(ui_ico_progress_brightness, "bar", progress_glyph("bright", percent));

        last_brightness = current_brightness;
        brightness_changed = 0;

        config.settings.general.brightness = current_brightness;

        if (initial_brightness_pending) {
            initial_brightness_pending = 0;

            if (strcmp(mux_module, "muxcharge") != 0 && strcmp(mux_module, "muxretro") != 0) {
                char bright_value[8];
                snprintf(bright_value, sizeof(bright_value), "%d", current_brightness);

                const char *bright_args[] = {DEV_SCRIPT "bright.sh", bright_value, NULL};
                run_exec(bright_args, A_SIZE(bright_args), 0, 0, NULL, NULL);
            }
        }

        blank_check();
        need_update = 1;
    }

    if (volume_changed || last_volume != current_volume) {
        const int percent = volume_to_percent(current_volume);
        mux_bar_set(ui_bar_progress_volume, percent);
        update_glyph(ui_ico_progress_volume, "bar", progress_glyph("volume", percent));

        last_volume = current_volume;
        volume_changed = 0;

        config.settings.general.volume = current_volume;
        need_update = 1;
    }

    return need_update;
}

void ui_common_handle_idle(void) {
    if (strcmp(mux_module, "mucredits") == 0 || strcmp(mux_module, "muxcharge") == 0) {
        mux_run_timers();
        return;
    }

    inotify_check(ino_proc);
    battery_task();
    ui_common_progress_tick();

    if (hdmi_refresh_exists) {
        remove(HDMI_REFRESH);
        hdmi_refresh_exists = 0;

        mux_repaint(ui_pnl_header);
        mux_repaint(ui_pnl_content);
        mux_repaint(ui_pnl_footer);
        mux_repaint(ui_screen);

        refresh_screen(ui_screen, 1);
    }

    if (theme_live_exists) {
        char *target = read_line_char_from(THEME_LIVE, 1);
        snprintf(theme_live_target, sizeof(theme_live_target), "%s", target ? target : "");
        free(target);

        remove(THEME_LIVE);
        theme_live_exists = 0;
        theme_live_reload = 1;
        mux_input_stop();
    }

    if (theme_request_exists && !theme_request_pending) {
        theme_request_pending = 1;
        mux_input_stop();
    }

    if (!blank_exists && mux_get_look_back_alpha(ui_blank, MUX_BODY) > MUX_ALPHA_NONE) blank_check();

    anim_process();

    const uint32_t wait = mux_run_timers();
    const uint32_t quiet = progress_onscreen >= 0 ? IDLE_MS : LOOP_QUIET_MS;
    mux_input_set_wait(wait < quiet ? wait : quiet);
}

mux_item_t *create_header_glyph(mux_item_t *parent, const struct theme_config *theme) {
    mux_item_t *ui_glyph = mux_image_new(parent);

    mux_set_width(ui_glyph, MUX_HUG);
    mux_set_height(ui_glyph, MUX_HUG);

    mux_set_anchor(ui_glyph, MUX_AT_CENTRE);

    mux_look_padding_left(ui_glyph, 6, MUX_BODY);
    mux_look_padding_right(ui_glyph, 0, MUX_BODY);
    mux_look_padding_top(ui_glyph, theme->font.header_icon_pad_top * 2, MUX_BODY);
    mux_look_padding_bottom(ui_glyph, theme->font.header_icon_pad_bottom * 2, MUX_BODY);

    return ui_glyph;
}

void apply_content_alignment(const struct theme_config *theme, mux_item_t *panel) {
    int left = theme->misc.content.padding_left;
    int right = 0;
    mux_pack_t align = MUX_PACK_START;

    if (theme->misc.content.alignment == 1) {
        left = theme->misc.content.padding_left * 2;
        align = MUX_PACK_CENTRE;
    } else if (theme->misc.content.alignment == 2) {
        left = 0;
        right = -theme->misc.content.padding_left;
        align = MUX_PACK_END;
    }

    mux_set_pack(panel, MUX_PACK_START, align, align);
    mux_look_padding_left(panel, (mux_px_t) left, MUX_BODY);
    mux_look_padding_right(panel, (mux_px_t) right, MUX_BODY);
}

int load_glyph_icon(
    const char *mux_dim, const char *glyph_folder, const char *glyph_name, char *image_path, size_t image_size
) {
    if (!glyph_folder || !glyph_name || !image_path || image_size == 0) return 0;

    char cache_key[MAX_BUFFER_SIZE];
    snprintf(cache_key, sizeof(cache_key), "icon:%s%s/%s", mux_dim, glyph_folder, glyph_name);

    int found = asset_cache_get(cache_key, image_path, image_size);
    if (found >= 0) return found;

    const char *const bases[] = {theme_base, INTERNAL_THEME};
    const char *const extensions[] = {"svg", "png"};
    const char *const dimensions[] = {mux_dim, ""};

    found = 0;
    for (size_t i = 0; i < 8 && !found; i++) {
        snprintf(
            image_path, image_size, "%s/%sglyph/%s/%s.%s", bases[i >> 2], dimensions[i & 1], glyph_folder, glyph_name,
            extensions[i >> 1 & 1]
        );
        LOG_DEBUG(mux_module, "Glyph path check: %s", image_path);
        found = file_exist_nocase(image_path, image_path, image_size);
    }

    LOG_DEBUG(mux_module, "Glyph %s: %s/%s", found ? "found" : "not found", glyph_folder, glyph_name);
    if (!found) image_path[0] = '\0';
    asset_cache_put(cache_key, image_path, found);
    return found;
}

int generate_image_embed(
    const char *dimension, const char *glyph_folder, const char *glyph_name, char *image_path, const size_t path_size,
    char *image_embed, const size_t embed_size
) {
    if (!load_glyph_icon(dimension, glyph_folder, glyph_name, image_path, path_size)) return 0;

    const int written = snprintf(image_embed, embed_size, "%s", image_path);
    if (written < 0 || (size_t) written >= embed_size) {
        image_embed[0] = '\0';
        return 0;
    }

    return 1;
}

void update_glyph(mux_item_t *ui_img, const char *glyph_folder, const char *glyph_name) {
    char image_path[MAX_BUFFER_SIZE];
    char image_embed[MAX_BUFFER_SIZE];

    if (generate_image_embed(
            mux_dim, glyph_folder, glyph_name, image_path, sizeof(image_path), image_embed, sizeof(image_embed)
        )) {
        mux_image_set(ui_img, image_embed);
    }
}

static int update_status_glyph(
    mux_item_t *ui_img, const struct theme_config *theme, const char *glyph_folder, const char *glyph_name
) {
    char image_path[MAX_BUFFER_SIZE];
    char image_embed[MAX_BUFFER_SIZE];

    if (generate_image_embed(
            mux_dim, glyph_folder, glyph_name, image_path, sizeof(image_path), image_embed, sizeof(image_embed)
        )) {
        int header_target = resolve_glyph_size(
            config.settings.themeopt.glyph_size_header, theme->glyph.header, theme->mux.item.height * 3 / 4
        );

        append_glyph_size_hint(image_embed, sizeof(image_embed), header_target);
        mux_image_set(ui_img, image_embed);
        apply_glyph_scale(ui_img, image_embed, header_target, header_target);
        return 1;
    }

    return 0;
}

static int header_extra_glyph(
    mux_item_t *ui_img, const struct theme_config *theme, const char *glyph_folder, const char *glyph_name
) {
    char image_path[MAX_BUFFER_SIZE];

    if (!glyph_name || !*glyph_name
        || !load_glyph_icon(mux_dim, glyph_folder, glyph_name, image_path, sizeof(image_path))) {
        mux_hide(ui_img);
        return 0;
    }

    // These belong to the clock rather than the status glyphs, so they take the clock's colour
    mux_look_image_tint(ui_img, mux_hex(theme->datetime.text), MUX_BODY);
    mux_look_image_tint_alpha(ui_img, theme->datetime.alpha, MUX_BODY);

    update_status_glyph(ui_img, theme, glyph_folder, glyph_name);
    mux_show(ui_img);

    return 1;
}

void update_header_extras(const struct theme_config *theme, const char *tag, const char *order) {
    if (!ui_sta_tag || !ui_sta_order || !ui_lbl_datetime) return;

    const int has_tag = header_extra_glyph(ui_sta_tag, theme, "muxtag", config.visual.tag_order ? tag : NULL);
    const int has_order = header_extra_glyph(ui_sta_order, theme, "muxorder", config.visual.sort_order ? order : NULL);

    mux_px_t used = 0;

    // They share the far left with the clock, so walk it across by however much they take up
    if (has_tag || has_order) {
        mux_layout_now(ui_pnl_header);

        if (has_tag) used += mux_get_width(ui_sta_tag);
        if (has_order) used += mux_get_width(ui_sta_order);
        if (has_tag && has_order) used += 6;

        used += 6;
    }

    mux_look_padding_left(ui_lbl_datetime, theme->datetime.padding_left + used, MUX_BODY);
}

void update_battery_capacity(mux_item_t *ui_sta_capacity, const struct theme_config *theme) {
    const char *battery_glyph_name = battery_get_capacity_glyph();

    if (str_startswith(battery_glyph_name, "capacity_charging_")) {
        mux_look_image_tint(ui_sta_capacity, mux_hex(theme->status.battery.active), MUX_BODY);
        mux_look_image_tint_alpha(ui_sta_capacity, theme->status.battery.active_alpha, MUX_BODY);
    } else if (battery_is_low()) {
        mux_look_image_tint(ui_sta_capacity, mux_hex(theme->status.battery.low), MUX_BODY);
        mux_look_image_tint_alpha(ui_sta_capacity, theme->status.battery.low_alpha, MUX_BODY);
    } else {
        mux_look_image_tint(ui_sta_capacity, mux_hex(theme->status.battery.normal), MUX_BODY);
        mux_look_image_tint_alpha(ui_sta_capacity, theme->status.battery.normal_alpha, MUX_BODY);
    }

    update_status_glyph(ui_sta_capacity, theme, "header", battery_glyph_name);
}

void update_battery_percent_label(mux_item_t *ui_label, const struct theme_config *theme) {
    if (!ui_label || !mux_exists(ui_label)) return;

    const int percent = battery_get_capacity();
    char buf[8];
    snprintf(buf, sizeof(buf), "%d%%", percent);
    mux_text_set(ui_label, buf);

    if (battery_is_charging()) {
        mux_look_text_colour(ui_label, mux_hex(theme->status.battery.active), MUX_BODY);
    } else if (battery_is_low()) {
        mux_look_text_colour(ui_label, mux_hex(theme->status.battery.low), MUX_BODY);
    } else {
        mux_look_text_colour(ui_label, mux_hex(theme->status.battery.normal), MUX_BODY);
    }
}

void update_bluetooth_status(mux_item_t *ui_sta_bluetooth, const struct theme_config *theme) {
    struct {
        mux_colour_t colour;
        mux_alpha_t alpha;
        const char *status;
    } status_style;

    if (device.board.has_bluetooth && is_bluetooth_connected()) {
        status_style.colour = mux_hex(theme->status.bluetooth.active);
        status_style.alpha = theme->status.bluetooth.active_alpha;
        status_style.status = "active";
    } else {
        status_style.colour = mux_hex(theme->status.bluetooth.normal);
        status_style.alpha = theme->status.bluetooth.normal_alpha;
        status_style.status = "normal";
    }

    mux_look_image_tint(ui_sta_bluetooth, status_style.colour, MUX_BODY);
    mux_look_image_tint_alpha(ui_sta_bluetooth, status_style.alpha, MUX_BODY);

    const char *bluetooth_status_filename = status_style.status[0] == 'a' ? "bluetooth_active" : "bluetooth_normal";

    update_status_glyph(ui_sta_bluetooth, theme, "header", bluetooth_status_filename);
}

void update_network_status(mux_item_t *ui_sta_network, const struct theme_config *theme, const int force_glyph) {
    struct {
        mux_colour_t colour;
        mux_alpha_t alpha;
        const char *status;
    } status_style;

    network_snapshot snapshot;
    get_network_snapshot(&snapshot, network_snapshot_signal);
    const int connected = force_glyph == 1 || (force_glyph == 0 && device.board.has_network && snapshot.connected);
    const int signal = connected && force_glyph == 0 ? snapshot.signal_percent : -1;

    if (connected) {
        status_style.colour = mux_hex(theme->status.network.active);
        status_style.alpha = theme->status.network.active_alpha;
        status_style.status = "active";
    } else {
        status_style.colour = mux_hex(theme->status.network.normal);
        status_style.alpha =
            theme->status.network.normal_alpha < MUX_ALPHA(60) ? MUX_ALPHA(60) : theme->status.network.normal_alpha;
        status_style.status = "normal";
    }

    int signal_band = -1;
    if (signal >= 0) {
        if (signal < 20)
            signal_band = 0;
        else if (signal < 45)
            signal_band = 25;
        else if (signal < 70)
            signal_band = 50;
        else if (signal < 90)
            signal_band = 75;
        else
            signal_band = 100;

        const int level = signal_band / 25;
        status_style.alpha = (mux_alpha_t) ((int) status_style.alpha * (45 + level * 55 / 4) / 100);
    }

    mux_look_image_tint(ui_sta_network, status_style.colour, MUX_BODY);
    mux_look_image_tint_alpha(ui_sta_network, status_style.alpha, MUX_BODY);

    const char *network_status_filename = connected ? "network_active" : "network_normal";

    if (connected && signal_band >= 0) {
        char strength_filename[32];
        snprintf(strength_filename, sizeof(strength_filename), "network_active_%d", signal_band);
        if (update_status_glyph(ui_sta_network, theme, "header", strength_filename)) return;
    }

    update_status_glyph(ui_sta_network, theme, "header", network_status_filename);
}

static void hide_message(mux_timer_t *msg_timer) {
    mux_item_t *target_item = msg_timer->data;
    mux_look_alpha(target_item, MUX_ALPHA_NONE, MUX_BODY);

    if (target_item == ui_pnl_message && toast_timer == msg_timer) {
        toast_timer = NULL;
    } else if (counter_timer == msg_timer) {
        counter_timer = NULL;
    }
}

static void
show_message(mux_item_t *panel, mux_item_t *label, const char *msg, const uint32_t delay, mux_timer_t **msg_timer) {
    rich_text_label_set(label, msg);

    mux_show(panel);
    mux_look_alpha(panel, MUX_ALPHA_FULL, MUX_BODY);

    if (*msg_timer != NULL) {
        mux_timer_stop(*msg_timer);
        *msg_timer = NULL;
    }

    if (delay > 0) {
        *msg_timer = mux_timer_new(delay, hide_message, panel);
        mux_timer_set_times(*msg_timer, 1);
    }
}

void toast_present(const char *msg, const uint32_t delay, const uint32_t border) {
    mux_look_border_colour(ui_pnl_message, mux_hex(border), MUX_BODY);

    show_message(ui_pnl_message, ui_lbl_message, msg, delay, &toast_timer);

    if (delay == tst_wait_f) {
        mux_to_front(ui_pnl_message);
        refresh_screen(ui_screen, 1);
        usleep(256);
    }
}

static uint32_t reading_time(const char *msg, const uint32_t least) {
    uint32_t letters = 0;
    for (const char *c = msg; *c; c++)
        if ((*c & 0xC0) != 0x80) letters++;

    uint32_t time = 600 + letters * 45;
    if (time > 4000) time = 4000;

    return time > least ? time : least;
}

void toast_message(const char *msg, const uint32_t delay) {
    if (!capable(cap_notification) && content_player()) return;

    if (delay == tst_wait_f) {
        notify_reset();
        toast_present(msg, delay, theme.message.border);

        return;
    }

    if (msg) notify_send_for(notify_info, msg, reading_time(msg, delay));
}

void counter_message(mux_item_t *ui_lbl_counter, const char *msg, const uint32_t delay) {
    show_message(ui_lbl_counter, ui_lbl_counter, msg, delay, &counter_timer);
}

void adjust_panel_priority(mux_item_t *panels[]) {
    for (size_t i = 0; panels[i] != NULL; i++) {
        mux_to_front(panels[i]);
    }
}

int adjust_wallpaper_element(mux_focus_list_t *ui_group, const int starter_image, const int wall_type) {
    LOG_DEBUG(
        mux_module, "Wallpaper for '%s': factory_reset=%d video=%d base=%s dim=%s",
        (const char *) mux_get_data(ui_screen), config.boot.factory_reset, config.visual.video_wallpaper, theme_base,
        mux_dim
    );

    if (config.boot.factory_reset) {
        int video_played = 0;
        if (config.visual.video_wallpaper) {
            const char *program = mux_get_data(ui_screen);
            const char *programs[] = {program, program && strcmp(program, "muxinstall") == 0 ? "muxlaunch" : NULL};
            char mp4_path[MAX_BUFFER_SIZE];
            const char *ad_dims[] = {mux_dim, ""};
            for (size_t i = 0; i < 2 * A_SIZE(programs) && !video_played; i++) {
                if (!programs[i / 2]) continue;
                const int w = snprintf(
                    mp4_path, sizeof(mp4_path), "%s/%simage/wall/%s.mp4", theme_base, ad_dims[i % 2], programs[i / 2]
                );
                const int exists =
                    w > 0 && (size_t) w < sizeof(mp4_path) && file_exist_nocase(mp4_path, mp4_path, sizeof(mp4_path));
                LOG_DEBUG(mux_module, "Wallpaper video check: %s (%s)", mp4_path, exists ? "yes" : "no");
                if (exists) {
                    video_wallpaper_play_still(mp4_path, config.visual.video_wallpaper == 2);
                    mux_image_set(ui_img_wall, &ui_img_blank);
                    mux_look_back_alpha(ui_screen_container, MUX_ALPHA_NONE, MUX_BODY);
                    set_video_wallpaper_background(video_wallpaper_active());
                    video_played = 1;
                }
            }
        }
        if (!video_played) {
            char init_wall[MAX_BUFFER_SIZE];
            snprintf(init_wall, sizeof(init_wall), "%s/%simage/wall/default.png", theme_base, mux_dim);
            mux_image_info_t wall_hdr;
            if (mux_image_probe(init_wall, &wall_hdr)) {
                mux_image_set(ui_img_wall, init_wall);
            } else {
                mux_image_set(ui_img_wall, &ui_img_blank);
            }
        }
    } else {
        load_wallpaper(ui_screen, ui_group, ui_img_wall, wall_type);
    }

    static char static_image[MAX_BUFFER_SIZE];
    snprintf(static_image, sizeof(static_image), "%s", load_static_image(ui_screen, ui_group, wall_type));

    if (*static_image) {
        LOG_INFO(mux_module, "Loading Static Image: %s", static_image);

        switch (theme.misc.static_alignment) {
            case 0: // Bottom + Front
                mux_set_x(ui_pnl_box, 0);
                mux_set_y(ui_pnl_box, 0);
                mux_set_width(ui_pnl_box, device.mux.width);
                mux_set_height(ui_pnl_box, device.mux.height);
                mux_set_anchor(ui_img_box, MUX_AT_BOTTOM_RIGHT);
                mux_to_front(ui_pnl_box);
                break;
            case 1: // Middle + Front
                mux_set_x(ui_pnl_box, 0);
                mux_set_y(ui_pnl_box, 0);
                mux_set_width(ui_pnl_box, device.mux.width);
                mux_set_height(ui_pnl_box, device.mux.height);
                mux_set_anchor(ui_img_box, MUX_AT_RIGHT);
                mux_to_front(ui_pnl_box);
                break;
            case 2: // Top + Front
                mux_set_x(ui_pnl_box, 0);
                mux_set_y(ui_pnl_box, 0);
                mux_set_width(ui_pnl_box, device.mux.width);
                mux_set_height(ui_pnl_box, device.mux.height);
                mux_set_anchor(ui_img_box, MUX_AT_TOP_RIGHT);
                mux_to_front(ui_pnl_box);
                break;
            case 3: // Fullscreen + Behind
                mux_set_x(ui_pnl_box, 0);
                mux_set_y(ui_pnl_box, 0);
                mux_set_width(ui_pnl_box, device.mux.width);
                mux_set_height(ui_pnl_box, device.mux.height);
                mux_set_anchor(ui_img_box, MUX_AT_CENTRE);
                mux_to_back(ui_pnl_box);
                mux_to_back(ui_pnl_wall);
                break;
            case 4: // Fullscreen + Front
                mux_set_x(ui_pnl_box, 0);
                mux_set_y(ui_pnl_box, 0);
                mux_set_width(ui_pnl_box, device.mux.width);
                mux_set_height(ui_pnl_box, device.mux.height);
                mux_set_anchor(ui_img_box, MUX_AT_CENTRE);
                mux_to_front(ui_pnl_box);
                break;
            default:
                break;
        }

        const size_t slen = strlen(static_image);
        if (slen > 4 && strcmp(static_image + slen - 4, ".svg") == 0) {
            char svg_path[MAX_BUFFER_SIZE];
            snprintf(
                svg_path, sizeof(svg_path), "%s?%dx%d", static_image, mux_get_width(ui_img_box),
                mux_get_height(ui_img_box)
            );

            mux_image_set(ui_img_box, svg_path);
        } else {
            mux_image_set(ui_img_box, static_image);
        }
        return 1;
    }

    if (!starter_image) {
        mux_image_set(ui_img_box, &ui_img_blank);
        return 0;
    }

    return 1;
}

static int calc_grid_row_count(const struct theme_config *theme, const int item_count) {
    if (theme->grid.column_count <= 0) return 1;

    if (is_carousel_grid_mode()) return theme->grid.row_count > 0 ? theme->grid.row_count : 1;
    return (item_count + theme->grid.column_count - 1) / theme->grid.column_count;
}

void create_grid_panel(const struct theme_config *theme, const int item_count) {
    const int column_count = theme->grid.column_count > 0 ? theme->grid.column_count : 1;
    const int row_count = calc_grid_row_count(theme, item_count);

    if (grid_col_alloc < column_count + 1) {
        mux_px_t *grid_alloc = realloc(grid_column_sizes, (column_count + 1) * sizeof(mux_px_t));
        if (!grid_alloc) {
            LOG_ERROR(mux_module, "Grid column allocation failed");
            return;
        }

        grid_column_sizes = grid_alloc;
        grid_col_alloc = column_count + 1;
    }

    if (grid_row_alloc < row_count + 1) {
        mux_px_t *grid_alloc = realloc(grid_row_sizes, (row_count + 1) * sizeof(mux_px_t));
        if (!grid_alloc) {
            LOG_ERROR(mux_module, "Grid row allocation failed");
            return;
        }

        grid_row_sizes = grid_alloc;
        grid_row_alloc = row_count + 1;
    }

    for (int i = 0; i < column_count; i++)
        grid_column_sizes[i] = theme->grid.column_width == 0 ? MUX_GRID_HUG : theme->grid.column_width;
    grid_column_sizes[column_count] = MUX_GRID_END;

    for (int i = 0; i < row_count; i++)
        grid_row_sizes[i] = theme->grid.row_height == 0 ? MUX_GRID_HUG : theme->grid.row_height;
    grid_row_sizes[row_count] = MUX_GRID_END;

    mux_look_grid_columns(ui_pnl_grid, grid_column_sizes, MUX_BODY);
    mux_look_grid_rows(ui_pnl_grid, grid_row_sizes, MUX_BODY);

    if (theme->grid.column_width == 0 && theme->grid.row_height == 0) {
        LOG_INFO(mux_module, "Setting Grid Size to: content");

        mux_set_width(ui_pnl_grid, MUX_HUG);
        mux_set_height(ui_pnl_grid, MUX_HUG);
    } else {
        const int visible_rows = theme->grid.row_count > 0 ? theme->grid.row_count : row_count;
        int extra_rows = row_count - visible_rows;
        if (extra_rows < 0) extra_rows = 0;

        LOG_INFO(
            mux_module, "Setting Grid Size to: height (%d) width (%d)", theme->grid.row_height, theme->grid.column_width
        );

        mux_set_size(ui_pnl_grid, column_count * theme->grid.column_width, visible_rows * theme->grid.row_height);
        mux_look_padding_bottom(ui_pnl_grid, (extra_rows + 1) * theme->grid.row_height, MUX_BODY);
    }

    if (theme->grid.alignment == 0) {
        mux_set_x(ui_pnl_grid, theme->grid.location_x);
        mux_set_y(ui_pnl_grid, theme->grid.location_y);
    } else {
        mux_place(ui_pnl_grid, theme->grid.alignment, theme->grid.alignment_x_offset, theme->grid.alignment_y_offset);
    }

    mux_set_layout(ui_pnl_grid, MUX_AS_GRID);
    mux_look_back_colour(ui_pnl_grid, mux_hex(theme->grid.background), MUX_BODY);
    mux_look_back_alpha(ui_pnl_grid, theme->grid.background_alpha, MUX_BODY);
    mux_set_scroll_axis(ui_pnl_grid, MUX_VERTICAL);
    mux_set_scrollbar(ui_pnl_grid, MUX_SCROLLBAR_ON);
    mux_set_snap(ui_pnl_grid, MUX_SNAP_NONE);
    mux_look_row_gap(ui_pnl_grid, theme->grid.row_padding, MUX_BODY);
    mux_look_column_gap(ui_pnl_grid, theme->grid.column_padding, MUX_BODY);

    mux_set_trait(ui_pnl_grid, MUX_SPILLS);

    mux_show(ui_pnl_grid_current_item);
    mux_place(
        ui_pnl_grid_current_item, theme->grid.current_item_label.alignment, theme->grid.current_item_label.offset_x,
        theme->grid.current_item_label.offset_y
    );

    mux_set_width(
        ui_pnl_grid_current_item,
        theme->grid.current_item_label.width == 0 ? MUX_HUG : theme->grid.current_item_label.width
    );
    mux_set_height(
        ui_pnl_grid_current_item,
        theme->grid.current_item_label.height == 0 ? MUX_HUG : theme->grid.current_item_label.height
    );

    mux_look_corner(ui_pnl_grid_current_item, theme->grid.current_item_label.radius, MUX_BODY);
    mux_look_border_width(ui_pnl_grid_current_item, theme->grid.current_item_label.border_width, MUX_BODY);

    mux_look_back_colour(ui_pnl_grid_current_item, mux_hex(theme->grid.current_item_label.background), MUX_BODY);
    if (theme->grid.current_item_label.background_alpha > MUX_ALPHA_NONE
        && theme->grid.current_item_label.background_alpha < MUX_ALPHA_FULL
        && theme->grid.current_item_label.background_gradient_direction > 0) {
        mux_look_whole_alpha(
            ui_pnl_grid_current_item, (mux_alpha_t) theme->grid.current_item_label.background_alpha, MUX_BODY
        );
        mux_look_back_alpha(ui_pnl_grid_current_item, MUX_ALPHA_FULL, MUX_BODY);
    } else {
        mux_look_back_alpha(
            ui_pnl_grid_current_item, (mux_alpha_t) theme->grid.current_item_label.background_alpha, MUX_BODY
        );
    }
    mux_look_back_blend(
        ui_pnl_grid_current_item, mux_hex(theme->grid.current_item_label.background_gradient_colour), MUX_BODY
    );
    mux_look_back_blend_from(
        ui_pnl_grid_current_item, theme->grid.current_item_label.background_gradient_start, MUX_BODY
    );
    mux_look_back_blend_to(ui_pnl_grid_current_item, theme->grid.current_item_label.background_gradient_stop, MUX_BODY);
    mux_look_back_blend_way(
        ui_pnl_grid_current_item, theme->grid.current_item_label.background_gradient_direction, MUX_BODY
    );

    mux_look_shadow_blur(ui_pnl_grid_current_item, theme->grid.current_item_label.shadow_width, MUX_BODY);
    mux_look_shadow_colour(ui_pnl_grid_current_item, mux_hex(theme->grid.current_item_label.shadow), MUX_BODY);
    mux_look_shadow_x(ui_pnl_grid_current_item, theme->grid.current_item_label.shadow_x_offset, MUX_BODY);
    mux_look_shadow_y(ui_pnl_grid_current_item, theme->grid.current_item_label.shadow_y_offset, MUX_BODY);

    mux_look_border_colour(ui_pnl_grid_current_item, mux_hex(theme->grid.current_item_label.border), MUX_BODY);
    mux_look_border_alpha(ui_pnl_grid_current_item, theme->grid.current_item_label.border_alpha, MUX_BODY);

    mux_look_padding_left(ui_pnl_grid_current_item, theme->grid.current_item_label.text_padding_left, MUX_BODY);
    mux_look_padding_right(ui_pnl_grid_current_item, theme->grid.current_item_label.text_padding_right, MUX_BODY);
    mux_look_padding_top(ui_pnl_grid_current_item, theme->grid.current_item_label.text_padding_top, MUX_BODY);
    mux_look_padding_bottom(ui_pnl_grid_current_item, theme->grid.current_item_label.text_padding_bottom, MUX_BODY);

    const int fit_width = theme->grid.current_item_label.width == 0;
    const int fit_height = theme->grid.current_item_label.height == 0;

    mux_set_width(ui_lbl_grid_current_item, fit_width ? MUX_HUG : MUX_PERCENT(100));
    mux_set_height(ui_lbl_grid_current_item, MUX_HUG);

    if (!fit_height) {
        mux_place(ui_lbl_grid_current_item, MUX_AT_CENTRE, 0, -2);
    }

    if (fit_width) {
        const mux_px_t pad_hor =
            theme->grid.current_item_label.text_padding_left + theme->grid.current_item_label.text_padding_right;
        mux_look_max_width(ui_pnl_grid_current_item, mux_screen_width(), MUX_BODY);
        mux_look_max_width(ui_lbl_grid_current_item, mux_screen_width() - pad_hor, MUX_BODY);
    }

    const mux_text_fit_t long_mode =
        theme->grid.current_item_label.label_long_mode == MUX_FIT_WRAP || fit_height ? MUX_FIT_WRAP : MUX_FIT_DOTS;
    mux_text_set_fit(ui_lbl_grid_current_item, long_mode);
    if (!fit_width && theme->grid.current_item_label.label_long_mode == MUX_FIT_LOOP) {
        set_label_scroll_always(ui_lbl_grid_current_item);
    }

    if (content_layout_name_bar_highlight()) {
        const mux_colour_t shadow = mux_hex(theme->list_focus.shadow_colour);
        const mux_alpha_t alpha = (mux_alpha_t) theme->list_focus.shadow_alpha;
        const int8_t x = (int8_t) theme->list_focus.shadow_x_offset;
        const int8_t y = (int8_t) theme->list_focus.shadow_y_offset;
        mux_shadow_zone_add(ui_pnl_grid_current_item, shadow, alpha, x, y, shadow, alpha, x, y);
    } else {
        mux_shadow_zone_remove(ui_pnl_grid_current_item);
    }
    mux_look_text_side(ui_lbl_grid_current_item, theme->grid.current_item_label.text_alignment, MUX_BODY);
    mux_look_text_colour(ui_lbl_grid_current_item, mux_hex(theme->grid.current_item_label.text), MUX_BODY);
    mux_look_text_alpha(ui_lbl_grid_current_item, theme->grid.current_item_label.text_alpha, MUX_BODY);
    mux_look_line_gap(ui_lbl_grid_current_item, theme->grid.current_item_label.text_line_spacing, MUX_BODY);
}

void grid_item_focus_event_cb(mux_signal_t *e) {
    const mux_item_t *cell_pnl = e->item;
    const uint32_t child_cnt = mux_get_child_count(cell_pnl);

    // Panel has no children (maybe being deleted)
    if (child_cnt == 0) return;

    const int32_t last_index = (int32_t) (child_cnt - 1);
    mux_item_t *cell_image_focused = mux_get_child(cell_pnl, last_index);
    if (!cell_image_focused) return;

    const mux_signal_kind_t code = e->kind;
    if (code == MUX_ON_FOCUS) {
        mux_look_image_alpha(cell_image_focused, 255, MUX_BODY);
        mux_set_width(cell_image_focused, MUX_HUG);
        mux_set_height(cell_image_focused, MUX_HUG);
    } else if (code == MUX_ON_LEAVE) {
        mux_look_image_alpha(cell_image_focused, 0, MUX_BODY);
        mux_set_width(cell_image_focused, 0);
        mux_set_height(cell_image_focused, 0);
    }
}

static const mux_prop_t grid_focus_props[] = {
    MUX_PROP_BACK_COLOUR,
    MUX_PROP_BACK_ALPHA,
    MUX_PROP_BACK_BLEND,
    MUX_PROP_BORDER_COLOUR,
    MUX_PROP_BORDER_ALPHA,
    MUX_PROP_TEXT_COLOUR,
    MUX_PROP_TEXT_ALPHA,
    MUX_PROP_IMAGE_TINT,
    MUX_PROP_IMAGE_TINT_ALPHA,
    MUX_PROP_IMAGE_ALPHA,
    0
};
static mux_fade_t grid_focus_transition;

static void apply_grid_focus_transition(const struct theme_config *theme, mux_item_t *item) {
    if (!item || theme->grid.animation_time <= 0) return;

    grid_focus_transition =
        (mux_fade_t) {.props = grid_focus_props, .curve = mux_curve_out, .time = (uint32_t) theme->grid.animation_time};
    mux_look_fade(item, &grid_focus_transition, MUX_BODY);
    mux_look_fade(item, &grid_focus_transition, MUX_BODY | MUX_FOCUSED);
}

void create_grid_item(
    const struct theme_config *theme, mux_item_t *cell_pnl, mux_item_t *cell_label, mux_item_t *cell_image,
    const int16_t col, const int16_t row, const char *item_image_path, const char *item_image_focused_path,
    const char *item_text
) {
    if (!grid_cell_shadow_style_ready) {
        mux_sheet_clear(&grid_cell_shadow_style);
        grid_cell_shadow_style_ready = 1;
    } else {
        mux_sheet_clear(&grid_cell_shadow_style);
    }

    mux_sheet_shadow_blur(&grid_cell_shadow_style, theme->grid.cell.shadow_width);
    mux_sheet_shadow_colour(&grid_cell_shadow_style, mux_hex(theme->grid.cell.shadow));
    mux_sheet_shadow_x(&grid_cell_shadow_style, theme->grid.cell.shadow_x_offset);
    mux_sheet_shadow_y(&grid_cell_shadow_style, theme->grid.cell.shadow_y_offset);

    mux_set_width(cell_pnl, theme->grid.cell.width == 0 ? MUX_HUG : theme->grid.cell.width);
    mux_set_height(cell_pnl, theme->grid.cell.height == 0 ? MUX_HUG : theme->grid.cell.height);

    mux_look_corner(cell_pnl, theme->grid.cell.radius, MUX_BODY);

    mux_look_clip_corners(cell_pnl, theme->grid.cell.clip_corner, MUX_BODY);
    mux_clear_trait(cell_pnl, MUX_SCROLLS);
    mux_look_border_width(cell_pnl, theme->grid.cell.border_width, MUX_BODY);
    mux_add_sheet(cell_pnl, &grid_cell_shadow_style, 0);

    mux_look_back_colour(cell_pnl, mux_hex(theme->grid.cell_default.background), MUX_BODY);

    if (theme->grid.cell_default.background_alpha > MUX_ALPHA_NONE
        && theme->grid.cell_default.background_alpha < MUX_ALPHA_FULL
        && theme->grid.cell_default.background_gradient_direction > 0) {
        mux_look_whole_alpha(cell_pnl, (mux_alpha_t) theme->grid.cell_default.background_alpha, MUX_BODY);
        mux_look_back_alpha(cell_pnl, MUX_ALPHA_FULL, MUX_BODY);
    } else {
        mux_look_back_alpha(cell_pnl, (mux_alpha_t) theme->grid.cell_default.background_alpha, MUX_BODY);
    }
    mux_look_back_blend(cell_pnl, mux_hex(theme->grid.cell_default.background_gradient_colour), MUX_BODY);
    mux_look_back_blend_from(cell_pnl, theme->grid.cell_default.background_gradient_start, MUX_BODY);
    mux_look_back_blend_to(cell_pnl, theme->grid.cell_default.background_gradient_stop, MUX_BODY);
    mux_look_back_blend_way(cell_pnl, theme->grid.cell_default.background_gradient_direction, MUX_BODY);
    mux_look_border_colour(cell_pnl, mux_hex(theme->grid.cell_default.border), MUX_BODY);
    mux_look_border_alpha(cell_pnl, theme->grid.cell_default.border_alpha, MUX_BODY);

    mux_look_text_colour(cell_label, mux_hex(theme->grid.cell_default.text), MUX_BODY);
    mux_look_text_alpha(cell_label, theme->grid.cell_default.text_alpha, MUX_BODY);
    mux_look_line_gap(cell_label, theme->grid.cell.text_line_spacing, MUX_BODY);

    mux_look_image_alpha(cell_image, theme->grid.cell_default.image_alpha, MUX_BODY);
    mux_look_image_tint(cell_image, mux_hex(theme->grid.cell_default.image_recolour), MUX_BODY);
    mux_look_image_tint_alpha(cell_image, theme->grid.cell_default.image_recolour_alpha, MUX_BODY);

    mux_look_back_colour(cell_pnl, mux_hex(theme->grid.cell_focus.background), MUX_BODY | MUX_FOCUSED);
    if (theme->grid.cell_focus.background_alpha > MUX_ALPHA_NONE
        && theme->grid.cell_focus.background_alpha < MUX_ALPHA_FULL
        && theme->grid.cell_focus.background_gradient_direction > 0) {
        mux_look_whole_alpha(cell_pnl, (mux_alpha_t) theme->grid.cell_focus.background_alpha, MUX_BODY | MUX_FOCUSED);
        mux_look_back_alpha(cell_pnl, MUX_ALPHA_FULL, MUX_BODY | MUX_FOCUSED);
    } else {
        mux_look_whole_alpha(cell_pnl, MUX_ALPHA_FULL, MUX_BODY | MUX_FOCUSED);
        mux_look_back_alpha(cell_pnl, (mux_alpha_t) theme->grid.cell_focus.background_alpha, MUX_BODY | MUX_FOCUSED);
    }
    mux_look_border_colour(cell_pnl, mux_hex(theme->grid.cell_focus.border), MUX_BODY | MUX_FOCUSED);
    mux_look_back_blend(cell_pnl, mux_hex(theme->grid.cell_focus.background_gradient_colour), MUX_BODY | MUX_FOCUSED);
    mux_look_back_blend_from(cell_pnl, theme->grid.cell_focus.background_gradient_start, MUX_BODY | MUX_FOCUSED);
    mux_look_back_blend_to(cell_pnl, theme->grid.cell_focus.background_gradient_stop, MUX_BODY | MUX_FOCUSED);
    mux_look_back_blend_way(cell_pnl, theme->grid.cell_focus.background_gradient_direction, MUX_BODY | MUX_FOCUSED);
    mux_look_border_alpha(cell_pnl, theme->grid.cell_focus.border_alpha, MUX_BODY | MUX_FOCUSED);

    mux_look_text_colour(cell_label, mux_hex(theme->grid.cell_focus.text), MUX_BODY | MUX_FOCUSED);
    mux_look_text_alpha(cell_label, theme->grid.cell_focus.text_alpha, MUX_BODY | MUX_FOCUSED);

    mux_look_image_alpha(cell_image, theme->grid.cell_focus.image_alpha, MUX_BODY | MUX_FOCUSED);
    mux_look_image_tint(cell_image, mux_hex(theme->grid.cell_focus.image_recolour), MUX_BODY | MUX_FOCUSED);
    mux_look_image_tint_alpha(cell_image, theme->grid.cell_focus.image_recolour_alpha, MUX_BODY | MUX_FOCUSED);

    apply_grid_focus_glow(theme, cell_pnl);
    apply_grid_focus_transition(theme, cell_pnl);
    apply_grid_focus_transition(theme, cell_label);
    apply_grid_focus_transition(theme, cell_image);

    mux_set_cell(cell_pnl, theme->grid.cell.column_align, col, 1, theme->grid.cell.row_align, row, 1);

    if (theme->grid.cell_default.text_alpha == 0 && theme->grid.cell_focus.text_alpha == 0) {
        mux_place(cell_image, MUX_AT_CENTRE, 0, theme->grid.cell.image_padding_top);
    } else {
        mux_place(cell_image, MUX_AT_TOP, 0, theme->grid.cell.image_padding_top);
    }

    // Grid glyph size: -1 native, 0 auto, > 0 fixed pixels
    int grid_hint_w, grid_hint_h, grid_box_w, grid_box_h;
    resolve_grid_glyph_hint(theme, &grid_hint_w, &grid_hint_h, &grid_box_w, &grid_box_h);

    if (item_image_path && *item_image_path && file_exist(item_image_path)) {
        char grid_image[MAX_BUFFER_SIZE];
        build_embed_path(grid_image, sizeof(grid_image), item_image_path, grid_hint_w, grid_hint_h);
        mux_image_set(cell_image, grid_image);
        apply_glyph_scale(cell_image, grid_image, grid_box_w, grid_box_h);
    } else {
        mux_image_set(cell_image, &ui_img_blank);
    }

    mux_item_t *cell_image_focused = mux_image_new(cell_pnl);
    mux_set_width(cell_image_focused, 0);
    mux_set_height(cell_image_focused, 0);

    if (item_image_focused_path && *item_image_focused_path && file_exist(item_image_focused_path)) {
        char grid_image_focused[MAX_BUFFER_SIZE];
        build_embed_path(
            grid_image_focused, sizeof(grid_image_focused), item_image_focused_path, grid_hint_w, grid_hint_h
        );
        mux_image_set(cell_image_focused, grid_image_focused);
        apply_glyph_scale(cell_image_focused, grid_image_focused, grid_box_w, grid_box_h);
    } else {
        mux_image_set(cell_image_focused, &ui_img_blank);
    }

    if (theme->grid.cell_default.text_alpha == 0 && theme->grid.cell_focus.text_alpha == 0) {
        mux_place(cell_image_focused, MUX_AT_CENTRE, 0, theme->grid.cell.image_padding_top);
    } else {
        mux_place(cell_image_focused, MUX_AT_TOP, 0, theme->grid.cell.image_padding_top);
    }

    mux_look_image_alpha(cell_image_focused, 0, MUX_BODY);
    mux_look_image_tint(cell_image_focused, mux_hex(theme->grid.cell_focus.image_recolour), MUX_BODY);
    mux_look_image_tint_alpha(cell_image_focused, theme->grid.cell_focus.image_recolour_alpha, MUX_BODY);
    mux_listen(cell_pnl, MUX_ON_FOCUS, grid_item_focus_event_cb, NULL);
    mux_listen(cell_pnl, MUX_ON_LEAVE, grid_item_focus_event_cb, NULL);

    if (theme->grid.cell.width == 0
        || (theme->grid.cell_default.text_alpha == 0 && theme->grid.cell_focus.text_alpha == 0)) {
        mux_set_width(cell_label, 0);
        mux_set_height(cell_label, 0);
        mux_text_set(cell_label, "");
    } else {
        const int wrap = theme->grid.cell.label_long_mode == MUX_FIT_WRAP;
        const mux_font_t *font = mux_get_look_font(cell_label, MUX_BODY);

        mux_set_width(cell_label, theme->grid.cell.width - theme->grid.cell.text_padding_side * 2);
        mux_set_height(cell_label, wrap ? MUX_HUG : font->height);
        mux_text_set(cell_label, item_text ? item_text : "");
        mux_text_set_fit(cell_label, theme->grid.cell.label_long_mode);
        mux_look_text_side(cell_label, MUX_TEXT_CENTRE, MUX_BODY);

        mux_place(cell_label, MUX_AT_BOTTOM, 0, -theme->grid.cell.text_padding_bottom);
    }
}

void scroll_help_content(const int direction, const int page_down) {
    if (!mux_is_hidden(ui_pnl_help_preview)) return;

    if (mux_get_inner_height(ui_lbl_help_content) <= mux_get_inner_height(ui_pnl_help_content)) return;

    const int line_height = (mux_get_look_font(ui_lbl_help_content, MUX_BODY))->height;
    const int line_space = mux_get_look_line_gap(ui_lbl_help_content, MUX_BODY);
    int total_line_height = line_height + line_space;

    if (page_down) {
        const int lines_per_page = mux_get_inner_height(ui_pnl_help_content) / total_line_height;
        total_line_height = lines_per_page * total_line_height;
    }

    const int scroll_y = mux_get_scrolled_y(ui_pnl_help_content);

    if (scroll_y - total_line_height * direction < 0) {
        mux_scroll_to_y(ui_pnl_help_content, 0, MUX_GLIDE);
    } else if (scroll_y - total_line_height * direction
               >= mux_get_inner_height(ui_lbl_help_content) - mux_get_inner_height(ui_pnl_help_content)) {
        mux_scroll_to_y(ui_pnl_help_content, mux_get_inner_height(ui_lbl_help_content), MUX_GLIDE);
    } else {
        mux_scroll_by(ui_pnl_help_content, 0, total_line_height * direction, MUX_GLIDE);
    }
}

const char *help_lookup_message(const struct help_msg *map, const size_t count, const char *key) {
    if (!map || !count || !key || !*key) return lang.generic.no_help;

    for (size_t i = 0; i < count; i++) {
        if (map[i].key && strcmp(map[i].key, key) == 0) {
            const char *msg = map[i].message;
            if (msg && strlen(msg) > 1) return msg;
            break;
        }
    }

    return lang.generic.no_help;
}

void gen_help(
    const int current_index, const struct help_msg *help_messages, const size_t msg_count,
    const mux_focus_list_t *group, const content_item *items
) {
    const char *title = lang.generic.unknown;
    const char *key = NULL;

    if (grid_mode_enabled) {
        if (items && current_index >= 0) {
            title = items[current_index].name ? items[current_index].name : lang.generic.unknown;
            key = items[current_index].glyph_icon;
        }
    } else {
        mux_item_t *e_focused = group ? mux_get_focused(group) : NULL;

        if (e_focused) {
            title = TRS(mux_text_get(e_focused));
            key = mux_get_data(e_focused);
        }
    }

    const char *msg = help_lookup_message(help_messages, msg_count, key);
    show_info_box(title, msg, 0);
}

void mu_img_no_shadow(mux_item_t *img) {
    mux_set_trait(img, MUX_SHADOWLESS);
}
