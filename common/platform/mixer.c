#include <stdlib.h>
#include <string.h>
#include <common/compat/sdl_mixer.h>
#include <common/runtime/log.h>
#include "mixer.h"

#if MU_SDL_MAJOR == 3

#define MUX_MIX_SOUND_TRACKS   8
#define MUX_MIX_SOUNDFONT_PROP "SDL_mixer.decoder.fluidsynth.soundfont_path"

struct mux_sound {
    MIX_Audio *audio;
    float gain;
};

struct mux_music {
    MIX_Audio *audio;
};

static MIX_Mixer *mixer = NULL;
static MIX_Track *music_track = NULL;
static MIX_Track *hook_track = NULL;
static MIX_Track *sound_tracks[MUX_MIX_SOUND_TRACKS];
static SDL_AudioStream *hook_stream = NULL;
static SDL_AudioSpec mixer_spec;

static mux_mix_done_fn music_done = NULL;
static mux_mix_pcm_fn hook_fn = NULL;
static void *hook_arg = NULL;
static Uint8 *hook_buffer = NULL;
static int hook_buffer_size = 0;
static int hook_paused_music = 0;
static mux_mix_pcm_fn postmix_fn = NULL;
static void *postmix_arg = NULL;
static float music_gain = 1.0f;
static char *soundfont_paths = NULL;

static Sint64 loops_from_sdl2(const int loops) {
    if (loops < 0) return -1;
    return loops > 1 ? loops - 1 : 0;
}

static void SDLCALL music_stopped(void *userdata, MIX_Track *track) {
    (void) userdata;
    (void) track;
    if (music_done) music_done();
}

static void SDLCALL hook_pull(void *userdata, SDL_AudioStream *stream, int additional, int total) {
    (void) userdata;
    (void) total;
    if (additional <= 0 || !hook_fn) return;

    if (additional > hook_buffer_size) {
        Uint8 *grown = realloc(hook_buffer, (size_t) additional);
        if (!grown) return;
        hook_buffer = grown;
        hook_buffer_size = additional;
    }

    memset(hook_buffer, 0, (size_t) additional);
    hook_fn(hook_arg, hook_buffer, additional);
    SDL_PutAudioStreamData(stream, hook_buffer, additional);
}

static void SDLCALL postmix_tap(void *userdata, MIX_Mixer *source, const SDL_AudioSpec *spec, float *pcm, int samples) {
    (void) userdata;
    (void) source;
    (void) spec;
    if (postmix_fn) postmix_fn(postmix_arg, (Uint8 *) pcm, samples * (int) sizeof(float));
}

void mux_mix_init(void) {
    if (!MIX_Init()) {
        LOG_ERROR("audio", "SDL_mixer init failed: %s", SDL_GetError());
        return;
    }

    int vorbis = 0;
    int midi = 0;
    const int count = MIX_GetNumAudioDecoders();
    for (int i = 0; i < count; i++) {
        const char *name = MIX_GetAudioDecoder(i);
        if (!name) continue;
        if (strcmp(name, "STBVORBIS") == 0 || strcmp(name, "VORBIS") == 0) vorbis = 1;
        if (strcmp(name, "TIMIDITY") == 0 || strcmp(name, "FLUIDSYNTH") == 0) midi = 1;
    }

    if (!vorbis) LOG_ERROR("audio", "Missing SDL_mixer support for OGG");
    if (!midi) LOG_WARN("audio", "Missing SDL_mixer support for MIDI");
}

void mux_mix_quit(void) {
    mux_mix_close();
    MIX_Quit();
}

