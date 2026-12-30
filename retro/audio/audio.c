#include <common/compat/sdl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <common/platform/audio.h>
#include <common/runtime/init.h>
#include <common/runtime/log.h>
#include "../core/muxretro.h"
#include "../core/perf.h"
#include "../netplay/netplay.h"
#include "../settings/settings.h"

#define AUDIO_SCRATCH_FRAMES 4096
#define SAMPLE_FIFO_FRAMES   256
#define AUDIO_RING_FRAMES    65536

#define CORE_MIN_LATENCY_CEILING_MS 512

#define AUDIO_PERIOD_SAFE_FRAMES        512
#define AUDIO_PERIOD_SETTLE_MS          3000
#define AUDIO_PERIOD_UNDERRUN_TOLERANCE 8

#define AUDIO_DEVICE_DEFAULT_RATE 44100

#define AUDIO_FADE_IN_MS            8
#define AUDIO_UNDERRUN_RAMP_MS      1
#define AUDIO_RESUME_PREFILL_MIN_MS 20
#define AUDIO_RESUME_PREFILL_MAX_MS 256

#define FLOOR_HOLD_MS         10000
#define FLOOR_HOLD_MAX_MS     160000
#define FLOOR_MARGIN_PERIODS  2.0
#define FLOOR_DRAIN_THRESHOLD 1.15
#define FLOOR_DRAIN_RATE      0.010

#define DRC_INTEGRAL_DIVISOR 500.0
#define DRC_FILL_SMOOTHING   0.05
#define DRC_OUT_FRAMES       1024
#define DRC_PHASE_ONE        UINT64_C(281474976710656)

#define PICKLES_BURST_RECOVERY_MIN 0.015
#define PICKLES_BURST_RECOVERY_MAX 0.020

#define HEADROOM_MAX_WAIT_MS 4
#define HEADROOM_SMOOTHING   0.25

#define HEADROOM_BACKPRESSURE_RATIO 2
#define HEADROOM_RECOVERY_QUEUE_MS  1000

#define AUDIO_WRITE_BACKPRESSURE_MAX_MS 100
#define CORE_PACED_CATCHUP_SECONDS      0.1
#define CORE_PACED_PULL                 0.02
#define HEADROOM_FORCED_WAIT_MS         20

#define CONTENT_FPS_SMOOTHING 0.25
#define CONTENT_FPS_MIN       20.0
#define CONTENT_FPS_MAX       130.0

#define CONTENT_FPS_SNAP_TOLERANCE 0.06
#define CONTENT_FPS_LOCK_WINDOWS   2
#define CONTENT_FPS_WINDOW_FRAMES  60

#define CONTENT_QUANTUM_SMOOTHING  0.25
#define CONTENT_HALF_RATE_ENTER_HZ 42.0
#define CONTENT_HALF_RATE_LEAVE_HZ 48.0

static SDL_AudioDeviceID audio_dev = 0;

static int opened_freq = 0;
static int opened_channels = 0;
static int opened_period_frames = 0;
static int requested_period_frames = 0;
static int period_floor_frames = 0;
static uint32_t opened_at_ms = 0;
static int device_paused = 0;
static int resume_pending = 0;
static int audio_muted = 0;

static double core_native_rate = 48000.0;
static SDL_AudioStream *resampler = NULL;

static struct {
    pthread_t warm_thread;
    pthread_t open_thread;
    int warming;
    int opening;
    int want_freq;
    int want_period;
    SDL_AudioDeviceID device;
    SDL_AudioSpec have;
    int have_period;
} early;

static void SDLCALL audio_callback(void *userdata, Uint8 *stream, int len);

#if MU_SDL_MAJOR == 3
static SDL_AudioStream *device_stream = NULL;
static Uint8 *device_buffer = NULL;
static int device_buffer_size = 0;

static void SDLCALL device_pull(void *userdata, SDL_AudioStream *stream, const int additional, const int total) {
    (void) total;
    if (additional <= 0) return;

    if (additional > device_buffer_size) {
        Uint8 *grown = realloc(device_buffer, (size_t) additional);
        if (!grown) return;
        device_buffer = grown;
        device_buffer_size = additional;
    }

    audio_callback(userdata, device_buffer, additional);
    SDL_PutAudioStreamData(stream, device_buffer, additional);
}

static SDL_AudioDeviceID
device_open(const SDL_AudioSpec *want, const int period, SDL_AudioSpec *have, int *have_period) {
    char frames[16];
    SDL_snprintf(frames, sizeof(frames), "%d", period);
    SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, frames);

    device_stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, want, device_pull, NULL);
    if (!device_stream) return 0;

    const SDL_AudioDeviceID device = SDL_GetAudioStreamDevice(device_stream);
    SDL_AudioSpec device_spec;
    int device_frames = 0;
    *have = *want;
    *have_period = period;
    if (SDL_GetAudioDeviceFormat(device, &device_spec, &device_frames)) {
        have->freq = device_spec.freq;
        if (device_frames > 0) *have_period = device_frames;
        SDL_AudioSpec stream_out = *want;
        stream_out.freq = have->freq;
        SDL_SetAudioStreamFormat(device_stream, NULL, &stream_out);
    }

    return device;
}

static void device_close(void) {
    if (device_stream) SDL_DestroyAudioStream(device_stream);
    device_stream = NULL;
    free(device_buffer);
    device_buffer = NULL;
    device_buffer_size = 0;
}

static void device_lock(void) {
    SDL_LockAudioStream(device_stream);
}

static void device_unlock(void) {
    SDL_UnlockAudioStream(device_stream);
}

static void device_pause(const int pause) {
    if (pause) {
        SDL_PauseAudioStreamDevice(device_stream);
    } else {
        SDL_ResumeAudioStreamDevice(device_stream);
    }
}
#else
static SDL_AudioDeviceID
device_open(const SDL_AudioSpec *want, const int period, SDL_AudioSpec *have, int *have_period) {
    SDL_AudioSpec request = *want;
    request.samples = (Uint16) period;
    request.callback = audio_callback;
    request.userdata = NULL;

    const SDL_AudioDeviceID device = SDL_OpenAudioDevice(NULL, 0, &request, have, SDL_AUDIO_ALLOW_SAMPLES_CHANGE);
    if (device) *have_period = (int) have->samples;
    return device;
}

static void device_close(void) {
    SDL_CloseAudioDevice(audio_dev);
}

static void device_lock(void) {
    SDL_LockAudioDevice(audio_dev);
}

static void device_unlock(void) {
    SDL_UnlockAudioDevice(audio_dev);
}

static void device_pause(const int pause) {
    SDL_PauseAudioDevice(audio_dev, pause);
}
#endif

static uint64_t submitted_frames = 0;
static double content_fps_ema = 0.0;
static unsigned content_fps_samples = 0;
static double content_fps_locked = 0.0;
static double content_fps_candidate = 0.0;
static unsigned content_fps_agree = 0;
static uint64_t content_pending_core_frames = 0;
static uint64_t content_window_core_frames = 0;
static uint64_t content_window_audio_frames = 0;
static double content_quantum_fps = 0.0;
static int content_half_rate = 0;

static int16_t scratch_buf[AUDIO_SCRATCH_FRAMES * 2];
static uint8_t resample_buf[AUDIO_SCRATCH_FRAMES * 2 * sizeof(int16_t)];

static int16_t sample_fifo[SAMPLE_FIFO_FRAMES * 2];
static size_t sample_fifo_count = 0;

static uint64_t single_sample_calls = 0;
static uint64_t single_sample_flushes = 0;
static size_t single_sample_max_batch = 0;

static int16_t audio_ring[AUDIO_RING_FRAMES * 2];
static _Atomic uint32_t ring_write_index = 0;
static _Atomic uint32_t ring_read_index = 0;
static _Atomic uint32_t underrun_count = 0;
static _Atomic uint32_t underrun_event_count = 0;
static _Atomic uint64_t underrun_missing_frames = 0;
static _Atomic int underrun_active = 0;
static _Atomic uint32_t ring_trough_frames = UINT32_MAX;
static uint64_t dropped_frames = 0;
static uint64_t latency_recovery_frames = 0;
static uint64_t latency_recovery_count = 0;
static uint64_t batch_calls = 0;

static uint64_t audio_backpressure_waits = 0;
static int core_paced = 0;
static pthread_t core_paced_owner;
static double core_paced_deadline = 0.0;
static uint64_t audio_backpressure_wait_ms = 0;
static size_t batch_peak_frames = 0;

