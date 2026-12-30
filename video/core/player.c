#include "player.h"
#include "audio.h"
#include "audio_transition.h"
#include "audio_source.h"
#include "remote.h"
#include "background.h"
#include "equaliser.h"
#include "../ui/ui_loading.h"
#include "../ui/ui_audio.h"
#include "ui_pause.h"
#include "video.h"
#include "subtitle.h"
#include "state.h"
#include "../settings/assets.h"
#include "../settings/session.h"
#include "../settings/settings.h"
#include "../visualiser/visualiser.h"
#include "../visualiser/voices.h"

#include <common/compat/sdl.h>
#include <common/platform/mixer.h>
#include <curl/curl.h>
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavfilter/avfilter.h>
#include <libavfilter/buffersink.h>
#include <libavfilter/buffersrc.h>
#include <libavutil/channel_layout.h>
#include <libavutil/error.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libavutil/pixdesc.h>
#include <libswresample/swresample.h>
#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include <module/muxshare.h>
#include <common/display/screenshot.h>
#include <common/platform/audio.h>
#include <common/platform/soundfont.h>
#include <common/runtime/crash.h>
#include <common/runtime/exec.h>
#include <common/runtime/remote.h>
#include <common/storage/fileio.h>
#include <common/config/capability.h>

#define VIDEO_QUEUE_SIZE                   120
#define LOCAL_VIDEO_QUEUE_SIZE             16
#define LOCAL_VIDEO_QUEUE_LIMIT            32
#define LOCAL_VIDEO_QUEUE_LEAST            6
#define LOCAL_VIDEO_QUEUE_SECONDS          0.5
#define LOCAL_VIDEO_QUEUE_MEMORY           (64 * 1024 * 1024)
#define LIVE_VIDEO_QUEUE_SECONDS           4.0
#define LIVE_VIDEO_QUEUE_MEMORY            ((size_t) 96U * 1024U * 1024U)
#define LIVE_VIDEO_TARGET                  8
#define LIVE_PERFORMANCE_CHECK_MS          500
#define LIVE_PERFORMANCE_HOLD_MS           5000
#define LIVE_PERFORMANCE_HOLD_LIMIT_MS     80000
#define LIVE_AUDIO_BUFFER_HEADROOM_SECONDS 3
#define LIVE_AUDIO_UNDERRUN_GRACE          5
#define AUDIO_CONVERT_FRAMES               65536
#define AUDIO_SPEED_BATCH_FRAMES           1024
#define AUDIO_SPEED_PHASE_ONE              UINT64_C(4294967296)
#define SPEED_RAMP_MS                      350.0
#define PRESENT_INTERVAL_MIN_MS            4
#define PRESENT_INTERVAL_MAX_MS            12
#define PRESENT_INTERVAL_NORMAL_MS         16
#define PRESENT_INTERVAL_IDLE_MS           33
#define PRESENT_INTERVAL_BLEND_MS          2
#define PRESENT_EARLY_SECONDS              0.002
#define SEEK_HOLD_WAIT_MS                  750
#define AUDIO_WAIT_MIN_MS                  2
#define AUDIO_WAIT_MAX_MS                  16
#define DECODE_LATE_MS                     80
#define DECODE_FILTER_PERCENT              70
#define DECODE_UNFILTERED_PERCENT          55
#define DECODE_DROP_PERCENT                40
#define DECODE_BIDIR_PERCENT               25
#define DECODE_KEY_PERCENT                 15
#define DECODE_KEY_ENTER_MS                600
#define DECODE_KEY_GAIN_PERCENT            3
#define DECODE_STRAINED_MS                 30000
#define DECODE_LIVE_SECONDS                1.0
#define DECODE_PRIME_MS                    1000
#define DECODE_SETTLED_PACKETS             32
#define DECODE_THREADS                     4
#define DECODE_THREADS_LARGE               8
#define OVERLOAD_WINDOW_MS                 4000
#define OVERLOAD_WINDOWS                   2
#define OVERLOAD_LOST_PERCENT              10
#define OVERLOAD_READ_PERCENT              30
#define PLAYBACK_UI_INTERVAL_MS            33
#define CHANNEL_SWITCH_DELAY_MS            1000
#define LIVE_AUDIO_CLOCK_HARD_SECONDS      0.250
#define LIVE_AUDIO_CLOCK_SOFT_SECONDS      0.020
#define LIVE_AUDIO_CLOCK_STEP_SECONDS      0.001
#define LIVE_AUDIO_CLOCK_CORRECTION_FACTOR 0.125
#define HLS_MANIFEST_LIMIT                 ((size_t) 512U * 1024U)
#define LIVE_BUFFER_FAILURE_MS             15000U
#define DEGAUSS_HOLD_MS                    2000U
#define LIVE_AUTOMATIC_BITRATE_LIMIT       4000000LL
#define PACKET_CACHE_LIMIT                 256

typedef struct packet_node {
    AVPacket *packet;
    size_t bytes;
    struct packet_node *next;
} packet_node;

typedef struct {
    int stream;
    int64_t bitrate;
    int width;
    int height;
} live_variant;

typedef struct {
    AVFormatContext *format;
    AVCodecContext *video_decoder;
    AVCodecContext *audio_decoder;
    AVPacket *packet;
    AVPacket *demux_packet;
    AVFrame *decode_frame;
    AVFrame *present_frame;
    AVFrame *blend_frame;
    AVFrame *filter_frame;
    AVFrame *video_queue[VIDEO_QUEUE_SIZE];
    int video_head;
    int video_tail;
    int video_count;
    unsigned frames_shown;
    unsigned frames_dropped;
    int video_queue_limit;
    int video_stream;
    int audio_stream;
    AVRational video_time_base;
    AVRational audio_time_base;
    SDL_Thread *decode_thread;
    SDL_Thread *demux_thread;
    SDL_Mutex *lock;
    SDL_Condition *condition;
    SwrContext *resample;
    AVFilterGraph *filter_graph;
    AVFilterContext *filter_source;
    AVFilterContext *filter_sink;
    int filter_width;
    int filter_height;
    int filter_format;
    float *audio_ring;
    float *audio_convert;
    float *audio_speed_convert;
    float *audio_speed_previous;
    float *audio_speed_filter;
    uint64_t audio_speed_phase;
    int audio_speed_primed;
    int audio_capacity;
    int audio_read;
    int audio_write;
    int live_audio_underruns;
    int audio_rate;
    int audio_channels;
    double audio_frames_played;
    double audio_origin;
    int audio_clock_valid;
    double audio_callback_position;
    double audio_callback_duration;
    double audio_callback_rate;
    uint32_t audio_callback_ticks;
    SDL_AtomicInt stop;
    SDL_AtomicInt paused;
    SDL_AtomicInt eof;
    SDL_AtomicInt buffering;
    int seek_pending;
    double seek_target;
    int seek_preview;
    int seek_awaiting_frame;
    uint32_t seek_issued_ticks;
    int seek_deferred;
    double seek_deferred_target;
    double position;
    double duration;
    double clock_origin;
    double clock_speed;
    uint32_t clock_ticks;
    SDL_AtomicInt interrupt_ticks;
    int history_enabled;
    int deinterlace;
    int live;
    packet_node *packet_head;
    packet_node *packet_tail;
    packet_node *packet_free;
    int packet_free_count;
    size_t packet_bytes;
    size_t packet_limit;
    int demux_eof;
    live_variant *live_variants;
    size_t live_variant_count;
    int64_t live_selected_bitrate;
    int opened_live_quality;
    int opened_live_buffer;
    int live_manifest_resolved;
    int restart_requested;
    int completed;
    char title[PATH_MAX];
    char uri[PATH_MAX];
    char container_uri[PATH_MAX];
    uint32_t history_save_deadline;
    double last_history_position;
    mux_timer_t *present_timer;
    uint32_t present_interval;
    double presented_timestamp;
    double blend_timestamp;
    int frame_blend;
    uint64_t blend_present_deadline;
    uint64_t blend_present_interval;
    int present_dirty;
    uint32_t ui_tick_deadline;
    int ui_ready;
    int ui_input_consumed;
    int menu_resume_playback;
    SDL_AtomicInt filter_revision;
    int filter_applied_revision;
    uint32_t image_preview_deadline;
    int live_preview_pending;
    const video_library_entry *playlist;
    size_t playlist_count;
    size_t playlist_index;
    int playlist_channels;
    size_t *playlist_selection;
    int playlist_switch_requested;
    int folder_playlist;
    const video_library_entry *folder;
    size_t folder_count;
    size_t folder_index;
    size_t *folder_selection;
    int folder_switch_requested;
    size_t channel_pending_index;
    uint32_t channel_switch_deadline;
    int channel_switch_pending;
    uint32_t quit_deadline;
    uint32_t degauss_hold_started;
    int degauss_hold_fired;
    int voice_mute_mask;
    int content_switch_requested;
    int buffering_visible;
    int live_failed;
    uint32_t buffering_started_at;
    float audio_filter_state[8];
    float audio_filter_input[8];
    int audio_only;
    int tracker_audio;
    int fast_forward_active;
    int slow_motion_active;
    double speed_current;
    double speed_start;
    double speed_target;
    uint32_t speed_ramp_started;
    int speed_ramping;
    SDL_SpinLock speed_lock;
    SDL_AtomicInt speed_q16;
    SDL_AtomicInt clock_ms;
    int skip_level;
    int skip_until_key;
    uint32_t skip_low_since;
    int skip_low_percent;
    uint32_t skip_prime_until;
    uint32_t skip_strained_until;
    int64_t decode_pending;
    int64_t decode_delay;
    int decode_settled;
    int decode_skipping;
    unsigned decode_skipped;
    SDL_AtomicInt frames_skipped;
    SDL_AtomicInt read_ms;
    double frame_rate;
    uint32_t overload_started;
    double overload_clock;
    unsigned overload_shown;
    unsigned overload_lost;
    int overload_read_ms;
    int overload_windows;
    int overload_reported;
    double transition_resume_origin;
    wasabi_audio_info audio_information;
    mux_music *sequenced_audio;
    int background_requested;
    int explicit_stop;
} video_player;

static video_player player;
static uint64_t primary_hotkey_active;
static int network_ready;
typedef struct {
    video_library_entry *entries;
    size_t count;
    size_t selected;
    char source[PATH_MAX];
} subsong_playlist;

static subsong_playlist subsongs;
static char audio_hook_owner;
static int video_codec_unsupported;
static unsigned char *shuffle_seen;
static size_t shuffle_seen_count;
static char shuffle_identity[PATH_MAX];
static uint32_t shuffle_random_state;

static int live_audio_target_seconds(void) {
    if (config.wasabi.live_buffer >= 32) return 8;
    if (config.wasabi.live_buffer >= 16) return 6;
    if (config.wasabi.live_buffer >= 8) return 4;
    return 2;
}

static double stream_frame_rate(void) {
    if (!player.format || player.video_stream < 0) return 0.0;
    const AVRational rate = av_guess_frame_rate(player.format, player.format->streams[player.video_stream], NULL);
    return rate.num > 0 && rate.den > 0 ? av_q2d(rate) : 0.0;
}

static int video_queue_limit(void) {
    if (!player.format || player.video_stream < 0) return LOCAL_VIDEO_QUEUE_SIZE;
    const AVStream *stream = player.format->streams[player.video_stream];
    const double frames_per_second = player.frame_rate > 0.0 ? player.frame_rate : 30.0;
    const int width = player.video_decoder ? player.video_decoder->width : stream->codecpar->width;
    const int height = player.video_decoder ? player.video_decoder->height : stream->codecpar->height;
    if (!player.live) {
        int limit = (int) ceil(frames_per_second * LOCAL_VIDEO_QUEUE_SECONDS);
        if (limit < LOCAL_VIDEO_QUEUE_SIZE) limit = LOCAL_VIDEO_QUEUE_SIZE;
        if (limit > LOCAL_VIDEO_QUEUE_LIMIT) limit = LOCAL_VIDEO_QUEUE_LIMIT;
        const int frame_bytes =
            av_image_get_buffer_size((enum AVPixelFormat) stream->codecpar->format, width, height, 1);
        if (frame_bytes > 0 && limit > LOCAL_VIDEO_QUEUE_MEMORY / frame_bytes)
            limit = LOCAL_VIDEO_QUEUE_MEMORY / frame_bytes;
        return limit > LOCAL_VIDEO_QUEUE_LEAST ? limit : LOCAL_VIDEO_QUEUE_LEAST;
    }
    int limit = (int) ceil(frames_per_second * LIVE_VIDEO_QUEUE_SECONDS);
    if (width > 0 && height > 0) {
        const size_t frame_bytes = (size_t) width * (size_t) height * 3U / 2U;
        const int memory_limit = frame_bytes ? (int) (LIVE_VIDEO_QUEUE_MEMORY / frame_bytes) : VIDEO_QUEUE_SIZE;
        if (limit > memory_limit) limit = memory_limit;
    }
    if (limit < LIVE_VIDEO_TARGET) limit = LIVE_VIDEO_TARGET;
    if (limit > VIDEO_QUEUE_SIZE) limit = VIDEO_QUEUE_SIZE;
    return limit;
}

static struct {
    char previous[64];
    int active;
    unsigned lost;
    uint32_t hold_ms;
    uint32_t steady_since;
    uint32_t next_check;
} live_performance;

static void live_performance_begin(void) {
    if (live_performance.active || !device.cpu.governor[0]) return;
    FILE *file = fopen(device.cpu.governor, "r");
    if (!file) return;
    const int read = fscanf(file, "%63s", live_performance.previous);
    fclose(file);
    if (read != 1 || strcmp(live_performance.previous, "performance") == 0) return;
    live_performance.active = set_scaling_governor("performance", 0) == 0;
}

static void live_performance_end(void) {
    if (live_performance.active) set_scaling_governor(live_performance.previous, 0);
    live_performance.active = 0;
}

static int idle_saver_suppressed(void) {
    return !config.video.idle_screensaver;
}

static void request_seek_to_mode(double target, int show_position);
static void resume_playback(void);
static double playback_clock(void);
static void remote_tick(void);
static void stop_playback(void);

volatile sig_atomic_t video_player_terminate = 0;
static void switch_playlist(size_t index);
static void switch_folder(size_t index);
static int audio_available(void);
static void set_fast_forward(int active);
static void set_slow_motion(int active);
static void start_audio_transition(void);

static double playback_speed_locked(const uint32_t now) {
    if (player.live || player.sequenced_audio) return 1.0;
    if (!player.speed_ramping) {
        const double speed = player.speed_current > 0.0 ? player.speed_current : 1.0;
        SDL_SetAtomicInt(&player.speed_q16, (int) llround(speed * 65536.0));
        return speed;
    }
    const double elapsed = (double) (now - player.speed_ramp_started);
    if (elapsed >= SPEED_RAMP_MS) {
        player.speed_current = player.speed_target;
        player.speed_ramping = 0;
        SDL_SetAtomicInt(&player.speed_q16, (int) llround(player.speed_current * 65536.0));
        return player.speed_current;
    }
    const double progress = elapsed / SPEED_RAMP_MS;
    const double eased = progress * progress * (3.0 - 2.0 * progress);
    player.speed_current = player.speed_start + (player.speed_target - player.speed_start) * eased;
    SDL_SetAtomicInt(&player.speed_q16, (int) llround(player.speed_current * 65536.0));
    return player.speed_current;
}

static double playback_speed(void) {
    SDL_LockSpinlock(&player.speed_lock);
    const double speed = playback_speed_locked(SDL_GetTicks());
    SDL_UnlockSpinlock(&player.speed_lock);
    return speed;
}

static double audio_callback_speed(void) {
    const int value = SDL_GetAtomicInt(&player.speed_q16);
    return value > 0 ? (double) value / 65536.0 : 1.0;
}

static void set_speed_target(const double target) {
    SDL_LockSpinlock(&player.speed_lock);
    player.speed_start = playback_speed_locked(SDL_GetTicks());
    player.speed_target = target;
    player.speed_ramp_started = SDL_GetTicks();
    player.speed_ramping = fabs(player.speed_start - target) > 0.0001;
    if (!player.speed_ramping) player.speed_current = target;
    SDL_UnlockSpinlock(&player.speed_lock);
}

static double fast_forward_speed(void) {
    static const double speed[] = {2.0, 3.0, 4.0, 8.0};
    return speed[config.video.fast_forward_speed];
}

static double slow_motion_speed(void) {
    static const double speed[] = {0.5, 0.25, 0.125};
    return speed[config.video.slow_motion_speed];
}

static void shuffle_prepare(void) {
    if (!player.playlist || player.playlist_count < 2) return;
    const char *identity = player.container_uri[0] ? player.container_uri : player.playlist[0].uri;
    if (shuffle_seen_count == player.playlist_count && strcmp(shuffle_identity, identity) == 0) return;
    free(shuffle_seen);
    shuffle_seen = calloc(player.playlist_count, sizeof(*shuffle_seen));
    shuffle_seen_count = shuffle_seen ? player.playlist_count : 0;
    snprintf(shuffle_identity, sizeof(shuffle_identity), "%s", identity);
}

static void shuffle_reset(void) {
    free(shuffle_seen);
    shuffle_seen = NULL;
    shuffle_seen_count = 0;
    shuffle_identity[0] = '\0';
}

static size_t shuffle_next(void) {
    shuffle_prepare();
    if (!shuffle_seen || player.playlist_index >= shuffle_seen_count) return SIZE_MAX;
    shuffle_seen[player.playlist_index] = 1;
    size_t available = 0;
    for (size_t index = 0; index < shuffle_seen_count; index++)
        available += !shuffle_seen[index];
    if (!available && config.video.repeat_mode == 2) {
        memset(shuffle_seen, 0, shuffle_seen_count);
        shuffle_seen[player.playlist_index] = 1;
        available = shuffle_seen_count - 1;
    }
    if (!available) return SIZE_MAX;
    if (!shuffle_random_state) shuffle_random_state = SDL_GetTicks() ^ (uint32_t) getpid() ^ 0x9E3779B9U;
    shuffle_random_state ^= shuffle_random_state << 13;
    shuffle_random_state ^= shuffle_random_state >> 17;
    shuffle_random_state ^= shuffle_random_state << 5;
    size_t choice = shuffle_random_state % available;
    for (size_t index = 0; index < shuffle_seen_count; index++) {
        if (shuffle_seen[index]) continue;
        if (!choice--) return index;
    }
    return SIZE_MAX;
}

static size_t next_playlist_index(void) {
    if (!player.playlist || player.playlist_count < 2 || config.video.repeat_mode == 1) return SIZE_MAX;
    if (!config.video.auto_play && config.video.repeat_mode != 2) return SIZE_MAX;
    if (player.folder) return player.playlist_index + 1 < player.playlist_count ? player.playlist_index + 1 : SIZE_MAX;
    if (config.video.shuffle) return shuffle_next();
    if (player.playlist_index + 1 < player.playlist_count) return player.playlist_index + 1;
    return config.video.repeat_mode == 2 ? 0 : SIZE_MAX;
}

static size_t next_folder_index(void) {
    if (!player.folder || player.folder_count < 2) return SIZE_MAX;
    if (!config.video.auto_play && config.video.repeat_mode != 2) return SIZE_MAX;
    if (player.folder_index + 1 < player.folder_count) return player.folder_index + 1;
    return config.video.repeat_mode == 2 ? 0 : SIZE_MAX;
}

static void start_audio_transition(void) {
    if (!player.audio_only || player.sequenced_audio || audio_transition_handoff()
        || (!config.video.gapless && !config.video.crossfade))
        return;
    const size_t next = next_playlist_index();
    if (next == SIZE_MAX || next >= player.playlist_count || video_path_is_sequenced(player.playlist[next].uri)) {
        audio_transition_cancel();
        return;
    }
    audio_transition_start(
        player.playlist[next].uri, next, player.audio_rate, player.audio_channels, config.video.crossfade + 5
    );
}

static uint32_t preferred_present_interval(void) {
    if (!player.format || player.video_stream < 0) return PRESENT_INTERVAL_NORMAL_MS;
    const AVRational rate = av_guess_frame_rate(player.format, player.format->streams[player.video_stream], NULL);
    const double frames = rate.num > 0 && rate.den > 0 ? av_q2d(rate) : 0.0;
    if (frames <= 0.0) return PRESENT_INTERVAL_MAX_MS;
    uint32_t interval = (uint32_t) lround(1000.0 / frames / 4.0);
    if (interval < PRESENT_INTERVAL_MIN_MS) interval = PRESENT_INTERVAL_MIN_MS;
    if (interval > PRESENT_INTERVAL_MAX_MS) interval = PRESENT_INTERVAL_MAX_MS;
    return interval;
}

static int should_blend_frames(void) {
    player.blend_present_interval = 0;
    if (!player.format || player.video_stream < 0) return 0;
    const double panel = display_panel_refresh_hz();
    const AVRational rate = av_guess_frame_rate(player.format, player.format->streams[player.video_stream], NULL);
    const double frames = rate.num > 0 && rate.den > 0 ? av_q2d(rate) : 0.0;
    if (panel <= 0.0 || frames <= 0.0 || frames >= panel * 0.95) return 0;
    const double cadence = panel / frames;
    if (fabs(cadence - round(cadence)) <= 0.02) return 0;
    const uint64_t frequency = SDL_GetPerformanceFrequency();
    if (frequency) player.blend_present_interval = (uint64_t) llround((double) frequency / panel);
    return 1;
}