bool mux_mix_open(const int frequency, const SDL_AudioFormat format, const int channels, const int samples) {
    if (mixer) return true;

    char frames[16];
    SDL_snprintf(frames, sizeof(frames), "%d", samples);
    SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, frames);

    const SDL_AudioSpec spec = {format, channels, frequency};
    mixer = MIX_CreateMixerDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec);
    if (!mixer) return false;

    if (!MIX_GetMixerFormat(mixer, &mixer_spec)) mixer_spec = spec;

    music_track = MIX_CreateTrack(mixer);
    hook_track = MIX_CreateTrack(mixer);
    for (int i = 0; i < MUX_MIX_SOUND_TRACKS; i++)
        sound_tracks[i] = MIX_CreateTrack(mixer);

    if (!music_track || !hook_track) {
        mux_mix_close();
        return false;
    }

    MIX_SetTrackGain(music_track, music_gain);
    MIX_SetTrackStoppedCallback(music_track, music_stopped, NULL);
    if (postmix_fn) MIX_SetPostMixCallback(mixer, postmix_tap, NULL);

    return true;
}

void mux_mix_close(void) {
    if (!mixer) return;

    MIX_SetTrackStoppedCallback(music_track, NULL, NULL);
    MIX_DestroyMixer(mixer);
    mixer = NULL;
    music_track = NULL;
    hook_track = NULL;
    for (int i = 0; i < MUX_MIX_SOUND_TRACKS; i++)
        sound_tracks[i] = NULL;

    if (hook_stream) {
        SDL_DestroyAudioStream(hook_stream);
        hook_stream = NULL;
    }

    hook_fn = NULL;
    hook_arg = NULL;
    hook_paused_music = 0;
}

bool mux_mix_query(int *frequency, SDL_AudioFormat *format, int *channels) {
    if (!mixer) return false;
    if (frequency) *frequency = mixer_spec.freq;
    if (format) *format = mixer_spec.format;
    if (channels) *channels = mixer_spec.channels;
    return true;
}

void mux_mix_lock(void) {
    if (mixer) MIX_LockMixer(mixer);
}

void mux_mix_unlock(void) {
    if (mixer) MIX_UnlockMixer(mixer);
}

void mux_mix_hook(const mux_mix_pcm_fn fn, void *owner) {
    if (!mixer) return;

    MIX_LockMixer(mixer);
    hook_fn = fn;
    hook_arg = fn ? owner : NULL;

    if (fn) {
        if (!hook_stream) {
            hook_stream = SDL_CreateAudioStream(&mixer_spec, &mixer_spec);
            if (hook_stream) SDL_SetAudioStreamGetCallback(hook_stream, hook_pull, NULL);
        }

        if (hook_stream && !MIX_TrackPlaying(hook_track)) {
            MIX_SetTrackAudioStream(hook_track, hook_stream);
            MIX_PlayTrack(hook_track, 0);
        }

        if (MIX_TrackPlaying(music_track)) {
            MIX_PauseTrack(music_track);
            hook_paused_music = 1;
        }
    } else {
        MIX_StopTrack(hook_track, 0);
        if (hook_stream) SDL_ClearAudioStream(hook_stream);

        if (hook_paused_music) {
            MIX_ResumeTrack(music_track);
            hook_paused_music = 0;
        }
    }
    MIX_UnlockMixer(mixer);
}

void *mux_mix_hook_owner(void) {
    return hook_fn ? hook_arg : NULL;
}

void mux_mix_postmix(const mux_mix_pcm_fn fn, void *userdata) {
    if (mixer) MIX_LockMixer(mixer);
    postmix_fn = fn;
    postmix_arg = userdata;
    if (mixer) {
        MIX_SetPostMixCallback(mixer, fn ? postmix_tap : NULL, NULL);
        MIX_UnlockMixer(mixer);
    }
}

mux_sound *mux_sound_load(const char *path) {
    MIX_Audio *audio = MIX_LoadAudio(mixer, path, true);
    if (!audio) return NULL;

    mux_sound *sound = calloc(1, sizeof(*sound));
    if (!sound) {
        MIX_DestroyAudio(audio);
        return NULL;
    }

    sound->audio = audio;
    sound->gain = 1.0f;
    return sound;
}

void mux_sound_free(mux_sound *sound) {
    if (!sound) return;
    for (int i = 0; i < MUX_MIX_SOUND_TRACKS; i++) {
        if (sound_tracks[i] && MIX_GetTrackAudio(sound_tracks[i]) == sound->audio) MIX_StopTrack(sound_tracks[i], 0);
    }
    MIX_DestroyAudio(sound->audio);
    free(sound);
}