static _Atomic uint32_t fade_in_remaining = 0;
static _Atomic uint32_t fade_in_total = 0;
static uint32_t fade_in_frames = 0;
static uint32_t underrun_ramp_frames = 0;

static double drc_bias = 0.0;
static double drc_fill_avg = -1.0;
static double headroom_queued_avg = -1.0;
static double drc_ratio = 1.0;
static double drc_rate_step = 1.0;
static double drc_limit = 0.0;
static int pickles_burst_recovery_active = 0;
static uint64_t pickles_burst_recovery_count = 0;
static double pickles_burst_recovery_peak = 0.0;
static uint64_t drc_phase_q48 = 0;
static int16_t drc_prev_l = 0;
static int16_t drc_prev_r = 0;
static int drc_primed = 0;
static double audio_speed_multiplier = 1.0;
static float speed_filter_alpha = 1.0f;
static float speed_filter_l = 0.0f;
static float speed_filter_r = 0.0f;
static int16_t drc_out_buf[DRC_OUT_FRAMES * 2];
static uint64_t drc_input_frames = 0;
static uint64_t drc_output_frames = 0;

static const double latency_profile_periods[audio_latency_count][2] = {
    [audio_latency_low] = {2.0, 3.0},
    [audio_latency_balanced] = {3.0, 5.0},
    [audio_latency_compat] = {6.0, 8.0},
};

static uint32_t pending_min_latency_ms = 0;
static int min_latency_pending = 0;
static uint32_t active_min_latency_ms = 0;
static uint32_t frontend_latency_floor_ms = 0;
static uint32_t adaptive_floor_ms = 0;
static double adaptive_dip_ms = 0.0;
static double adaptive_level_ms = -1.0;
static uint32_t adaptive_hold_ms = FLOOR_HOLD_MS;
static uint32_t adaptive_since_ms = 0;
static uint32_t adaptive_underrun_events = 0;
static uint32_t catchup_floor_ms = 0;
static uint32_t catchup_reserve_ms = 0;

static retro_audio_buffer_status_callback_t buffer_status_cb = NULL;
static uint32_t last_queued_ms_sample = 0;
static int last_queued_ms_valid = 0;

static void audio_bridge_maybe_finish_resume(void);

static int16_t *ui_sound_data[sound_total];
static uint32_t ui_sound_frames[sound_total];
static int ui_sound_type = 0;
static int ui_loaded_type = 0;
static int ui_loaded_freq = 0;
static const int16_t *ui_voice = NULL;
static uint32_t ui_voice_frames = 0;
static uint32_t ui_voice_pos = 0;
static volatile int ui_only = 0;

static void ui_mix(int16_t *out, const uint32_t frames) {
    if (!ui_voice) return;

    uint32_t count = ui_voice_frames - ui_voice_pos;
    if (count > frames) count = frames;

    const int16_t *src = ui_voice + (size_t) ui_voice_pos * 2;
    for (uint32_t i = 0; i < count * 2; i++) {
        const int32_t mixed = (int32_t) out[i] + src[i];
        out[i] = (int16_t) (mixed > INT16_MAX ? INT16_MAX : mixed < INT16_MIN ? INT16_MIN : mixed);
    }

    ui_voice_pos += count;
    if (ui_voice_pos >= ui_voice_frames) ui_voice = NULL;
}

static void ui_sound_play(const int sound) {
    if (!audio_dev || !ui_sound_data[sound]) return;

    device_lock();
    ui_voice = ui_sound_data[sound];
    ui_voice_frames = ui_sound_frames[sound];
    ui_voice_pos = 0;
    device_unlock();

    if (device_paused && !ui_only) {
        ui_only = 1;
        device_pause(0);
    }
}

static void ui_settle(void) {
    if (!ui_only) return;

    device_lock();
    const int playing = ui_voice != NULL;
    device_unlock();
    if (playing) return;

    device_pause(1);
    ui_only = 0;
}

static SDL_Thread *ui_sound_loader = NULL;

static void ui_sounds_wait(void) {
    if (!ui_sound_loader) return;
    SDL_WaitThread(ui_sound_loader, NULL);
    ui_sound_loader = NULL;
}

static void ui_sounds_free(void) {
    ui_sounds_wait();
    audio_set_sound_hook(NULL);
    fe_snd = 0;
    ui_loaded_type = 0;
    ui_loaded_freq = 0;

    for (int i = 0; i < sound_total; i++) {
        SDL_free(ui_sound_data[i]);
        ui_sound_data[i] = NULL;
        ui_sound_frames[i] = 0;
    }
}

static int ui_sounds_decode(void *background) {
    if (background) SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW);
    int loaded = 0;
    for (int i = 0; i < sound_total; i++) {
        char path[MAX_BUFFER_SIZE];
        if (!sound_file_path(ui_sound_type, i, path, sizeof(path))) continue;

        SDL_AudioSpec spec;
        Uint8 *wav = NULL;
        Uint32 wav_len = 0;
        if (!SDL_LoadWAV(path, &spec, &wav, &wav_len)) continue;

        const SDL_AudioSpec target = {.format = SDL_AUDIO_S16, .channels = 2, .freq = opened_freq};
        Uint8 *converted = NULL;
        int converted_len = 0;

        if (SDL_ConvertAudioSamples(&spec, wav, (int) wav_len, &target, &converted, &converted_len)) {
            device_lock();
            ui_sound_data[i] = (int16_t *) converted;
            ui_sound_frames[i] = (uint32_t) converted_len / (2 * sizeof(int16_t));
            device_unlock();
            loaded++;
        }

        SDL_free(wav);
    }

    LOG_INFO(mux_module, "Loaded %d interface sound(s) at %d Hz", loaded, opened_freq);
    return 0;
}

static void ui_sounds_load(void) {
    if (ui_sound_type && opened_freq && ui_loaded_type == ui_sound_type && ui_loaded_freq == opened_freq) return;

    ui_sounds_free();
    if (!ui_sound_type || !opened_freq) return;

    ui_loaded_type = ui_sound_type;
    ui_loaded_freq = opened_freq;
    fe_snd = 1;
    audio_set_sound_hook(ui_sound_play);
    ui_sound_loader = SDL_CreateThread(ui_sounds_decode, "ui-sounds", &ui_sound_type);
    if (!ui_sound_loader) ui_sounds_decode(NULL);
}

void audio_bridge_load_ui_sounds(const int sound_type) {
    ui_sound_type = sound_type;
    ui_sounds_load();
}

static int16_t scale_sample(const int16_t sample) {
    const int32_t scaled = (int32_t) sample * session_settings.volume / 100;

    if (scaled > INT16_MAX) return INT16_MAX;
    if (scaled < INT16_MIN) return INT16_MIN;

    return (int16_t) scaled;
}

typedef struct {
    float prev_in;
    float prev_out;
} audio_filter_state_t;

static audio_filter_state_t filter_state_l = {0};
static audio_filter_state_t filter_state_r = {0};
static float filter_coeff = 0.0f;

static void audio_filter_recompute(void) {
    double cutoff_hz;
    switch (session_settings.audio_filter) {
        case audio_filter_low_pass:
            cutoff_hz = 8000.0;
            break;
        case audio_filter_high_pass:
            cutoff_hz = 400.0;
            break;
        default:
            filter_coeff = 0.0f;
            return;
    }

    const double freq = core_native_rate > 0.0 ? core_native_rate : (double) AUDIO_DEVICE_DEFAULT_RATE;
    const double dt = 1.0 / freq;
    const double rc = 1.0 / (2.0 * 3.14159265358979323846 * cutoff_hz);

    filter_coeff = (float) (session_settings.audio_filter == audio_filter_high_pass ? rc / (rc + dt) : dt / (rc + dt));
}

static void audio_filter_reset(void) {
    filter_state_l.prev_in = 0.0f;
    filter_state_l.prev_out = 0.0f;
    filter_state_r.prev_in = 0.0f;
    filter_state_r.prev_out = 0.0f;
}

static int16_t apply_audio_filter(const int16_t sample, audio_filter_state_t *st, const int high_pass) {
    const float in = sample;
    float out;

    if (high_pass) {
        out = filter_coeff * (st->prev_out + in - st->prev_in);
    } else {
        out = st->prev_out + filter_coeff * (in - st->prev_out);
    }

    st->prev_in = in;
    st->prev_out = out;

    if (out > 32767.0f) out = 32767.0f;
    if (out < -32768.0f) out = -32768.0f;
    return (int16_t) out;
}