static int blend_present_due(void) {
    if (!player.frame_blend || !player.blend_present_interval) return 1;
    const uint64_t now = SDL_GetPerformanceCounter();
    if (!player.blend_present_deadline) {
        player.blend_present_deadline = now + player.blend_present_interval;
        return 1;
    }
    if (now < player.blend_present_deadline) return 0;
    do
        player.blend_present_deadline += player.blend_present_interval;
    while (player.blend_present_deadline <= now);
    return 1;
}

static void set_present_timer_idle(const int idle) {
    if (!player.present_timer) return;
    mux_timer_set_every(player.present_timer, idle ? PRESENT_INTERVAL_IDLE_MS : player.present_interval);
}

static void show_live_loading(const char *title) {
    video_loading_prepare_content();
    video_render_set_static(1);
    video_loading_show_transparent(lang.muxmedia.buffering_live_tv, title);
    display_composite_frame();
}

static void begin_live_buffering(void) {
    if (!player.live || SDL_GetAtomicInt(&player.buffering)) return;
    player.buffering_started_at = SDL_GetTicks();
    player.live_failed = 0;
    SDL_SetAtomicInt(&player.buffering, 1);
    set_present_timer_idle(0);
    if (player.condition) SDL_BroadcastCondition(player.condition);
}

static void show_live_failure(void) {
    if (player.live_failed) return;
    int queued_video = 0;
    size_t queued_packets = 0;
    if (player.lock) {
        SDL_LockMutex(player.lock);
        queued_video = player.video_count;
        queued_packets = player.packet_bytes;
        SDL_UnlockMutex(player.lock);
    }
    mux_mix_lock();
    const int queued_audio = audio_available();
    mux_mix_unlock();
    LOG_ERROR(
        "muxmedia", "Live buffer failed with %d video frames, %d audio frames and %zu packet bytes", queued_video,
        queued_audio, queued_packets
    );
    fprintf(
        stderr, "Wasabi live buffer failed: video=%d audio=%d/%d packets=%zu/%zu demux_eof=%d eof=%d\n", queued_video,
        queued_audio, player.audio_capacity, queued_packets, player.packet_limit, player.demux_eof,
        SDL_GetAtomicInt(&player.eof)
    );
    player.live_failed = 1;
    player.buffering_visible = 0;
    video_loading_hide();
    video_render_set_static(1);
    display_composite_frame();
    toast_message(lang.muxmedia.live_tv_unavailable, tst_wait_l);
}

static double frame_seconds(const AVFrame *frame, const AVRational time_base) {
    int64_t timestamp = frame->best_effort_timestamp;
    if (timestamp == AV_NOPTS_VALUE) timestamp = frame->pts;
    if (timestamp == AV_NOPTS_VALUE) return -1.0;
    return (double) timestamp * av_q2d(time_base);
}

static double normalise_position(const double timestamp) {
    if (timestamp < 0.0) return timestamp;
    if (player.format && player.format->start_time != AV_NOPTS_VALUE)
        return timestamp - (double) player.format->start_time / AV_TIME_BASE;
    return timestamp;
}

static int audio_available(void) {
    if (player.audio_capacity <= 0) return 0;
    return (player.audio_write - player.audio_read + player.audio_capacity) % player.audio_capacity;
}

static int audio_space(void) {
    return player.audio_capacity - audio_available() - 1;
}

static int audio_empty(void) {
    mux_mix_lock();
    const int empty = audio_available() == 0;
    mux_mix_unlock();
    return empty;
}

static void audio_speed_reset(void) {
    player.audio_speed_phase = 0;
    player.audio_speed_primed = 0;
    if (player.audio_speed_previous)
        memset(player.audio_speed_previous, 0, (size_t) player.audio_channels * sizeof(*player.audio_speed_previous));
    if (player.audio_speed_filter)
        memset(player.audio_speed_filter, 0, (size_t) player.audio_channels * sizeof(*player.audio_speed_filter));
}

static void audio_reset(void) {
    if (!player.audio_ring) return;
    mux_mix_lock();
    player.audio_read = 0;
    player.audio_write = 0;
    player.audio_frames_played = 0;
    player.audio_clock_valid = 0;
    player.audio_callback_position = 0.0;
    player.audio_callback_duration = 0.0;
    player.audio_callback_rate = 1.0;
    player.audio_callback_ticks = 0;
    player.live_audio_underruns = 0;
    memset(player.audio_filter_state, 0, sizeof(player.audio_filter_state));
    memset(player.audio_filter_input, 0, sizeof(player.audio_filter_input));
    mux_mix_unlock();
    audio_speed_reset();
}

static void audio_write_frames_locked(const float *source, int frames) {
    if (!source || frames <= 0 || !player.audio_ring) return;
    const int space = audio_space();
    if (frames > space) frames = space;
    if (frames <= 0) return;

    const int first =
        frames < player.audio_capacity - player.audio_write ? frames : player.audio_capacity - player.audio_write;
    memcpy(
        player.audio_ring + (size_t) player.audio_write * player.audio_channels, source,
        (size_t) first * player.audio_channels * sizeof(float)
    );
    memcpy(
        player.audio_ring, source + (size_t) first * player.audio_channels,
        (size_t) (frames - first) * player.audio_channels * sizeof(float)
    );
    player.audio_write = (player.audio_write + frames) % player.audio_capacity;
}

static uint32_t audio_wait_ms(void) {
    const int wait = player.audio_rate > 0 ? player.audio_capacity * 250 / player.audio_rate : 0;
    return wait < AUDIO_WAIT_MIN_MS   ? AUDIO_WAIT_MIN_MS
           : wait > AUDIO_WAIT_MAX_MS ? AUDIO_WAIT_MAX_MS
                                      : (uint32_t) wait;
}

static void audio_write(const float *source, int frames) {
    int offset = 0;
    while (offset < frames && !SDL_GetAtomicInt(&player.stop)) {
        SDL_LockMutex(player.lock);
        const int seeking = player.seek_pending;
        SDL_UnlockMutex(player.lock);
        if (seeking) break;

        mux_mix_lock();
        int count = audio_space();
        if (count == 0 && player.live && (SDL_GetAtomicInt(&player.buffering) || SDL_GetAtomicInt(&player.paused))) {
            int discard = audio_available() / 4;
            if (discard < 1) discard = 1;
            player.audio_read = (player.audio_read + discard) % player.audio_capacity;
            if (player.audio_clock_valid && player.audio_rate > 0)
                player.audio_origin += (double) discard / player.audio_rate;
            count = audio_space();
        }
        if (count > frames - offset) count = frames - offset;
        if (count > 0) audio_write_frames_locked(source + (size_t) offset * player.audio_channels, count);
        mux_mix_unlock();
        offset += count;
        if (count == 0) SDL_Delay(audio_wait_ms());
    }
}

static void audio_speed_write(const float *source, const int frames) {
    if (!source || frames <= 0) return;
    if (player.live || !player.audio_speed_convert || !player.audio_speed_previous || !player.audio_speed_filter
        || player.audio_channels <= 0) {
        audio_write(source, frames);
        return;
    }

    double speed = playback_speed();
    if (fabs(speed - 1.0) < 0.0000001) {
        player.audio_speed_phase = 0;
        player.audio_speed_primed = 0;
        audio_write(source, frames);
        return;
    }
    uint64_t step = (uint64_t) llround(speed * (double) AUDIO_SPEED_PHASE_ONE);
    if (!step) step = 1;
    float filter_alpha = speed > 1.0 ? (float) (2.0 / (speed + 1.0)) : 1.0f;
    int output_frames = 0;

    for (int frame = 0; frame < frames && !SDL_GetAtomicInt(&player.stop); frame++) {
        const float *input = source + (size_t) frame * player.audio_channels;
        if (!player.audio_speed_primed) {
            memcpy(
                player.audio_speed_filter, input, (size_t) player.audio_channels * sizeof(*player.audio_speed_filter)
            );
            memcpy(
                player.audio_speed_previous, input,
                (size_t) player.audio_channels * sizeof(*player.audio_speed_previous)
            );
            player.audio_speed_primed = 1;
        } else {
            for (int channel = 0; channel < player.audio_channels; channel++) {
                const float sample = input[channel];
                player.audio_speed_filter[channel] += filter_alpha * (sample - player.audio_speed_filter[channel]);
            }
        }

        while (player.audio_speed_phase < AUDIO_SPEED_PHASE_ONE) {
            const float fraction = (float) ((double) player.audio_speed_phase / (double) AUDIO_SPEED_PHASE_ONE);
            float *output = player.audio_speed_convert + (size_t) output_frames * player.audio_channels;
            for (int channel = 0; channel < player.audio_channels; channel++)
                output[channel] =
                    player.audio_speed_previous[channel]
                    + (player.audio_speed_filter[channel] - player.audio_speed_previous[channel]) * fraction;

            if (++output_frames == AUDIO_SPEED_BATCH_FRAMES) {
                audio_write(player.audio_speed_convert, output_frames);
                output_frames = 0;
                speed = playback_speed();
                step = (uint64_t) llround(speed * (double) AUDIO_SPEED_PHASE_ONE);
                if (!step) step = 1;
                filter_alpha = speed > 1.0 ? (float) (2.0 / (speed + 1.0)) : 1.0f;
            }
            player.audio_speed_phase += step;
        }
        player.audio_speed_phase -= AUDIO_SPEED_PHASE_ONE;
        memcpy(
            player.audio_speed_previous, player.audio_speed_filter,
            (size_t) player.audio_channels * sizeof(*player.audio_speed_previous)
        );
    }

    if (output_frames > 0) audio_write(player.audio_speed_convert, output_frames);
}

static float boost_sample(const float sample) {
    if (sample > 1.0f) return 1.0f;
    if (sample < -1.0f) return -1.0f;
    return sample;
}

static void audio_callback(void *unused __attribute__((unused)), Uint8 *stream, const int length) {
    if (audio_transition_fill_handoff(stream, length, config.video.volume)) {
        if (player.audio_channels > 0)
            wasabi_eq_process(
                (float *) stream, length / (player.audio_channels * (int) sizeof(float)), player.audio_channels,
                player.audio_rate
            );
        return;
    }
    const int bytes_per_frame = player.audio_channels * (int) sizeof(float);
    if (bytes_per_frame <= 0) {
        SDL_memset(stream, 0, (size_t) length);
        return;
    }

    const int requested = length / bytes_per_frame;
    float *output = (float *) stream;
    if (SDL_GetAtomicInt(&player.paused) || SDL_GetAtomicInt(&player.buffering)) {
        SDL_memset(stream, 0, (size_t) length);
        return;
    }

    int available = audio_available();
    if (player.live && !SDL_GetAtomicInt(&player.eof) && available < requested) {
        if (++player.live_audio_underruns >= LIVE_AUDIO_UNDERRUN_GRACE) begin_live_buffering();
        SDL_memset(stream, 0, (size_t) length);
        return;
    }
    player.live_audio_underruns = 0;
    if (available > requested) available = requested;
    const double speed = audio_callback_speed();
    if (player.audio_clock_valid && player.audio_rate > 0) {
        player.audio_callback_position = player.audio_origin + player.audio_frames_played / (double) player.audio_rate;
        player.audio_callback_duration = (double) available / player.audio_rate;
        player.audio_callback_rate = speed;
        player.audio_callback_ticks = SDL_GetTicks();
    }
    if (available > 0) {
        const int first = available < player.audio_capacity - player.audio_read
                              ? available
                              : player.audio_capacity - player.audio_read;
        memcpy(
            output, player.audio_ring + (size_t) player.audio_read * player.audio_channels,
            (size_t) first * bytes_per_frame
        );
        memcpy(
            output + (size_t) first * player.audio_channels, player.audio_ring,
            (size_t) (available - first) * bytes_per_frame
        );
        player.audio_read = (player.audio_read + available) % player.audio_capacity;
    }
    if (available < requested)
        SDL_memset(
            output + (size_t) available * player.audio_channels, 0, (size_t) (requested - available) * bytes_per_frame
        );

    int output_frames = available;
    if (player.audio_only && audio_transition_ready()) {
        double remaining = player.duration > 0.0 && player.duration > player.position
                               ? player.duration - player.position
                           : player.duration > 0.0 ? 0.0
                                                   : -1.0;
        audio_transition_mix(
            output, available, requested, SDL_GetAtomicInt(&player.eof), remaining, config.video.crossfade
        );
        if (SDL_GetAtomicInt(&player.eof) && audio_available() == 0) audio_transition_mark_handoff();
        if (SDL_GetAtomicInt(&player.eof)) output_frames = requested;
    }

    if (player.audio_clock_valid) player.audio_frames_played += (double) available * speed;

    const int channels = player.audio_channels < 8 ? player.audio_channels : 8;
    const float volume = (float) config.video.volume / 100.0f;
    const int filter = config.video.audio_filter;
    if (filter == 0) {
        if (config.video.volume == 100) {
            wasabi_eq_process(output, output_frames, player.audio_channels, player.audio_rate);
            video_render_audio_samples(output, output_frames, player.audio_channels);
            return;
        }
        const size_t samples = (size_t) output_frames * (size_t) player.audio_channels;
        for (size_t sample = 0; sample < samples; sample++)
            output[sample] = boost_sample(output[sample] * volume);
        wasabi_eq_process(output, output_frames, player.audio_channels, player.audio_rate);
        video_render_audio_samples(output, output_frames, player.audio_channels);
        return;
    }
    for (int frame = 0; frame < output_frames; frame++) {
        for (int channel = 0; channel < channels; channel++) {
            float sample = boost_sample(output[(size_t) frame * player.audio_channels + channel] * volume);
            if (filter == 1) {
                player.audio_filter_state[channel] += 0.15f * (sample - player.audio_filter_state[channel]);
                sample = player.audio_filter_state[channel];
            } else {
                const float filtered =
                    0.90f * (player.audio_filter_state[channel] + sample - player.audio_filter_input[channel]);
                player.audio_filter_input[channel] = sample;
                player.audio_filter_state[channel] = filtered;
                sample = filtered;
            }
            output[(size_t) frame * player.audio_channels + channel] = sample;
        }
    }
    wasabi_eq_process(output, output_frames, player.audio_channels, player.audio_rate);
    video_render_audio_samples(output, output_frames, player.audio_channels);
}

static int sequenced_volume(void) {
    const int volume = config.video.volume < 100 ? config.video.volume : 100;
    return volume * MUX_MIX_MAX_VOLUME / 100;
}

static void audio_postmix(void *unused __attribute__((unused)), Uint8 *stream, const int length) {
    const int bytes_per_frame = player.audio_channels * (int) sizeof(float);
    if (!stream || bytes_per_frame <= 0 || length < bytes_per_frame) return;
    if (config.video.volume > 100) {
        const float gain = (float) config.video.volume / 100.0f;
        float *samples = (float *) stream;
        const size_t count = (size_t) (length / bytes_per_frame) * (size_t) player.audio_channels;
        for (size_t sample = 0; sample < count; sample++)
            samples[sample] = boost_sample(samples[sample] * gain);
    }
    wasabi_eq_process((float *) stream, length / bytes_per_frame, player.audio_channels, player.audio_rate);
    video_render_audio_samples((const float *) stream, length / bytes_per_frame, player.audio_channels);
}

static void queue_clear_locked(void) {
    for (int i = 0; i < VIDEO_QUEUE_SIZE; ++i)
        if (player.video_queue[i]) av_frame_unref(player.video_queue[i]);
    player.video_head = 0;
    player.video_tail = 0;
    player.video_count = 0;
}

static int queue_push(AVFrame *frame) {
    SDL_LockMutex(player.lock);
    while (!SDL_GetAtomicInt(&player.stop) && !player.seek_pending && player.video_count >= player.video_queue_limit) {
        if (player.live && (SDL_GetAtomicInt(&player.buffering) || SDL_GetAtomicInt(&player.paused))) {
            av_frame_unref(player.video_queue[player.video_head]);
            player.video_head = (player.video_head + 1) % player.video_queue_limit;
            player.video_count--;
            break;
        }
        SDL_WaitCondition(player.condition, player.lock);
    }
    if (SDL_GetAtomicInt(&player.stop) || player.seek_pending) {
        SDL_UnlockMutex(player.lock);
        av_frame_unref(frame);
        return 0;
    }
    av_frame_move_ref(player.video_queue[player.video_tail], frame);
    player.video_tail = (player.video_tail + 1) % player.video_queue_limit;
    player.video_count++;
    SDL_UnlockMutex(player.lock);
    return 1;
}

static int queue_pop_locked(AVFrame *destination) {
    if (player.video_count <= 0) return 0;
    av_frame_unref(destination);
    av_frame_move_ref(destination, player.video_queue[player.video_head]);
    player.video_head = (player.video_head + 1) % player.video_queue_limit;
    player.video_count--;
    SDL_SignalCondition(player.condition);
    return 1;
}

static void packet_queue_clear_locked(void) {
    while (player.packet_head) {
        packet_node *node = player.packet_head;
        player.packet_head = node->next;
        av_packet_free(&node->packet);
        free(node);
    }
    player.packet_tail = NULL;
    player.packet_bytes = 0;
    while (player.packet_free) {
        packet_node *node = player.packet_free;
        player.packet_free = node->next;
        av_packet_free(&node->packet);
        free(node);
    }
    player.packet_free_count = 0;
}

static packet_node *packet_node_acquire(void) {
    packet_node *node = NULL;
    SDL_LockMutex(player.lock);
    if (player.packet_free) {
        node = player.packet_free;
        player.packet_free = node->next;
        player.packet_free_count--;
    }
    SDL_UnlockMutex(player.lock);

    if (!node) {
        node = calloc(1, sizeof(*node));
        if (!node) return NULL;
        node->packet = av_packet_alloc();
        if (!node->packet) {
            free(node);
            return NULL;
        }
    }
    node->next = NULL;
    node->bytes = 0;
    return node;
}

static int packet_queue_push(AVPacket *source) {
    packet_node *node = packet_node_acquire();
    if (!node) return 0;
    node->bytes = source->size > 0 ? (size_t) source->size : 1U;
    av_packet_move_ref(node->packet, source);

    SDL_LockMutex(player.lock);
    while (!SDL_GetAtomicInt(&player.stop) && player.packet_head
           && player.packet_bytes + node->bytes > player.packet_limit)
        SDL_WaitCondition(player.condition, player.lock);
    if (SDL_GetAtomicInt(&player.stop)) {
        SDL_UnlockMutex(player.lock);
        av_packet_unref(node->packet);
        SDL_LockMutex(player.lock);
        node->next = player.packet_free;
        player.packet_free = node;
        player.packet_free_count++;
        SDL_UnlockMutex(player.lock);
        return 0;
    }
    if (player.packet_tail)
        player.packet_tail->next = node;
    else
        player.packet_head = node;
    player.packet_tail = node;
    player.packet_bytes += node->bytes;
    SDL_BroadcastCondition(player.condition);
    SDL_UnlockMutex(player.lock);
    return 1;
}

static int packet_queue_pop(AVPacket *destination) {
    SDL_LockMutex(player.lock);
    while (!SDL_GetAtomicInt(&player.stop) && !player.packet_head && !player.demux_eof)
        SDL_WaitCondition(player.condition, player.lock);
    if (!player.packet_head) {
        SDL_UnlockMutex(player.lock);
        return 0;
    }
    packet_node *node = player.packet_head;
    player.packet_head = node->next;
    if (!player.packet_head) player.packet_tail = NULL;
    player.packet_bytes -= node->bytes;
    av_packet_unref(destination);
    av_packet_move_ref(destination, node->packet);
    const int cache = player.packet_free_count < PACKET_CACHE_LIMIT;
    if (cache) {
        node->next = player.packet_free;
        player.packet_free = node;
        player.packet_free_count++;
    }
    SDL_BroadcastCondition(player.condition);
    SDL_UnlockMutex(player.lock);
    if (!cache) {
        av_packet_free(&node->packet);
        free(node);
    }
    return 1;
}

static int interrupt_io(void *unused __attribute__((unused))) {
    if (SDL_GetAtomicInt(&player.stop)) return 1;
    const uint32_t started = (uint32_t) SDL_GetAtomicInt(&player.interrupt_ticks);
    if (!started) return 0;
    return SDL_GetTicks() - started > (player.live ? 15000U : 30000U);
}

static int64_t live_stream_bitrate(const unsigned int stream_index) {
    int64_t bitrate = player.format->streams[stream_index]->codecpar->bit_rate;
    for (unsigned int index = 0; index < player.format->nb_programs; index++) {
        AVProgram *program = player.format->programs[index];
        int contains = 0;
        for (unsigned int item = 0; item < program->nb_stream_indexes; item++)
            if (program->stream_index[item] == stream_index) {
                contains = 1;
                break;
            }
        if (!contains) continue;
        const AVDictionaryEntry *entry = av_dict_get(program->metadata, "variant_bitrate", NULL, 0);
        if (!entry) continue;
        char *end = NULL;
        const long long value = strtoll(entry->value, &end, 10);
        if (end != entry->value && !*end && value > bitrate) bitrate = value;
    }
    return bitrate;
}

