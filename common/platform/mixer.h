#pragma once

#include <stdbool.h>
#include <common/compat/sdl.h>

#define MUX_MIX_MAX_VOLUME 128

typedef struct mux_sound mux_sound;
typedef struct mux_music mux_music;

typedef void (*mux_mix_pcm_fn)(void *userdata, Uint8 *stream, int length);
typedef void (*mux_mix_done_fn)(void);

void mux_mix_init(void);

void mux_mix_quit(void);

bool mux_mix_open(int frequency, SDL_AudioFormat format, int channels, int samples);

void mux_mix_close(void);

bool mux_mix_query(int *frequency, SDL_AudioFormat *format, int *channels);

void mux_mix_lock(void);

void mux_mix_unlock(void);

void mux_mix_hook(mux_mix_pcm_fn fn, void *owner);

void *mux_mix_hook_owner(void);

void mux_mix_postmix(mux_mix_pcm_fn fn, void *userdata);

mux_sound *mux_sound_load(const char *path);

void mux_sound_free(mux_sound *sound);

void mux_sound_volume(mux_sound *sound, int volume);

int mux_sound_play(mux_sound *sound);

bool mux_sound_playing(int channel);

void mux_sound_halt(int channel);

mux_music *mux_music_load(const char *path);

mux_music *mux_music_load_io(SDL_IOStream *io);

void mux_music_free(mux_music *music);

void mux_music_soundfonts(const char *paths);

bool mux_music_play(mux_music *music, int loops);

bool mux_music_fade_in(mux_music *music, int loops, int ms);

void mux_music_fade_out(int ms);

void mux_music_halt(void);

void mux_music_pause(void);

void mux_music_resume(void);

bool mux_music_playing(void);

void mux_music_volume(int volume);

double mux_music_position(mux_music *music);

bool mux_music_seek(double seconds);

double mux_music_duration(mux_music *music);

void mux_music_finished(mux_mix_done_fn fn);