void audio_bridge_apply_filter(void) {
    audio_filter_recompute();
    audio_filter_reset();
}

static void free_resampler(void) {
    if (resampler) {
        SDL_DestroyAudioStream(resampler);
        resampler = NULL;
    }
}

static void drc_reset_stream(void) {
    drc_phase_q48 = 0;
    drc_prev_l = 0;
    drc_prev_r = 0;
    drc_primed = 0;
    speed_filter_l = 0.0f;
    speed_filter_r = 0.0f;
}

static size_t ring_write_frames(const int16_t *src, const size_t frames) {
    const uint32_t write_idx = ring_write_index;
    const uint32_t read_idx = ring_read_index;
    const uint32_t occupied = write_idx - read_idx;
    const uint32_t free_frames = AUDIO_RING_FRAMES - occupied;

    const size_t to_write = frames > free_frames ? free_frames : frames;
    const uint32_t start = write_idx & (AUDIO_RING_FRAMES - 1);
    const size_t first = to_write < AUDIO_RING_FRAMES - start ? to_write : AUDIO_RING_FRAMES - start;
    const size_t second = to_write - first;

    memcpy(audio_ring + (size_t) start * 2, src, first * 2 * sizeof(int16_t));
    if (second > 0) memcpy(audio_ring, src + first * 2, second * 2 * sizeof(int16_t));
    if (to_write < frames) dropped_frames += frames - to_write;

    ring_write_index = write_idx + (uint32_t) to_write;
    return to_write;
}

static void SDLCALL audio_callback(void *userdata, Uint8 *stream, const int len) {
    (void) userdata;

    const uint32_t requested = (uint32_t) len / (2 * sizeof(int16_t));

    if (ui_only) {
        memset(stream, 0, (size_t) len);
        ui_mix((int16_t *) stream, requested);
        return;
    }

    const uint32_t write_idx = ring_write_index;
    const uint32_t read_idx = ring_read_index;
    const uint32_t available = write_idx - read_idx;

    const uint32_t to_read = available < requested ? available : requested;
    int16_t *out = (int16_t *) stream;

    static int16_t last_l = 0;
    static int16_t last_r = 0;

    const uint32_t fade_started = fade_in_remaining;
    const uint32_t fade_total = fade_in_total;
    uint32_t fade_remaining = fade_started;

    if (fade_remaining == 0 || fade_total == 0) {
        const uint32_t start = read_idx & (AUDIO_RING_FRAMES - 1);
        const uint32_t first = to_read < AUDIO_RING_FRAMES - start ? to_read : AUDIO_RING_FRAMES - start;
        const uint32_t second = to_read - first;

        memcpy(out, audio_ring + (size_t) start * 2, (size_t) first * 2 * sizeof(int16_t));
        if (second > 0) memcpy(out + (size_t) first * 2, audio_ring, (size_t) second * 2 * sizeof(int16_t));
    } else {
        for (uint32_t i = 0; i < to_read; i++) {
            const uint32_t pos = (read_idx + i) & (AUDIO_RING_FRAMES - 1);
            int16_t l = audio_ring[pos * 2 + 0];
            int16_t r = audio_ring[pos * 2 + 1];

            if (fade_remaining > 0) {
                const int32_t step = (int32_t) (fade_total - fade_remaining + 1);
                l = (int16_t) ((int32_t) l * step / (int32_t) fade_total);
                r = (int16_t) ((int32_t) r * step / (int32_t) fade_total);
                fade_remaining--;
            }

            out[i * 2 + 0] = l;
            out[i * 2 + 1] = r;
        }
    }

    if (fade_started > 0) fade_in_remaining = fade_remaining;

    if (to_read > 0) {
        last_l = out[(to_read - 1) * 2 + 0];
        last_r = out[(to_read - 1) * 2 + 1];
    }

    if (to_read < requested) {
        const uint32_t missing = requested - to_read;
        const uint32_t ramp = missing < underrun_ramp_frames ? missing : underrun_ramp_frames;

        for (uint32_t i = 0; i < ramp; i++) {
            const int32_t gain = (int32_t) (ramp - i);
            out[(to_read + i) * 2 + 0] = (int16_t) ((int32_t) last_l * gain / (int32_t) ramp);
            out[(to_read + i) * 2 + 1] = (int16_t) ((int32_t) last_r * gain / (int32_t) ramp);
        }

        if (missing > ramp) memset(out + (to_read + ramp) * 2, 0, (size_t) (missing - ramp) * 2 * sizeof(int16_t));

        last_l = 0;
        last_r = 0;

        fade_in_total = fade_in_frames;
        fade_in_remaining = fade_in_frames;
        if (!underrun_active) {
            underrun_active = 1;
            underrun_event_count++;
        }
        underrun_missing_frames += missing;
        underrun_count++;
    } else {
        underrun_active = 0;
    }

    ring_read_index = read_idx + to_read;
    if (available - to_read < ring_trough_frames) ring_trough_frames = available - to_read;
    ui_mix(out, requested);
}

static int16_t drc_interpolate_q48(const int16_t previous, const int16_t current, const uint64_t phase) {
    const uint32_t fraction = (uint32_t) (phase >> 16);
    const int32_t diff = (int32_t) current - (int32_t) previous;
    const uint64_t product = (uint64_t) (uint32_t) diff * fraction;
    const uint32_t high = (uint32_t) (product >> 32) - (diff < 0 ? fraction : 0);
    int32_t sample = (int32_t) previous + (int32_t) high;
    if (sample < 0 && (uint32_t) product) sample++;
    return (int16_t) sample;
}

static void drc_write_frames(const int16_t *src, const size_t frames) {
    size_t out_count = 0;

    if (drc_ratio < 0.5) drc_ratio = 0.5;
    double effective_ratio = drc_ratio * audio_speed_multiplier * drc_rate_step;
    if (effective_ratio < 0.0625) effective_ratio = 0.0625;
    if (effective_ratio > 16.0) effective_ratio = 16.0;
    const uint64_t step_q48 = (uint64_t) (effective_ratio * (double) DRC_PHASE_ONE + 0.5);
    drc_input_frames += frames;

    const int speed_filter = audio_speed_multiplier > 1.0001;

    for (size_t i = 0; i < frames; i++) {
        int16_t cur_l = src[i * 2 + 0];
        int16_t cur_r = src[i * 2 + 1];

        if (speed_filter) {
            speed_filter_l += speed_filter_alpha * ((float) cur_l - speed_filter_l);
            speed_filter_r += speed_filter_alpha * ((float) cur_r - speed_filter_r);
            cur_l = (int16_t) speed_filter_l;
            cur_r = (int16_t) speed_filter_r;
        }

        if (!drc_primed) {
            drc_prev_l = cur_l;
            drc_prev_r = cur_r;
            drc_primed = 1;
        }

        while (drc_phase_q48 < DRC_PHASE_ONE) {
            drc_out_buf[out_count * 2 + 0] = drc_interpolate_q48(drc_prev_l, cur_l, drc_phase_q48);
            drc_out_buf[out_count * 2 + 1] = drc_interpolate_q48(drc_prev_r, cur_r, drc_phase_q48);

            drc_phase_q48 += step_q48;

            if (++out_count == DRC_OUT_FRAMES) {
                ring_write_frames(drc_out_buf, out_count);
                drc_output_frames += out_count;
                out_count = 0;
            }
        }

        drc_phase_q48 -= DRC_PHASE_ONE;
        drc_prev_l = cur_l;
        drc_prev_r = cur_r;
    }

    if (!speed_filter && frames > 0) {
        speed_filter_l = (float) src[frames * 2 - 2];
        speed_filter_r = (float) src[frames * 2 - 1];
    }

    if (out_count > 0) {
        ring_write_frames(drc_out_buf, out_count);
        drc_output_frames += out_count;
    }
}

static void queue_samples(const int16_t *data, const size_t frames) {
    if (!resampler) {
        drc_write_frames(data, frames);
        return;
    }

    const int bytes = (int) (frames * 2 * sizeof(int16_t));
    if (!SDL_PutAudioStreamData(resampler, data, bytes)) return;

    int avail;
    while ((avail = SDL_GetAudioStreamAvailable(resampler)) > 0) {
        const int chunk = avail > (int) sizeof(resample_buf) ? (int) sizeof(resample_buf) : avail;
        const int got = SDL_GetAudioStreamData(resampler, resample_buf, chunk);
        if (got <= 0) break;
        drc_write_frames((const int16_t *) resample_buf, (size_t) got / (2 * sizeof(int16_t)));
    }
}