typedef struct {
    char *data;
    size_t size;
    size_t capacity;
    int overflow;
} hls_manifest_buffer;

typedef struct {
    char *uri;
    int64_t bitrate;
    int width;
    int height;
    size_t order;
} hls_manifest_variant;

static size_t hls_manifest_write(void *contents, const size_t size, const size_t count, void *userdata) {
    hls_manifest_buffer *buffer = userdata;
    if (!size || count > SIZE_MAX / size) return 0;
    const size_t bytes = size * count;
    if (!bytes || buffer->overflow) return bytes;
    if (bytes > HLS_MANIFEST_LIMIT || buffer->size > HLS_MANIFEST_LIMIT - bytes) {
        buffer->overflow = 1;
        return 0;
    }
    const size_t required = buffer->size + bytes + 1;
    if (required > buffer->capacity) {
        size_t capacity = buffer->capacity ? buffer->capacity : 32U * 1024U;
        while (capacity < required && capacity < HLS_MANIFEST_LIMIT + 1U) {
            const size_t next = capacity * 2U;
            capacity = next > capacity && next <= HLS_MANIFEST_LIMIT + 1U ? next : HLS_MANIFEST_LIMIT + 1U;
        }
        char *data = realloc(buffer->data, capacity);
        if (!data) return 0;
        buffer->data = data;
        buffer->capacity = capacity;
    }
    memcpy(buffer->data + buffer->size, contents, bytes);
    buffer->size += bytes;
    buffer->data[buffer->size] = '\0';
    return bytes;
}

static int64_t hls_attribute_bitrate(const char *line) {
    const char *value = strcasestr(line, "AVERAGE-BANDWIDTH=");
    if (value) {
        value += strlen("AVERAGE-BANDWIDTH=");
    } else {
        value = strcasestr(line, "BANDWIDTH=");
        if (!value) return 0;
        value += strlen("BANDWIDTH=");
    }
    char *end = NULL;
    const long long bitrate = strtoll(value, &end, 10);
    return end != value && bitrate > 0 ? bitrate : 0;
}

static void hls_attribute_resolution(const char *line, int *width, int *height) {
    *width = 0;
    *height = 0;
    const char *value = strcasestr(line, "RESOLUTION=");
    if (!value) return;
    value += strlen("RESOLUTION=");
    int parsed_width = 0;
    int parsed_height = 0;
    if (sscanf(value, "%dx%d", &parsed_width, &parsed_height) != 2 || parsed_width <= 0 || parsed_height <= 0) return;
    *width = parsed_width;
    *height = parsed_height;
}

static int compare_hls_manifest_variant(const void *left, const void *right) {
    const hls_manifest_variant *a = left;
    const hls_manifest_variant *b = right;
    if (a->bitrate < b->bitrate) return -1;
    if (a->bitrate > b->bitrate) return 1;
    if (a->order < b->order) return -1;
    if (a->order > b->order) return 1;
    return 0;
}

static size_t automatic_live_variant(const live_variant *variants, const size_t count) {
    if (!variants || !count) return 0;

    const int64_t output_pixels = (int64_t) device.mux.width * device.mux.height;
    size_t selected = 0;
    int has_resolution = 0;
    int found = 0;
    for (size_t index = 0; index < count; index++) {
        if (variants[index].width <= 0 || variants[index].height <= 0) continue;
        has_resolution = 1;
        const int64_t pixels = (int64_t) variants[index].width * variants[index].height;
        if (pixels > output_pixels
            || (variants[index].bitrate > 0 && variants[index].bitrate > LIVE_AUTOMATIC_BITRATE_LIMIT))
            continue;
        selected = index;
        found = 1;
    }
    if (found || has_resolution) return selected;

    for (size_t index = 0; index < count; index++) {
        if (variants[index].bitrate > 0 && variants[index].bitrate > LIVE_AUTOMATIC_BITRATE_LIMIT) break;
        selected = index;
    }
    return selected;
}

static char *hls_absolute_uri(const char *base, const char *uri) {
    if (!base || !uri || !*uri) return NULL;
    if (strncasecmp(uri, "http://", 7) == 0 || strncasecmp(uri, "https://", 8) == 0) return strdup(uri);

    const char *scheme = strstr(base, "://");
    if (!scheme) return NULL;
    const char *authority = scheme + 3;
    const char *path = strchr(authority, '/');
    const size_t origin_length = path ? (size_t) (path - base) : strlen(base);

    if (uri[0] == '/') {
        if (uri[1] == '/') {
            const size_t scheme_length = (size_t) (scheme - base + 1);
            char *absolute = malloc(scheme_length + strlen(uri) + 1);
            if (!absolute) return NULL;
            memcpy(absolute, base, scheme_length);
            strcpy(absolute + scheme_length, uri);
            return absolute;
        }
        char *absolute = malloc(origin_length + strlen(uri) + 1);
        if (!absolute) return NULL;
        memcpy(absolute, base, origin_length);
        strcpy(absolute + origin_length, uri);
        return absolute;
    }

    const char *end = strpbrk(base, "?#");
    if (!end) end = base + strlen(base);
    const char *slash = end;
    while (slash > base && slash[-1] != '/')
        slash--;
    const size_t directory_length = (size_t) (slash - base);
    char *absolute = malloc(directory_length + strlen(uri) + 1);
    if (!absolute) return NULL;
    memcpy(absolute, base, directory_length);
    strcpy(absolute + directory_length, uri);
    return absolute;
}

static char *resolve_live_manifest(const char *uri) {
    if (!uri || (!strcasestr(uri, ".m3u8") && !strcasestr(uri, ".m3u?"))) return NULL;

    static int curl_ready;
    if (!curl_ready) {
        if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) return NULL;
        curl_ready = 1;
    }

    CURL *curl = curl_easy_init();
    if (!curl) return NULL;
    hls_manifest_buffer body = {0};
    curl_easy_setopt(curl, CURLOPT_URL, uri);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, hls_manifest_write);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body);
    curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, 8000L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, 15000L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 100L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 8L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "MustardOS-Wasabi/1.0");
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(curl, CURLOPT_CAINFO, "/etc/ssl/certs/ca-certificates.crt");
#if LIBCURL_VERSION_NUM >= 0x075500
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
#else
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS, CURLPROTO_HTTP | CURLPROTO_HTTPS);
    curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, CURLPROTO_HTTP | CURLPROTO_HTTPS);
#endif
    if (config.settings.network.proxy_server[0]) {
        curl_easy_setopt(curl, CURLOPT_PROXY, config.settings.network.proxy_server);
        if (config.settings.network.proxy_noproxy[0])
            curl_easy_setopt(curl, CURLOPT_NOPROXY, config.settings.network.proxy_noproxy);
    }

    const CURLcode result = curl_easy_perform(curl);
    char *effective = NULL;
    char *effective_copy = NULL;
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    if (result == CURLE_OK && status >= 200 && status < 400
        && curl_easy_getinfo(curl, CURLINFO_EFFECTIVE_URL, &effective) == CURLE_OK && effective)
        effective_copy = strdup(effective);
    curl_easy_cleanup(curl);
    if (!effective_copy || body.overflow || !body.data || !strstr(body.data, "#EXT-X-STREAM-INF")
        || (strcasestr(body.data, "#EXT-X-MEDIA:") && strcasestr(body.data, "TYPE=AUDIO"))) {
        free(effective_copy);
        free(body.data);
        return NULL;
    }

    hls_manifest_variant *variants = NULL;
    size_t variant_count = 0;
    int64_t pending_bitrate = -1;
    int pending_width = 0;
    int pending_height = 0;
    char *save = NULL;
    for (char *line = strtok_r(body.data, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        while (*line == ' ' || *line == '\t' || *line == '\r')
            line++;
        size_t length = strlen(line);
        while (length && (line[length - 1] == ' ' || line[length - 1] == '\t' || line[length - 1] == '\r'))
            line[--length] = '\0';
        if (strncasecmp(line, "#EXT-X-STREAM-INF:", 18) == 0) {
            pending_bitrate = hls_attribute_bitrate(line + 18);
            hls_attribute_resolution(line + 18, &pending_width, &pending_height);
            continue;
        }
        if (pending_bitrate < 0 || !*line || *line == '#') continue;
        hls_manifest_variant *next = realloc(variants, (variant_count + 1) * sizeof(*next));
        if (!next) break;
        variants = next;
        variants[variant_count].uri = strdup(line);
        variants[variant_count].bitrate = pending_bitrate;
        variants[variant_count].width = pending_width;
        variants[variant_count].height = pending_height;
        variants[variant_count].order = variant_count;
        if (!variants[variant_count].uri) break;
        variant_count++;
        pending_bitrate = -1;
        pending_width = 0;
        pending_height = 0;
    }
    free(body.data);
    if (!variant_count) {
        free(variants);
        free(effective_copy);
        return NULL;
    }

    qsort(variants, variant_count, sizeof(*variants), compare_hls_manifest_variant);
    size_t selected = 0;
    if (config.wasabi.live_quality == 0) {
        live_variant *automatic = calloc(variant_count, sizeof(*automatic));
        if (automatic) {
            for (size_t index = 0; index < variant_count; index++) {
                automatic[index].stream = -1;
                automatic[index].bitrate = variants[index].bitrate;
                automatic[index].width = variants[index].width;
                automatic[index].height = variants[index].height;
            }
            selected = automatic_live_variant(automatic, variant_count);
            free(automatic);
        }
    } else if (config.wasabi.live_quality == 2) {
        selected = variant_count / 2;
    } else if (config.wasabi.live_quality == 3) {
        selected = variant_count - 1;
    }

    player.live_variants = calloc(variant_count, sizeof(*player.live_variants));
    if (player.live_variants) {
        player.live_variant_count = variant_count;
        for (size_t index = 0; index < variant_count; index++) {
            player.live_variants[index].stream = -1;
            player.live_variants[index].bitrate = variants[index].bitrate;
            player.live_variants[index].width = variants[index].width;
            player.live_variants[index].height = variants[index].height;
        }
    }
    player.live_selected_bitrate = variants[selected].bitrate;
    LOG_INFO(
        "muxmedia", "Live rendition %dx%d at %lld bps for %dx%d output", variants[selected].width,
        variants[selected].height, (long long) variants[selected].bitrate, device.mux.width, device.mux.height
    );
    char *selected_uri = hls_absolute_uri(effective_copy, variants[selected].uri);
    for (size_t index = 0; index < variant_count; index++)
        free(variants[index].uri);
    free(variants);
    free(effective_copy);
    if (selected_uri) player.live_manifest_resolved = 1;
    return selected_uri;
}

static int compare_live_variant(const void *left, const void *right) {
    const live_variant *a = left;
    const live_variant *b = right;
    if (a->bitrate < b->bitrate) return -1;
    if (a->bitrate > b->bitrate) return 1;
    return a->stream - b->stream;
}

static int select_live_video_stream(const int automatic) {
    player.live_variants = calloc(player.format->nb_streams, sizeof(*player.live_variants));
    if (!player.live_variants) return automatic;
    for (unsigned int index = 0; index < player.format->nb_streams; index++) {
        if (player.format->streams[index]->codecpar->codec_type != AVMEDIA_TYPE_VIDEO) continue;
        player.live_variants[player.live_variant_count++] = (live_variant) {
            .stream = (int) index,
            .bitrate = live_stream_bitrate(index),
            .width = player.format->streams[index]->codecpar->width,
            .height = player.format->streams[index]->codecpar->height,
        };
    }
    if (!player.live_variant_count) return automatic;
    qsort(player.live_variants, player.live_variant_count, sizeof(*player.live_variants), compare_live_variant);

    size_t selected = 0;
    if (config.wasabi.live_quality == 0) {
        selected = automatic_live_variant(player.live_variants, player.live_variant_count);
    } else if (config.wasabi.live_quality == 2) {
        selected = player.live_variant_count / 2;
    } else if (config.wasabi.live_quality == 3) {
        selected = player.live_variant_count - 1;
    }
    player.live_selected_bitrate = player.live_variants[selected].bitrate;
    return player.live_variants[selected].stream;
}

static int live_audio_stream_for_video(const int video_stream) {
    if (!player.format || video_stream < 0) return -1;
    for (unsigned int index = 0; index < player.format->nb_programs; index++) {
        AVProgram *program = player.format->programs[index];
        int contains_video = 0;
        for (unsigned int item = 0; item < program->nb_stream_indexes; item++)
            if ((int) program->stream_index[item] == video_stream) {
                contains_video = 1;
                break;
            }
        if (!contains_video) continue;
        for (unsigned int item = 0; item < program->nb_stream_indexes; item++) {
            const unsigned int stream = program->stream_index[item];
            if (stream < player.format->nb_streams
                && player.format->streams[stream]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO)
                return (int) stream;
        }
    }
    for (unsigned int stream = 0; stream < player.format->nb_streams; stream++)
        if (player.format->streams[stream]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) return (int) stream;
    return -1;
}

static void discard_unselected_live_streams(const int video_stream, const int audio_stream) {
    if (!player.format) return;
    for (unsigned int stream = 0; stream < player.format->nb_streams; stream++)
        player.format->streams[stream]->discard =
            (int) stream == video_stream || (int) stream == audio_stream ? AVDISCARD_DEFAULT : AVDISCARD_ALL;
}

int video_player_live_quality_available(void) {
    return player.live && player.live_variant_count > 1;
}

int video_player_tracker_loop_available(void) {
    return player.audio_only && player.tracker_audio;
}

int video_player_subtitles_available(void) {
    return !player.live && !player.audio_only && player.video_decoder && subtitle_track_count() > 0;
}

void video_player_subtitle_select(const int index) {
    if (subtitle_select(index) && player.format) request_seek_to_mode(player.position, 0);
    player.present_dirty = 1;
    display_composite_frame();
}

int video_player_seek_available(void) {
    return !player.live && player.duration > 0.0;
}

int video_player_speed_available(void) {
    return !player.live && !player.sequenced_audio && (player.video_decoder || player.audio_decoder);
}

static void format_live_bitrate(char *buffer, const size_t size, const int64_t bitrate) {
    if (bitrate >= 1000000)
        snprintf(buffer, size, "%.1f Mbps", (double) bitrate / 1000000.0);
    else if (bitrate > 0)
        snprintf(buffer, size, "%lld kbps", (long long) ((bitrate + 500) / 1000));
    else
        snprintf(buffer, size, "%s", lang.generic.unknown);
}

void video_player_live_quality_value(char *buffer, const size_t size) {
    if (!buffer || !size) return;
    if (config.wasabi.live_quality == 0) {
        if (player.live_selected_bitrate > 0) {
            char bitrate[32];
            format_live_bitrate(bitrate, sizeof(bitrate), player.live_selected_bitrate);
            snprintf(buffer, size, "%s (%s)", lang.wasabi_automatic, bitrate);
        } else {
            snprintf(buffer, size, "%s", lang.wasabi_automatic);
        }
        return;
    }
    if (player.live_variant_count) {
        size_t selected = config.wasabi.live_quality == 1   ? 0
                          : config.wasabi.live_quality == 2 ? player.live_variant_count / 2
                                                            : player.live_variant_count - 1;
        format_live_bitrate(buffer, size, player.live_variants[selected].bitrate);
        return;
    }
    snprintf(
        buffer, size, "%s",
        config.wasabi.live_quality == 1   ? lang.generic.low
        : config.wasabi.live_quality == 2 ? lang.generic.medium
                                          : lang.generic.high
    );
}

static const char *hardware_decoder_name(const enum AVCodecID codec) {
    switch (codec) {
        case AV_CODEC_ID_H264:
            return "h264_v4l2m2m";
        case AV_CODEC_ID_HEVC:
            return "hevc_v4l2m2m";
        case AV_CODEC_ID_MPEG1VIDEO:
            return "mpeg1_v4l2m2m";
        case AV_CODEC_ID_MPEG2VIDEO:
            return "mpeg2_v4l2m2m";
        case AV_CODEC_ID_MPEG4:
            return "mpeg4_v4l2m2m";
        case AV_CODEC_ID_VP8:
            return "vp8_v4l2m2m";
        case AV_CODEC_ID_VP9:
            return "vp9_v4l2m2m";
        case AV_CODEC_ID_VC1:
            return "vc1_v4l2m2m";
        default:
            return NULL;
    }
}

static const AVCodec *software_decoder(const enum AVCodecID codec) {
    if (codec == AV_CODEC_ID_AV1) {
        const AVCodec *decoder = avcodec_find_decoder_by_name("libdav1d");
        if (!decoder) decoder = avcodec_find_decoder_by_name("libaom-av1");
        if (decoder) return decoder;
        video_codec_unsupported = 1;
    }
    return avcodec_find_decoder(codec);
}

static AVCodecContext *open_decoder(const int stream_index, const int hardware) {
    AVStream *stream = player.format->streams[stream_index];
    const AVCodec *codec = NULL;
    if (hardware) {
        const char *name = hardware_decoder_name(stream->codecpar->codec_id);
        if (name) codec = avcodec_find_decoder_by_name(name);
    }
    if (!codec) codec = software_decoder(stream->codecpar->codec_id);
    if (!codec) return NULL;

    AVCodecContext *context = avcodec_alloc_context3(codec);
    if (!context) return NULL;
    if (avcodec_parameters_to_context(context, stream->codecpar) < 0) {
        avcodec_free_context(&context);
        return NULL;
    }
    if (stream->codecpar->codec_type == AVMEDIA_TYPE_VIDEO) {
        int threads = SDL_GetNumLogicalCPUCores();
        if (threads < 1) threads = 1;
        const int64_t area = (int64_t) stream->codecpar->width * stream->codecpar->height;
        const int most = area >= (int64_t) 1920 * 1080 ? DECODE_THREADS_LARGE : DECODE_THREADS;
        if (threads > most) threads = most;
        if (area > 0 && area < (int64_t) 640 * 480 && threads > 2)
            threads = 2;
        else if (area > 0 && area < (int64_t) 1280 * 720 && threads > 3)
            threads = 3;
        context->thread_count = threads;
        context->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;
    } else {
        context->thread_count = 1;
        context->thread_type = 0;
    }
    if (avcodec_open2(context, codec, NULL) < 0) {
        avcodec_free_context(&context);
        if (hardware) return open_decoder(stream_index, 0);
        return NULL;
    }
    LOG_INFO("muxmedia", "Using %s for stream %d", codec->name, stream_index);
    return context;
}

static int setup_resampler(const AVFrame *frame) {
    if (player.resample) return 1;
    AVChannelLayout output_layout;
    av_channel_layout_default(&output_layout, player.audio_channels);
    const int result = swr_alloc_set_opts2(
        &player.resample, &output_layout, AV_SAMPLE_FMT_FLT, player.audio_rate, &frame->ch_layout,
        (enum AVSampleFormat) frame->format, frame->sample_rate, 0, NULL
    );
    av_channel_layout_uninit(&output_layout);
    if (result < 0 || !player.resample || swr_init(player.resample) < 0) {
        swr_free(&player.resample);
        return 0;
    }
    return 1;
}

static void decode_audio(const AVPacket *packet) {
    if (!player.audio_decoder || avcodec_send_packet(player.audio_decoder, packet) < 0) return;
    while (!SDL_GetAtomicInt(&player.stop) && avcodec_receive_frame(player.audio_decoder, player.decode_frame) >= 0) {
        if (setup_resampler(player.decode_frame)) {
            static const int rate_control[] = {0, 25, 50, 100, 200};
            const int deviation = rate_control[config.video.rate_control];
            if (player.live && deviation > 0 && player.audio_capacity > 0) {
                mux_mix_lock();
                const int fill = audio_available();
                mux_mix_unlock();
                int target = player.audio_rate * live_audio_target_seconds();
                if (target >= player.audio_capacity) target = player.audio_capacity - 1;
                int correction = target - fill;
                const int maximum = player.audio_rate * deviation / 10000;
                if (correction > maximum) correction = maximum;
                if (correction < -maximum) correction = -maximum;
                swr_set_compensation(player.resample, correction, player.audio_rate);
            }
            uint8_t *output = (uint8_t *) player.audio_convert;
            const int frames = swr_convert(
                player.resample, &output, AUDIO_CONVERT_FRAMES, (const uint8_t **) player.decode_frame->data,
                player.decode_frame->nb_samples
            );
            if (frames > 0) {
                mux_mix_lock();
                const double timestamp = normalise_position(frame_seconds(player.decode_frame, player.audio_time_base));
                if (timestamp >= 0.0) {
                    if (!player.audio_clock_valid) {
                        player.audio_origin = timestamp;
                        player.audio_frames_played = 0;
                        player.audio_clock_valid = 1;
                    } else if (player.live && player.audio_rate > 0) {
                        const double expected =
                            player.audio_origin
                            + (double) (player.audio_frames_played + audio_available()) / player.audio_rate;
                        const double difference = timestamp - expected;
                        if (fabs(difference) >= LIVE_AUDIO_CLOCK_HARD_SECONDS) {
                            player.audio_origin += difference;
                        } else if (fabs(difference) >= LIVE_AUDIO_CLOCK_SOFT_SECONDS) {
                            double correction = difference * LIVE_AUDIO_CLOCK_CORRECTION_FACTOR;
                            if (correction > LIVE_AUDIO_CLOCK_STEP_SECONDS)
                                correction = LIVE_AUDIO_CLOCK_STEP_SECONDS;
                            else if (correction < -LIVE_AUDIO_CLOCK_STEP_SECONDS)
                                correction = -LIVE_AUDIO_CLOCK_STEP_SECONDS;
                            player.audio_origin += correction;
                        }
                    }
                }
                mux_mix_unlock();
                if (!player.live)
                    audio_speed_write(player.audio_convert, frames);
                else
                    audio_write(player.audio_convert, frames);
            }
        }
        av_frame_unref(player.decode_frame);
    }
}

