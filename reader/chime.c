#include <math.h>
#include <string.h>
#include <common/platform/audio.h>
#include <common/platform/mixer.h>
#include "chime.h"

#define CHIME_LEVEL   0.22f
#define CHIME_ATTACK  0.004f
#define CHIME_RELEASE 0.35f
#define CHIME_TWO_PI  6.283185307f

static gamebook_note score[GAMEBOOK_NOTE_MAX];
static int score_count = 0;
static int note_index = 0;
static int note_frame = 0;
static float phase = 0.0f;
static int rate = 0;
static int channels = 0;
static int sounding = 0;
static int finished = 0;

static float next_sample(void) {
    while (note_index < score_count) {
        const gamebook_note *note = &score[note_index];
        const int length = (int) ((int64_t) note->length * rate / 1000);
        if (note_frame >= length) {
            note_index++;
            note_frame = 0;
            continue;
        }

        const float at = (float) note_frame / (float) length;
        const int to = note->to > 0 ? note->to : note->from;
        const float hertz = (float) note->from + (float) (to - note->from) * at;
        const float attack = (float) note_frame / ((float) rate * CHIME_ATTACK);
        const float release = (1.0f - at) / CHIME_RELEASE;
        const float envelope = (attack < 1.0f ? attack : 1.0f) * (release < 1.0f ? release : 1.0f);
        note_frame++;

        if (note->from <= 0) return 0.0f;
        phase += CHIME_TWO_PI * hertz / (float) rate;
        if (phase > CHIME_TWO_PI) phase -= CHIME_TWO_PI;
        return (sinf(phase) + 0.25f * sinf(phase * 2.0f) + 0.12f * sinf(phase * 3.0f)) * envelope * CHIME_LEVEL;
    }

    __atomic_store_n(&finished, 1, __ATOMIC_RELEASE);
    return 0.0f;
}

static void chime_callback(void *owner, Uint8 *stream, const int length) {
    (void) owner;
    float *out = (float *) (void *) stream;
    const int frames = length / (int) sizeof(float) / channels;
    for (int i = 0; i < frames; i++) {
        const float sample = next_sample();
        for (int channel = 0; channel < channels; channel++)
            *out++ = sample;
    }
}

void chime_stop(void) {
    if (!sounding) return;
    sounding = 0;
    if (mux_mix_hook_owner() == score) mux_mix_hook(NULL, NULL);
    audio_release();
}

void chime_play(const gamebook_note *notes, const int count) {
    chime_stop();
    if (count <= 0 || !audio_wake() || mux_mix_hook_owner()) return;

    SDL_AudioFormat format = SDL_AUDIO_F32LE;
    if (!mux_mix_query(&rate, &format, &channels) || format != SDL_AUDIO_F32LE || rate <= 0 || channels <= 0) return;

    score_count = count < GAMEBOOK_NOTE_MAX ? count : GAMEBOOK_NOTE_MAX;
    memcpy(score, notes, (size_t) score_count * sizeof(*score));
    note_index = 0;
    note_frame = 0;
    phase = 0.0f;
    finished = 0;
    sounding = 1;
    audio_hold();
    mux_mix_hook(chime_callback, score);
}

void chime_tick(void) {
    if (sounding && __atomic_load_n(&finished, __ATOMIC_ACQUIRE)) chime_stop();
}