static void submit_audio_frames(const int16_t *data, const size_t frames) {
    submitted_frames += frames;

    const int need_volume = session_settings.volume != 100;
    const int need_filter = session_settings.audio_filter != audio_filter_none;

    if (!need_volume && !need_filter) {
        queue_samples(data, frames);
        return;
    }

    const int high_pass = session_settings.audio_filter == audio_filter_high_pass;

    size_t remaining = frames;
    const int16_t *src = data;

    while (remaining > 0) {
        const size_t chunk = remaining > AUDIO_SCRATCH_FRAMES ? AUDIO_SCRATCH_FRAMES : remaining;

        for (size_t i = 0; i < chunk; i++) {
            int16_t l = src[i * 2 + 0];
            int16_t r = src[i * 2 + 1];

            if (need_volume) {
                l = scale_sample(l);
                r = scale_sample(r);
            }

            if (need_filter) {
                l = apply_audio_filter(l, &filter_state_l, high_pass);
                r = apply_audio_filter(r, &filter_state_r, high_pass);
            }

            scratch_buf[i * 2 + 0] = l;
            scratch_buf[i * 2 + 1] = r;
        }

        queue_samples(scratch_buf, chunk);
        src += chunk * 2;
        remaining -= chunk;
    }
}

void audio_bridge_set_core_paced(const int paced) {
    core_paced = paced;
    core_paced_owner = pthread_self();
    core_paced_deadline = 0.0;
}

int audio_bridge_core_paced(void) {
    return core_paced;
}

static int core_paced_thread(void) {
    return core_paced && !pthread_equal(pthread_self(), core_paced_owner);
}

static double core_paced_pull(void) {
    const double target = (double) audio_bridge_target_ms();
    if (target <= 0.0) return 1.0;

    double lead = ((double) audio_bridge_queued_ms() - target) / target;
    if (lead > 1.0) lead = 1.0;
    return 1.0 + lead * CORE_PACED_PULL;
}

static void core_paced_clock_wait(const size_t frames, const double pull) {
    if (core_native_rate <= 0.0 || audio_speed_multiplier <= 0.0) return;

    const double frequency = (double) SDL_GetPerformanceFrequency();
    const double now = (double) SDL_GetPerformanceCounter();
    const double period = (double) frames / core_native_rate / audio_speed_multiplier * frequency * pull;
    if (core_paced_deadline < now - frequency * CORE_PACED_CATCHUP_SECONDS) core_paced_deadline = now;

    core_paced_deadline += period;
    frame_pacer_rest_until((uint64_t) core_paced_deadline);
}

static void core_paced_wait_below(const uint32_t ceiling_ms) {
    const uint32_t started = SDL_GetTicks();
    while (SDL_GetTicks() - started < AUDIO_WRITE_BACKPRESSURE_MAX_MS) {
        const int held = device_paused && !resume_pending;
        if (!held && audio_bridge_queued_ms() <= ceiling_ms) return;
        SDL_Delay(1);
    }
}

static void core_paced_wait(const size_t frames) {
    if (audio_speed_multiplier > 1.0001) return;
    if (!audio_dev || audio_muted || opened_freq == 0) {
        core_paced_clock_wait(frames, 1.0);
        return;
    }

    const uint32_t high = audio_bridge_high_water_ms();
    if (device_paused || resume_pending) {
        const uint32_t prefill = audio_bridge_prefill_target_ms();
        core_paced_wait_below(prefill > high ? prefill : high);
        core_paced_deadline = 0.0;
        return;
    }

    if (audio_bridge_queued_ms() < audio_bridge_low_water_ms() / 2) {
        core_paced_deadline = 0.0;
        return;
    }

    core_paced_clock_wait(frames, core_paced_pull());
    core_paced_wait_below(high);
}

static void audio_write_wait_for_room(void) {
    if (!session_settings.speed_limiter) return;
    if (!audio_dev || audio_muted || device_paused || resume_pending || opened_freq == 0 || netplay_is_active()) return;
    if (audio_speed_multiplier > 1.0001) return;

    const uint32_t ceiling = audio_bridge_backpressure_ceiling_ms();
    if (ceiling == 0 || audio_bridge_queued_ms() <= ceiling) return;

    audio_backpressure_waits++;

    const uint64_t wait_start = perf_begin();
    const uint32_t started = SDL_GetTicks();
    while (audio_bridge_queued_ms() > ceiling && SDL_GetTicks() - started < AUDIO_WRITE_BACKPRESSURE_MAX_MS)
        SDL_Delay(1);
    audio_backpressure_wait_ms += SDL_GetTicks() - started;
    perf_end(perf_stage_audio_backpressure, wait_start);
}

uint64_t audio_bridge_backpressure_waits(void) {
    return audio_backpressure_waits;
}

uint64_t audio_bridge_backpressure_wait_ms(void) {
    return audio_backpressure_wait_ms;
}

void audio_bridge_flush_sample_fifo(void) {
    if (sample_fifo_count == 0) return;

    if (audio_dev && !audio_muted) {
        submit_audio_frames(sample_fifo, sample_fifo_count);
        audio_write_wait_for_room();

        single_sample_flushes++;
        if (sample_fifo_count > single_sample_max_batch) single_sample_max_batch = sample_fifo_count;
    }

    sample_fifo_count = 0;
}

void audio_bridge_discard_sample_fifo(void) {
    sample_fifo_count = 0;
}

static int requested_rate(void) {
    return session_settings.sample_rate > 0 ? session_settings.sample_rate : AUDIO_DEVICE_DEFAULT_RATE;
}

static int requested_period(void) {
    const int period = session_settings.audio_period_frames > 0 ? session_settings.audio_period_frames : 512;
    return period_floor_frames > period ? period_floor_frames : period;
}

static void *start_subsystem(void *arg) {
    (void) arg;
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) LOG_WARN(mux_module, "Early audio start failed: %s", SDL_GetError());
    return NULL;
}

static void *open_device(void *arg) {
    (void) arg;
    if (early.warming) pthread_join(early.warm_thread, NULL);
    early.warming = 0;
    if (!SDL_WasInit(SDL_INIT_AUDIO)) return NULL;

    SDL_AudioSpec want;
    memset(&want, 0, sizeof(want));
    want.freq = early.want_freq;
    want.format = SDL_AUDIO_S16;
    want.channels = 2;
    early.device = device_open(&want, early.want_period, &early.have, &early.have_period);
    return NULL;
}

void audio_bridge_warm_up(void) {
    early.warming = pthread_create(&early.warm_thread, NULL, start_subsystem, NULL) == 0;
}

void audio_bridge_open_early(void) {
    early.want_freq = requested_rate();
    early.want_period = requested_period();
    early.opening = pthread_create(&early.open_thread, NULL, open_device, NULL) == 0;
}

static void finish_early_open(void) {
    if (early.opening) pthread_join(early.open_thread, NULL);
    early.opening = 0;
    if (early.warming) pthread_join(early.warm_thread, NULL);
    early.warming = 0;
}

static int take_early_device(const int freq, const int period, SDL_AudioSpec *have, int *have_period) {
    if (!early.device) return 0;

    audio_dev = early.device;
    early.device = 0;
    if (early.want_freq == freq && early.want_period == period) {
        *have = early.have;
        *have_period = early.have_period;
        return 1;
    }

    device_close();
    audio_dev = 0;
    return 0;
}