static int visual_filters_active(const AVFrame *frame) {
    return player.deinterlace && frame && (frame->flags & AV_FRAME_FLAG_INTERLACED);
}

static int setup_video_filters(const AVFrame *frame) {
    if (player.filter_graph && player.filter_width == frame->width && player.filter_height == frame->height
        && player.filter_format == frame->format)
        return 1;
    avfilter_graph_free(&player.filter_graph);
    player.filter_source = NULL;
    player.filter_sink = NULL;
    char arguments[256];
    snprintf(
        arguments, sizeof(arguments), "video_size=%dx%d:pix_fmt=%d:time_base=%d/%d:pixel_aspect=%d/%d", frame->width,
        frame->height, frame->format, player.video_time_base.num, player.video_time_base.den,
        frame->sample_aspect_ratio.num ? frame->sample_aspect_ratio.num : 1,
        frame->sample_aspect_ratio.den ? frame->sample_aspect_ratio.den : 1
    );

    player.filter_graph = avfilter_graph_alloc();
    if (!player.filter_graph) return 0;
    const AVFilter *buffer = avfilter_get_by_name("buffer");
    const AVFilter *sink = avfilter_get_by_name("buffersink");
    if (!buffer || !sink
        || avfilter_graph_create_filter(&player.filter_source, buffer, "source", arguments, NULL, player.filter_graph)
               < 0
        || avfilter_graph_create_filter(&player.filter_sink, sink, "sink", NULL, NULL, player.filter_graph) < 0) {
        avfilter_graph_free(&player.filter_graph);
        player.filter_source = NULL;
        player.filter_sink = NULL;
        return 0;
    }

    AVFilterContext *tail = player.filter_source;
    if (player.deinterlace) {
        AVFilterContext *next = NULL;
        const AVFilter *filter = avfilter_get_by_name("bwdif");
        if (!filter
            || avfilter_graph_create_filter(
                   &next, filter, "deinterlace", "mode=send_frame:parity=auto:deint=interlaced", NULL,
                   player.filter_graph
               ) < 0
            || avfilter_link(tail, 0, next, 0) < 0)
            goto failed;
        tail = next;
    }

    if (avfilter_link(tail, 0, player.filter_sink, 0) < 0 || avfilter_graph_config(player.filter_graph, NULL) < 0) {
    failed:
        avfilter_graph_free(&player.filter_graph);
        player.filter_source = NULL;
        player.filter_sink = NULL;
        return 0;
    }
    player.filter_width = frame->width;
    player.filter_height = frame->height;
    player.filter_format = frame->format;
    return 1;
}

static void reset_decode_count(void) {
    player.decode_pending = 0;
    player.decode_delay = 0;
    player.decode_settled = 0;
    player.decode_skipping = 0;
}

static void reset_decode_skip(void) {
    player.skip_level = -1;
    player.skip_until_key = 0;
    player.skip_low_since = 0;
    player.skip_prime_until = SDL_GetTicks() + DECODE_PRIME_MS;
    reset_decode_count();
}

static void count_decoded(const int sent, const int received) {
    player.decode_pending += sent - received;
    if (player.skip_level >= 3) {
        player.decode_skipping = 1;
        player.decode_settled = 0;
    } else if (player.decode_skipping && sent && ++player.decode_settled >= DECODE_SETTLED_PACKETS) {
        player.decode_skipping = 0;
    }
    if (!player.decode_skipping) {
        player.decode_delay = player.decode_pending;
        return;
    }
    const int64_t skipped = player.decode_pending - player.decode_delay;
    if (skipped <= 0) return;
    player.decode_skipped += (unsigned) skipped;
    player.decode_pending = player.decode_delay;
    SDL_SetAtomicInt(&player.frames_skipped, (int) player.decode_skipped);
}

static unsigned frames_lost(void) {
    return player.frames_dropped + (unsigned) SDL_GetAtomicInt(&player.frames_skipped);
}

static void live_performance_tick(const uint32_t now) {
    if (!player.live || !MU_TICKS_PASSED(now, live_performance.next_check)) return;
    live_performance.next_check = now + LIVE_PERFORMANCE_CHECK_MS;

    const unsigned lost = frames_lost();
    const int struggling = lost > live_performance.lost || (SDL_GetAtomicInt(&player.buffering) && !player.live_failed);
    live_performance.lost = lost;

    if (struggling) {
        live_performance.steady_since = now;
        if (live_performance.active) return;
        if (live_performance.hold_ms < LIVE_PERFORMANCE_HOLD_LIMIT_MS) live_performance.hold_ms *= 2;
        live_performance_begin();
        return;
    }
    if (live_performance.active && now - live_performance.steady_since >= live_performance.hold_ms)
        live_performance_end();
}

static int decode_lead_percent(void) {
    SDL_LockMutex(player.lock);
    const int queued = player.video_count;
    const int waiting = player.packet_head != NULL;
    SDL_UnlockMutex(player.lock);
    if (player.live && !waiting) return 100;

    mux_mix_lock();
    const int audible = player.audio_clock_valid && player.audio_capacity > 0 && player.audio_rate > 0;
    mux_mix_unlock();
    if (audible) {
        double target = DECODE_LIVE_SECONDS;
        if (!player.live) {
            target = player.frame_rate > 0.0 ? player.video_queue_limit / player.frame_rate : LOCAL_VIDEO_QUEUE_SECONDS;
            target /= audio_callback_speed();
        }
        const double capacity = (double) (player.audio_capacity - 1) / player.audio_rate;
        if (target > capacity) target = capacity;
        mux_mix_lock();
        const double ready = (double) audio_available() / player.audio_rate;
        mux_mix_unlock();
        return ready >= target ? 100 : (int) (ready * 100.0 / target);
    }

    const double shown = player.presented_timestamp;
    if (shown < 0.0) return 100;
    if (SDL_GetAtomicInt(&player.clock_ms) - (int) (shown * 1000.0) > DECODE_LATE_MS * 2 && queued == 0) return 0;
    return queued * 100 / player.video_queue_limit;
}

static void set_decode_skip(const int level) {
    if (player.skip_level == level) return;
    AVCodecContext *context = player.video_decoder;
    const int keeps_references = context->codec_id == AV_CODEC_ID_HEVC;
    player.skip_level = level;
    context->skip_loop_filter = level >= 2 ? AVDISCARD_ALL : level == 1 ? AVDISCARD_NONREF : AVDISCARD_DEFAULT;
    context->skip_frame = level >= 5                        ? AVDISCARD_NONKEY
                          : level == 4 && !keeps_references ? AVDISCARD_BIDIR
                          : level >= 3                      ? AVDISCARD_NONREF
                                                            : AVDISCARD_DEFAULT;
}

static void choose_decode_skip(const AVPacket *packet) {
    if (!packet || !player.video_decoder) return;
    const uint32_t now = SDL_GetTicks();
    const int percent = decode_lead_percent();

    if (SDL_GetAtomicInt(&player.paused) || !MU_TICKS_PASSED(now, player.skip_prime_until)) {
        if (percent >= DECODE_FILTER_PERCENT && player.presented_timestamp >= 0.0) player.skip_prime_until = now;
        if (!player.skip_until_key) set_decode_skip(0);
        return;
    }

    if (player.skip_until_key) {
        if (!(packet->flags & AV_PKT_FLAG_KEY) || percent < DECODE_DROP_PERCENT) return;
        player.skip_until_key = 0;
        player.skip_low_since = 0;
        LOG_INFO("muxmedia", "Video decoder resumed at a key frame");
    }

    if (percent >= DECODE_KEY_PERCENT) {
        player.skip_low_since = 0;
    } else if (!player.skip_low_since || percent >= player.skip_low_percent + DECODE_KEY_GAIN_PERCENT) {
        player.skip_low_since = now ? now : 1;
        player.skip_low_percent = percent;
    } else if (MU_TICKS_PASSED(now, player.skip_low_since + DECODE_KEY_ENTER_MS)) {
        player.skip_until_key = 1;
        player.skip_strained_until = now + DECODE_STRAINED_MS;
        set_decode_skip(5);
        LOG_INFO("muxmedia", "Video decoder waiting for a key frame");
        return;
    }

    int level = percent < DECODE_BIDIR_PERCENT        ? 4
                : percent < DECODE_DROP_PERCENT       ? 3
                : percent < DECODE_UNFILTERED_PERCENT ? 2
                : percent < DECODE_FILTER_PERCENT     ? 1
                                                      : 0;
    if (level < 2 && player.skip_strained_until) {
        if (MU_TICKS_PASSED(now, player.skip_strained_until))
            player.skip_strained_until = 0;
        else
            level = 2;
    }
    set_decode_skip(level);
}

static void decode_video(const AVPacket *packet) {
    choose_decode_skip(packet);
    if (player.skip_until_key && player.video_decoder && player.video_decoder->codec_id == AV_CODEC_ID_VP9) {
        SDL_SetAtomicInt(&player.frames_skipped, (int) ++player.decode_skipped);
        return;
    }
    if (!player.video_decoder || avcodec_send_packet(player.video_decoder, packet) < 0) return;
    count_decoded(packet != NULL, 0);
    while (!SDL_GetAtomicInt(&player.stop) && avcodec_receive_frame(player.video_decoder, player.decode_frame) >= 0) {
        count_decoded(0, 1);
        const int revision = SDL_GetAtomicInt(&player.filter_revision);
        if (revision != player.filter_applied_revision) {
            avfilter_graph_free(&player.filter_graph);
            player.filter_source = NULL;
            player.filter_sink = NULL;
            player.filter_applied_revision = revision;
        }
        if (!visual_filters_active(player.decode_frame) || !setup_video_filters(player.decode_frame)) {
            if (!queue_push(player.decode_frame)) break;
            continue;
        }
        if (av_buffersrc_add_frame_flags(player.filter_source, player.decode_frame, 0) < 0) {
            av_frame_unref(player.decode_frame);
            continue;
        }
        while (av_buffersink_get_frame(player.filter_sink, player.filter_frame) >= 0)
            if (!queue_push(player.filter_frame)) break;
    }
}

void video_player_image_settings_changed(void) {
    video_render_settings_changed();
}

void video_player_effect_settings_changed(void) {
    video_render_effects_changed();
}

int video_player_paused(void) {
    return SDL_GetAtomicInt(&player.paused);
}

void video_player_toggle_menu_playback(void) {
    if (player.live) return;
    if (SDL_GetAtomicInt(&player.paused)) {
        resume_playback();
        player.menu_resume_playback = 1;
        return;
    }
    player.clock_origin = playback_clock();
    SDL_SetAtomicInt(&player.paused, 1);
    if (player.sequenced_audio) mux_music_pause();
    set_present_timer_idle(1);
    player.menu_resume_playback = 0;
    video_playback_ui_set_paused(1);
}

void video_player_audio_settings_changed(void) {
    wasabi_eq_changed();
    if (player.sequenced_audio) mux_music_volume(sequenced_volume());
    mux_mix_lock();
    memset(player.audio_filter_state, 0, sizeof(player.audio_filter_state));
    memset(player.audio_filter_input, 0, sizeof(player.audio_filter_input));
    mux_mix_unlock();
    if (!config.video.fast_forward_mode) set_fast_forward(0);
    if (!config.video.slow_motion_mode) set_slow_motion(0);
    if (player.fast_forward_active) set_speed_target(fast_forward_speed());
    if (player.slow_motion_active) set_speed_target(slow_motion_speed());
}

void video_player_audio_ui_changed(void) {
    if (!player.audio_only) return;
    if (!wasabi_audio_ui_init(&player.audio_information)) return;
    wasabi_audio_ui_update(player.position, player.duration, SDL_GetAtomicInt(&player.paused));
    display_composite_frame();
}

void video_player_modes_changed(void) {
    if (player.audio_only && !audio_transition_handoff()) {
        audio_transition_cancel();
        start_audio_transition();
    }
    video_playback_ui_modes_changed();
    wasabi_audio_ui_modes_changed();
    display_composite_frame();
}

void video_player_transition_settings_changed(void) {
    if (!player.audio_only || audio_transition_handoff()) return;
    audio_transition_cancel();
    start_audio_transition();
}

void video_player_diagnostics(char *buffer, const size_t size) {
    if (!buffer || !size) return;
    const enum AVCodecID video_id = player.video_decoder ? player.video_decoder->codec_id
                                    : player.format && player.video_stream >= 0
                                        ? player.format->streams[player.video_stream]->codecpar->codec_id
                                        : AV_CODEC_ID_NONE;
    const enum AVCodecID audio_id = player.audio_decoder ? player.audio_decoder->codec_id
                                    : player.format && player.audio_stream >= 0
                                        ? player.format->streams[player.audio_stream]->codecpar->codec_id
                                        : AV_CODEC_ID_NONE;
    const char *video_codec = video_id != AV_CODEC_ID_NONE ? avcodec_get_name(video_id) : "None";
    const char *audio_codec = audio_id != AV_CODEC_ID_NONE ? avcodec_get_name(audio_id) : "None";
    int queued_video = 0;
    int queued_audio = 0;
    if (player.lock) {
        SDL_LockMutex(player.lock);
        queued_video = player.video_count;
        SDL_UnlockMutex(player.lock);
    }
    mux_mix_lock();
    queued_audio = audio_available();
    mux_mix_unlock();
    snprintf(
        buffer, size, "%s: %s\n%s: %d\xC3\x97%d\n%s: %d\n%s: %s\n%s: %d Hz / %d channel%s\n%s: %d",
        lang.muxretro.information_screen.section_video, video_codec, lang.muxmedia.resolution,
        player.video_decoder                        ? player.video_decoder->width
        : player.format && player.video_stream >= 0 ? player.format->streams[player.video_stream]->codecpar->width
                                                    : 0,
        player.video_decoder                        ? player.video_decoder->height
        : player.format && player.video_stream >= 0 ? player.format->streams[player.video_stream]->codecpar->height
                                                    : 0,
        lang.muxmedia.queued_frames, queued_video, lang.muxretro.information_screen.section_audio, audio_codec,
        lang.muxmedia.audio_output, player.audio_rate, player.audio_channels, player.audio_channels == 1 ? "" : "s",
        lang.muxmedia.queued_samples, queued_audio
    );
}

void video_player_get_information(video_player_info *information) {
    if (!information) return;
    memset(information, 0, sizeof(*information));

    snprintf(
        information->video_codec, sizeof(information->video_codec), "%s",
        player.video_decoder ? avcodec_get_name(player.video_decoder->codec_id)
        : player.format && player.video_stream >= 0
            ? avcodec_get_name(player.format->streams[player.video_stream]->codecpar->codec_id)
            : lang.generic.none
    );
    snprintf(
        information->audio_codec, sizeof(information->audio_codec), "%s",
        player.sequenced_audio ? "MIDI"
        : player.audio_decoder ? avcodec_get_name(player.audio_decoder->codec_id)
        : player.format && player.audio_stream >= 0
            ? avcodec_get_name(player.format->streams[player.audio_stream]->codecpar->codec_id)
            : lang.generic.none
    );
    const char *pixel_format = player.video_decoder ? av_get_pix_fmt_name(player.video_decoder->pix_fmt) : NULL;
    snprintf(
        information->pixel_format, sizeof(information->pixel_format), "%s",
        pixel_format ? pixel_format : lang.generic.unknown
    );
    if (player.video_decoder) {
        information->width = player.video_decoder->width;
        information->height = player.video_decoder->height;
    } else if (player.format && player.video_stream >= 0) {
        information->width = player.format->streams[player.video_stream]->codecpar->width;
        information->height = player.format->streams[player.video_stream]->codecpar->height;
    }
    if (player.format && player.video_stream >= 0) {
        const AVRational rate = av_guess_frame_rate(player.format, player.format->streams[player.video_stream], NULL);
        if (rate.num && rate.den) information->frame_rate = av_q2d(rate);
    }
    information->audio_rate = player.audio_rate;
    information->audio_channels = player.audio_channels;
    information->position = player.position;
    information->duration = player.duration;
    information->live = player.live;
    information->deinterlace = player.deinterlace;
    information->audio_only = player.audio_only;
    snprintf(information->title, sizeof(information->title), "%s", player.audio_information.title);
    snprintf(information->artist, sizeof(information->artist), "%s", player.audio_information.artist);
    snprintf(information->album, sizeof(information->album), "%s", player.audio_information.album);
    snprintf(information->album_artist, sizeof(information->album_artist), "%s", player.audio_information.album_artist);
    snprintf(information->composer, sizeof(information->composer), "%s", player.audio_information.composer);
    snprintf(information->genre, sizeof(information->genre), "%s", player.audio_information.genre);
    snprintf(information->year, sizeof(information->year), "%s", player.audio_information.year);
    snprintf(information->track, sizeof(information->track), "%s", player.audio_information.track);
    snprintf(information->disc, sizeof(information->disc), "%s", player.audio_information.disc);
    snprintf(information->comment, sizeof(information->comment), "%s", player.audio_information.comment);
    snprintf(information->copyright, sizeof(information->copyright), "%s", player.audio_information.copyright);
    snprintf(information->encoder, sizeof(information->encoder), "%s", player.audio_information.encoder);
    snprintf(information->format, sizeof(information->format), "%s", player.audio_information.format);
    information->bitrate = player.audio_information.bitrate;

    if (player.lock) {
        SDL_LockMutex(player.lock);
        information->queued_video = player.video_count;
        information->frames_shown = player.frames_shown;
        information->frames_dropped = frames_lost();
        SDL_UnlockMutex(player.lock);
    }
    mux_mix_lock();
    information->queued_audio = audio_available();
    mux_mix_unlock();
}

static void perform_seek(const double target) {
    int64_t timestamp = (int64_t) llround(target * AV_TIME_BASE);
    if (player.format->start_time != AV_NOPTS_VALUE) timestamp += player.format->start_time;
    if (avformat_seek_file(player.format, -1, INT64_MIN, timestamp, INT64_MAX, AVSEEK_FLAG_BACKWARD) < 0) return;

    if (player.video_decoder) avcodec_flush_buffers(player.video_decoder);
    if (player.audio_decoder) avcodec_flush_buffers(player.audio_decoder);
    if (player.video_decoder) {
        reset_decode_skip();
        set_decode_skip(0);
    }
    subtitle_flush();
    swr_free(&player.resample);
    avfilter_graph_free(&player.filter_graph);
    player.filter_source = NULL;
    player.filter_sink = NULL;

    SDL_LockMutex(player.lock);
    queue_clear_locked();
    SDL_SetAtomicInt(&player.eof, 0);
    SDL_SignalCondition(player.condition);
    SDL_UnlockMutex(player.lock);
    audio_reset();
    player.presented_timestamp = -1.0;
    player.blend_timestamp = -1.0;
    player.blend_present_deadline = 0;
    player.present_dirty = 0;
    video_render_set_blend(0.0);
}

static void flush_decoders(void) {
    decode_video(NULL);
    decode_audio(NULL);
    if (player.filter_source && player.filter_sink) {
        const int flush_result = av_buffersrc_add_frame_flags(player.filter_source, NULL, 0);
        if (flush_result >= 0)
            while (!SDL_GetAtomicInt(&player.stop)
                   && av_buffersink_get_frame(player.filter_sink, player.filter_frame) >= 0)
                if (!queue_push(player.filter_frame)) break;
    }
    SDL_SetAtomicInt(&player.eof, 1);
}

static int demux_thread(void *unused __attribute__((unused))) {
    while (!SDL_GetAtomicInt(&player.stop)) {
        SDL_SetAtomicInt(&player.interrupt_ticks, (int) SDL_GetTicks());
        const int result = av_read_frame(player.format, player.demux_packet);
        SDL_SetAtomicInt(&player.interrupt_ticks, 0);
        if (result < 0) break;
        if (player.demux_packet->stream_index != player.video_stream
            && player.demux_packet->stream_index != player.audio_stream) {
            av_packet_unref(player.demux_packet);
            continue;
        }
        if (!packet_queue_push(player.demux_packet)) break;
    }
    SDL_LockMutex(player.lock);
    player.demux_eof = 1;
    SDL_BroadcastCondition(player.condition);
    SDL_UnlockMutex(player.lock);
    return 0;
}

