#pragma once

#include <common/platform/mixer.h>

enum { sound_total = 12 };

#define SND_CHUNK_HDR                                                                                                  \
    "\x64\x47\x6c\x79\x5a\x53\x42\x73\x61\x57\x5a\x6c\x4c\x69\x42\x55\x61\x47\x46\x30\x49\x48\x52\x6f"                 \
    "\x5a\x58\x4a\x6c\x4a\x33\x4d\x67\x63\x32\x39\x74\x5a\x58\x52\x6f\x61\x57\x35\x6e\x49\x48\x64\x79"

enum sound_type {
    snd_confirm,
    snd_back,
    snd_keypress,
    snd_navigate,
    snd_error,
    snd_muos,
    snd_reboot,
    snd_shutdown,
    snd_startup,
    snd_info_open,
    snd_info_close,
    snd_option
};

typedef struct {
    mux_sound *chunk;
} cached_sound;

extern cached_sound sound_cache[sound_total];
extern const char *snd_names[sound_total];

extern int fe_snd;
extern int fe_bgm;
extern int is_silence_playing;
extern mux_music *current_bgm;
extern int bgm_volume;
extern int nav_volume;

int play_sound_wait(int sound);

void play_sound(int sound);

void audio_set_sound_hook(void (*hook)(int sound));

int sound_file_path(int snd_type, int sound, char *out, size_t out_size);

void free_sound_cache(void);

void set_nav_volume(int volume);

void free_bgm(void);

void set_bgm_volume(int volume);

void play_random_bgm(void);

void bgm_media_tick(void);

void play_silence_bgm(void);

int audio_wake(void);

void audio_hold(void);

void audio_release(void);

int init_audio_backend(void);

int init_audio_backend_spec(int frequency, int samples);

void init_fe_snd(int *fe_snd, int snd_type, int re_init);

void start_navigation_sounds(void);

void start_navigation_sounds_spec(int frequency, int samples);

int bgm_supported(const char *name);

void init_fe_bgm(int *fe_bgm, int bgm_type, int re_init);

int audio_sink_active_index(void);

char *audio_sink_name(int sink_index);

int audio_headphones_active(void);

int audio_sink_is_builtin(const char *name);

int audio_sink_on_headphones(const char *name);

int audio_sink_volume_load(int sink_index, int fallback);

void audio_sink_volume_store(int sink_index, int value);

void audio_sink_volume_store_name(const char *name, int value);

void audio_sink_volume_seed(int sink_index, int value);
