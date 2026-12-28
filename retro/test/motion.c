#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <core/libretro.h>

#define SCREEN_W    320
#define SCREEN_H    240
#define STRIP_H     43
#define FRAME_RATE  60
#define SOUND_RATE  48000
#define SETTLE      FRAME_RATE
#define GLYPH_W     5
#define GLYPH_H     7
#define GLYPH_SCALE 2
#define GLYPH_STEP  ((GLYPH_W + 1) * GLYPH_SCALE)
#define BAR_WIDTH   16
#define BAR_STEP    4

enum { pattern_colours, pattern_bar, pattern_red, pattern_green, pattern_blue, pattern_white, pattern_black };

static const uint16_t solid[] = {
    [pattern_red] = 0xF800,
    [pattern_green] = 0x07E0,
    [pattern_blue] = 0x001F,
    [pattern_white] = 0xFFFF,
    [pattern_black] = 0x0000
};

static const uint8_t glyphs[][GLYPH_H] = {
    ['0'] = {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E}, ['1'] = {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E},
    ['2'] = {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F}, ['3'] = {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E},
    ['4'] = {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}, ['5'] = {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E},
    ['6'] = {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E}, ['7'] = {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08},
    ['8'] = {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}, ['9'] = {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C},
    ['.'] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C}, ['A'] = {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11},
    ['B'] = {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E}, ['E'] = {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F},
    ['F'] = {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10}, ['H'] = {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11},
    ['I'] = {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E}, ['L'] = {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F},
    ['M'] = {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11}, ['N'] = {0x11, 0x11, 0x19, 0x15, 0x13, 0x11, 0x11},
    ['P'] = {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10}, ['R'] = {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11},
    ['S'] = {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E}, ['T'] = {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04},
    ['X'] = {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11},
};

static retro_environment_t environment;
static retro_video_refresh_t show;
static retro_audio_sample_batch_t play;
static retro_input_poll_t poll_input;
static retro_input_state_t button;

static char report_path[4096];
static uint16_t screen[SCREEN_W * SCREEN_H];
static int16_t silence[SOUND_RATE / FRAME_RATE * 2];

static int pattern;
static bool held = true;
static uint32_t frame;
static uint32_t counted;
static uint32_t late;
static double last;
static double total;
static double longest;

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double) t.tv_sec + (double) t.tv_nsec / 1e9;
}

static double rate(void) {
    return total > 0.0 ? counted / total : 0.0;
}

static void measure(void) {
    const double at = now();
    const double wait = at - last;
    last = at;
    if (frame < SETTLE || wait > 1.0) return;

    counted++;
    total += wait;
    if (wait > longest) longest = wait;
    if (wait * FRAME_RATE > 1.5) late++;
}

static void write_text(const char *text, int x, const int y) {
    for (; *text && x + GLYPH_STEP <= SCREEN_W; text++, x += GLYPH_STEP) {
        const uint8_t *shape = glyphs[(unsigned char) *text];
        for (int row = 0; row < GLYPH_H * GLYPH_SCALE; row++)
            for (int column = 0; column < GLYPH_W * GLYPH_SCALE; column++)
                if (shape[row / GLYPH_SCALE] >> (GLYPH_W - 1 - column / GLYPH_SCALE) & 1)
                    screen[(y + row) * SCREEN_W + x + column] = 0xFFFF;
    }
}

static void draw_numbers(void) {
    char line[64];
    memset(&screen[(SCREEN_H - STRIP_H) * SCREEN_W], 0, STRIP_H * SCREEN_W * sizeof(*screen));
    snprintf(line, sizeof(line), "%.1f FPS LATE %u MAX %.0fMS", rate(), late, longest * 1000.0);
    write_text(line, 5, SCREEN_H - STRIP_H + 5);
    write_text("A NEXT PATTERN  B FINISH", 5, SCREEN_H - STRIP_H + 24);
}