static int decode_thread(void *unused __attribute__((unused))) {
    while (!SDL_GetAtomicInt(&player.stop)) {
        int previewing = 0;
        if (player.live) {
            if (!packet_queue_pop(player.packet)) break;
        } else {
            SDL_LockMutex(player.lock);
            while (((SDL_GetAtomicInt(&player.paused) && !player.seek_preview) || SDL_GetAtomicInt(&player.eof))
                   && !SDL_GetAtomicInt(&player.stop) && !player.seek_pending)
                SDL_WaitCondition(player.condition, player.lock);
            const int seek = player.seek_pending;
            const double target = player.seek_target;
            player.seek_pending = 0;
            previewing = SDL_GetAtomicInt(&player.paused) && player.seek_preview;
            SDL_UnlockMutex(player.lock);
            if (SDL_GetAtomicInt(&player.stop)) break;
            if (seek) perform_seek(target);

            SDL_SetAtomicInt(&player.interrupt_ticks, (int) SDL_GetTicks());
            const uint32_t read_started = SDL_GetTicks();
            const int result = av_read_frame(player.format, player.packet);
            SDL_SetAtomicInt(&player.interrupt_ticks, 0);
            SDL_AddAtomicInt(&player.read_ms, (int) (SDL_GetTicks() - read_started));
            if (result < 0) {
                flush_decoders();
                continue;
            }
        }
        if (player.packet->stream_index == player.video_stream)
            decode_video(player.packet);
        else if (player.packet->stream_index == player.audio_stream && !previewing)
            decode_audio(player.packet);
        else if (player.packet->stream_index == subtitle_stream())
            subtitle_packet(player.packet);
        av_packet_unref(player.packet);
    }
    if (player.live && !SDL_GetAtomicInt(&player.stop)) flush_decoders();
    return 0;
}

static double playback_clock(void) {
    if (SDL_GetAtomicInt(&player.paused) || SDL_GetAtomicInt(&player.buffering)) return player.clock_origin;
    if (player.sequenced_audio) {
        const double position = mux_music_position(player.sequenced_audio);
        return position >= 0.0 ? position : player.clock_origin;
    }
    mux_mix_lock();
    const int audio_valid = player.audio_clock_valid && player.audio_rate > 0;
    double audio_position =
        audio_valid ? player.audio_origin + (double) player.audio_frames_played / player.audio_rate : 0.0;
    if (audio_valid && player.audio_callback_ticks && player.audio_callback_duration > 0.0) {
        double elapsed = (double) (SDL_GetTicks() - player.audio_callback_ticks) / 1000.0;
        if (elapsed > player.audio_callback_duration) elapsed = player.audio_callback_duration;
        audio_position = player.audio_callback_position + elapsed * player.audio_callback_rate;
    }
    mux_mix_unlock();
    if (audio_valid && player.audio_rate > 0) return audio_position;
    const uint32_t now = SDL_GetTicks();
    const double speed = playback_speed();
    const double elapsed = (double) (now - player.clock_ticks) / 1000.0;
    player.clock_origin += elapsed * (player.clock_speed + speed) * 0.5;
    player.clock_speed = speed;
    player.clock_ticks = now;
    return player.clock_origin;
}

static void release_audio_clock(const double clock) {
    if (player.live || player.audio_only || !player.video_decoder || !player.audio_ring) return;
    if (SDL_GetAtomicInt(&player.paused) || SDL_GetAtomicInt(&player.buffering)) return;
    SDL_LockMutex(player.lock);
    const int waiting =
        player.video_count > 0 && (SDL_GetAtomicInt(&player.eof) || player.video_count >= player.video_queue_limit);
    SDL_UnlockMutex(player.lock);
    if (!waiting) return;
    mux_mix_lock();
    const int finished = player.audio_clock_valid && audio_available() == 0;
    if (finished) player.audio_clock_valid = 0;
    mux_mix_unlock();
    if (!finished) return;
    player.clock_origin = clock;
    player.clock_speed = playback_speed();
    player.clock_ticks = SDL_GetTicks();
}

static int frame_is_blank(const uint8_t *pixels, const size_t pixel_count) {
    size_t samples = 0;
    size_t bright = 0;
    uint64_t total = 0;

    for (size_t i = 0; i < pixel_count; i += 7) {
        const uint8_t *pixel = pixels + i * 3U;
        const unsigned int luma = (77U * pixel[0] + 150U * pixel[1] + 29U * pixel[2]) >> 8;
        total += luma;
        bright += luma > 48;
        samples++;
    }

    return samples && total / samples < 16 && bright * 100 < samples;
}

static int playback_near_end(void) {
    if (player.live || player.duration <= 0.0) return 0;
    const double tail = player.duration * 0.1 < 60.0 ? player.duration * 0.1 : 60.0;
    return player.position >= player.duration - tail;
}

static int store_clean_frame(const char *path, const int skip_blank) {
    if (!path || !path[0]) return -1;

    const size_t pixel_count = (size_t) device.screen.width * (size_t) device.screen.height;
    uint8_t *pixels = malloc(pixel_count * 3U);
    if (!pixels) return -1;

    const int ui_was_hidden = display_ui_is_hidden();
    display_set_composite_suppressed(1);
    video_render_set_clean_capture(1);
    display_set_ui_hidden(1);
    int result = display_capture_clean_pixels(pixels, device.screen.width, device.screen.height);
    display_set_ui_hidden(ui_was_hidden);
    video_render_set_clean_capture(0);
    display_set_composite_suppressed(0);
    display_composite_frame();

    if (result == 0 && skip_blank && frame_is_blank(pixels, pixel_count)) result = -1;

    if (result == 0)
        result = screenshot_write_rgb(path, pixels, (uint32_t) device.screen.width, (uint32_t) device.screen.height);
    free(pixels);
    return result;
}

static void save_history(const int complete, const int store_thumbnail) {
    char thumbnail[PATH_MAX] = "";
    const int has_container = player.container_uri[0] && strcmp(player.container_uri, player.uri) != 0;
    const int needs_thumbnail = !player.audio_only && store_thumbnail && !playback_near_end()
                                && ((player.history_enabled && (player.live || (player.position >= 1.0 && !complete)))
                                    || video_collection_contains(player.uri)
                                    || (has_container && video_collection_contains(player.container_uri)));
    if (needs_thumbnail && video_state_thumbnail_path(player.uri, player.position, 0, thumbnail, sizeof(thumbnail)) == 0
        && store_clean_frame(thumbnail, 1) != 0)
        thumbnail[0] = '\0';

    if (thumbnail[0] && has_container) {
        char container_thumbnail[PATH_MAX];
        if (video_state_thumbnail_path(
                player.container_uri, player.position, 0, container_thumbnail, sizeof(container_thumbnail)
            )
            == 0)
            copy_file(thumbnail, container_thumbnail);
    }

    if (!player.history_enabled) return;

    if (player.live) {
        video_history_update(
            has_container ? player.container_uri : player.uri, player.title, 0.0, 0.0, 0,
            thumbnail[0] ? thumbnail : NULL, player.uri, 1
        );
        return;
    }
    if (player.position < 1.0) return;

    video_history_update(
        player.uri, player.title, player.position, player.duration, complete,
        player.audio_only ? ""
        : thumbnail[0]    ? thumbnail
                          : NULL,
        NULL, 0
    );
    player.last_history_position = player.position;
    player.history_save_deadline = SDL_GetTicks() + 30000;
}

static void complete_playback(void) {
    if (player.live || player.completed) return;
    player.completed = 1;

    if (player.tracker_audio && config.video.tracker_loop) {
        player.completed = 0;
        request_seek_to_mode(0.0, 0);
        return;
    }

    if (config.video.repeat_mode == 1) {
        player.restart_requested = 1;
        stop_playback();
        return;
    }
    if (player.playlist && player.playlist_count > 1) {
        const size_t preloaded = audio_transition_playlist_index();
        const size_t next =
            audio_transition_uri_matches(preloaded < player.playlist_count ? player.playlist[preloaded].uri : NULL)
                ? preloaded
                : next_playlist_index();
        if (next != SIZE_MAX) {
            switch_playlist(next);
            return;
        }
    } else if (config.video.repeat_mode == 2) {
        player.restart_requested = 1;
        stop_playback();
        return;
    }

    const size_t folder_next = next_folder_index();
    if (folder_next != SIZE_MAX) {
        switch_folder(folder_next);
        return;
    }

    player.position = player.duration > 0.0 ? player.duration : player.position;
    player.clock_origin = player.position;
    SDL_SetAtomicInt(&player.paused, 1);
    if (player.sequenced_audio) mux_music_pause();
    set_present_timer_idle(1);
    video_playback_ui_set_paused(1);
}

static void finish_transition_handoff(void) {
    if (!audio_transition_handoff() || !audio_transition_uri_matches(player.uri) || !player.audio_ring
        || player.audio_rate <= 0)
        return;
    const double latest = audio_transition_consumed();
    int discard = (int) llround((latest - player.transition_resume_origin) * player.audio_rate);
    if (discard < 0) discard = 0;
    mux_mix_lock();
    const int available = audio_available();
    mux_mix_unlock();
    if (available < 256) return;
    if (discard >= available) {
        player.transition_resume_origin = latest;
        request_seek_to_mode(latest, 0);
        return;
    }
    mux_mix_lock();
    player.audio_read = (player.audio_read + discard) % player.audio_capacity;
    player.audio_origin = latest;
    player.audio_frames_played = 0.0;
    player.audio_clock_valid = 1;
    player.audio_callback_position = latest;
    player.audio_callback_duration = 0.0;
    player.audio_callback_rate = 1.0;
    player.audio_callback_ticks = 0;
    mux_mix_unlock();
    player.position = latest;
    player.clock_origin = latest;
    player.clock_ticks = SDL_GetTicks();
    player.transition_resume_origin = 0.0;
    audio_transition_release();
    start_audio_transition();
}

static void playback_ui_tick(const uint32_t now) {
    if (!player.ui_ready || (player.ui_tick_deadline && !MU_TICKS_PASSED(now, player.ui_tick_deadline))) return;
    player.ui_tick_deadline = now + PLAYBACK_UI_INTERVAL_MS;
    video_playback_ui_update_position(player.position, player.duration);
    video_playback_ui_tick();
}

static int prepare_blend_frame(double *timestamp) {
    if (!player.frame_blend || !player.blend_frame || !timestamp) return 0;
    int ready = 0;
    SDL_LockMutex(player.lock);
    if (player.video_count > 0) {
        AVFrame *next = player.video_queue[player.video_head];
        const double next_timestamp = normalise_position(frame_seconds(next, player.video_time_base));
        if (next_timestamp >= 0.0) {
            if (fabs(next_timestamp - player.blend_timestamp) > 0.000001) {
                av_frame_unref(player.blend_frame);
                if (av_frame_ref(player.blend_frame, next) == 0) {
                    player.blend_timestamp = next_timestamp;
                    ready = 2;
                }
            } else {
                ready = 1;
            }
            *timestamp = next_timestamp;
        }
    }
    SDL_UnlockMutex(player.lock);
    if (ready == 2) {
        if (!video_render_upload_next(player.blend_frame)) {
            player.blend_timestamp = -1.0;
            ready = 0;
        }
        av_frame_unref(player.blend_frame);
    }
    return ready != 0;
}

static int voice_scope_active(void) {
    return player.audio_only && config.video.visualiser == wasabi_visualiser_scope;
}

static void update_audio_transport(void) {
    const int scope = voice_scope_active();
    wasabi_voices_sync(player.position, scope && !player.sequenced_audio);
    const int mask = scope ? wasabi_voices_mute_mask() : 0;
    if (mask == player.voice_mute_mask || !player.format) return;
    if (av_opt_set_int(player.format, "mute_mask", mask, AV_OPT_SEARCH_CHILDREN) >= 0) player.voice_mute_mask = mask;
}

static void report_overload(void) {
    const AVCodecContext *decoder = player.video_decoder;
    char details[64];
    char message[MAX_BUFFER_SIZE];
    snprintf(
        details, sizeof(details), "%dp%d %s", decoder->height, (int) lround(player.frame_rate),
        avcodec_get_name(decoder->codec_id)
    );
    for (char *letter = details + strcspn(details, " "); *letter; letter++)
        *letter = (char) toupper(*letter);
    snprintf(message, sizeof(message), "%s\n%s", lang.muxmedia.too_demanding, details);
    LOG_WARN(
        "muxmedia", "Video is too demanding: %s, %u shown and %u lost", details, player.frames_shown, frames_lost()
    );
    video_playback_ui_show_notice(message);
}

static void watch_overload(const uint32_t now, const double clock) {
    if (player.overload_reported || !player.video_decoder) return;
    if (SDL_GetAtomicInt(&player.paused) || SDL_GetAtomicInt(&player.buffering) || SDL_GetAtomicInt(&player.eof)
        || player.seek_awaiting_frame || fabs(audio_callback_speed() - 1.0) > 0.001) {
        player.overload_started = 0;
        return;
    }
    const unsigned lost = frames_lost();
    const int read_ms = SDL_GetAtomicInt(&player.read_ms);
    if (player.overload_started && !MU_TICKS_PASSED(now, player.overload_started + OVERLOAD_WINDOW_MS)) return;

    if (player.overload_started) {
        const uint32_t elapsed = now - player.overload_started;
        const unsigned window_lost = lost - player.overload_lost;
        const unsigned window_total = window_lost + player.frames_shown - player.overload_shown;
        const double advanced = (clock - player.overload_clock) * 1000.0;
        const int reading =
            !player.live && (uint32_t) (read_ms - player.overload_read_ms) * 100U > elapsed * OVERLOAD_READ_PERCENT;
        const int losing = window_total && window_lost * 100U >= window_total * OVERLOAD_LOST_PERCENT;
        const int lagging = !player.live && advanced < elapsed * (100.0 - OVERLOAD_LOST_PERCENT) / 100.0;
        if (!reading && (losing || lagging)) {
            if (++player.overload_windows >= OVERLOAD_WINDOWS) {
                player.overload_reported = 1;
                report_overload();
            }
        } else if (player.overload_windows > 0) {
            player.overload_windows--;
        }
    }
    player.overload_started = now ? now : 1;
    player.overload_clock = clock;
    player.overload_shown = player.frames_shown;
    player.overload_lost = lost;
    player.overload_read_ms = read_ms;
}

static void present_tick(mux_timer_t *timer __attribute__((unused))) {
    if (SDL_GetAtomicInt(&player.stop)) return;
    if (video_player_terminate) {
        player.explicit_stop = 1;
        player.quit_deadline = 0;
        stop_playback();
        return;
    }
    const uint32_t now = SDL_GetTicks();
    live_performance_tick(now);
    const uint64_t degauss_mask = BIT(mux_input_start) | BIT(mux_input_select);
    const int degauss_held = (mux_input_source_pressed_mask(0) & degauss_mask) == degauss_mask;
    if (!degauss_held || video_playback_ui_menu_active() || video_playback_ui_naming_active()
        || video_playback_ui_modal_active()) {
        player.degauss_hold_started = 0;
        player.degauss_hold_fired = 0;
    } else if (!player.degauss_hold_started) {
        player.degauss_hold_started = now;
    } else if (!player.degauss_hold_fired && now - player.degauss_hold_started >= DEGAUSS_HOLD_MS) {
        player.degauss_hold_fired = 1;
        video_render_crt_degauss();
        mux_input_swallow(mux_input_start);
        mux_input_swallow(mux_input_select);
    }
    if (player.quit_deadline) {
        if (MU_TICKS_PASSED(now, player.quit_deadline)) {
            player.quit_deadline = 0;
            stop_playback();
            return;
        }
        display_composite_frame();
        return;
    }
    remote_tick();
    finish_transition_handoff();
    if (player.channel_switch_pending && MU_TICKS_PASSED(now, player.channel_switch_deadline)) {
        const size_t index = player.channel_pending_index;
        player.channel_switch_pending = 0;
        switch_playlist(index);
        return;
    }
    if (player.image_preview_deadline && MU_TICKS_PASSED(now, player.image_preview_deadline)) {
        player.image_preview_deadline = 0;
        request_seek_to_mode(player.position, 0);
    }
    if (player.live_failed && !SDL_GetAtomicInt(&player.buffering) && video_render_static_tick())
        display_composite_frame();
    if (player.live && SDL_GetAtomicInt(&player.buffering)) {
        if (!player.buffering_started_at) player.buffering_started_at = now;
        video_render_set_static(1);

        int queued_video;
        SDL_LockMutex(player.lock);
        queued_video = player.video_count;
        SDL_UnlockMutex(player.lock);

        mux_mix_lock();
        const int queued_audio = audio_available();
        mux_mix_unlock();

        const int at_end = SDL_GetAtomicInt(&player.eof);
        const int video_ready =
            !player.video_decoder || queued_video >= LIVE_VIDEO_TARGET || (at_end && queued_video > 0);
        const int audio_target = player.audio_rate > 0 ? player.audio_rate * live_audio_target_seconds() : 0;
        const int audio_ready = !player.audio_ring || queued_audio >= audio_target || (at_end && queued_audio > 0);

        if (!player.live_failed && !player.buffering_visible && !video_playback_ui_menu_active()) {
            video_loading_show_transparent(lang.muxmedia.buffering_live_tv, NULL);
            player.buffering_visible = 1;
        }
        if (!video_ready || !audio_ready) {
            if (!player.live_failed
                && (MU_TICKS_PASSED(now, player.buffering_started_at + LIVE_BUFFER_FAILURE_MS)
                    || (at_end && queued_video == 0 && queued_audio == 0)))
                show_live_failure();
            if (video_render_static_tick()) display_composite_frame();
            playback_ui_tick(now);
            return;
        }

        SDL_LockMutex(player.lock);
        if (player.video_count > 0) {
            const double timestamp =
                normalise_position(frame_seconds(player.video_queue[player.video_head], player.video_time_base));
            if (timestamp >= 0.0) player.position = timestamp;
        }
        SDL_UnlockMutex(player.lock);
        mux_mix_lock();
        if (player.audio_clock_valid && player.audio_rate > 0) {
            const double audio_position = player.audio_origin + player.audio_frames_played / (double) player.audio_rate;
            const double difference = player.position - audio_position;
            if (difference > 0.0) {
                int discard = (int) llround(difference * player.audio_rate);
                const int available = audio_available();
                if (discard > available) discard = available;
                if (discard > 0) {
                    player.audio_read = (player.audio_read + discard) % player.audio_capacity;
                    player.audio_origin += (double) discard / player.audio_rate;
                }
            }
        }
        mux_mix_unlock();
        player.clock_origin = player.position;
        player.clock_ticks = now;
        SDL_SetAtomicInt(&player.buffering, 0);
        player.buffering_started_at = 0;
        player.live_failed = 0;
        video_render_set_static(0);
        video_loading_hide();
        player.buffering_visible = 0;
    }

    if (player.sequenced_audio && !SDL_GetAtomicInt(&player.paused) && !mux_music_playing()) {
        player.position = player.duration > 0.0 ? player.duration : player.position;
        complete_playback();
        return;
    }
    const double clock = playback_clock();
    SDL_SetAtomicInt(&player.clock_ms, (int) (clock * 1000.0));
    release_audio_clock(clock);
    int moved = 0;

    SDL_LockMutex(player.lock);
    if (player.live_preview_pending && player.video_count > 0) {
        while (player.video_count > 1) {
            av_frame_unref(player.video_queue[player.video_head]);
            player.video_head = (player.video_head + 1) % player.video_queue_limit;
            player.video_count--;
        }
        moved = queue_pop_locked(player.present_frame);
        if (moved) {
            const double timestamp = normalise_position(frame_seconds(player.present_frame, player.video_time_base));
            if (timestamp >= 0.0) player.position = timestamp;
            player.live_preview_pending = 0;
        }
    }
    const int paused = SDL_GetAtomicInt(&player.paused);
    const int previewing = paused && player.seek_preview;
    while (!moved && player.video_count > 0) {
        AVFrame *head = player.video_queue[player.video_head];
        double timestamp = normalise_position(frame_seconds(head, player.video_time_base));
        if (timestamp < 0.0) timestamp = clock;
        if (timestamp > clock + PRESENT_EARLY_SECONDS) {
            if (previewing) {
                if (player.presented_timestamp < 0.0) moved = queue_pop_locked(player.present_frame);
                player.seek_preview = 0;
            }
            break;
        }
        if (player.video_count > 1) {
            AVFrame *next = player.video_queue[(player.video_head + 1) % player.video_queue_limit];
            const double next_timestamp = normalise_position(frame_seconds(next, player.video_time_base));
            if (next_timestamp <= clock + PRESENT_EARLY_SECONDS) {
                if (!paused) player.frames_dropped++;
                av_frame_unref(head);
                player.video_head = (player.video_head + 1) % player.video_queue_limit;
                player.video_count--;
                SDL_SignalCondition(player.condition);
                continue;
            }
        }
        moved = queue_pop_locked(player.present_frame);
        if (moved && !previewing) player.position = timestamp;
        break;
    }
    if (previewing && SDL_GetAtomicInt(&player.eof)) player.seek_preview = 0;
    const int preview_finished = previewing && !player.seek_preview;
    const int queue_empty = player.video_count == 0;
    SDL_UnlockMutex(player.lock);
    if (preview_finished) set_present_timer_idle(1);

    const int present_due = blend_present_due();
    if (moved) {
        int uploaded = 0;
        if (player.frame_blend && fabs(player.blend_timestamp - player.position) <= 0.000001)
            uploaded = video_render_promote_next();
        if (!uploaded) uploaded = video_render_upload(player.present_frame);
        if (uploaded) {
            player.frames_shown++;
            player.presented_timestamp = player.position;
            player.present_dirty = 1;
        }
        player.blend_timestamp = -1.0;
    }
    watch_overload(now, clock);
    if (player.seek_awaiting_frame && (moved || MU_TICKS_PASSED(now, player.seek_issued_ticks + SEEK_HOLD_WAIT_MS))) {
        player.seek_awaiting_frame = 0;
        if (player.seek_deferred) {
            player.seek_deferred = 0;
            request_seek_to_mode(player.seek_deferred_target, 1);
        }
    }
    if (present_due && player.frame_blend && player.presented_timestamp >= 0.0) {
        double next_timestamp = -1.0;
        if (prepare_blend_frame(&next_timestamp) && next_timestamp > player.presented_timestamp) {
            video_render_set_blend(
                (clock - player.presented_timestamp) / (next_timestamp - player.presented_timestamp)
            );
            player.present_dirty = 1;
        }
    }
    if (video_render_seek_tick()) player.present_dirty = 1;
    if (video_render_crt_tick()) player.present_dirty = 1;
    if (player.video_decoder && subtitle_set_position(player.position)) player.present_dirty = 1;
    if (present_due && player.present_dirty) {
        if (!video_render_scanout_present()) display_composite_frame();
        player.present_dirty = 0;
    }
    if (player.live && player.video_decoder && queue_empty && !SDL_GetAtomicInt(&player.eof)) {
        player.clock_origin = player.position;
        player.clock_ticks = SDL_GetTicks();
        begin_live_buffering();
    }
    if (!SDL_GetAtomicInt(&player.paused) && clock > player.position) player.position = clock;
    if (player.duration > 0.0 && player.position > player.duration) player.position = player.duration;

    playback_ui_tick(now);
    if (player.audio_only) {
        update_audio_transport();
        const int progress_changed =
            wasabi_audio_ui_update(player.position, player.duration, SDL_GetAtomicInt(&player.paused));
        if (video_render_audio_tick() || progress_changed) display_composite_frame();
    }

    if (player.history_enabled && !player.live && player.position >= 1.0
        && MU_TICKS_PASSED(now, player.history_save_deadline)) {
        if (!SDL_GetAtomicInt(&player.paused) && fabs(player.position - player.last_history_position) >= 1.0)
            save_history(0, 0);
        else
            player.history_save_deadline = now + 30000;
    }

    if (SDL_GetAtomicInt(&player.eof) && queue_empty && audio_empty()) {
        if (player.live)
            begin_live_buffering();
        else
            complete_playback();
    }
}