int audio_bridge_open(const double core_sample_rate) {
    core_native_rate = core_sample_rate;
    finish_early_open();

    SDL_AudioSpec want;
    SDL_AudioSpec have;
    memset(&want, 0, sizeof(want));
    memset(&have, 0, sizeof(have));

    if (!SDL_WasInit(SDL_INIT_AUDIO) && !SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        LOG_ERROR(mux_module, "Failed to init SDL audio subsystem: %s", SDL_GetError());
        return -1;
    }

    want.freq = requested_rate();
    want.format = SDL_AUDIO_S16;
    want.channels = 2;

    const int want_period = requested_period();
    requested_period_frames = want_period;

    int have_period = 0;
    if (!take_early_device(want.freq, want_period, &have, &have_period))
        audio_dev = device_open(&want, want_period, &have, &have_period);
    if (audio_dev == 0) {
        LOG_ERROR(mux_module, "Failed to open audio device: %s", SDL_GetError());
        return -1;
    }

    opened_freq = have.freq;
    opened_channels = have.channels;
    opened_period_frames = have_period;

    fade_in_frames = (uint32_t) opened_freq * AUDIO_FADE_IN_MS / 1000;
    underrun_ramp_frames = (uint32_t) opened_freq * AUDIO_UNDERRUN_RAMP_MS / 1000;
    if (underrun_ramp_frames == 0) underrun_ramp_frames = 1;

    audio_filter_recompute();
    audio_filter_reset();

    ring_write_index = 0;
    ring_read_index = 0;
    underrun_count = 0;
    underrun_event_count = 0;
    underrun_missing_frames = 0;
    adaptive_underrun_events = 0;
    ring_trough_frames = UINT32_MAX;
    underrun_active = 0;
    opened_at_ms = SDL_GetTicks();
    fade_in_remaining = 0;
    fade_in_total = 0;

    drc_bias = 0.0;
    drc_fill_avg = -1.0;
    adaptive_level_ms = -1.0;
    headroom_queued_avg = -1.0;
    drc_ratio = 1.0;
    drc_limit = 0.0;
    pickles_burst_recovery_active = 0;
    pickles_burst_recovery_count = 0;
    pickles_burst_recovery_peak = 0.0;
    drc_reset_stream();
    drc_input_frames = 0;
    drc_output_frames = 0;

    submitted_frames = 0;
    content_fps_ema = 0.0;
    content_fps_samples = 0;
    content_fps_locked = 0.0;
    content_fps_candidate = 0.0;
    content_fps_agree = 0;
    content_pending_core_frames = 0;
    content_window_core_frames = 0;
    content_window_audio_frames = 0;
    content_quantum_fps = 0.0;
    content_half_rate = 0;

    free_resampler();
    drc_rate_step = core_sample_rate > (double) have.freq ? 1.0 : core_sample_rate / (double) have.freq;
    if (core_sample_rate > (double) have.freq) {
        const SDL_AudioSpec resample_in = {.format = SDL_AUDIO_S16, .channels = 2, .freq = (int) core_sample_rate};
        const SDL_AudioSpec resample_out = {.format = SDL_AUDIO_S16, .channels = 2, .freq = have.freq};
        resampler = SDL_CreateAudioStream(&resample_in, &resample_out);
        if (!resampler) {
            LOG_ERROR(
                mux_module, "Failed to create audio resampler (%d -> %d Hz): %s", (int) core_sample_rate, have.freq,
                SDL_GetError()
            );
        }
    }

    device_pause(1);
    device_paused = 1;
    resume_pending = 1;

    if (ui_sound_type) ui_sounds_load();

    LOG_SUCCESS(
        mux_module, "Audio device opened at %d Hz (core native %d Hz), period %d frames", have.freq,
        (int) core_sample_rate, opened_period_frames
    );

    return 0;
}

static void close_device(void) {
    finish_early_open();
    if (early.device) {
        audio_dev = early.device;
        early.device = 0;
    }

    ui_sounds_wait();
    if (audio_dev) {
        device_close();
        audio_dev = 0;
    }

    ui_voice = NULL;
    ui_only = 0;

    free_resampler();

    opened_freq = 0;
    opened_channels = 0;
    opened_period_frames = 0;
    device_paused = 0;
    resume_pending = 0;
    last_queued_ms_valid = 0;
}

void audio_bridge_apply_sample_rate(void) {
    if (!audio_dev) return;
    audio_bridge_discard_sample_fifo();
    close_device();
    audio_bridge_open(core_native_rate);
}

void audio_bridge_reconfigure_rate(const double new_core_rate) {
    if (new_core_rate <= 0.0 || !audio_dev) return;

    // Reopening the device is slow, so only do it when the rate really moved
    if ((int) new_core_rate == (int) core_native_rate) return;

    core_native_rate = new_core_rate;
    audio_bridge_apply_sample_rate();
}

void audio_bridge_close(void) {
    if (single_sample_calls > 0) {
        LOG_DEBUG(
            mux_module, "Core used single-sample audio: %llu calls, %llu flushes, avg batch %.1f, max batch %zu",
            (unsigned long long) single_sample_calls, (unsigned long long) single_sample_flushes,
            single_sample_flushes ? (double) single_sample_calls / (double) single_sample_flushes : 0.0,
            single_sample_max_batch
        );
    }

    const uint32_t underruns = underrun_count;
    if (underruns > 0) LOG_DEBUG(mux_module, "Audio ring underran %u time(s) this session", underruns);

    if (dropped_frames > 0)
        LOG_WARN(
            mux_module, "Audio ring overran and discarded %llu frame(s) this session (%.2f seconds of sound)",
            (unsigned long long) dropped_frames, opened_freq > 0 ? (double) dropped_frames / (double) opened_freq : 0.0
        );

    LOG_DEBUG(mux_module, "Audio rate control settled at %+.3f%% correction", (1.0 - drc_ratio) * 100.0);

    audio_bridge_discard_sample_fifo();
    close_device();
    ui_sounds_free();

    if (SDL_WasInit(SDL_INIT_AUDIO)) SDL_QuitSubSystem(SDL_INIT_AUDIO);
}

static double snap_content_fps(const double raw) {
    static const double standard[] = {59.94, 50.0, 29.97, 25.0};

    double best = 0.0;
    double best_error = CONTENT_FPS_SNAP_TOLERANCE;

    for (size_t i = 0; i < sizeof(standard) / sizeof(standard[0]); i++) {
        const double diff = raw > standard[i] ? raw - standard[i] : standard[i] - raw;
        const double error = diff / standard[i];
        if (error < best_error) {
            best_error = error;
            best = standard[i];
        }
    }

    return best;
}

void audio_bridge_note_core_frames(const unsigned frames) {
    const uint64_t produced = submitted_frames;
    submitted_frames = 0;

    if (!frames) return;
    if (audio_muted || core_native_rate <= 0.0) {
        content_pending_core_frames = 0;
        return;
    }

    content_pending_core_frames += frames;
    if (!produced) return;

    const uint64_t observed_frames = content_pending_core_frames;
    content_pending_core_frames = 0;

    const double quantum = core_native_rate * (double) observed_frames / (double) produced;
    if (quantum >= CONTENT_FPS_MIN && quantum <= CONTENT_FPS_MAX) {
        content_quantum_fps = content_quantum_fps <= 0.0 ? quantum
                                                         : content_quantum_fps * (1.0 - CONTENT_QUANTUM_SMOOTHING)
                                                               + quantum * CONTENT_QUANTUM_SMOOTHING;

        const int was_half_rate = content_half_rate;
        if (!core_adapts_half_rate())
            content_half_rate = 0;
        else if (!content_half_rate && content_quantum_fps < CONTENT_HALF_RATE_ENTER_HZ)
            content_half_rate = 1;
        else if (content_half_rate && content_quantum_fps > CONTENT_HALF_RATE_LEAVE_HZ)
            content_half_rate = 0;

        if (content_half_rate != was_half_rate) {
            content_fps_ema = 0.0;
            content_fps_samples = 0;
            content_fps_locked = 0.0;
            content_fps_candidate = 0.0;
            content_fps_agree = 0;
            content_window_core_frames = 0;
            content_window_audio_frames = 0;
            LOG_INFO(
                mux_module, "Core audio quantum switched to %s-rate pacing (%.2f Hz)",
                content_half_rate ? "half" : "full", content_quantum_fps
            );
            video_bridge_apply_fps_limit();
        }
    }

    content_window_core_frames += observed_frames;
    content_window_audio_frames += produced;
    if (content_window_core_frames < CONTENT_FPS_WINDOW_FRAMES) return;

    const double window = core_native_rate * (double) content_window_core_frames / (double) content_window_audio_frames;
    content_window_core_frames = 0;
    content_window_audio_frames = 0;
    if (window < CONTENT_FPS_MIN || window > CONTENT_FPS_MAX) return;

    content_fps_ema = content_fps_ema <= 0.0
                          ? window
                          : content_fps_ema * (1.0 - CONTENT_FPS_SMOOTHING) + window * CONTENT_FPS_SMOOTHING;
    content_fps_samples++;

    LOG_DEBUG(
        mux_module, "Content rate window %.2f Hz, average %.2f Hz, locked %.2f Hz", window, content_fps_ema,
        content_fps_locked
    );

    if (content_fps_locked > 0.0) return;

    const double snapped = snap_content_fps(window);
    if (snapped <= 0.0) {
        content_fps_candidate = 0.0;
        content_fps_agree = 0;
        return;
    }

    if (snapped != content_fps_candidate) {
        content_fps_candidate = snapped;
        content_fps_agree = 1;
        return;
    }

    if (content_fps_agree < CONTENT_FPS_LOCK_WINDOWS) content_fps_agree++;
    if (content_fps_agree >= CONTENT_FPS_LOCK_WINDOWS && content_fps_locked != snapped) {
        content_fps_locked = snapped;
        LOG_INFO(mux_module, "Content rate locked at %.2f Hz", snapped);
        video_bridge_apply_fps_limit();
    }
}

