#include "ui_audio.h"
#include "ui_progress.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <module/muxshare.h>
#include <common/ui/glyph.h>
#include <common/ui/image.h>

static mux_item_t *audio_panel;
static wasabi_progress audio_progress;
static mux_item_t *audio_elapsed;
static mux_item_t *audio_remaining;
static mux_item_t *audio_modes;
static mux_item_t *audio_shuffle;
static mux_item_t *audio_repeat;
static mux_item_t *audio_repeat_badge;
static int shown_second = -1;
static void mode_glyph(mux_item_t *image, const char *name) {
    char path[MAX_BUFFER_SIZE];
    if (!get_glyph_path(mux_module, name, path, sizeof(path))) {
        mux_hide(image);
        return;
    }
    set_footer_glyph_image(image, path);
    mux_look_image_alpha(image, (mux_alpha_t) theme.list_default.glyph_alpha, MUX_BODY);
    mux_look_image_tint(image, mux_hex(theme.list_default.glyph_recolour), MUX_BODY);
    mux_look_image_tint_alpha(image, (mux_alpha_t) theme.list_default.glyph_recolour_alpha, MUX_BODY);
}

static mux_item_t *audio_label(mux_item_t *parent, const char *text, const int primary, const int centred) {
    mux_item_t *label = mux_text_new(parent);
    mux_set_width(label, MUX_PERCENT(100));
    mux_text_set_fit(label, MUX_FIT_LOOP);
    mux_text_set(label, text && text[0] ? text : "");
    mux_look_text_side(label, centred ? MUX_TEXT_CENTRE : MUX_TEXT_LEFT, MUX_BODY);
    mux_look_text_colour(label, mux_hex(primary ? theme.list_focus.background : theme.list_default.text), MUX_BODY);
    mux_look_text_alpha(label, primary ? theme.list_focus.background_alpha : theme.list_default.text_alpha, MUX_BODY);
    return label;
}

static void compact_message(const char *source, char *output, const size_t size) {
    size_t written = 0;
    int spacing = 0;
    for (const unsigned char *cursor = (const unsigned char *) source; cursor && *cursor && written + 1 < size;
         cursor++) {
        if (*cursor == '\r' || *cursor == '\n' || *cursor == '\t' || *cursor == ' ') {
            spacing = written > 0;
            continue;
        }
        if (spacing && written + 1 < size) output[written++] = ' ';
        output[written++] = (char) *cursor;
        spacing = 0;
    }
    output[written] = '\0';
}

static void audio_time(const double seconds, char *buffer, const size_t size) {
    const int value = seconds > 0.0 ? (int) seconds : 0;
    if (value >= 3600)
        snprintf(buffer, size, "%d:%02d:%02d", value / 3600, value / 60 % 60, value % 60);
    else
        snprintf(buffer, size, "%02d:%02d", value / 60, value % 60);
}