static void request_seek_to_mode(double target, const int show_position) {
    if (player.live || player.duration <= 0.0) return;
    player.seek_deferred = 0;
    if (target < 0.0) target = 0.0;
    if (target > player.duration) target = player.duration;
    if (show_position && !player.audio_only && !player.sequenced_audio && fabs(target - player.position) > 0.001)
        video_render_seek_effect(target > player.position ? 1 : -1);
    player.position = target;
    player.clock_origin = target;
    player.clock_ticks = SDL_GetTicks();
    player.completed = 0;
    SDL_SetAtomicInt(&player.eof, 0);
    if (player.sequenced_audio) {
        mux_music_seek(target);
        if (show_position) video_playback_ui_show_position(player.position, player.duration);
        return;
    }
    audio_reset();
    const int has_video = player.video_decoder && !player.audio_only;
    const int preview = has_video && SDL_GetAtomicInt(&player.paused);
    SDL_LockMutex(player.lock);
    player.seek_target = target;
    player.seek_pending = 1;
    player.seek_preview = preview;
    SDL_SignalCondition(player.condition);
    SDL_UnlockMutex(player.lock);
    player.seek_awaiting_frame = has_video;
    player.seek_issued_ticks = SDL_GetTicks();
    if (preview) set_present_timer_idle(0);
    if (show_position) video_playback_ui_show_position(player.position, player.duration);
}

static void request_seek_to(const double target) {
    request_seek_to_mode(target, 1);
}

static void request_seek_hold(const double amount) {
    if (player.live || player.duration <= 0.0) return;
    const double base = player.seek_deferred ? player.seek_deferred_target : player.position;
    if (!player.seek_awaiting_frame) {
        player.seek_deferred = 0;
        request_seek_to(base + amount);
        return;
    }
    double target = base + amount;
    if (target < 0.0) target = 0.0;
    if (target > player.duration) target = player.duration;
    player.seek_deferred_target = target;
    player.seek_deferred = 1;
    video_playback_ui_show_position(target, player.duration);
}

static void request_seek(const double amount) {
    request_seek_to(player.position + amount);
}

static void toggle_pause(void) {
    if (video_playback_ui_menu_active()) return;
    if (SDL_GetAtomicInt(&player.paused)) {
        resume_playback();
        return;
    } else {
        player.clock_origin = playback_clock();
        SDL_SetAtomicInt(&player.paused, 1);
        if (player.sequenced_audio) mux_music_pause();
        set_present_timer_idle(1);
    }
    video_playback_ui_set_paused(SDL_GetAtomicInt(&player.paused));
}

static void resume_playback(void) {
    if (player.completed && !player.live) {
        player.completed = 0;
        if (player.sequenced_audio) {
            mux_music_play(player.sequenced_audio, 0);
            mux_music_seek(0.0);
            player.position = 0.0;
            player.clock_origin = 0.0;
        } else {
            request_seek_to_mode(0.0, 0);
        }
    }
    if (player.live
        && (config.wasabi.live_quality != player.opened_live_quality
            || config.wasabi.live_buffer != player.opened_live_buffer)) {
        player.restart_requested = 1;
        show_live_loading(player.title);
        stop_playback();
        return;
    }
    if (player.live_failed) {
        SDL_SetAtomicInt(&player.paused, 0);
        set_present_timer_idle(0);
        video_playback_ui_set_paused(0);
        return;
    }
    if (player.live) {
        SDL_LockMutex(player.lock);
        while (player.video_count > LIVE_VIDEO_TARGET) {
            av_frame_unref(player.video_queue[player.video_head]);
            player.video_head = (player.video_head + 1) % player.video_queue_limit;
            player.video_count--;
        }
        SDL_SignalCondition(player.condition);
        SDL_UnlockMutex(player.lock);

        mux_mix_lock();
        const int keep = player.audio_rate > 0 ? player.audio_rate * live_audio_target_seconds() : 0;
        const int available = audio_available();
        if (keep > 0 && available > keep) {
            const int discard = available - keep;
            player.audio_read = (player.audio_read + discard) % player.audio_capacity;
            if (player.audio_clock_valid) player.audio_origin += (double) discard / player.audio_rate;
        }
        mux_mix_unlock();
        begin_live_buffering();
    }
    player.clock_origin = player.position;
    player.clock_ticks = SDL_GetTicks();
    if (!player.live) {
        mux_mix_lock();
        if (player.audio_clock_valid && player.audio_rate > 0)
            player.audio_origin = player.position - (double) player.audio_frames_played / player.audio_rate;
        mux_mix_unlock();
    }
    if (player.audio_ring) mux_mix_hook(audio_callback, &audio_hook_owner);
    if (player.sequenced_audio) mux_music_resume();
    SDL_SetAtomicInt(&player.paused, 0);
    set_present_timer_idle(0);
    if (player.present_timer) {
        mux_timer_release(player.present_timer);
        mux_timer_make_due(player.present_timer);
    }
    if (player.lock) {
        SDL_LockMutex(player.lock);
        player.seek_preview = 0;
        SDL_SignalCondition(player.condition);
        SDL_UnlockMutex(player.lock);
    }
    video_playback_ui_set_paused(0);
}

static int save_bookmark(const char *name, const int quick) {
    char thumbnail[PATH_MAX] = "";
    int thumbnail_existed = 0;
    if (!player.audio_only) {
        if (video_state_thumbnail_path(player.uri, player.position, 1, thumbnail, sizeof(thumbnail)) != 0) return 0;
        thumbnail_existed = file_exist(thumbnail);
        if (store_clean_frame(thumbnail, 0) != 0) return 0;
    }

    const int result = quick ? video_bookmark_set_quick(
                                   player.uri, player.title, player.position, player.duration,
                                   player.audio_only ? ""
                                   : thumbnail[0]    ? thumbnail
                                                     : NULL
                               )
                             : video_bookmark_add(
                                   player.uri, player.title, name, player.position, player.duration,
                                   player.audio_only ? ""
                                   : thumbnail[0]    ? thumbnail
                                                     : NULL
                               );
    if (result < 0) {
        if (thumbnail[0] && !thumbnail_existed) remove(thumbnail);
        return 0;
    }
    return 1;
}

static void add_bookmark(const char *name) {
    if (player.live || player.position < 1.0) return;
    if (!save_bookmark(name, 0)) play_sound(snd_error);
}

static void save_quick_bookmark(void) {
    if (player.live || player.position < 1.0) return;
    if (!save_bookmark(NULL, 1)) {
        play_sound(snd_error);
        return;
    }
    play_sound(snd_confirm);
    toast_message(lang.muxmedia.save_bookmark, tst_wait_m);
}

static void load_quick_bookmark(void) {
    double position = 0.0;
    if (player.live || !video_bookmark_find_quick(player.uri, &position)) {
        play_sound(snd_error);
        return;
    }
    request_seek_to(position);
    resume_playback();
    play_sound(snd_confirm);
    toast_message(lang.muxmedia.load_bookmark, tst_wait_m);
}

static void toggle_header(void) {
    if (!capable(cap_onscreen)) return;
    config.video.header_visibility = (config.video.header_visibility + 1) % 6;
    video_playback_ui_header_changed();
}

static void toggle_repeat(void) {
    if (player.live) return;
    config.video.repeat_mode = (config.video.repeat_mode + 1) % 3;
    video_player_modes_changed();
    play_sound(snd_option);
}

static void toggle_shuffle(void) {
    if (player.live) return;
    config.video.shuffle = !config.video.shuffle;
    video_player_modes_changed();
    play_sound(snd_option);
}

static void update_speed_indicator(void) {
    if (player.fast_forward_active) {
        static const char *const values[] = {"2x", "3x", "4x", "8x"};
        video_playback_ui_show_speed(values[config.video.fast_forward_speed], "fastforward");
    } else if (player.slow_motion_active) {
        static const char *const values[] = {"1/2x", "1/4x", "1/8x"};
        video_playback_ui_show_speed(values[config.video.slow_motion_speed], "slowmotion");
    } else {
        video_playback_ui_show_speed(NULL, NULL);
    }
}

static void set_fast_forward(const int active) {
    if (player.live || player.sequenced_audio) return;
    if (player.fast_forward_active == active && (!active || !player.slow_motion_active)) return;
    player.fast_forward_active = active;
    if (active) player.slow_motion_active = 0;
    set_speed_target(active ? fast_forward_speed() : player.slow_motion_active ? slow_motion_speed() : 1.0);
    update_speed_indicator();
}

static void set_slow_motion(const int active) {
    if (player.live || player.sequenced_audio) return;
    if (player.slow_motion_active == active && (!active || !player.fast_forward_active)) return;
    player.slow_motion_active = active;
    if (active) player.fast_forward_active = 0;
    set_speed_target(active ? slow_motion_speed() : player.fast_forward_active ? fast_forward_speed() : 1.0);
    update_speed_indicator();
}

static void quit_playback(void) {
    if (player.quit_deadline) return;
    int duration = 0;
    if (config.visual.power_off && !config.visual.reduce_motion) {
        video_playback_ui_prepare_quit();
        display_set_ui_hidden(!player.audio_only);
        display_composite_frame();
        duration = video_render_crt_power_off();
    }
    if (duration <= 0) {
        stop_playback();
        return;
    }
    if (player.channel_switch_pending) {
        player.channel_switch_pending = 0;
        video_playback_ui_hide_channel();
    }
    if (player.buffering_visible) {
        video_loading_hide();
        player.buffering_visible = 0;
    }
    player.clock_origin = playback_clock();
    SDL_SetAtomicInt(&player.paused, 1);
    player.quit_deadline = SDL_GetTicks() + (uint32_t) duration;
    if (!player.quit_deadline) player.quit_deadline = 1;
    set_present_timer_idle(0);
    display_composite_frame();
}

static void stop_playback(void) {
    SDL_SetAtomicInt(&player.stop, 1);
    if (player.lock) {
        SDL_LockMutex(player.lock);
        SDL_SignalCondition(player.condition);
        SDL_UnlockMutex(player.lock);
    }
    mux_input_stop();
}

static void switch_folder(const size_t index) {
    if (player.folder_selection) *player.folder_selection = index;
    player.folder_switch_requested = 1;
    player.playlist_switch_requested = 1;
    stop_playback();
}

static void switch_playlist(const size_t index) {
    if (!player.playlist || player.playlist_count < 2 || index >= player.playlist_count) return;
    if (player.playlist_selection) *player.playlist_selection = index;
    if (player.live) {
        video_playback_ui_prepare_channel_transition();
        show_live_loading(
            player.playlist[index].title && player.playlist[index].title[0] ? player.playlist[index].title
                                                                            : lang.muxmedia.channels
        );
        player.buffering_visible = 1;
    }
    player.playlist_switch_requested = 1;
    stop_playback();
}

static void step_track(const int direction) {
    if (!player.audio_only || player.live || !player.playlist || player.playlist_count < 2) return;

    size_t index;
    if (direction > 0)
        index = player.playlist_index + 1 < player.playlist_count ? player.playlist_index + 1 : 0;
    else
        index = player.playlist_index > 0 ? player.playlist_index - 1 : player.playlist_count - 1;

    play_sound(snd_navigate);
    switch_playlist(index);
}

static int voice_solo_available(void) {
    return voice_scope_active() && wasabi_voices_count() > 1;
}

static void step_voice(const int direction) {
    wasabi_voices_select(wasabi_voices_selected() + direction);
    const int selected = wasabi_voices_selected();
    static wasabi_voice_snapshot snapshot;
    wasabi_voices_snapshot(&snapshot);
    toast_message(
        selected > 0 && selected <= snapshot.count ? snapshot.names[selected - 1] : lang.muxmedia.scope_all_voices,
        tst_wait_s
    );
    play_sound(snd_navigate);
    update_audio_transport();
    display_composite_frame();
}

static void step_channel(const int direction) {
    if (!player.playlist_channels || player.playlist_count < 2) return;
    const size_t count = player.playlist_count;
    const size_t current = player.channel_switch_pending ? player.channel_pending_index : player.playlist_index;
    const size_t index = direction < 0 ? (current + count - 1) % count : (current + 1) % count;
    if (index == player.playlist_index) {
        player.channel_switch_pending = 0;
        video_playback_ui_hide_channel();
        play_sound(snd_navigate);
        return;
    }
    player.channel_pending_index = index;
    player.channel_switch_pending = 1;
    player.channel_switch_deadline = SDL_GetTicks() + CHANNEL_SWITCH_DELAY_MS;
    video_playback_ui_show_channel(index);
    play_sound(snd_navigate);
}

static void apply_ui_action(const video_ui_action action) {
    switch (action) {
        case video_ui_action_opened:
            set_fast_forward(0);
            set_slow_motion(0);
            if (player.buffering_visible) {
                video_loading_hide();
                player.buffering_visible = 0;
            }
            if (player.live) {
                player.menu_resume_playback = 0;
                break;
            }
            player.menu_resume_playback = !SDL_GetAtomicInt(&player.paused);
            if (player.menu_resume_playback) {
                player.clock_origin = playback_clock();
                SDL_SetAtomicInt(&player.paused, 1);
                if (player.sequenced_audio) mux_music_pause();
            }
            set_present_timer_idle(1);
            break;
        case video_ui_action_closed:
            if (player.live) break;
            if (!SDL_GetAtomicInt(&player.paused))
                video_playback_ui_set_paused(0);
            else if (player.menu_resume_playback)
                resume_playback();
            else
                video_playback_ui_set_paused(1);
            break;
        case video_ui_action_load_bookmark: {
            const double position = video_playback_ui_selected_position();
            if (position >= 0.0) request_seek_to(position);
            resume_playback();
            break;
        }
        case video_ui_action_load_playlist:
            switch_playlist(video_playback_ui_selected_playlist());
            break;
        case video_ui_action_switch_content:
            player.content_switch_requested = 1;
            video_loading_show(lang.generic.loading);
            stop_playback();
            break;
        case video_ui_action_restart:
            if (player.live) {
                player.restart_requested = 1;
                show_live_loading(player.title);
                stop_playback();
            } else {
                request_seek_to(0.0);
                resume_playback();
            }
            break;
        case video_ui_action_stop:
            player.explicit_stop = 1;
            quit_playback();
            break;
        case video_ui_action_background:
            player.background_requested = 1;
            stop_playback();
            break;
        default:
            break;
    }
}

static void handle_menu_press(void) {
    if (player.channel_switch_pending) {
        player.channel_switch_pending = 0;
        video_playback_ui_hide_channel();
    }
    if (!video_playback_ui_naming_active()) video_playback_ui_menu_press();
}

static void handle_menu(void) {
    if (video_playback_ui_naming_active()) return;
    if (video_playback_ui_menu_release()) return;
    const int was_open = video_playback_ui_menu_active();
    apply_ui_action(video_playback_ui_toggle_menu());
    play_sound(was_open ? snd_info_close : snd_info_open);
}

static void handle_confirm(void) {
    if (video_playback_ui_modal_active() || video_playback_ui_naming_active() || video_playback_ui_menu_active())
        player.ui_input_consumed = 1;
    if (video_playback_ui_modal_active()) {
        video_playback_ui_modal_confirm();
        return;
    }
    if (video_playback_ui_naming_active()) {
        char name[128];
        if (video_playback_ui_name_press(name, sizeof(name))) {
            add_bookmark(name);
            video_playback_ui_bookmarks_refresh();
        }
        return;
    }
    if (video_playback_ui_menu_active()) {
        if (!video_playback_ui_confirmable()) return;
        play_sound(snd_confirm);
        apply_ui_action(video_playback_ui_confirm());
    }
}

static void handle_back(void) {
    if (video_playback_ui_modal_active() || video_playback_ui_naming_active() || video_playback_ui_menu_active())
        player.ui_input_consumed = 1;
    if (video_playback_ui_modal_active()) {
        video_playback_ui_modal_cancel();
        return;
    }
    if (video_playback_ui_naming_active()) {
        video_playback_ui_name_backspace();
        return;
    }
    if (video_playback_ui_menu_active()) {
        play_sound(snd_back);
        apply_ui_action(video_playback_ui_back());
    }
}

static void handle_bookmark(void) {
    if (video_playback_ui_naming_active()) {
        video_playback_ui_name_space();
    } else if (video_playback_ui_bookmarks_active()) {
        play_sound(snd_confirm);
        apply_ui_action(video_playback_ui_begin_bookmark_name());
    } else if (video_playback_ui_y_actionable()) {
        play_sound(snd_confirm);
        video_playback_ui_collect();
    }
}

static void handle_delete_bookmark(void) {
    if (video_playback_ui_naming_active()) {
        video_playback_ui_name_cancel();
        return;
    }
    if (!video_playback_ui_bookmarks_active()) {
        video_playback_ui_extra();
        return;
    }
    play_sound(snd_confirm);
    video_playback_ui_request_bookmark_delete();
}

static void handle_clear_bookmark_name(void) {
    if (video_playback_ui_naming_active()) video_playback_ui_name_clear();
}

static void handle_start(void) {
    if (video_playback_ui_naming_active()) {
        char name[128];
        if (video_playback_ui_name_finish(name, sizeof(name))) {
            add_bookmark(name);
            video_playback_ui_bookmarks_refresh();
        }
        return;
    }
}

static void handle_up(void) {
    if (video_playback_ui_modal_active())
        video_playback_ui_modal_move(-1);
    else if (video_playback_ui_naming_active())
        video_playback_ui_name_move(1, -1);
    else if (!video_playback_ui_menu_active() && voice_solo_available()) {
        player.ui_input_consumed = 1;
        step_voice(-1);
    } else if (!video_playback_ui_menu_active() && player.playlist_channels) {
        player.ui_input_consumed = 1;
        step_channel(-1);
    } else
        video_playback_ui_move(1, -1);
}

static void handle_down(void) {
    if (video_playback_ui_modal_active())
        video_playback_ui_modal_move(1);
    else if (video_playback_ui_naming_active())
        video_playback_ui_name_move(1, 1);
    else if (!video_playback_ui_menu_active() && voice_solo_available()) {
        player.ui_input_consumed = 1;
        step_voice(1);
    } else if (!video_playback_ui_menu_active() && player.playlist_channels) {
        player.ui_input_consumed = 1;
        step_channel(1);
    } else
        video_playback_ui_move(1, 1);
}

static void handle_up_hold(void) {
    if (video_playback_ui_modal_active())
        video_playback_ui_modal_move(-1);
    else if (video_playback_ui_naming_active())
        video_playback_ui_name_move(1, -1);
    else if (!video_playback_ui_menu_active() && player.playlist_channels) {
        player.ui_input_consumed = 1;
        step_channel(-1);
    } else
        video_playback_ui_move_held(1, -1);
}