double audio_bridge_locked_content_fps(void) {
    return content_fps_locked;
}

void audio_bridge_reset_content_rate(void) {
    submitted_frames = 0;
    content_fps_ema = 0.0;
    content_fps_samples = 0;
    content_fps_locked = 0.0;
    content_fps_candidate = 0.0;
    content_fps_agree = 0;
    content_pending_core_frames = 0;
    content_window_core_frames = 0;
    content_window_audio_frames = 0;
    content_quantum_fps = 0.0;
    content_half_rate = 0;
}

double audio_bridge_content_fps(void) {
    return content_fps_samples ? content_fps_ema : 0.0;
}

double audio_bridge_content_quantum_fps(void) {
    return content_quantum_fps;
}

double audio_bridge_core_pace_divisor(void) {
    return content_half_rate ? 2.0 : 1.0;
}

void audio_bridge_get_info(int *freq, int *channels) {
    *freq = opened_freq;
    *channels = opened_channels;
}

unsigned audio_bridge_target_sample_rate(void) {
    if (opened_freq > 0) return (unsigned) opened_freq;
    if (session_settings.sample_rate > 0) return (unsigned) session_settings.sample_rate;
    return AUDIO_DEVICE_DEFAULT_RATE;
}

int audio_bridge_is_active(void) {
    return audio_dev != 0;
}

int audio_bridge_is_prefilling(void) {
    return audio_dev != 0 && resume_pending;
}

static void audio_bridge_trigger_fade_in(void) {
    if (opened_freq == 0) return;

    fade_in_total = fade_in_frames;
    fade_in_remaining = fade_in_frames;
}

void audio_bridge_set_paused(const int pause) {
    if (!audio_dev) return;

    if (pause) {
        if (device_paused && !resume_pending) {
            ui_settle();
            return;
        }

        resume_pending = 0;
        device_paused = 1;
        if (ui_voice) {
            ui_only = 1;
        } else {
            device_pause(1);
        }
        audio_bridge_clear_queued();

        return;
    }

    if (!device_paused && !resume_pending) return;
    if (resume_pending) return;

    resume_pending = 1;
    audio_bridge_maybe_finish_resume();
}

void audio_bridge_set_muted(const int mute) {
    if (mute && !audio_muted) audio_bridge_discard_sample_fifo();
    audio_muted = mute;
}

uint64_t audio_bridge_dropped_frames(void) {
    return dropped_frames;
}

uint64_t audio_bridge_latency_recovery_frames(void) {
    return latency_recovery_frames;
}

uint64_t audio_bridge_latency_recovery_count(void) {
    return latency_recovery_count;
}

uint32_t audio_bridge_underrun_count(void) {
    return underrun_count;
}

uint32_t audio_bridge_underrun_event_count(void) {
    return underrun_event_count;
}

uint64_t audio_bridge_underrun_missing_frames(void) {
    return underrun_missing_frames;
}

double audio_bridge_rate_correction_percent(void) {
    return (drc_ratio - 1.0) * 100.0;
}

double audio_bridge_rate_limit_percent(void) {
    return drc_limit * 100.0;
}

int audio_bridge_pickles_burst_recovery_active(void) {
    return pickles_burst_recovery_active;
}

uint64_t audio_bridge_pickles_burst_recovery_count(void) {
    return pickles_burst_recovery_count;
}

double audio_bridge_pickles_burst_recovery_peak_percent(void) {
    return pickles_burst_recovery_peak * 100.0;
}

int audio_bridge_is_muted(void) {
    return audio_muted;
}

void audio_bridge_set_speed_multiplier(double multiplier) {
    if (multiplier < 0.125) multiplier = 0.125;
    if (multiplier > 8.0) multiplier = 8.0;
    if (multiplier == audio_speed_multiplier) return;
    audio_speed_multiplier = multiplier;
    speed_filter_alpha = multiplier > 1.0 ? (float) (2.0 / (multiplier + 1.0)) : 1.0f;
}

void audio_bridge_clear_queued(void) {
    audio_bridge_discard_sample_fifo();

    if (audio_dev) {
        device_lock();
        const uint32_t read_idx = ring_read_index;
        ring_write_index = read_idx;
        fade_in_remaining = 0;
        fade_in_total = 0;
        device_unlock();
    }

    if (resampler) SDL_ClearAudioStream(resampler);
    underrun_active = 0;
    ring_trough_frames = UINT32_MAX;
    last_queued_ms_valid = 0;

    drc_bias = 0.0;
    drc_fill_avg = -1.0;
    adaptive_level_ms = -1.0;
    headroom_queued_avg = -1.0;
    drc_ratio = 1.0;
    drc_limit = 0.0;
    pickles_burst_recovery_active = 0;
    drc_reset_stream();
    audio_filter_reset();
}

Uint32 audio_bridge_queued_ms(void) {
    if (!audio_dev || opened_freq == 0) return 0;

    const uint32_t write_idx = ring_write_index;
    const uint32_t read_idx = ring_read_index;
    const uint32_t occupied_frames = write_idx - read_idx;

    return (Uint32) ((uint64_t) occupied_frames * 1000ULL / (uint64_t) opened_freq);
}

static double period_ms(void) {
    if (!audio_dev || opened_freq == 0) return 0.0;
    return (double) opened_period_frames * 1000.0 / (double) opened_freq;
}

static void compute_latency_targets(const uint32_t floor_ms, uint32_t *low_ms, uint32_t *high_ms) {
    const int profile = session_settings.audio_latency_profile;
    const int valid = profile >= 0 && profile < audio_latency_count;
    const double low_periods = latency_profile_periods[valid ? profile : audio_latency_balanced][0];
    const double high_periods = latency_profile_periods[valid ? profile : audio_latency_balanced][1];

    const double p_ms = period_ms();
    uint32_t low = (uint32_t) (p_ms * low_periods);
    uint32_t high = (uint32_t) (p_ms * high_periods);

    const uint32_t effective_floor = frontend_latency_floor_ms > 0 ? adaptive_floor_ms : floor_ms;
    if (effective_floor > low) {
        const uint32_t spread = high - low;
        low = effective_floor;
        high = low + spread;
    }

    if (catchup_floor_ms > low) low = catchup_floor_ms;
    if (low + catchup_reserve_ms > high) high = low + catchup_reserve_ms;

    *low_ms = low;
    *high_ms = high;
}

uint32_t audio_bridge_low_water_ms(void) {
    uint32_t low, high;
    compute_latency_targets(active_min_latency_ms, &low, &high);
    return low;
}

uint32_t audio_bridge_high_water_ms(void) {
    uint32_t low, high;
    compute_latency_targets(active_min_latency_ms, &low, &high);
    return high;
}

uint32_t audio_bridge_target_ms(void) {
    uint32_t low, high;
    compute_latency_targets(active_min_latency_ms, &low, &high);
    return (low + high) / 2;
}

uint32_t audio_bridge_burst_reservoir_ms(void) {
    if (batch_peak_frames == 0 || core_native_rate <= 0.0) return 0;

    return (uint32_t) ((double) batch_peak_frames * 1000.0 / core_native_rate + 0.999);
}

uint32_t audio_bridge_backpressure_ceiling_ms(void) {
    const uint32_t high = audio_bridge_high_water_ms();
    if (frontend_latency_floor_ms == 0) return high;

    const uint32_t burst_ms = audio_bridge_burst_reservoir_ms();
    const uint32_t period_reserve_ms = (uint32_t) (period_ms() + 0.999);
    uint64_t ceiling = (uint64_t) high + burst_ms + period_reserve_ms;

    if (ceiling > AUDIO_RESUME_PREFILL_MAX_MS) ceiling = AUDIO_RESUME_PREFILL_MAX_MS;
    if (ceiling < high) ceiling = high;
    return (uint32_t) ceiling;
}