int wasabi_audio_ui_init(const wasabi_audio_info *information) {
    if (!information || !ui_screen) return 0;
    wasabi_audio_ui_shutdown();

    audio_panel = mux_box_new(ui_screen);
    mux_clear_looks(audio_panel);
    mux_set_size(audio_panel, device.mux.width, device.mux.height);
    mux_place_centre(audio_panel);
    mux_clear_trait(audio_panel, MUX_SCROLLS);
    mux_to_back(audio_panel);
    load_font_section(FONT_PANEL_DIR, audio_panel);

    const int padding = device.mux.width / 32 > 8 ? device.mux.width / 32 : 8;
    const int progress_height = 58;
    const int progress_y = device.mux.height - theme.footer.height - progress_height - 14;
    const int media_top = theme.header.height + 12;
    const int media_height = progress_y - media_top - 14;
    const int art_size = media_height < device.mux.width * 2 / 5 ? media_height : device.mux.width * 2 / 5;
    const int artwork_enabled = config.video.artwork_position != 2 && art_size > 0;
    const int artwork_left = config.video.artwork_position == 1;
    const int details_x = !artwork_enabled ? padding * 2 : artwork_left ? art_size + padding * 2 : padding;
    const int details_width =
        !artwork_enabled ? device.mux.width - padding * 4 : device.mux.width - art_size - padding * 3;
    const int content_y = media_top + (media_height - art_size) / 2;

    mux_item_t *details = mux_box_new(audio_panel);
    mux_clear_looks(details);
    mux_set_position(details, details_x, content_y);
    mux_set_size(details, details_width, art_size);
    mux_set_flow(details, MUX_FLOW_DOWN);
    mux_set_pack(details, MUX_PACK_CENTRE, artwork_enabled ? MUX_PACK_START : MUX_PACK_CENTRE, MUX_PACK_CENTRE);
    mux_look_row_gap(details, 6, MUX_BODY);
    mux_clear_trait(details, MUX_SCROLLS);

    audio_label(details, information->title, 1, !artwork_enabled);
    audio_label(
        details, information->artist[0] ? information->artist : lang.muxmedia.unknown_artist, 0, !artwork_enabled
    );
    if (information->album[0]) audio_label(details, information->album, 0, !artwork_enabled);
    if (information->year[0]) audio_label(details, information->year, 0, !artwork_enabled);
    if (information->genre[0]) audio_label(details, information->genre, 0, !artwork_enabled);
    if (information->comment[0]) {
        char message[sizeof(information->comment)];
        compact_message(information->comment, message, sizeof(message));
        if (message[0]) audio_label(details, message, 0, !artwork_enabled);
    }

    if (artwork_enabled) {
        mux_item_t *art_panel = mux_box_new(audio_panel);
        mux_set_position(art_panel, artwork_left ? padding : device.mux.width - art_size - padding, content_y);
        mux_set_size(art_panel, art_size, art_size);
        mux_look_corner(art_panel, theme.list_default.radius, MUX_BODY);
        mux_look_back_colour(art_panel, mux_hex(theme.list_default.background), MUX_BODY);
        mux_look_back_alpha(art_panel, 160, MUX_BODY);
        mux_look_border_width(art_panel, 2, MUX_BODY);
        mux_look_border_colour(art_panel, mux_hex(theme.list_focus.background), MUX_BODY);
        mux_look_border_alpha(
            art_panel,
            theme.list_focus.background_alpha > MUX_ALPHA(50) ? theme.list_focus.background_alpha : MUX_ALPHA(50),
            MUX_BODY
        );
        mux_clear_trait(art_panel, MUX_SCROLLS);

        if (information->artwork[0]) {
            mux_item_t *art = mux_image_new(art_panel);
            const struct image_settings settings = {
                .image_path = information->artwork,
                .align = MUX_AT_CENTRE,
                .max_width = (int16_t) (art_size - 8),
                .max_height = (int16_t) (art_size - 8),
            };
            update_image(art, settings);
        } else {
            char glyph[MAX_BUFFER_SIZE];
            if (get_glyph_path(mux_module, "audio", glyph, sizeof(glyph))) {
                mux_item_t *placeholder = mux_image_new(art_panel);
                append_glyph_size_hint(glyph, sizeof(glyph), art_size / 3);
                mux_image_set(placeholder, glyph);
                apply_glyph_scale(placeholder, glyph, art_size / 3, art_size / 3);
                mux_look_image_alpha(placeholder, (mux_alpha_t) theme.list_default.glyph_alpha, MUX_BODY);
                mux_look_image_tint(placeholder, mux_hex(theme.list_default.glyph_recolour), MUX_BODY);
                mux_look_image_tint_alpha(placeholder, (mux_alpha_t) theme.list_default.glyph_recolour_alpha, MUX_BODY);
                mux_place_centre(placeholder);
            }
        }
    }

    mux_item_t *progress_panel = mux_box_new(audio_panel);
    mux_clear_looks(progress_panel);
    mux_set_position(progress_panel, padding, progress_y);
    mux_set_size(progress_panel, device.mux.width - padding * 2, progress_height);
    mux_clear_trait(progress_panel, MUX_SCROLLS);

    wasabi_progress_init(&audio_progress, progress_panel, device.mux.width - padding * 2);

    audio_elapsed = mux_text_new(progress_panel);
    audio_remaining = mux_text_new(progress_panel);
    const int time_y = 34;
    mux_place(audio_elapsed, MUX_AT_TOP_LEFT, 0, time_y);
    mux_place(audio_remaining, MUX_AT_TOP_RIGHT, 0, time_y);
    mux_look_text_colour(audio_elapsed, mux_hex(theme.list_default.text), MUX_BODY);
    mux_look_text_colour(audio_remaining, mux_hex(theme.list_default.text), MUX_BODY);
    mux_text_set(audio_elapsed, "00:00");
    mux_text_set(audio_remaining, "00:00");

    audio_modes = mux_box_new(progress_panel);
    mux_clear_looks(audio_modes);
    mux_set_size(audio_modes, MUX_HUG, MUX_HUG);
    mux_set_flow(audio_modes, MUX_FLOW_ACROSS);
    mux_set_pack(audio_modes, MUX_PACK_CENTRE, MUX_PACK_CENTRE, MUX_PACK_CENTRE);
    mux_look_column_gap(audio_modes, 4, MUX_BODY);
    mux_place(audio_modes, MUX_AT_TOP, 0, time_y - 4);
    mux_clear_trait(audio_modes, MUX_SCROLLS);
    audio_shuffle = mux_image_new(audio_modes);
    audio_repeat = mux_image_new(audio_modes);
    audio_repeat_badge = mux_text_new(audio_modes);
    mux_look_text_colour(audio_repeat_badge, mux_hex(theme.list_default.text), MUX_BODY);
    mux_look_text_alpha(audio_repeat_badge, theme.list_default.text_alpha, MUX_BODY);
    wasabi_audio_ui_modes_changed();
    shown_second = -1;
    return 1;
}