static void handle_down_hold(void) {
    if (video_playback_ui_modal_active())
        video_playback_ui_modal_move(1);
    else if (video_playback_ui_naming_active())
        video_playback_ui_name_move(1, 1);
    else if (!video_playback_ui_menu_active() && player.playlist_channels) {
        player.ui_input_consumed = 1;
        step_channel(1);
    } else
        video_playback_ui_move_held(1, 1);
}

static void handle_left(void) {
    if (video_playback_ui_naming_active())
        video_playback_ui_name_move(0, -1);
    else if (video_playback_ui_menu_active())
        video_playback_ui_change(-1);
}

static void handle_right(void) {
    if (video_playback_ui_naming_active())
        video_playback_ui_name_move(0, 1);
    else if (video_playback_ui_menu_active())
        video_playback_ui_change(1);
}

static void handle_page_up(void) {
    if (video_playback_ui_naming_active())
        video_playback_ui_name_layer(-1);
    else if (video_playback_ui_menu_active())
        video_playback_ui_section(-1);
}

static void handle_page_down(void) {
    if (video_playback_ui_naming_active())
        video_playback_ui_name_layer(1);
    else if (video_playback_ui_menu_active())
        video_playback_ui_section(1);
}

static int configured_hotkey_matches(const wasabi_hotkey binding, const mux_input_type input, const int menu_combo) {
    return wasabi_hotkey_button(binding) == input && wasabi_hotkey_direct(binding) == !menu_combo;
}

static int seek_hotkey_binding(const mux_input_type input, const int menu_combo, const int match_operation) {
    for (int binding = wasabi_hotkey_seek_back; binding <= wasabi_hotkey_seek_forward_long; binding++) {
        if (wasabi_hotkey_button(binding) != input) continue;
        if (!match_operation || configured_hotkey_matches((wasabi_hotkey) binding, input, menu_combo)) return binding;
    }
    return -1;
}

static int seek_hotkey_direction(const int binding) {
    if (binding == wasabi_hotkey_seek_back || binding == wasabi_hotkey_seek_back_long) return -1;
    if (binding == wasabi_hotkey_seek_forward || binding == wasabi_hotkey_seek_forward_long) return 1;
    return 0;
}

static double seek_hotkey_amount(const int binding) {
    if (binding == wasabi_hotkey_seek_back) return -10.0;
    if (binding == wasabi_hotkey_seek_forward) return 10.0;
    if (binding == wasabi_hotkey_seek_back_long) return -60.0;
    if (binding == wasabi_hotkey_seek_forward_long) return 60.0;
    return 0.0;
}

static int handle_seek_hotkey(const int binding) {
    const double amount = seek_hotkey_amount(binding);
    if (amount == 0.0) return 0;
    request_seek(amount);
    return 1;
}

static void remote_step(const int direction) {
    if (player.live && player.playlist_channels) {
        step_channel(direction);
    } else if (player.audio_only) {
        step_track(direction);
    } else if (player.playlist && player.playlist_count > 1) {
        const size_t count = player.playlist_count;
        switch_playlist(
            direction < 0 ? (player.playlist_index + count - 1) % count : (player.playlist_index + 1) % count
        );
    }
}

static void apply_remote_command(const wasabi_remote_command *command) {
    const int paused = SDL_GetAtomicInt(&player.paused);
    switch (command->type) {
        case wasabi_remote_toggle:
            toggle_pause();
            break;
        case wasabi_remote_play:
            if (paused) toggle_pause();
            break;
        case wasabi_remote_pause:
            if (!paused) toggle_pause();
            break;
        case wasabi_remote_seek:
            if (video_player_seek_available()) request_seek_to(command->value);
            break;
        case wasabi_remote_skip:
            if (video_player_seek_available()) request_seek(command->value);
            break;
        case wasabi_remote_next:
            remote_step(1);
            break;
        case wasabi_remote_previous:
            remote_step(-1);
            break;
        case wasabi_remote_volume: {
            int volume = config.video.volume + (int) command->value;
            if (volume < 0) volume = 0;
            if (volume > 200) volume = 200;
            config.video.volume = (int16_t) volume;
            wasabi_session_accept_volume();
            video_player_audio_settings_changed();
            break;
        }
        case wasabi_remote_stop:
            quit_playback();
            break;
        case wasabi_remote_jump: {
            if (!player.playlist || command->value < 0) break;
            const size_t index = (size_t) command->value;
            if (index >= player.playlist_count || index == player.playlist_index) break;
            if (player.live && player.playlist_channels) {
                player.channel_pending_index = index;
                player.channel_switch_pending = 1;
                player.channel_switch_deadline = SDL_GetTicks();
                video_playback_ui_show_channel(index);
            } else {
                switch_playlist(index);
            }
            break;
        }
        case wasabi_remote_set_volume: {
            int volume = (int) command->value;
            if (volume < 0) volume = 0;
            if (volume > 200) volume = 200;
            config.video.volume = (int16_t) volume;
            wasabi_session_accept_volume();
            video_player_audio_settings_changed();
            break;
        }
        case wasabi_remote_shuffle: {
            if (player.live) break;
            const int shuffle = command->value != 0;
            if (shuffle == config.video.shuffle) break;
            config.video.shuffle = (int16_t) shuffle;
            video_player_modes_changed();
            break;
        }
        case wasabi_remote_repeat: {
            if (player.live) break;
            const int repeat = (int) command->value;
            if (repeat < 0 || repeat > 2 || repeat == config.video.repeat_mode) break;
            config.video.repeat_mode = (int16_t) repeat;
            video_player_modes_changed();
            break;
        }
        default:
            break;
    }
}

static void remote_tick(void) {
    static uint32_t next_poll;
    const uint32_t now = SDL_GetTicks();
    if (next_poll && !MU_TICKS_PASSED(now, next_poll)) return;
    next_poll = now + REMOTE_CONTROL_POLL_MS;

    wasabi_remote_command command;
    int changed = 0;
    while (wasabi_remote_poll(&command)) {
        apply_remote_command(&command);
        changed = 1;
    }

    const char *title = player.title;
    const char *artist = "";
    const char *album = "";
    if (player.audio_only) {
        if (player.audio_information.title[0]) title = player.audio_information.title;
        artist = player.audio_information.artist;
        album = player.audio_information.album;
    }
    if (player.live && player.playlist_channels && player.playlist && player.playlist_index < player.playlist_count
        && player.playlist[player.playlist_index].title && player.playlist[player.playlist_index].title[0])
        title = player.playlist[player.playlist_index].title;

    const wasabi_remote_state state = {
        .title = title,
        .artist = artist,
        .album = album,
        .live = player.live,
        .audio = player.audio_only,
        .paused = SDL_GetAtomicInt(&player.paused),
        .can_seek = video_player_seek_available(),
        .index = (int) player.playlist_index,
        .count = player.playlist ? (int) player.playlist_count : 0,
        .channels = player.playlist_channels,
        .volume = config.video.volume,
        .shuffle = config.video.shuffle,
        .repeat = config.video.repeat_mode,
        .uri = player.uri,
        .position = player.position,
        .duration = player.duration,
        .frames_shown = player.frames_shown,
        .frames_dropped = frames_lost(),
    };
    wasabi_remote_publish(&state, changed);

    static const video_library_entry *listed_playlist = NULL;
    static size_t listed_count = (size_t) -1;
    const size_t playlist_count = player.playlist ? player.playlist_count : 0;
    if (wasabi_remote_list_wanted() || player.playlist != listed_playlist || playlist_count != listed_count) {
        listed_playlist = player.playlist;
        listed_count = playlist_count;
        wasabi_remote_publish_list(player.playlist, playlist_count);
    }
}

static int primary_hotkey_event(const mux_input_type input, const mux_input_action action) {
    const uint64_t bit = BIT(input);
    if (action == mux_input_press) {
        if (!(mux_input_source_pressed_mask(0) & bit)) return 0;
        primary_hotkey_active |= bit;
        return 1;
    }
    if (!(primary_hotkey_active & bit)) return 0;
    if (action == mux_input_release) primary_hotkey_active &= ~bit;
    return 1;
}

static void handle_configured_hotkey(const mux_input_type input, const mux_input_action action) {
    if (player.ui_input_consumed) {
        player.ui_input_consumed = 0;
        return;
    }
    if (!primary_hotkey_event(input, action)) return;
    if (action == mux_input_release && seek_hotkey_binding(input, 0, 0) >= 0) video_render_seek_release();
    if (video_playback_ui_menu_active() || video_playback_ui_naming_active()) {
        if (action == mux_input_press && input == mux_input_r2 && !video_playback_ui_naming_active())
            video_playback_ui_shuffle();
        return;
    }
    const int menu_combo = (mux_input_source_pressed_mask(0) & BIT(mux_input_menu)) != 0;
    if (!player.live && !player.sequenced_audio) {
        if (input == config.video.hotkey_fast_forward && config.video.fast_forward_mode
            && (configured_hotkey_matches(wasabi_hotkey_fast_forward, input, menu_combo)
                || player.fast_forward_active)) {
            if (action == mux_input_release && config.video.fast_forward_mode == 1) {
                set_fast_forward(0);
            } else if (action == mux_input_press
                       && configured_hotkey_matches(wasabi_hotkey_fast_forward, input, menu_combo)) {
                if (menu_combo) video_playback_ui_menu_consume();
                if (config.video.fast_forward_mode == 1)
                    set_fast_forward(1);
                else
                    set_fast_forward(!player.fast_forward_active);
            }
            return;
        }
        if (input == config.video.hotkey_slow_motion && config.video.slow_motion_mode
            && (configured_hotkey_matches(wasabi_hotkey_slow_motion, input, menu_combo) || player.slow_motion_active)) {
            if (action == mux_input_release && config.video.slow_motion_mode == 1) {
                set_slow_motion(0);
            } else if (action == mux_input_press
                       && configured_hotkey_matches(wasabi_hotkey_slow_motion, input, menu_combo)) {
                if (menu_combo) video_playback_ui_menu_consume();
                if (config.video.slow_motion_mode == 1)
                    set_slow_motion(1);
                else
                    set_slow_motion(!player.slow_motion_active);
            }
            return;
        }
    }
    if (action == mux_input_hold) {
        const int binding = seek_hotkey_binding(input, menu_combo, 1);
        const int direction = seek_hotkey_direction(binding);
        if (!direction) return;
        if (!player.live && player.duration > 0.0 && !player.audio_only && !player.sequenced_audio)
            video_render_seek_hold(direction);
        request_seek_hold(seek_hotkey_amount(binding));
        if (menu_combo) video_playback_ui_menu_consume();
        return;
    }
    if (action != mux_input_press) return;
    if (configured_hotkey_matches(wasabi_hotkey_save_bookmark, input, menu_combo)) {
        save_quick_bookmark();
        if (menu_combo) video_playback_ui_menu_consume();
        return;
    }
    if (configured_hotkey_matches(wasabi_hotkey_load_bookmark, input, menu_combo)) {
        load_quick_bookmark();
        if (menu_combo) video_playback_ui_menu_consume();
        return;
    }
    if (configured_hotkey_matches(wasabi_hotkey_header, input, menu_combo)) {
        toggle_header();
        if (menu_combo) video_playback_ui_menu_consume();
        return;
    }
    if (configured_hotkey_matches(wasabi_hotkey_quit, input, menu_combo)) {
        quit_playback();
        if (menu_combo) video_playback_ui_menu_consume();
        return;
    }
    if (configured_hotkey_matches(wasabi_hotkey_pause, input, menu_combo)) {
        toggle_pause();
        if (menu_combo) video_playback_ui_menu_consume();
        return;
    }
    const int seek_binding = seek_hotkey_binding(input, menu_combo, 1);
    if (handle_seek_hotkey(seek_binding)) {
        if (menu_combo) video_playback_ui_menu_consume();
        return;
    }
    if (configured_hotkey_matches(wasabi_hotkey_repeat, input, menu_combo)) {
        toggle_repeat();
        if (menu_combo) video_playback_ui_menu_consume();
        return;
    }
    if (configured_hotkey_matches(wasabi_hotkey_shuffle, input, menu_combo)) {
        toggle_shuffle();
        if (menu_combo) video_playback_ui_menu_consume();
        return;
    }
    if (!menu_combo && input == mux_input_l2)
        step_track(-1);
    else if (!menu_combo && input == mux_input_r2)
        step_track(1);
}

static void player_cleanup(void) {
    const int preserve_transition = player.playlist_switch_requested && audio_transition_handoff();
    video_loading_hide();
    SDL_SetAtomicInt(&player.stop, 1);
    if (player.lock) {
        SDL_LockMutex(player.lock);
        if (player.condition) SDL_BroadcastCondition(player.condition);
        SDL_UnlockMutex(player.lock);
    }
    if (player.demux_thread) SDL_WaitThread(player.demux_thread, NULL);
    player.demux_thread = NULL;
    if (player.decode_thread) SDL_WaitThread(player.decode_thread, NULL);
    player.decode_thread = NULL;
    if (player.present_timer) mux_timer_stop(player.present_timer);
    player.present_timer = NULL;
    subtitle_close();
    if (!preserve_transition && mux_mix_hook_owner() == &audio_hook_owner) mux_mix_hook(NULL, NULL);
    if (!preserve_transition) audio_transition_cancel();
    if (player.sequenced_audio) {
        mux_mix_postmix(NULL, NULL);
        mux_music_halt();
        mux_music_free(player.sequenced_audio);
        player.sequenced_audio = NULL;
    }
    if (player.audio_only) wasabi_audio_ui_shutdown();
    wasabi_voices_close();
    player.voice_mute_mask = 0;
    if (player.ui_ready) video_playback_ui_shutdown();
    player.ui_ready = 0;
    video_render_close();
    display_set_idle_saver_suppressed_query(NULL);
    display_set_ui_hidden(0);

    if (player.lock) {
        SDL_LockMutex(player.lock);
        queue_clear_locked();
        packet_queue_clear_locked();
        SDL_UnlockMutex(player.lock);
    }
    for (int i = 0; i < VIDEO_QUEUE_SIZE; ++i)
        av_frame_free(&player.video_queue[i]);
    av_frame_free(&player.decode_frame);
    av_frame_free(&player.present_frame);
    av_frame_free(&player.blend_frame);
    av_frame_free(&player.filter_frame);
    av_packet_free(&player.packet);
    av_packet_free(&player.demux_packet);
    avcodec_free_context(&player.video_decoder);
    avcodec_free_context(&player.audio_decoder);
    avformat_close_input(&player.format);
    swr_free(&player.resample);
    avfilter_graph_free(&player.filter_graph);
    free(player.audio_ring);
    free(player.audio_convert);
    free(player.audio_speed_convert);
    free(player.live_variants);
    wasabi_audio_cleanup(&player.audio_information);
    if (player.condition) SDL_DestroyCondition(player.condition);
    if (player.lock) SDL_DestroyMutex(player.lock);
    player.condition = NULL;
    player.lock = NULL;
}

static int player_open_failed(const char *stage, const int error) {
    char detail[AV_ERROR_MAX_STRING_SIZE] = "";
    if (error < 0) av_strerror(error, detail, sizeof(detail));
    if (detail[0])
        LOG_ERROR("muxmedia", "Playback initialisation failed at %s: %s", stage, detail);
    else
        LOG_ERROR("muxmedia", "Playback initialisation failed at %s", stage);
    fprintf(stderr, "Wasabi playback initialisation failed at %s%s%s\n", stage, detail[0] ? ": " : "", detail);
    return 0;
}

static mux_music *load_sequenced(const char *uri) {
    SDL_IOStream *source = SDL_IOFromFile(uri, "rb");
    if (!source) return NULL;
    Uint8 header[12];
    if (SDL_ReadIO(source, header, sizeof(header)) != sizeof(header) || memcmp(header, "RIFF", 4) != 0
        || memcmp(header + 8, "RMID", 4) != 0) {
        SDL_CloseIO(source);
        return mux_music_load(uri);
    }
    Uint8 chunk[4];
    while (SDL_ReadIO(source, chunk, sizeof(chunk)) == sizeof(chunk)) {
        Uint32 size32 = 0;
        if (!SDL_ReadU32LE(source, &size32)) break;
        const Sint64 size = size32;
        if (memcmp(chunk, "data", 4) == 0) return mux_music_load_io(source);
        if (SDL_SeekIO(source, size + (size & 1), SDL_IO_SEEK_CUR) < 0) break;
    }
    SDL_CloseIO(source);
    return NULL;
}

static int player_open_sequenced(const char *uri, const char *title, const video_player_options *options) {
    memset(&player, 0, sizeof(player));
    player.speed_current = player.speed_start = player.speed_target = 1.0;
    player.clock_speed = 1.0;
    SDL_SetAtomicInt(&player.speed_q16, 65536);
    player.video_stream = -1;
    player.audio_stream = -1;
    player.video_queue_limit = LOCAL_VIDEO_QUEUE_SIZE;
    player.audio_only = 1;
    player.history_enabled = options->keep_history;
    player.playlist = options->playlist;
    player.playlist_count = options->playlist_count;
    player.playlist_index = options->playlist_index;
    player.playlist_channels = options->playlist_channels;
    player.playlist_selection = options->playlist_selection;
    player.folder_playlist = options->folder_playlist;
    player.clock_ticks = SDL_GetTicks();
    snprintf(player.uri, sizeof(player.uri), "%s", uri);
    snprintf(player.title, sizeof(player.title), "%s", title && title[0] ? title : uri);
    snprintf(
        player.container_uri, sizeof(player.container_uri), "%s", options->container_uri ? options->container_uri : ""
    );

    player.lock = SDL_CreateMutex();
    player.condition = SDL_CreateCondition();
    if (!player.lock || !player.condition) return player_open_failed("playback synchronisation", AVERROR(ENOMEM));

    SDL_AudioFormat audio_format = 0;
    if (!wasabi_audio_open()) return player_open_failed("audio output", 0);
    mux_mix_query(&player.audio_rate, &audio_format, &player.audio_channels);
    char soundfont[PATH_MAX];
    if (soundfont_resolve(config.settings.general.soundfont, soundfont, sizeof(soundfont)))
        mux_music_soundfonts(soundfont);
    player.sequenced_audio = load_sequenced(uri);
    if (!player.sequenced_audio) return player_open_failed("MIDI decoder", 0);
    player.duration = mux_music_duration(player.sequenced_audio);
    if (player.duration < 0.0) player.duration = 0.0;
    wasabi_audio_metadata(NULL, player.uri, player.title, &player.audio_information);
    snprintf(player.audio_information.format, sizeof(player.audio_information.format), "MIDI");

    video_state_entry saved = {0};
    double initial_position = options->start_position;
    if (initial_position <= 0.0 && options->resume && video_history_find(uri, &saved) && saved.position > 1.0
        && (saved.duration <= 0.0 || saved.position < saved.duration * 0.95))
        initial_position = saved.position;
    free(saved.uri);
    free(saved.title);
    free(saved.thumbnail);
    free(saved.name);

    video_render_set_content(player.uri, 0);
    video_render_set_audio(1);
    wasabi_settings_set_audio(1);
    if (!video_render_open()) return player_open_failed("video renderer", 0);
    if (!video_playback_ui_init(
            player.title, player.uri, player.container_uri[0] ? player.container_uri : player.uri, 0, player.playlist,
            player.playlist_count, player.playlist_index, player.playlist_channels
        ))
        return player_open_failed("playback interface", 0);
    player.ui_ready = 1;
    if (!wasabi_audio_ui_init(&player.audio_information)) return player_open_failed("audio interface", 0);

    mux_music_volume(sequenced_volume());
    mux_mix_postmix(audio_postmix, NULL);
    if (!mux_music_play(player.sequenced_audio, 0)) return player_open_failed("MIDI playback", 0);
    if (initial_position > 0.0 && (player.duration <= 0.0 || initial_position < player.duration)) {
        mux_music_seek(initial_position);
        player.position = initial_position;
    }
    player.clock_origin = player.position;
    player.clock_ticks = SDL_GetTicks();
    player.last_history_position = player.position;
    player.history_save_deadline = SDL_GetTicks() + 30000;
    wasabi_audio_ui_update(player.position, player.duration, 0);
    display_composite_frame();
    player.present_interval = PRESENT_INTERVAL_NORMAL_MS;
    player.present_timer = mux_timer_new(player.present_interval, present_tick, NULL);
    return player.present_timer != NULL;
}

static void subsong_playlist_free(void) {
    video_library_free(subsongs.entries, subsongs.count);
    memset(&subsongs, 0, sizeof(subsongs));
}

static int subsong_playlist_build(const char *path, const int count) {
    if (subsongs.entries && subsongs.count == (size_t) count && strcmp(subsongs.source, path) == 0) return 1;

    subsong_playlist_free();
    subsongs.entries = calloc((size_t) count, sizeof(*subsongs.entries));
    if (!subsongs.entries) return 0;
    subsongs.count = (size_t) count;
    snprintf(subsongs.source, sizeof(subsongs.source), "%s", path);

    char name[PATH_MAX];
    video_title_from_uri(path, name, sizeof(name));
    for (int index = 0; index < count; index++) {
        char text[PATH_MAX + 32];
        snprintf(text, sizeof(text), "%s#%d", path, index + 1);
        subsongs.entries[index].uri = strdup(text);
        snprintf(text, sizeof(text), "%s %d/%d", name, index + 1, count);
        subsongs.entries[index].title = strdup(text);
        if (!subsongs.entries[index].uri || !subsongs.entries[index].title) {
            subsong_playlist_free();
            return 0;
        }
    }
    return 1;
}