uint32_t audio_bridge_prefill_target_ms(void) {
    if (frontend_latency_floor_ms > 0) return audio_bridge_backpressure_ceiling_ms();

    uint32_t target = audio_bridge_low_water_ms();
    const uint32_t burst_ms = audio_bridge_burst_reservoir_ms();
    const uint32_t period_reserve_ms = (uint32_t) (period_ms() + 0.999);
    const uint32_t burst_target = burst_ms + period_reserve_ms;

    if (burst_target > target) target = burst_target;

    if (target < AUDIO_RESUME_PREFILL_MIN_MS) target = AUDIO_RESUME_PREFILL_MIN_MS;
    if (target > AUDIO_RESUME_PREFILL_MAX_MS) target = AUDIO_RESUME_PREFILL_MAX_MS;

    const uint32_t high = audio_bridge_high_water_ms();
    if (high > 0 && target > high) target = high;

    return target;
}

static void audio_bridge_maybe_finish_resume(void) {
    if (!audio_dev || !resume_pending) return;

    const uint32_t target_ms = audio_bridge_prefill_target_ms();
    const uint32_t queued_ms = audio_bridge_queued_ms();
    if (queued_ms < target_ms) return;

    audio_bridge_trigger_fade_in();

    resume_pending = 0;
    device_paused = 0;
    last_queued_ms_sample = queued_ms;
    last_queued_ms_valid = 1;

    ui_only = 0;
    device_pause(0);
    LOG_DEBUG(mux_module, "Audio resumed with %ums queued (target %ums)", queued_ms, target_ms);
}

static void period_stability_check(void) {
    if (!audio_dev || opened_period_frames <= 0 || opened_period_frames >= AUDIO_PERIOD_SAFE_FRAMES) return;
    if (SDL_GetTicks() - opened_at_ms < AUDIO_PERIOD_SETTLE_MS) return;
    const uint32_t underruns = underrun_count;
    if (underruns <= AUDIO_PERIOD_UNDERRUN_TOLERANCE) return;

    int stepped = opened_period_frames * 2;
    if (stepped > AUDIO_PERIOD_SAFE_FRAMES) stepped = AUDIO_PERIOD_SAFE_FRAMES;
    if (stepped <= requested_period_frames) return;

    LOG_WARN(
        mux_module, "Audio period of %d frames underran %u times; using %d frames for the rest of this session",
        opened_period_frames, underruns, stepped
    );

    period_floor_frames = stepped;
    audio_bridge_apply_sample_rate();
}

void audio_bridge_reset_period_floor(void) {
    period_floor_frames = 0;
}

static void adapt_latency_floor(const double queued_ms, const uint32_t spread_ms) {
    adaptive_level_ms = adaptive_level_ms < 0.0
                            ? queued_ms
                            : adaptive_level_ms * (1.0 - DRC_FILL_SMOOTHING) + queued_ms * DRC_FILL_SMOOTHING;

    const uint32_t now = (uint32_t) SDL_GetTicks();
    const uint32_t trough = ring_trough_frames;
    ring_trough_frames = UINT32_MAX;
    if (trough == UINT32_MAX) return;

    const double margin_ms = period_ms() * FLOOR_MARGIN_PERIODS;
    double dip_ms = adaptive_level_ms - (double) trough * 1000.0 / (double) opened_freq;

    const uint32_t events = underrun_event_count;
    if (events != adaptive_underrun_events) {
        adaptive_underrun_events = events;
        dip_ms += margin_ms;
        if (adaptive_floor_ms < frontend_latency_floor_ms && adaptive_hold_ms < FLOOR_HOLD_MAX_MS)
            adaptive_hold_ms *= 2;
    }
    if (dip_ms > adaptive_dip_ms) adaptive_dip_ms = dip_ms;

    double wanted_ms = adaptive_dip_ms + margin_ms - (double) spread_ms / 2.0;
    if (wanted_ms < 0.0) wanted_ms = 0.0;
    if (wanted_ms > (double) frontend_latency_floor_ms) wanted_ms = (double) frontend_latency_floor_ms;

    const uint32_t wanted = (uint32_t) wanted_ms;
    if (wanted <= adaptive_floor_ms && now - adaptive_since_ms < adaptive_hold_ms) return;

    if (wanted != adaptive_floor_ms)
        LOG_DEBUG(mux_module, "Audio latency floor changed from %ums to %ums", adaptive_floor_ms, wanted);
    adaptive_dip_ms = wanted > adaptive_floor_ms ? dip_ms : 0.0;
    adaptive_floor_ms = wanted;
    adaptive_since_ms = now;
}

void audio_bridge_drc_tick(void) {
    period_stability_check();
    if (!audio_dev || audio_muted || device_paused || opened_freq == 0) return;

    const double configured_deviation = (double) session_settings.audio_rate_control / 10000.0;
    drc_limit = configured_deviation;
    if (configured_deviation <= 0.0) {
        drc_bias = 0.0;
        drc_ratio = 1.0;
        pickles_burst_recovery_active = 0;
        return;
    }

    uint32_t low, high;
    compute_latency_targets(active_min_latency_ms, &low, &high);

    const uint64_t target_frames = (uint64_t) (low + high) / 2ULL * (uint64_t) opened_freq / 1000ULL;
    if (target_frames == 0) return;

    const uint32_t write_idx = ring_write_index;
    const uint32_t read_idx = ring_read_index;
    const uint32_t queued_frames = write_idx - read_idx;
    const uint32_t queued_ms = (uint32_t) ((uint64_t) queued_frames * 1000ULL / (uint64_t) opened_freq);
    const double fill = (double) queued_frames / (double) target_frames;

    if (frontend_latency_floor_ms > 0) {
        if (pickles_burst_recovery_active) {
            if (queued_ms >= high) pickles_burst_recovery_active = 0;
        } else if (queued_ms <= low) {
            pickles_burst_recovery_active = 1;
            pickles_burst_recovery_count++;
        }
    } else {
        pickles_burst_recovery_active = 0;
    }

    drc_fill_avg = drc_fill_avg < 0.0 ? fill : drc_fill_avg * (1.0 - DRC_FILL_SMOOTHING) + fill * DRC_FILL_SMOOTHING;

    if (frontend_latency_floor_ms > 0) adapt_latency_floor((double) queued_ms, high - low);

    double error = 1.0 - drc_fill_avg;
    if (error > 1.0) error = 1.0;
    if (error < -1.0) error = -1.0;

    drc_bias += error * configured_deviation / DRC_INTEGRAL_DIVISOR;
    if (drc_bias > configured_deviation) drc_bias = configured_deviation;
    if (drc_bias < -configured_deviation) drc_bias = -configured_deviation;

    double correction = configured_deviation * error + drc_bias;
    if (correction > configured_deviation) correction = configured_deviation;
    if (correction < -configured_deviation) correction = -configured_deviation;

    if (frontend_latency_floor_ms > 0 && drc_fill_avg > FLOOR_DRAIN_THRESHOLD && correction > -FLOOR_DRAIN_RATE) {
        correction = -FLOOR_DRAIN_RATE;
        drc_limit = FLOOR_DRAIN_RATE;
    }

    if (pickles_burst_recovery_active) {
        double deficit = low > 0 && queued_ms < low ? (double) (low - queued_ms) / (double) low : 0.0;
        if (deficit > 1.0) deficit = 1.0;

        const double recovery =
            PICKLES_BURST_RECOVERY_MIN + (PICKLES_BURST_RECOVERY_MAX - PICKLES_BURST_RECOVERY_MIN) * deficit;
        if (correction < recovery) correction = recovery;
        if (correction > PICKLES_BURST_RECOVERY_MAX) correction = PICKLES_BURST_RECOVERY_MAX;
        if (correction > pickles_burst_recovery_peak) pickles_burst_recovery_peak = correction;
        drc_limit = PICKLES_BURST_RECOVERY_MAX;
    }

    drc_ratio = 1.0 - correction;
}

static uint32_t recover_stale_audio(uint32_t queued, const uint32_t ceiling_ms) {
    const uint32_t high = audio_bridge_high_water_ms();
    if (queued < ceiling_ms || high == 0) return queued;

    const uint32_t keep_frames = (uint32_t) ((uint64_t) high * (uint64_t) opened_freq / 1000ULL);

    device_lock();
    const uint32_t write_idx = ring_write_index;
    const uint32_t occupied = write_idx - ring_read_index;
    if (occupied > keep_frames) {
        const uint32_t discarded = occupied - keep_frames;
        ring_read_index = write_idx - keep_frames;
        dropped_frames += discarded;
        latency_recovery_frames += discarded;
        latency_recovery_count++;
        audio_bridge_trigger_fade_in();
    }
    device_unlock();

    queued = audio_bridge_queued_ms();
    headroom_queued_avg = (double) queued;
    return queued;
}