void mux_sound_volume(mux_sound *sound, const int volume) {
    if (!sound) return;
    const int clamped = volume < 0 ? 0 : volume > MUX_MIX_MAX_VOLUME ? MUX_MIX_MAX_VOLUME : volume;
    sound->gain = (float) clamped / (float) MUX_MIX_MAX_VOLUME;
}

int mux_sound_play(mux_sound *sound) {
    if (!mixer || !sound) return -1;

    for (int i = 0; i < MUX_MIX_SOUND_TRACKS; i++) {
        MIX_Track *track = sound_tracks[i];
        if (!track || MIX_TrackPlaying(track)) continue;
        if (!MIX_SetTrackAudio(track, sound->audio)) return -1;
        MIX_SetTrackGain(track, sound->gain);
        return MIX_PlayTrack(track, 0) ? i : -1;
    }

    return -1;
}

bool mux_sound_playing(const int channel) {
    if (!mixer) return false;
    if (channel >= 0) return channel < MUX_MIX_SOUND_TRACKS && MIX_TrackPlaying(sound_tracks[channel]);

    for (int i = 0; i < MUX_MIX_SOUND_TRACKS; i++) {
        if (sound_tracks[i] && MIX_TrackPlaying(sound_tracks[i])) return true;
    }
    return false;
}

void mux_sound_halt(const int channel) {
    if (!mixer) return;
    for (int i = 0; i < MUX_MIX_SOUND_TRACKS; i++) {
        if ((channel < 0 || channel == i) && sound_tracks[i]) MIX_StopTrack(sound_tracks[i], 0);
    }
}

static mux_music *wrap_music(MIX_Audio *audio) {
    if (!audio) return NULL;

    mux_music *music = calloc(1, sizeof(*music));
    if (!music) {
        MIX_DestroyAudio(audio);
        return NULL;
    }

    music->audio = audio;
    return music;
}

static mux_music *load_music_io(SDL_IOStream *io) {
    const SDL_PropertiesID props = SDL_CreateProperties();
    if (!props) {
        SDL_CloseIO(io);
        return NULL;
    }

    SDL_SetPointerProperty(props, MIX_PROP_AUDIO_LOAD_IOSTREAM_POINTER, io);
    SDL_SetBooleanProperty(props, MIX_PROP_AUDIO_LOAD_CLOSEIO_BOOLEAN, true);
    SDL_SetBooleanProperty(props, MIX_PROP_AUDIO_LOAD_PREDECODE_BOOLEAN, false);
    if (mixer) SDL_SetPointerProperty(props, MIX_PROP_AUDIO_LOAD_PREFERRED_MIXER_POINTER, mixer);
    if (soundfont_paths) SDL_SetStringProperty(props, MUX_MIX_SOUNDFONT_PROP, soundfont_paths);

    MIX_Audio *audio = MIX_LoadAudioWithProperties(props);
    SDL_DestroyProperties(props);
    return wrap_music(audio);
}

mux_music *mux_music_load(const char *path) {
    SDL_IOStream *io = path ? SDL_IOFromFile(path, "rb") : NULL;
    return io ? load_music_io(io) : NULL;
}

mux_music *mux_music_load_io(SDL_IOStream *io) {
    return io ? load_music_io(io) : NULL;
}

void mux_music_free(mux_music *music) {
    if (!music) return;

    if (mixer) {
        MIX_LockMixer(mixer);
        if (MIX_GetTrackAudio(music_track) == music->audio) {
            MIX_SetTrackStoppedCallback(music_track, NULL, NULL);
            MIX_StopTrack(music_track, 0);
            MIX_SetTrackAudio(music_track, NULL);
            MIX_SetTrackStoppedCallback(music_track, music_stopped, NULL);
        }
        MIX_UnlockMixer(mixer);
    }

    MIX_DestroyAudio(music->audio);
    free(music);
}

void mux_music_soundfonts(const char *paths) {
    free(soundfont_paths);
    soundfont_paths = paths && *paths ? strdup(paths) : NULL;
}