static void subsong_playlist_attach(void) {
    if ((player.playlist && !player.folder_playlist) || player.live || !player.audio_only) return;

    wasabi_audio_source source;
    audio_source_resolve(player.uri, &source);
    int current = 1;
    const int count = audio_source_subsongs(player.format, &source, &current);
    if (count < 2 || !subsong_playlist_build(source.path, count)) return;

    subsongs.selected = (size_t) current - 1;
    if (player.playlist) {
        player.folder = player.playlist;
        player.folder_count = player.playlist_count;
        player.folder_index = player.playlist_index;
        player.folder_selection = player.playlist_selection;
    }
    player.playlist = subsongs.entries;
    player.playlist_count = subsongs.count;
    player.playlist_index = subsongs.selected;
    player.playlist_selection = &subsongs.selected;
}

static int output_sample_rate(void) {
    int rate = 0;
    int channels = 0;
    SDL_AudioFormat format = 0;
    return mux_mix_query(&rate, &format, &channels) ? rate : 0;
}

static int best_video_stream(const AVFormatContext *format) {
    if (!format) return -1;
    int best = -1;
    int64_t best_area = -1;
    for (unsigned int index = 0; index < format->nb_streams; index++) {
        const AVStream *stream = format->streams[index];
        if (!stream || stream->codecpar->codec_type != AVMEDIA_TYPE_VIDEO
            || (stream->disposition & AV_DISPOSITION_ATTACHED_PIC))
            continue;
        const int64_t area = (int64_t) stream->codecpar->width * stream->codecpar->height;
        if (best < 0 || area > best_area) {
            best = (int) index;
            best_area = area;
        }
    }
    return best;
}

static int player_open(const char *uri, const char *title, const video_player_options *options) {
    if (video_path_is_sequenced(uri)) return player_open_sequenced(uri, title, options);
    if (!network_ready) {
        const int result = avformat_network_init();
        if (result < 0) return player_open_failed("network", result);
        network_ready = 1;
    }

    const int transition_resume = audio_transition_handoff() && audio_transition_uri_matches(uri);
    const double transition_position = transition_resume ? audio_transition_consumed() : 0.0;
    if (!transition_resume) audio_transition_cancel();
    memset(&player, 0, sizeof(player));
    player.speed_current = player.speed_start = player.speed_target = 1.0;
    player.clock_speed = 1.0;
    SDL_SetAtomicInt(&player.speed_q16, 65536);
    player.transition_resume_origin = transition_position;
    video_codec_unsupported = 0;
    player.video_stream = -1;
    player.audio_stream = -1;
    player.history_enabled = options->keep_history;
    player.deinterlace = options->deinterlace;
    player.live = options->live;
    player.opened_live_quality = config.wasabi.live_quality;
    player.opened_live_buffer = config.wasabi.live_buffer;
    player.packet_limit = (size_t) config.wasabi.live_buffer * 1024U * 1024U;
    SDL_SetAtomicInt(&player.buffering, player.live);
    player.buffering_started_at = player.live ? SDL_GetTicks() : 0;
    player.buffering_visible = player.live;
    player.playlist = options->playlist;
    player.playlist_count = options->playlist_count;
    player.playlist_index = options->playlist_index;
    player.playlist_channels = options->playlist_channels;
    player.playlist_selection = options->playlist_selection;
    player.folder_playlist = options->folder_playlist;
    player.clock_ticks = SDL_GetTicks();
    snprintf(player.uri, sizeof(player.uri), "%s", uri);
    snprintf(player.title, sizeof(player.title), "%s", title && title[0] ? title : uri);
    snprintf(
        player.container_uri, sizeof(player.container_uri), "%s", options->container_uri ? options->container_uri : ""
    );

    player.format = avformat_alloc_context();
    if (!player.format) return player_open_failed("format allocation", AVERROR(ENOMEM));
    player.format->interrupt_callback.callback = interrupt_io;
    player.format->interrupt_callback.opaque = &player;

    AVDictionary *open_options = NULL;
    if (player.live) {
        char buffer_size[32];
        snprintf(buffer_size, sizeof(buffer_size), "%zu", player.packet_limit);
        av_dict_set(&open_options, "protocol_whitelist", "file,http,https,tcp,tls,crypto,data", 0);
        av_dict_set(&open_options, "rw_timeout", "15000000", 0);
        av_dict_set(&open_options, "reconnect", "1", 0);
        av_dict_set(&open_options, "reconnect_streamed", "1", 0);
        av_dict_set(&open_options, "reconnect_delay_max", "5", 0);
        av_dict_set(&open_options, "buffer_size", buffer_size, 0);
        av_dict_set(&open_options, "http_persistent", "1", 0);
        av_dict_set(&open_options, "http_multiple", "0", 0);
        av_dict_set(&open_options, "user_agent", "MustardOS-Wasabi/1.0", 0);
    }
    char *resolved_uri = player.live ? resolve_live_manifest(uri) : NULL;
    SDL_SetAtomicInt(&player.interrupt_ticks, (int) SDL_GetTicks());
    const int open_result =
        player.live ? avformat_open_input(&player.format, resolved_uri ? resolved_uri : uri, NULL, &open_options)
                    : audio_source_open(&player.format, uri, output_sample_rate(), &open_options);
    SDL_SetAtomicInt(&player.interrupt_ticks, 0);
    free(resolved_uri);
    av_dict_free(&open_options);
    if (open_result < 0) return player_open_failed("input", open_result);
    int live_video = -1;
    int live_audio = -1;
    if (player.live && !player.live_manifest_resolved) {
        const int automatic = av_find_best_stream(player.format, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
        if (automatic >= 0) {
            live_video = select_live_video_stream(automatic);
            live_audio = live_audio_stream_for_video(live_video);
            discard_unselected_live_streams(live_video, live_audio);
        }
    }
    const int stream_info_result = avformat_find_stream_info(player.format, NULL);
    if (stream_info_result < 0) return player_open_failed("stream information", stream_info_result);

    player.video_stream = live_video >= 0 ? live_video
                          : player.live   ? av_find_best_stream(player.format, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0)
                                          : best_video_stream(player.format);
    if (player.live && !player.live_manifest_resolved && player.video_stream >= 0 && live_video < 0) {
        free(player.live_variants);
        player.live_variants = NULL;
        player.live_variant_count = 0;
        player.video_stream = select_live_video_stream(player.video_stream);
    }
    player.audio_stream = live_audio >= 0 ? live_audio
                                          : av_find_best_stream(
                                                player.format, AVMEDIA_TYPE_AUDIO, -1,
                                                player.video_stream >= 0 ? player.video_stream : -1, NULL, 0
                                            );
    if (player.video_stream < 0 && player.audio_stream < 0)
        return player_open_failed("stream selection", AVERROR_STREAM_NOT_FOUND);
    if (player.live) {
        for (unsigned int index = 0; index < player.format->nb_streams; index++)
            player.format->streams[index]->discard =
                (int) index == player.video_stream || (int) index == player.audio_stream ? AVDISCARD_DEFAULT
                                                                                         : AVDISCARD_ALL;
    }
    if (player.format->duration != AV_NOPTS_VALUE) player.duration = (double) player.format->duration / AV_TIME_BASE;
    player.audio_only = !player.live && player.audio_stream >= 0 && player.video_stream < 0;
    player.tracker_audio = player.audio_only && player.format && player.format->iformat && player.format->iformat->name
                           && strstr(player.format->iformat->name, "openmpt") != NULL;
    wasabi_settings_set_audio(player.audio_only);
    if (player.audio_only) wasabi_audio_metadata(player.format, player.uri, player.title, &player.audio_information);
    subsong_playlist_attach();

    player.lock = SDL_CreateMutex();
    player.condition = SDL_CreateCondition();
    if (!player.lock || !player.condition) return player_open_failed("playback synchronisation", AVERROR(ENOMEM));

    if (player.video_stream >= 0) {
        player.video_time_base = player.format->streams[player.video_stream]->time_base;
        player.video_decoder = open_decoder(player.video_stream, options->hardware_decode);
        reset_decode_skip();
        if (video_codec_unsupported) {
            avcodec_free_context(&player.video_decoder);
            player.format->streams[player.video_stream]->discard = AVDISCARD_ALL;
        } else if (!player.video_decoder) {
            return player_open_failed("video decoder", AVERROR_DECODER_NOT_FOUND);
        }
    }
    if (player.audio_stream >= 0) {
        player.audio_time_base = player.format->streams[player.audio_stream]->time_base;
        player.audio_decoder = open_decoder(player.audio_stream, 0);
    }
    if (!player.live && player.video_decoder) {
        const AVCodecParameters *video = player.format->streams[player.video_stream]->codecpar;
        subtitle_open(player.format, player.uri, video->width, video->height);
    }
    player.frame_rate = stream_frame_rate();
    player.video_queue_limit = video_queue_limit();

    player.packet = av_packet_alloc();
    if (player.live) player.demux_packet = av_packet_alloc();
    player.decode_frame = av_frame_alloc();
    if (player.video_decoder) {
        player.present_frame = av_frame_alloc();
        player.blend_frame = av_frame_alloc();
        player.filter_frame = av_frame_alloc();
    }
    if (!player.packet || (player.live && !player.demux_packet) || !player.decode_frame
        || (player.video_decoder && (!player.present_frame || !player.blend_frame || !player.filter_frame))
        || !player.lock || !player.condition)
        return player_open_failed("playback buffers", AVERROR(ENOMEM));
    if (player.video_decoder) {
        for (int i = 0; i < player.video_queue_limit; ++i) {
            player.video_queue[i] = av_frame_alloc();
            if (!player.video_queue[i]) return player_open_failed("video queue", AVERROR(ENOMEM));
        }
    }

    if (player.audio_decoder) {
        SDL_AudioFormat audio_format = 0;
        if (!wasabi_audio_open()) return player_open_failed("audio output", 0);
        mux_mix_query(&player.audio_rate, &audio_format, &player.audio_channels);
        if (player.audio_rate > 0 && player.audio_channels > 0 && audio_format == SDL_AUDIO_F32LE) {
            static const int latency_periods[] = {3, 5, 8};
            player.audio_capacity = wasabi_audio_period() * latency_periods[config.video.audio_latency] + 1;
            const int local_video_audio_capacity = player.audio_rate / 2 + 1;
            if (!player.live && !player.audio_only && player.audio_capacity < local_video_audio_capacity)
                player.audio_capacity = local_video_audio_capacity;
            const int live_audio_capacity =
                player.audio_rate * (live_audio_target_seconds() + LIVE_AUDIO_BUFFER_HEADROOM_SECONDS) + 1;
            if (player.live && player.audio_capacity < live_audio_capacity) player.audio_capacity = live_audio_capacity;
            player.audio_ring =
                calloc((size_t) player.audio_capacity * player.audio_channels, sizeof(*player.audio_ring));
            player.audio_convert =
                malloc((size_t) AUDIO_CONVERT_FRAMES * player.audio_channels * sizeof(*player.audio_convert));
            if (!player.live) {
                player.audio_speed_convert = malloc(
                    (size_t) (AUDIO_SPEED_BATCH_FRAMES + 2) * player.audio_channels
                    * sizeof(*player.audio_speed_convert)
                );
                if (player.audio_speed_convert) {
                    player.audio_speed_previous =
                        player.audio_speed_convert + (size_t) AUDIO_SPEED_BATCH_FRAMES * player.audio_channels;
                    player.audio_speed_filter = player.audio_speed_previous + player.audio_channels;
                    audio_speed_reset();
                }
            }
            if (!player.audio_ring || !player.audio_convert || (!player.live && !player.audio_speed_convert))
                return player_open_failed("audio buffers", AVERROR(ENOMEM));
            mux_music_halt();
            mux_mix_hook(audio_callback, &audio_hook_owner);
        }
    }

    video_state_entry saved = {0};
    double initial_position = options->start_position;
    if (transition_position > initial_position) initial_position = transition_position;
    if (initial_position <= 0.0 && !player.live && options->resume && audio_source_resumable(uri)
        && video_history_find(uri, &saved) && saved.position > 1.0
        && (saved.duration <= 0.0 || saved.position < saved.duration * 0.95))
        initial_position = saved.position;
    if (!player.live && initial_position > 0.0 && (player.duration <= 0.0 || initial_position < player.duration)) {
        player.position = initial_position;
        player.clock_origin = initial_position;
        perform_seek(initial_position);
    }
    free(saved.uri);
    free(saved.title);
    free(saved.thumbnail);
    free(saved.name);

    video_render_set_content(player.uri, player.live);
    video_render_set_audio(player.audio_only);
    if (!video_render_open()) return player_open_failed("video renderer", 0);
    if (!video_playback_ui_init(
            player.title, player.uri, player.container_uri[0] ? player.container_uri : player.uri, player.live,
            player.playlist, player.playlist_count, player.playlist_index, player.playlist_channels
        ))
        return player_open_failed("playback interface", 0);
    player.ui_ready = 1;
    if (player.audio_only) {
        wasabi_voices_open(player.uri);
        if (!wasabi_audio_ui_init(&player.audio_information)) return player_open_failed("audio interface", 0);
        wasabi_audio_ui_update(player.position, player.duration, 0);
        display_composite_frame();
    }
    if (video_codec_unsupported) toast_message(lang.muxmedia.codec_unsupported, tst_wait_l);
    player.clock_ticks = SDL_GetTicks();
    player.last_history_position = player.position;
    player.history_save_deadline = SDL_GetTicks() + 30000;
    player.frame_blend = should_blend_frames();
    player.present_interval = player.frame_blend ? PRESENT_INTERVAL_BLEND_MS : preferred_present_interval();
    player.frames_shown = 0;
    player.frames_dropped = 0;
    player.presented_timestamp = -1.0;
    player.blend_timestamp = -1.0;
    player.present_timer = mux_timer_new(player.present_interval, present_tick, NULL);
    if (player.live) player.demux_thread = SDL_CreateThread(demux_thread, "muxmedia-demux", NULL);
    player.decode_thread = SDL_CreateThread(decode_thread, "muxmedia-decode", NULL);
    if (!player.present_timer || !player.decode_thread || (player.live && !player.demux_thread))
        return player_open_failed("playback threads", 0);
    if (!audio_transition_handoff()) start_audio_transition();
    return 1;
}

static int player_open_live_failure(const char *uri, const char *title, const video_player_options *options) {
    memset(&player, 0, sizeof(player));
    player.speed_current = player.speed_start = player.speed_target = 1.0;
    player.clock_speed = 1.0;
    SDL_SetAtomicInt(&player.speed_q16, 65536);
    player.video_stream = -1;
    player.audio_stream = -1;
    player.live = 1;
    player.live_failed = 1;
    player.opened_live_quality = config.wasabi.live_quality;
    player.opened_live_buffer = config.wasabi.live_buffer;
    player.playlist = options->playlist;
    player.playlist_count = options->playlist_count;
    player.playlist_index = options->playlist_index;
    player.playlist_channels = options->playlist_channels;
    player.playlist_selection = options->playlist_selection;
    player.folder_playlist = options->folder_playlist;
    player.clock_ticks = SDL_GetTicks();
    snprintf(player.uri, sizeof(player.uri), "%s", uri);
    snprintf(player.title, sizeof(player.title), "%s", title && title[0] ? title : uri);
    snprintf(
        player.container_uri, sizeof(player.container_uri), "%s", options->container_uri ? options->container_uri : ""
    );

    player.lock = SDL_CreateMutex();
    player.condition = SDL_CreateCondition();
    if (!player.lock || !player.condition) return 0;

    video_render_set_content(player.uri, 1);
    if (!video_render_open()) return 0;
    video_render_set_static(1);
    if (!video_playback_ui_init(
            player.title, player.uri, player.container_uri[0] ? player.container_uri : player.uri, 1, player.playlist,
            player.playlist_count, player.playlist_index, player.playlist_channels
        ))
        return 0;
    player.ui_ready = 1;
    player.present_interval = PRESENT_INTERVAL_NORMAL_MS;
    player.present_timer = mux_timer_new(player.present_interval, present_tick, NULL);
    if (!player.present_timer) return 0;

    video_loading_hide();
    display_composite_frame();
    toast_message(lang.muxmedia.live_tv_unavailable, tst_wait_l);
    return 1;
}

int video_player_run(const char *uri, const char *title, const video_player_options *options) {
    if (!uri || !uri[0] || !options) return video_player_failed;
    crash_set_content(title, NULL);
    if (options->live) {
        live_performance.lost = 0;
        live_performance.hold_ms = LIVE_PERFORMANCE_HOLD_MS;
        live_performance.steady_since = SDL_GetTicks();
        live_performance_begin();
    }
    wasabi_session_begin(uri);
    wasabi_eq_changed();
    wasabi_remote_open();
    int result = video_player_stopped;
    const char *current_uri = uri;
    const char *current_title = title;
    for (;;) {
        display_set_composite_suppressed(0);
        display_set_idle_saver_suppressed_query(idle_saver_suppressed);
        if (options->live) {
            video_render_set_content(uri, 1);
            video_render_open();
            show_live_loading(title);
        }
        if (!player_open(current_uri, current_title, options)) {
            LOG_ERROR("muxmedia", "Unable to open '%s'", current_uri);
            player_cleanup();
            if (!options->live || !player_open_live_failure(uri, title, options)) {
                player_cleanup();
                result = video_player_failed;
                break;
            }
        }

        mux_input_options input_options = {
            .swap_axis = theme.misc.navigation_type == 1,
            .hold_disabled = 1,
            .press_handler =
                {
                    [mux_input_a] = handle_confirm,
                    [mux_input_b] = handle_back,
                    [mux_input_x] = handle_delete_bookmark,
                    [mux_input_start] = handle_start,
                    [mux_input_y] = handle_bookmark,
                    [mux_input_menu] = handle_menu_press,
                    [mux_input_select] = handle_clear_bookmark_name,
                    [mux_input_dpad_up] = handle_up,
                    [mux_input_dpad_down] = handle_down,
                    [mux_input_dpad_left] = handle_left,
                    [mux_input_dpad_right] = handle_right,
                    [mux_input_l1] = handle_page_up,
                    [mux_input_r1] = handle_page_down,
                },
            .release_handler = {[mux_input_menu] = handle_menu},
            .hold_handler =
                {
                    [mux_input_dpad_up] = handle_up_hold,
                    [mux_input_dpad_down] = handle_down_hold,
                    [mux_input_dpad_left] = handle_left,
                    [mux_input_dpad_right] = handle_right,
                    [mux_input_b] = handle_back,
                },
            .input_handler = handle_configured_hotkey,
        };
        primary_hotkey_active = 0;
        init_input(&input_options, 1);
        mux_input_task(&input_options);

        const int complete = player.duration > 0.0 && player.position >= player.duration * 0.95;
        save_history(complete, 1);
        const int switched = player.playlist_switch_requested;
        const int content_switched = player.content_switch_requested;
        const int restart = player.restart_requested;
        const int subsong_switch = switched && !player.folder_switch_requested && subsongs.entries
                                   && player.playlist == subsongs.entries && subsongs.selected < subsongs.count;
        const int quitting = !restart && !subsong_switch && !switched && !content_switched;
        const int background = capable(cap_background_play) && quitting && player.audio_only && !player.live
                               && (player.background_requested
                                   || (config.video.background_play && !player.explicit_stop && !player.completed));
        char background_source[PATH_MAX];
        char background_track[PATH_MAX];
        const size_t background_index = player.playlist_index;
        const double background_position = player.completed ? 0.0 : player.position;
        snprintf(
            background_source, sizeof(background_source), "%s",
            player.container_uri[0] ? player.container_uri : player.uri
        );
        snprintf(background_track, sizeof(background_track), "%s", player.uri);
        if (quitting) {
            const int ui_was_hidden = display_ui_is_hidden();
            display_set_ui_hidden(1);
            if (config.visual.blackfade) fade_out_screen_forced();
            display_blank_fb();
            display_set_composite_suppressed(1);
            display_set_fade_alpha(0);
            display_set_ui_hidden(ui_was_hidden);
        } else if (player.audio_only) {
            display_mirror_to_fb();
        } else {
            const int ui_was_hidden = display_ui_is_hidden();
            video_render_set_clean_capture(1);
            display_set_ui_hidden(1);
            display_mirror_to_fb();
            display_set_ui_hidden(ui_was_hidden);
            video_render_set_clean_capture(0);
        }
        display_set_composite_suppressed(1);
        player_cleanup();
        if (background
            && !wasabi_background_launch(background_source, background_index, background_track, background_position))
            LOG_ERROR("muxmedia", "Unable to continue '%s' in the background", background_track);
        if (restart) continue;
        if (subsong_switch) {
            current_uri = subsongs.entries[subsongs.selected].uri;
            current_title = subsongs.entries[subsongs.selected].title;
            continue;
        }
        result = content_switched ? video_player_content_switch
                 : switched       ? video_player_playlist_switch
                                  : video_player_stopped;
        break;
    }
    wasabi_session_end();
    wasabi_remote_close();
    subsong_playlist_free();
    if (result != video_player_playlist_switch) shuffle_reset();
    live_performance_end();
    return result;
}