void audio_bridge_recover_cadence(void) {
    audio_bridge_maybe_finish_resume();
    if (!audio_dev || audio_muted || device_paused || opened_freq == 0) return;

    recover_stale_audio(audio_bridge_queued_ms(), HEADROOM_RECOVERY_QUEUE_MS);
}

void audio_bridge_wait_for_headroom(const uint32_t budget_ms) {
    audio_bridge_maybe_finish_resume();
    if (device_paused) return;

    uint32_t queued = audio_bridge_queued_ms();
    const uint32_t high = audio_bridge_high_water_ms();

    queued = recover_stale_audio(queued, HEADROOM_RECOVERY_QUEUE_MS);

    uint32_t backpressure_at = high * HEADROOM_BACKPRESSURE_RATIO;
    if (backpressure_at < high) backpressure_at = high;

    uint32_t wait_budget = budget_ms;
    if (queued >= backpressure_at && wait_budget < HEADROOM_FORCED_WAIT_MS) wait_budget = HEADROOM_FORCED_WAIT_MS;
    if (wait_budget == 0) return;

    headroom_queued_avg = headroom_queued_avg < 0.0
                              ? (double) queued
                              : headroom_queued_avg * (1.0 - HEADROOM_SMOOTHING) + (double) queued * HEADROOM_SMOOTHING;

    const double depth = queued >= backpressure_at               ? (double) queued
                         : headroom_queued_avg < (double) queued ? headroom_queued_avg
                                                                 : (double) queued;
    if (depth <= (double) high) return;

    uint32_t wait_ms = (uint32_t) (depth - (double) high);
    const uint32_t max_wait = queued >= backpressure_at ? HEADROOM_FORCED_WAIT_MS : HEADROOM_MAX_WAIT_MS;
    if (wait_ms > max_wait) wait_ms = max_wait;
    if (wait_ms > wait_budget) wait_ms = wait_budget;
    if (wait_ms == 0) return;

    SDL_Delay(wait_ms);
}

void audio_bridge_request_min_latency(const uint32_t ms) {
    pending_min_latency_ms = ms > CORE_MIN_LATENCY_CEILING_MS ? CORE_MIN_LATENCY_CEILING_MS : ms;
    min_latency_pending = 1;
}

void audio_bridge_set_latency_floor(const uint32_t ms) {
    frontend_latency_floor_ms = ms > CORE_MIN_LATENCY_CEILING_MS ? CORE_MIN_LATENCY_CEILING_MS : ms;
    adaptive_floor_ms = frontend_latency_floor_ms;
    adaptive_hold_ms = FLOOR_HOLD_MS;
    adaptive_since_ms = (uint32_t) SDL_GetTicks();
    adaptive_dip_ms = 0.0;
}

void audio_bridge_set_catchup_floor(const uint32_t floor_ms, const uint32_t reserve_ms) {
    catchup_floor_ms = floor_ms;
    catchup_reserve_ms = reserve_ms;
}

uint32_t audio_bridge_latency_floor_ms(void) {
    return adaptive_floor_ms;
}

void audio_bridge_apply_pending_min_latency(void) {
    if (!min_latency_pending) return;
    min_latency_pending = 0;

    const uint32_t requested = pending_min_latency_ms;
    if (requested == active_min_latency_ms) return;

    uint32_t profile_low, profile_high;
    compute_latency_targets(0, &profile_low, &profile_high);

    const uint32_t old_active = active_min_latency_ms;
    active_min_latency_ms = requested;

    if (frontend_latency_floor_ms == 0 && requested > profile_low && requested > old_active) {
        char msg[96];
        snprintf(msg, sizeof(msg), "Core requested %ums audio latency", requested);
        pause_menu_show_toast(msg);
        LOG_INFO(
            mux_module, "Core raised effective audio latency to %ums (profile default %ums)", requested, profile_low
        );
    }
}

void audio_bridge_set_buffer_status_callback(const retro_audio_buffer_status_callback_t cb) {
    buffer_status_cb = cb;
    last_queued_ms_valid = 0;
}

void audio_bridge_notify_buffer_status(void) {
    if (!buffer_status_cb) return;
    if (netplay_is_active()) {
        buffer_status_cb(true, 50, false);
        return;
    }

    const bool active = audio_dev != 0 && !audio_muted && !device_paused;
    unsigned occupancy_pct = 0;
    bool underrun_likely = false;

    if (active) {
        const uint32_t queued = audio_bridge_queued_ms();
        const uint32_t low = audio_bridge_low_water_ms();
        const uint32_t high = audio_bridge_high_water_ms();

        const uint64_t pct = high > 0 ? (uint64_t) queued * 100ULL / (uint64_t) high : 0;
        occupancy_pct = (unsigned) (pct > 100 ? 100 : pct);

        if (last_queued_ms_valid) {
            const int32_t trend = (int32_t) queued - (int32_t) last_queued_ms_sample;
            underrun_likely = queued <= low && trend <= 0;
        } else {
            underrun_likely = queued <= low;
        }

        last_queued_ms_sample = queued;
        last_queued_ms_valid = 1;
    }

    buffer_status_cb(active, occupancy_pct, underrun_likely);
}

static int stage_active;
static int16_t *stage_buf;
static size_t stage_frames;
static size_t stage_cap;
static int16_t *ready_buf;
static size_t ready_frames;
static size_t ready_cap;

static size_t audio_submit_batch(const int16_t *data, size_t frames);

static void stage_append(const int16_t *data, const size_t frames) {
    if (!data || frames > SIZE_MAX - stage_frames) return;
    const size_t total = stage_frames + frames;
    const size_t maximum = SIZE_MAX / (2 * sizeof(int16_t));
    if (total > maximum) return;

    if (total > stage_cap) {
        const size_t want = total <= maximum / 2 ? total * 2 : total;
        int16_t *grown = realloc(stage_buf, want * 2 * sizeof(int16_t));
        if (!grown) return;
        stage_buf = grown;
        stage_cap = want;
    }

    memcpy(stage_buf + stage_frames * 2, data, frames * 2 * sizeof(int16_t));
    stage_frames = total;
}

void audio_bridge_set_staging(const int staging) {
    stage_active = staging;
    if (staging || !stage_frames) return;

    if (ready_frames) {
        audio_submit_batch(ready_buf, ready_frames);
        ready_frames = 0;
    }

    int16_t *buf = ready_buf;
    const size_t cap = ready_cap;
    ready_buf = stage_buf;
    ready_cap = stage_cap;
    ready_frames = stage_frames;
    stage_buf = buf;
    stage_cap = cap;
    stage_frames = 0;
}

void audio_bridge_commit_staged(void) {
    if (!ready_frames) return;

    const size_t frames = ready_frames;
    ready_frames = 0;
    audio_submit_batch(ready_buf, frames);
}

void mux_retro_audio_sample_cb(const int16_t left, const int16_t right) {
    if (stage_active) {
        const int16_t frame[2] = {left, right};
        stage_append(frame, 1);
        return;
    }

    if (!audio_dev || audio_muted) return;

    single_sample_calls++;

    sample_fifo[sample_fifo_count * 2 + 0] = left;
    sample_fifo[sample_fifo_count * 2 + 1] = right;

    if (++sample_fifo_count == SAMPLE_FIFO_FRAMES) audio_bridge_flush_sample_fifo();
}

size_t mux_retro_audio_sample_batch_cb(const int16_t *data, const size_t frames) {
    if (stage_active) {
        if (data) stage_append(data, frames);
        return frames;
    }

    return audio_submit_batch(data, frames);
}

static size_t audio_submit_batch(const int16_t *data, const size_t frames) {
    if (!audio_dev || !data || audio_muted) {
        if (core_paced_thread()) core_paced_wait(frames);
        return frames;
    }

    batch_calls++;
    if (frames > batch_peak_frames) batch_peak_frames = frames;

    submit_audio_frames(data, frames);
    if (core_paced_thread())
        core_paced_wait(frames);
    else
        audio_write_wait_for_room();
    return frames;
}

uint64_t audio_bridge_batch_calls(void) {
    return batch_calls;
}

size_t audio_bridge_batch_peak_frames(void) {
    return batch_peak_frames;
}

uint64_t audio_bridge_drc_input_frames(void) {
    return drc_input_frames;
}

uint64_t audio_bridge_drc_output_frames(void) {
    return drc_output_frames;
}