static bool start_music(mux_music *music, const int loops, const int fade_ms) {
    if (!mixer || !music) return false;

    MIX_LockMixer(mixer);
    MIX_SetTrackStoppedCallback(music_track, NULL, NULL);
    MIX_StopTrack(music_track, 0);
    MIX_SetTrackStoppedCallback(music_track, music_stopped, NULL);

    bool ok = MIX_SetTrackAudio(music_track, music->audio);
    if (ok) {
        const SDL_PropertiesID options = SDL_CreateProperties();
        if (options) {
            SDL_SetNumberProperty(options, MIX_PROP_PLAY_LOOPS_NUMBER, loops_from_sdl2(loops));
            if (fade_ms > 0) SDL_SetNumberProperty(options, MIX_PROP_PLAY_FADE_IN_MILLISECONDS_NUMBER, fade_ms);
        }
        ok = MIX_PlayTrack(music_track, options);
        if (options) SDL_DestroyProperties(options);
    }

    hook_paused_music = 0;
    MIX_UnlockMixer(mixer);
    return ok;
}

bool mux_music_play(mux_music *music, const int loops) {
    return start_music(music, loops, 0);
}

bool mux_music_fade_in(mux_music *music, const int loops, const int ms) {
    return start_music(music, loops, ms);
}

void mux_music_fade_out(const int ms) {
    if (!mixer) return;
    MIX_StopTrack(music_track, MIX_TrackMSToFrames(music_track, ms > 0 ? ms : 0));
}

void mux_music_halt(void) {
    if (mixer) MIX_StopTrack(music_track, 0);
}

void mux_music_pause(void) {
    if (mixer) MIX_PauseTrack(music_track);
}

void mux_music_resume(void) {
    if (mixer) MIX_ResumeTrack(music_track);
}

bool mux_music_playing(void) {
    if (!mixer) return false;
    return MIX_TrackPlaying(music_track) || MIX_TrackPaused(music_track);
}

void mux_music_volume(const int volume) {
    const int clamped = volume < 0 ? 0 : volume > MUX_MIX_MAX_VOLUME ? MUX_MIX_MAX_VOLUME : volume;
    music_gain = (float) clamped / (float) MUX_MIX_MAX_VOLUME;
    if (mixer) MIX_SetTrackGain(music_track, music_gain);
}

double mux_music_position(mux_music *music) {
    if (!mixer || !music || MIX_GetTrackAudio(music_track) != music->audio) return -1.0;
    const Sint64 frames = MIX_GetTrackPlaybackPosition(music_track);
    if (frames < 0) return -1.0;
    return (double) MIX_TrackFramesToMS(music_track, frames) / 1000.0;
}

bool mux_music_seek(const double seconds) {
    if (!mixer) return false;
    const Sint64 ms = (Sint64) (seconds * 1000.0);
    return MIX_SetTrackPlaybackPosition(music_track, MIX_TrackMSToFrames(music_track, ms > 0 ? ms : 0));
}

double mux_music_duration(mux_music *music) {
    if (!music) return -1.0;
    const Sint64 frames = MIX_GetAudioDuration(music->audio);
    if (frames < 0) return -1.0;
    return (double) MIX_AudioFramesToMS(music->audio, frames) / 1000.0;
}

void mux_music_finished(const mux_mix_done_fn fn) {
    if (mixer) MIX_LockMixer(mixer);
    music_done = fn;
    if (mixer) MIX_UnlockMixer(mixer);
}

#else

struct mux_sound {
    Mix_Chunk *chunk;
};

struct mux_music {
    Mix_Music *music;
};

void mux_mix_init(void) {
    const int flags = MIX_INIT_OGG | MIX_INIT_MID;
    const int inited = Mix_Init(flags);
    if (!(inited & MIX_INIT_OGG)) LOG_ERROR("audio", "Missing SDL_mixer support for OGG");
    if (!(inited & MIX_INIT_MID)) LOG_WARN("audio", "Missing SDL_mixer support for MIDI");
}

void mux_mix_quit(void) {
    Mix_Quit();
}

bool mux_mix_open(const int frequency, const SDL_AudioFormat format, const int channels, const int samples) {
    return Mix_OpenAudio(frequency, format, channels, samples) == 0;
}