void wasabi_audio_ui_modes_changed(void) {
    if (!audio_modes || !mux_exists(audio_modes)) return;
    if (config.video.shuffle) {
        mode_glyph(audio_shuffle, "shuffle");
        mux_show(audio_shuffle);
    } else {
        mux_hide(audio_shuffle);
    }
    if (config.video.repeat_mode) {
        mode_glyph(audio_repeat, "repeat");
        mux_show(audio_repeat);
        mux_text_set(audio_repeat_badge, config.video.repeat_mode == 1 ? "1" : "A");
        mux_show(audio_repeat_badge);
    } else {
        mux_hide(audio_repeat);
        mux_hide(audio_repeat_badge);
    }
    if (config.video.shuffle || config.video.repeat_mode)
        mux_show(audio_modes);
    else
        mux_hide(audio_modes);
}

int wasabi_audio_ui_update(const double position, const double duration, const int paused __attribute__((unused))) {
    if (!audio_panel || !mux_exists(audio_panel)) return 0;
    const int progress = duration > 0.0 ? (int) (position * 1000.0 / duration) : 0;
    int changed = wasabi_progress_update(&audio_progress, progress);
    const int second = position > 0.0 ? (int) position : 0;
    if (second != shown_second) {
        shown_second = second;
        char elapsed[24];
        char total[24];
        audio_time(position, elapsed, sizeof(elapsed));
        audio_time(duration, total, sizeof(total));
        mux_text_set(audio_elapsed, elapsed);
        mux_text_set(audio_remaining, total);
        changed = 1;
    }
    return changed;
}

void wasabi_audio_ui_shutdown(void) {
    if (audio_panel && mux_exists(audio_panel)) mux_remove(audio_panel);
    audio_panel = NULL;
    wasabi_progress_reset(&audio_progress);
    audio_elapsed = NULL;
    audio_remaining = NULL;
    audio_modes = NULL;
    audio_shuffle = NULL;
    audio_repeat = NULL;
    audio_repeat_badge = NULL;
    shown_second = -1;
}

void wasabi_audio_ui_set_hidden(const int hidden) {
    if (!audio_panel || !mux_exists(audio_panel)) return;
    if (hidden)
        mux_hide(audio_panel);
    else
        mux_show(audio_panel);
}