static void draw(void) {
    const uint32_t bar = frame * BAR_STEP % SCREEN_W;
    for (uint32_t y = 0; y < SCREEN_H; y++) {
        for (uint32_t x = 0; x < SCREEN_W; x++) {
            uint16_t colour = solid[pattern_black];
            if (pattern == pattern_colours) colour = (uint16_t) (y + frame);
            if (pattern == pattern_bar && (x + SCREEN_W - bar) % SCREEN_W < BAR_WIDTH) colour = solid[pattern_white];
            if (pattern >= pattern_red) colour = solid[pattern];
            screen[y * SCREEN_W + x] = colour;
        }
    }
    if (pattern < pattern_red) draw_numbers();
}

void retro_set_environment(const retro_environment_t callback) {
    environment = callback;
}

void retro_set_video_refresh(const retro_video_refresh_t callback) {
    show = callback;
}

void retro_set_audio_sample(const retro_audio_sample_t callback) {
    (void) callback;
}

void retro_set_audio_sample_batch(const retro_audio_sample_batch_t callback) {
    play = callback;
}

void retro_set_input_poll(const retro_input_poll_t callback) {
    poll_input = callback;
}

void retro_set_input_state(const retro_input_state_t callback) {
    button = callback;
}

void retro_init(void) {
}

void retro_deinit(void) {
}

unsigned retro_api_version(void) {
    return RETRO_API_VERSION;
}

void retro_set_controller_port_device(const unsigned port, const unsigned kind) {
    (void) port;
    (void) kind;
}

void retro_get_system_info(struct retro_system_info *info) {
    *info = (struct retro_system_info) {
        .library_name = "Screen Motion Test",
        .library_version = "1",
        .valid_extensions = "txt",
        .need_fullpath = true,
    };
}

void retro_get_system_av_info(struct retro_system_av_info *info) {
    *info = (struct retro_system_av_info) {
        .geometry = {SCREEN_W, SCREEN_H, SCREEN_W, SCREEN_H, (float) SCREEN_W / SCREEN_H},
        .timing = {FRAME_RATE, SOUND_RATE},
    };
}

bool retro_load_game(const struct retro_game_info *game) {
    enum retro_pixel_format format = RETRO_PIXEL_FORMAT_RGB565;
    if (game && game->path) snprintf(report_path, sizeof(report_path), "%s", game->path);
    return environment(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &format);
}

bool retro_load_game_special(const unsigned kind, const struct retro_game_info *game, const size_t count) {
    (void) kind;
    (void) game;
    (void) count;
    return false;
}

void retro_unload_game(void) {
    FILE *report = counted && *report_path ? fopen(report_path, "w") : NULL;
    if (!report) return;
    fprintf(
        report, "Frames per second: %.2f\nFrames counted: %u\nLate frames: %u\nLongest wait: %.1f ms\n", rate(),
        counted, late, longest * 1000.0
    );
    fclose(report);
}

void retro_reset(void) {
    frame = 0;
    counted = 0;
    late = 0;
    total = 0.0;
    longest = 0.0;
}

void retro_run(void) {
    measure();
    poll_input();

    const bool next = button(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_A);
    if (next && !held) pattern = pattern == pattern_black ? pattern_colours : pattern + 1;
    held = next;
    if (button(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_B)) environment(RETRO_ENVIRONMENT_SHUTDOWN, NULL);

    draw();
    frame++;
    play(silence, SOUND_RATE / FRAME_RATE);
    show(screen, SCREEN_W, SCREEN_H, SCREEN_W * sizeof(*screen));
}

unsigned retro_get_region(void) {
    return RETRO_REGION_NTSC;
}

size_t retro_serialize_size(void) {
    return 0;
}

bool retro_serialize(void *data, const size_t size) {
    (void) data;
    (void) size;
    return false;
}

bool retro_unserialize(const void *data, const size_t size) {
    (void) data;
    (void) size;
    return false;
}

void retro_cheat_reset(void) {
}

void retro_cheat_set(const unsigned index, const bool enabled, const char *code) {
    (void) index;
    (void) enabled;
    (void) code;
}

void *retro_get_memory_data(const unsigned id) {
    (void) id;
    return NULL;
}

size_t retro_get_memory_size(const unsigned id) {
    (void) id;
    return 0;
}