void mux_mix_close(void) {
    Mix_CloseAudio();
}

bool mux_mix_query(int *frequency, SDL_AudioFormat *format, int *channels) {
    int f = 0;
    Uint16 fmt = 0;
    int ch = 0;
    if (!Mix_QuerySpec(&f, &fmt, &ch)) return false;
    if (frequency) *frequency = f;
    if (format) *format = fmt;
    if (channels) *channels = ch;
    return true;
}

void mux_mix_lock(void) {
    SDL_LockAudio();
}

void mux_mix_unlock(void) {
    SDL_UnlockAudio();
}

void mux_mix_hook(const mux_mix_pcm_fn fn, void *owner) {
    Mix_HookMusic(fn, fn ? owner : NULL);
}

void *mux_mix_hook_owner(void) {
    return Mix_GetMusicHookData();
}

void mux_mix_postmix(const mux_mix_pcm_fn fn, void *userdata) {
    Mix_SetPostMix(fn, userdata);
}

mux_sound *mux_sound_load(const char *path) {
    Mix_Chunk *chunk = Mix_LoadWAV(path);
    if (!chunk) return NULL;

    mux_sound *sound = calloc(1, sizeof(*sound));
    if (!sound) {
        Mix_FreeChunk(chunk);
        return NULL;
    }

    sound->chunk = chunk;
    return sound;
}

void mux_sound_free(mux_sound *sound) {
    if (!sound) return;
    Mix_FreeChunk(sound->chunk);
    free(sound);
}

void mux_sound_volume(mux_sound *sound, const int volume) {
    if (sound) Mix_VolumeChunk(sound->chunk, volume);
}

int mux_sound_play(mux_sound *sound) {
    return sound ? Mix_PlayChannel(-1, sound->chunk, 0) : -1;
}

bool mux_sound_playing(const int channel) {
    return Mix_Playing(channel) != 0;
}

void mux_sound_halt(const int channel) {
    Mix_HaltChannel(channel);
}

static mux_music *wrap_music(Mix_Music *raw) {
    if (!raw) return NULL;

    mux_music *music = calloc(1, sizeof(*music));
    if (!music) {
        Mix_FreeMusic(raw);
        return NULL;
    }

    music->music = raw;
    return music;
}

mux_music *mux_music_load(const char *path) {
    return wrap_music(Mix_LoadMUS(path));
}

mux_music *mux_music_load_io(SDL_IOStream *io) {
    return io ? wrap_music(Mix_LoadMUSType_RW(io, MUS_MID, 1)) : NULL;
}

void mux_music_free(mux_music *music) {
    if (!music) return;
    Mix_FreeMusic(music->music);
    free(music);
}

void mux_music_soundfonts(const char *paths) {
    Mix_SetSoundFonts(paths);
}

bool mux_music_play(mux_music *music, const int loops) {
    return music && Mix_PlayMusic(music->music, loops) == 0;
}

bool mux_music_fade_in(mux_music *music, const int loops, const int ms) {
    return music && Mix_FadeInMusic(music->music, loops, ms) == 0;
}

void mux_music_fade_out(const int ms) {
    Mix_FadeOutMusic(ms);
}

void mux_music_halt(void) {
    Mix_HaltMusic();
}

void mux_music_pause(void) {
    Mix_PauseMusic();
}

void mux_music_resume(void) {
    Mix_ResumeMusic();
}

bool mux_music_playing(void) {
    return Mix_PlayingMusic() != 0;
}

void mux_music_volume(const int volume) {
    Mix_VolumeMusic(volume);
}

double mux_music_position(mux_music *music) {
    return music ? Mix_GetMusicPosition(music->music) : -1.0;
}

bool mux_music_seek(const double seconds) {
    return Mix_SetMusicPosition(seconds) == 0;
}

double mux_music_duration(mux_music *music) {
    return music ? Mix_MusicDuration(music->music) : -1.0;
}

void mux_music_finished(const mux_mix_done_fn fn) {
    Mix_HookMusicFinished(fn);
}

#endif
