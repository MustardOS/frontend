#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL2/SDL.h>
#include <SDL2/SDL_image.h>
#include <SDL2/SDL_ttf.h>
#include <SDL2/SDL_mixer.h>
#include "muxshare.h"
#include <common/base/message.h>
#include <common/display/text.h>

#define SHARE_DIR             "/opt/muos/share/"
#define MEDIA_DIR             SHARE_DIR "media/credits"
#define FONT_FILE             SHARE_DIR "font/mucredits.ttf"
#define FACTORY_COMPLETE_FILE "/tmp/mustardos/mucredits.complete"

#define REF_H 480

#define MIN_COLUMNS   2
#define MAX_COLUMNS   4
#define PAGE_PAD_FRAC 0.05f

#define INTRO_HOLD_S 0.5f
#define OUTRO_HOLD_S 3.0f

#define SCROLL_PX_PER_S 42.0f
#define MUSIC_FADE_IN_S 2.0f

#define QUIT_FADE_S 0.6f
#define BG_FADE_S   2.5f

#define KB_ZOOM 0.18f
#define KB_PAN  0.06f

/* ========================================================================= */
/* PERSPECTIVE CRAWL TUNING PARAMETERS                                       */
/* ========================================================================= */
#define PERSPECTIVE_ENABLE        1     // 1 = Perspective crawl, 0 = Classic 2D
#define PERSPECTIVE_TOP_SCALE     0.50f // Scale at top horizon (~50% width)
#define PERSPECTIVE_BOTTOM_SCALE  1.15f // Scale at bottom entry (wider than screen)
#define PERSPECTIVE_SLOPE_EXP     1.0f  // Slope curve power: 1.0 = linear slope, >1.0 = steeper tilt
#define PERSPECTIVE_SPEED_MULT    1.0f  // Overall scroll speed multiplier
#define PERSPECTIVE_SLICE_H       2     // Strip slice height (px) for smooth rasterization
#define PERSPECTIVE_FADE_TOP_FRAC 0.08f // Fade-out distance fraction at top horizon
#define PERSPECTIVE_FADE_BOT_FRAC 0.04f // Fade-in distance fraction at bottom entry

/* QR CODE CONFIGURATION */
#define QR_KEEP_SQUARE      1  // 1 = Keep QR square & scannable, 0 = perspective warp
#define QR_EXTRA_PAD_TOP_PX 30 // Extra padding (px @ REF_H) above QR block
#define QR_EXTRA_PAD_BOT_PX 5  // Extra padding (px @ REF_H) below QR block
/* ========================================================================= */

#define COL_TITLE_R 247
#define COL_TITLE_G 227
#define COL_TITLE_B 24

#define COL_BODY_R 221
#define COL_BODY_G 162
#define COL_BODY_B 0

#define COL_CMD_R 255
#define COL_CMD_G 0
#define COL_CMD_B 0

#define COL_ENF_R 255
#define COL_ENF_G 69
#define COL_ENF_B 0

#define COL_WIZ_R 237
#define COL_WIZ_G 105
#define COL_WIZ_B 0

#define COL_HERO_R 255
#define COL_HERO_G 221
#define COL_HERO_B 34

#define COL_KNIGHT_R 237
#define COL_KNIGHT_G 105
#define COL_KNIGHT_B 0

#define COL_CON_R 135
#define COL_CON_G 201
#define COL_CON_B 124

#define BG_DARKEN_ALPHA 0

// clang-format off
static const char *commanders[] = {
    "antikk", "bitter_bizarro", "corey", "xonglebongle"
};

static const char *enforcers[] = {
    "acmeplus", "bgelmini", "delibirb77", "duncanyoyo1", "ilfordhp5", "trademarked69"
};

static const char *wizards[] = {
    "aeverdyn", "ajmandourah", "arkun_", "bcat24", ".cebion", "ee1000", "habbening", "irilivibi", "johnnyonflame",
    "joyrider3774", "kitfox618", "kloptops", "mikhailzrick", "retrogfx_", "shauninman", "shengy.",
    "siliconexarch", "skorpy", "snowram", "spycat88", "stanley_00", "sundownersport", "thegammasqueeze",
    ".tokyovigilante", "trngaje", "vagueparade", "xanxic", "xquader"
};

static const char *heroes[] = {
    "amildinconvenience.", "amos_06286", "asiaclonk", "bazkart", "brohsnbluffs", "btreecat",
    "chiefwally_73445", "djwyman", ".dririan", "eddie51a15", "foamygames", "fragilesilver133",
    "hueykablooey", "hybrid_sith", "intelliaim", "ivar2028", "jimmycrackedcorn_4711", "jmtn070",
    "julas8799", "kaeltis", "kalamer.", "kentonftw", "kernelkritic", "lip.kim", "lmarcomiranda",
    "losermatic", "luckyphil", "mach5682", "meanagar", "meowman_", "mfsimba", "milkworlds",
    "misfitsorbet", "mrwhistles", "msx6011", ".natsgames", ".nikonic", "paletochen", "pastapizzamancer",
    "pr0j3kt2501", "qpla", "rabite890", "regicyde93", "robbiet480", "romus85", "rosemelody254",
    "roundpi", "scy0n", "sheeshfr", "snesfan1", "spivvmeister", "sshinyrayquaza", "superzu", "suribii",
    "techagent", "techyysean", "teggydave", "timecarp", "turner74.", "urgul", "verctexius",
    "warlordwossman", "western_oni", "x_tremis", "xakontrack", "xraygoggles", ".zerohalo"
};

static const char *knights[] = {
    "admiralthrawn_1", "allepac", "arkholt", "azlekayn", "billynaing", "clempurp9868", "crownlessk",
    "crusader4hope3222", "digdugnate", "doanchibinhidol", "drisc", "freacky8", "galloc", "hai6266",
    "jdanteq_18123", "jupyter.", "kevdoy", "kiko_lake", "madyak69", "nuke_67641", "oolongnoon", "rbndr_",
    "retrogamecorps", "sanelessone", "skyarcher", "smittywerbenjaegermanjensen9250", "stin87",
    "surge_84306", "thewalruzz", "_wizdude", "zauberpony"
};

static const char *contributors[] = {
    "xonglebongle"
};
// clang-format on

#define LANG_THANKS "Thank you for choosing MustardOS"
#define LANG_MESSAGE                                                                                                   \
    "The people listed throughout have been amazing supporters and "                                                   \
    "contributors to MustardOS, helping shape its wild future.\n\n"                                                    \
    "From the bottom of my heart, thank you for your time, ideas, "                                                    \
    "testing, and support. MustardOS is better because of you."

#define LANG_SPECIAL "Special Thanks"
#define LANG_EVERYONE                                                                                                  \
    "A heartfelt thanks to the artificers, druids, porters, theme creators, "                                          \
    "and translators who have helped shape MustardOS. Your dedication, "                                               \
    "creativity, testing, and care have enriched this project in so many "                                             \
    "ways, and I am truly grateful for everything you have contributed."

#define LANG_SHOUTS "Shout Out"
#define LANG_AWESOME                                                                                                   \
    "I would like to thank one of our MustardOS community members. Here is "                                           \
    "to Egg for keeping a much needed positive and warm energy within the "                                            \
    "MustardOS community. Thank you for being someone people can talk to, "                                            \
    "for greeting new people, and for always sharing good vibes. Your kindness "                                       \
    "and presence help make this community feel welcoming, friendly, and special."

#define LANG_SUPPORT "My One True Supporter"
#define LANG_BONGLE                                                                                                    \
    "To my wonderful wife, Mrs. Bongle, whose endless support, guidance, "                                             \
    "and patience have been my light throughout this entire adventure. "                                               \
    "Thank you for believing in me, standing beside me, and helping make "                                             \
    "this journey possible. You mean everything to me, and I love you more "                                           \
    "than words could ever express!"

#define LANG_DONATE                                                                                                    \
    "You can support MustardOS by donating or subscribing, which helps "                                               \
    "keep the project running, from development and new device support "                                               \
    "to the website, forums, and other community services.\n\nMustardOS "                                              \
    "is made and maintained as a free time hobby!"

#define LANG_QRCODE "Scan the QR code below to visit the Ko-fi page!"

#define SONG_TITLE   "Supporter Music"
#define SONG_TRACK   "Andromeda"
#define SONG_ARTIST  "Selfmademusic"
#define SONG_REBOOT  "Please wait while we reboot..."
#define SONG_BLESSED "Have a blessed day..."

typedef enum {
    blk_title_big,
    blk_title_med,
    blk_paragraph,
    blk_names,
    blk_spacer,
    blk_qr,
} block_kind_t;

typedef struct {
    block_kind_t kind;
    const char *bg_key;

    SDL_Texture *image;
    int img_w, img_h;

    SDL_Texture **lines;
    int *line_w;
    int *line_h;
    int line_count;

    int spacer_h;

    int height;
    int y_top;
} block_t;

#define MAX_BLOCKS 64
static block_t g_blocks[MAX_BLOCKS];
static int g_block_count = 0;

static SDL_Window *g_window = NULL;
static SDL_Renderer *g_renderer = NULL;

static int g_screen_w = 0;
static int g_screen_h = 0;
static float g_scale = 1.0f;

static TTF_Font *g_font_huge = NULL;
static TTF_Font *g_font_big = NULL;
static TTF_Font *g_font_med = NULL;
static TTF_Font *g_font_sml = NULL;

static Mix_Music *g_music = NULL;

static int g_reel_height = 0;
static float g_scroll_y = 0.0f;

static block_t *g_quote_block = NULL;
static char *g_quote_raw = NULL;

typedef struct {
    char key[32];
    SDL_Texture *tex;
    SDL_Surface *surf;
    int pending;
    int w, h;
} bg_image_t;

#define MAX_BG 16
static bg_image_t g_bgs[MAX_BG];
static int g_bg_count = 0;

static pthread_t g_bg_thread;
static pthread_mutex_t g_bg_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_bg_ready = PTHREAD_COND_INITIALIZER;
static int g_bg_thread_on = 0;
static int g_bg_stop = 0;
static int g_bg_queued = 0;
static int g_bg_target_h = 0;

static bg_image_t *g_bg_current = NULL;
static bg_image_t *g_bg_previous = NULL;
static float g_bg_fade = 1.0f;
static float g_bg_kb_t = 0.0f;
static float g_bg_kb_dir = 1.0f;
static const char *g_bg_active_key = "";

static int g_running = 1;
static int g_first_pass_done = 0;
static int g_skip_requested = 0;
static int g_quit_requested = 0;
static float g_quit_fade = 0.0f;

static int g_factory_music_fading = 0;

static int sx(const int v) {
    return (int) lroundf((float) v * g_scale);
}

/* ========================================================================= */
/* PERSPECTIVE PROJECTION UTILITIES                                          */
/* ========================================================================= */

static inline float get_perspective_scale(const float sy) {
#if !PERSPECTIVE_ENABLE
    (void) sy;
    return 1.0f;
#else
    const float H = (float) g_screen_h;
    const float s0 = PERSPECTIVE_TOP_SCALE;
    const float s1 = PERSPECTIVE_BOTTOM_SCALE;
    float norm_y = sy / H;
    if (norm_y < 0.0f) norm_y = 0.0f;
    if (norm_y > 1.0f) norm_y = 1.0f;
    if (PERSPECTIVE_SLOPE_EXP != 1.0f) {
        norm_y = powf(norm_y, PERSPECTIVE_SLOPE_EXP);
    }
    return s0 + (s1 - s0) * norm_y;
#endif
}

static inline float screen_to_world_y(const float sy) {
#if !PERSPECTIVE_ENABLE
    return sy;
#else
    if (sy <= 0.0f) return sy / PERSPECTIVE_TOP_SCALE;
    const float H = (float) g_screen_h;
    const float s0 = PERSPECTIVE_TOP_SCALE;
    const float s1 = PERSPECTIVE_BOTTOM_SCALE;
    const float m = (s1 - s0) / H;
    if (fabsf(m) < 0.00001f) return sy / s0;
    return (1.0f / m) * logf(1.0f + (m * sy) / s0);
#endif
}

static inline float world_to_screen_y(const float wy) {
#if !PERSPECTIVE_ENABLE
    return wy;
#else
    const float H = (float) g_screen_h;
    const float s0 = PERSPECTIVE_TOP_SCALE;
    const float s1 = PERSPECTIVE_BOTTOM_SCALE;
    const float m = (s1 - s0) / H;
    if (fabsf(m) < 0.00001f) return wy * s0;
    if (wy <= 0.0f) return wy * s0;
    return (s0 / m) * (expf(m * wy) - 1.0f);
#endif
}

static inline float get_perspective_alpha(const float sy) {
#if !PERSPECTIVE_ENABLE
    (void) sy;
    return 1.0f;
#else
    const float H = (float) g_screen_h;
    const float top_fade = H * PERSPECTIVE_FADE_TOP_FRAC;
    const float bot_fade = H * PERSPECTIVE_FADE_BOT_FRAC;
    float a = 1.0f;
    if (sy < top_fade) {
        if (top_fade <= 0.0001f) return 0.0f;
        a = sy / top_fade;
    } else if (sy > H - bot_fade) {
        if (bot_fade <= 0.0001f) return 0.0f;
        a = (H - sy) / bot_fade;
    }
    if (a < 0.0f) a = 0.0f;
    if (a > 1.0f) a = 1.0f;
    return a;
#endif
}

/* ========================================================================= */

static SDL_Texture *load_image_scaled(const char *path, const int target_w, int *out_w, int *out_h) {
    SDL_Surface *surf = IMG_Load(path);
    if (!surf) return NULL;

    SDL_Surface *scaled = surf;
    if (target_w > 0 && surf->w != target_w) {
        const float r = (float) target_w / (float) surf->w;
        const int new_h = (int) lroundf((float) surf->h * r);
        scaled = SDL_CreateRGBSurfaceWithFormat(0, target_w, new_h, 32, SDL_PIXELFORMAT_RGBA32);
        if (scaled) {
            SDL_BlitScaled(surf, NULL, scaled, NULL);
        } else {
            scaled = surf;
        }
    }

    SDL_Texture *t = SDL_CreateTextureFromSurface(g_renderer, scaled);
    *out_w = scaled->w;
    *out_h = scaled->h;

    if (scaled != surf) SDL_FreeSurface(scaled);
    SDL_FreeSurface(surf);
    return t;
}

static int random_u32(uint32_t *out) {
    FILE *f = fopen("/dev/urandom", "rb");
    if (!f) return 0;

    uint32_t v = 0;
    const size_t n = fread(&v, 1, sizeof(v), f);
    const int saved_errno = ferror(f) ? errno : 0;

    fclose(f);

    if (n != sizeof(v)) {
        errno = saved_errno;
        return 0;
    }

    *out = v;
    return 1;
}

static int random_index(const int count) {
    if (count <= 1) return 0;

    const uint32_t limit = UINT32_MAX - UINT32_MAX % (uint32_t) count;
    uint32_t v = 0;

    do {
        if (!random_u32(&v)) return 0;
    } while (v >= limit);

    return (int) (v % (uint32_t) count);
}

static char *pick_random_quote_excluding(const char *exclude) {
    message_set set;
    if (!message_load(MESSAGE_FILE, &set)) return NULL;

    char *result = strdup(set.lines[message_index(&set, random_index(set.count), exclude)]);
    message_free(&set);

    return result;
}

static char *pick_random_quote(void) {
    return pick_random_quote_excluding(NULL);
}

static SDL_Surface *bg_decode(const char *key, const int target_h) {
    static const char *exts[] = {"png", "jpg", "jpeg", NULL};
    for (int i = 0; exts[i]; ++i) {
        char path[512];
        snprintf(path, sizeof(path), "%s/%s.%s", MEDIA_DIR, key, exts[i]);
        SDL_Surface *surf = IMG_Load(path);
        if (!surf) continue;
        if (target_h <= 0 || surf->h <= target_h) return surf;

        SDL_Surface *rgba = SDL_ConvertSurfaceFormat(surf, SDL_PIXELFORMAT_RGBA32, 0);
        const int target_w = (int) lroundf((float) surf->w * (float) target_h / (float) surf->h);
        SDL_Surface *scaled =
            rgba ? SDL_CreateRGBSurfaceWithFormat(0, target_w, target_h, 32, SDL_PIXELFORMAT_RGBA32) : NULL;
        if (scaled && SDL_SoftStretchLinear(rgba, NULL, scaled, NULL) == 0) {
            SDL_FreeSurface(rgba);
            SDL_FreeSurface(surf);
            return scaled;
        }
        if (scaled) SDL_FreeSurface(scaled);
        if (rgba) SDL_FreeSurface(rgba);
        return surf;
    }
    return NULL;
}

static void bg_upload(bg_image_t *slot) {
    pthread_mutex_lock(&g_bg_lock);
    SDL_Surface *surf = slot->pending ? NULL : slot->surf;
    slot->surf = NULL;
    pthread_mutex_unlock(&g_bg_lock);
    if (!surf) return;

    slot->w = surf->w;
    slot->h = surf->h;
    slot->tex = SDL_CreateTextureFromSurface(g_renderer, surf);
    if (slot->tex) {
        SDL_SetTextureScaleMode(slot->tex, SDL_ScaleModeLinear);
        SDL_SetTextureBlendMode(slot->tex, SDL_BLENDMODE_BLEND);
    }
    SDL_FreeSurface(surf);
}

static void bg_upload_next(void) {
    for (int i = 0; i < g_bg_queued; ++i) {
        if (g_bgs[i].tex) continue;
        pthread_mutex_lock(&g_bg_lock);
        const int ready = !g_bgs[i].pending && g_bgs[i].surf;
        pthread_mutex_unlock(&g_bg_lock);
        if (ready) {
            bg_upload(&g_bgs[i]);
            return;
        }
    }
}

static void *bg_worker(void *arg) {
    (void) arg;
    for (int i = 0; i < g_bg_queued; ++i) {
        pthread_mutex_lock(&g_bg_lock);
        const int stop = g_bg_stop;
        pthread_mutex_unlock(&g_bg_lock);

        SDL_Surface *surf = stop ? NULL : bg_decode(g_bgs[i].key, g_bg_target_h);

        pthread_mutex_lock(&g_bg_lock);
        g_bgs[i].surf = surf;
        g_bgs[i].pending = 0;
        pthread_cond_broadcast(&g_bg_ready);
        pthread_mutex_unlock(&g_bg_lock);
    }
    return NULL;
}

static bg_image_t *bg_lookup_or_load(const char *key) {
    if (!key || !*key) return NULL;

    for (int i = 0; i < g_bg_count; ++i) {
        if (strcmp(g_bgs[i].key, key) != 0) continue;
        bg_image_t *slot = &g_bgs[i];
        if (!slot->tex) {
            pthread_mutex_lock(&g_bg_lock);
            while (slot->pending)
                pthread_cond_wait(&g_bg_ready, &g_bg_lock);
            pthread_mutex_unlock(&g_bg_lock);
            bg_upload(slot);
        }
        return slot->tex ? slot : NULL;
    }

    if (g_bg_count >= MAX_BG) return NULL;

    bg_image_t *slot = &g_bgs[g_bg_count++];
    snprintf(slot->key, sizeof(slot->key), "%s", key);
    slot->tex = NULL;
    slot->pending = 0;
    slot->surf = bg_decode(key, g_bg_target_h);
    bg_upload(slot);
    return slot->tex ? slot : NULL;
}

static void prewarm_backgrounds(void) {
    g_bg_target_h = (int) ceilf((float) g_screen_h * (1.0f + KB_ZOOM));

    for (int i = 0; i < g_block_count; ++i) {
        const char *k = g_blocks[i].bg_key;
        if (!k || !*k || g_bg_count >= MAX_BG) continue;

        int known = 0;
        for (int j = 0; j < g_bg_count; ++j) {
            if (strcmp(g_bgs[j].key, k) == 0) known = 1;
        }
        if (known) continue;

        bg_image_t *slot = &g_bgs[g_bg_count++];
        snprintf(slot->key, sizeof(slot->key), "%s", k);
        slot->tex = NULL;
        slot->surf = NULL;
        slot->pending = 1;
    }

    g_bg_queued = g_bg_count;
    g_bg_thread_on = pthread_create(&g_bg_thread, NULL, bg_worker, NULL) == 0;
    if (!g_bg_thread_on) {
        for (int i = 0; i < g_bg_queued; ++i) {
            g_bgs[i].pending = 0;
            g_bgs[i].surf = bg_decode(g_bgs[i].key, g_bg_target_h);
        }
    }
}

static float g_bg_prev_kb_frozen = 0.0f;
static float g_bg_prev_dir = 1.0f;

static void bg_set_active(const char *key) {
    if (key == g_bg_active_key) return;
    if (g_bg_active_key && key && strcmp(g_bg_active_key, key) == 0) return;

    g_bg_prev_kb_frozen = g_bg_kb_t;
    g_bg_prev_dir = g_bg_kb_dir;
    g_bg_previous = g_bg_current;

    g_bg_current = bg_lookup_or_load(key);
    g_bg_active_key = key ? key : "";
    g_bg_fade = 0.0f;

    g_bg_kb_t = 0.0f;
    g_bg_kb_dir = -g_bg_kb_dir;

    if (g_bg_kb_dir == 0.0f) g_bg_kb_dir = 1.0f;
}

static void bg_render_one(const bg_image_t *bg, const float kb_t, const float kb_dir, const Uint8 alpha) {
    if (!bg->tex) return;

    const float img_w = (float) bg->w;
    const float img_h = (float) bg->h;

    const float screen_aspect = (float) g_screen_w / (float) g_screen_h;
    const float img_aspect = img_w / img_h;

    float crop_w = img_w;
    float crop_h = img_h;

    if (img_aspect > screen_aspect) {
        crop_w = img_h * screen_aspect;
    } else {
        crop_h = img_w / screen_aspect;
    }

    SDL_Rect src;

    src.w = (int) lroundf(crop_w);
    src.h = (int) lroundf(crop_h);

    if (src.w < 1) src.w = 1;
    if (src.h < 1) src.h = 1;

    if (src.w > bg->w) src.w = bg->w;
    if (src.h > bg->h) src.h = bg->h;

    src.x = (bg->w - src.w) / 2;
    src.y = (bg->h - src.h) / 2;

    const float t = sdl_smoothstep01(kb_t);

    const float zoom = kb_dir > 0 ? 1.0f + KB_ZOOM * t : 1.0f + KB_ZOOM * (1.0f - t);

    const float dw = (float) g_screen_w * zoom;
    const float dh = (float) g_screen_h * zoom;

    const float slack_x = dw - (float) g_screen_w;
    const float slack_y = dh - (float) g_screen_h;

    const float pan_x = (t - 0.5f) * 2.0f * KB_PAN * slack_x * 0.5f;
    const float pan_y = (t - 0.5f) * 2.0f * KB_PAN * slack_y * 0.5f * 0.6f;

    SDL_FRect dst;

    dst.x = -slack_x * 0.5f + pan_x;
    dst.y = -slack_y * 0.5f + pan_y;

    dst.w = dw;
    dst.h = dh;

    SDL_SetTextureAlphaMod(bg->tex, alpha);
    SDL_RenderCopyF(g_renderer, bg->tex, &src, &dst);
}

static void render_backgrounds(const float dt) {
    SDL_SetRenderDrawColor(g_renderer, 0, 0, 0, 255);
    SDL_RenderClear(g_renderer);

    if (g_bg_fade < 1.0f) {
        g_bg_fade += dt / BG_FADE_S;
        if (g_bg_fade > 1.0f) g_bg_fade = 1.0f;
    }

    g_bg_kb_t += dt / 45.0f;
    if (g_bg_kb_t > 1.0f) g_bg_kb_t = 1.0f;

    if (g_bg_previous && g_bg_fade < 1.0f) {
        const float eased_out = sdl_smoothstep01(g_bg_fade);
        bg_render_one(g_bg_previous, g_bg_prev_kb_frozen, g_bg_prev_dir, (Uint8) ((1.0f - eased_out) * 255));
    }
    if (g_bg_current) {
        const float eased_in = sdl_smoothstep01(g_bg_fade);
        bg_render_one(g_bg_current, g_bg_kb_t, g_bg_kb_dir, (Uint8) (eased_in * 255));
    }
}

static int g_text_shadow_offset = 1;

static void recompute_text_shadow_offset(void) {
    const int v = sx(1);
    g_text_shadow_offset = v < 1 ? 1 : v;
}

static int text_shadow_offset(void) {
    return g_text_shadow_offset;
}

static SDL_Surface *render_text_surface(TTF_Font *font, const char *text, const SDL_Color col) {
    return sdl_render_text_surface(font, text, col, text_shadow_offset());
}

static SDL_Texture *render_text(TTF_Font *font, const char *text, const SDL_Color col, int *out_w, int *out_h) {
    return sdl_render_text(g_renderer, font, text, col, text_shadow_offset(), out_w, out_h);
}

static SDL_Texture *
render_text_wrapped(TTF_Font *font, const char *text, const SDL_Color col, const int wrap_w, int *out_w, int *out_h) {
    return sdl_render_text_wrapped(g_renderer, font, text, col, wrap_w, text_shadow_offset(), out_w, out_h);
}

static block_t *new_block(const block_kind_t kind, const char *bg_key) {
    if (g_block_count >= MAX_BLOCKS) {
        fprintf(stderr, "%s: too many blocks\n", mux_module);
        exit(1);
    }

    block_t *b = &g_blocks[g_block_count++];
    memset(b, 0, sizeof(*b));

    b->kind = kind;
    b->bg_key = bg_key;

    return b;
}

static int block_install_single(block_t *b, SDL_Texture *tex, const int w, const int h) {
    SDL_Texture **arr = malloc(sizeof(SDL_Texture *));
    int *aw = malloc(sizeof(int));
    int *ah = malloc(sizeof(int));

    if (!arr || !aw || !ah) {
        free(arr);
        free(aw);
        free(ah);
        return 0;
    }

    arr[0] = tex;
    aw[0] = w;
    ah[0] = h;

    b->lines = arr;
    b->line_w = aw;
    b->line_h = ah;
    b->line_count = 1;
    b->height = h;

    return 1;
}

static void block_free_lines(block_t *b) {
    for (int i = 0; i < b->line_count; ++i) {
        if (b->lines[i]) SDL_DestroyTexture(b->lines[i]);
    }

    free(b->lines);
    free(b->line_w);
    free(b->line_h);

    b->lines = NULL;
    b->line_w = NULL;
    b->line_h = NULL;
    b->line_count = 0;
    b->height = 0;
}

static char *format_quote_text(const char *quote) {
    if (!quote || !*quote) return NULL;

    const size_t len = strlen(quote) + 16;
    char *text = malloc(len);
    if (!text) return NULL;

    snprintf(text, len, "\u201C%s\u201D", quote);
    return text;
}

static void add_spacer(const int px, const char *bg_key) {
    block_t *b = new_block(blk_spacer, bg_key);
    b->spacer_h = px;
    b->height = px;
}

static void add_kofi_qr(void) {
    char path[512];
    snprintf(path, sizeof(path), "%s/kofi_qr.png", MEDIA_DIR);

    const int target_w = (int) ((float) g_screen_h * 0.42f);
    int w = 0, h = 0;
    SDL_Texture *t = load_image_scaled(path, target_w, &w, &h);
    if (!t) return;

    block_t *b = new_block(blk_qr, "kofi");
    b->image = t;
    b->img_w = w;
    b->img_h = h;
    b->height = h;
}

static void add_logo(void) {
    char path[512];
    snprintf(path, sizeof(path), "%s/logo.png", MEDIA_DIR);

    SDL_Surface *tmp = IMG_Load(path);
    if (!tmp) return;
    const int natural_w = tmp->w;
    const int natural_h = tmp->h;
    SDL_FreeSurface(tmp);

    int target_h = (int) ((float) g_screen_h * 0.30f);
    const float aspect = natural_h > 0 ? (float) natural_w / (float) natural_h : 1.0f;
    int target_w = (int) lroundf((float) target_h * aspect);

    const int page_pad = (int) ((float) g_screen_w * PAGE_PAD_FRAC);
    const int max_w = g_screen_w - 2 * page_pad;
    if (target_w > max_w) {
        target_w = max_w;
        target_h = (int) lroundf((float) target_w / aspect);
    }

    int w = 0, h = 0;
    SDL_Texture *t = load_image_scaled(path, target_w, &w, &h);
    if (!t) return;

    block_t *b = new_block(blk_qr, "intro");
    b->image = t;
    b->img_w = w;
    b->img_h = h;
    b->height = h;
}

static void add_title(TTF_Font *font, const char *text, const SDL_Color col, const char *bg_key) {
    int w = 0, h = 0;
    SDL_Texture *t = render_text(font, text, col, &w, &h);
    if (!t) return;

    const int page_pad = (int) ((float) g_screen_w * PAGE_PAD_FRAC);
    const int max_w = g_screen_w - 2 * page_pad;
    if (w > max_w) {
        SDL_DestroyTexture(t);
        t = render_text_wrapped(font, text, col, max_w, &w, &h);
        if (!t) return;
    }

    block_t *b = new_block(font == g_font_huge ? blk_title_big : blk_title_med, bg_key);
    if (!block_install_single(b, t, w, h)) {
        SDL_DestroyTexture(t);
        --g_block_count;
    }
}

static block_t *add_paragraph(const char *text, const SDL_Color col, const char *bg_key) {
    const int page_pad = (int) ((float) g_screen_w * PAGE_PAD_FRAC);
    const int wrap = g_screen_w - 2 * page_pad;
    int w = 0, h = 0;
    SDL_Texture *t = render_text_wrapped(g_font_med, text, col, wrap, &w, &h);
    if (!t) return NULL;

    block_t *b = new_block(blk_paragraph, bg_key);
    if (!block_install_single(b, t, w, h)) {
        SDL_DestroyTexture(t);
        --g_block_count;
        return NULL;
    }

    return b;
}

#define ADD_NAMES(arr, col, key, top_cols)                                                                             \
    add_names_impl((arr), (int) (sizeof(arr) / sizeof((arr)[0])), (col), (key), (top_cols))

static void add_names_impl(const char **names, const int n, const SDL_Color col, const char *bg_key, const int t_cols) {
    int *widths = NULL;
    int *tier = NULL;
    SDL_Surface *full = NULL;

    if (n < 1) return;

    widths = malloc(sizeof(*widths) * (size_t) n);
    tier = malloc(sizeof(*tier) * (size_t) n);
    if (!widths || !tier) goto cleanup;

    int total_name_w = 0;
    for (int i = 0; i < n; ++i) {
        int tw = 0, th = 0;
        TTF_SizeUTF8(g_font_sml, names[i], &tw, &th);
        widths[i] = tw;
        total_name_w += tw;
    }
    const int avg_name_w = total_name_w / n;

    const int page_pad = (int) ((float) g_screen_w * PAGE_PAD_FRAC);
    const int avail = g_screen_w - 2 * page_pad;
    if (avail < 1) goto cleanup;

    const int cell_inset = sx(10);
    int line_h = TTF_FontHeight(g_font_sml) + sx(6) + text_shadow_offset();
    if (line_h < 1) line_h = 1;

    int top_cols;
    if (t_cols > 0) {
        top_cols = t_cols;
    } else {
        top_cols = avail / (avg_name_w + cell_inset);
        if (top_cols > MAX_COLUMNS) top_cols = MAX_COLUMNS;
    }
    if (top_cols < MIN_COLUMNS) top_cols = MIN_COLUMNS;

    for (int i = 0; i < n; ++i)
        tier[i] = 1;

    for (int i = 0; i < n; ++i) {
        for (int c = top_cols; c >= 1; --c) {
            const int budget = avail / c - cell_inset;
            if (budget > 0 && widths[i] <= budget) {
                tier[i] = c;
                break;
            }
        }
    }

    int total_rows = 0;
    for (int c = top_cols; c >= 1; --c) {
        int count = 0;
        for (int i = 0; i < n; ++i)
            if (tier[i] == c) count++;

        total_rows += (count + c - 1) / c;
    }

    if (total_rows == 0) goto cleanup;

    const int total_h = total_rows * line_h;

    full = SDL_CreateRGBSurfaceWithFormat(0, avail, total_h, 32, SDL_PIXELFORMAT_RGBA32);
    if (!full) goto cleanup;

    SDL_FillRect(full, NULL, SDL_MapRGBA(full->format, 0, 0, 0, 0));

    int cursor_y = 0;

    for (int c = top_cols; c >= 1; --c) {
        const int cell_w = avail / c;
        int placed = 0;

        for (int i = 0; i < n; ++i) {
            if (tier[i] != c) continue;

            if (placed % c == 0) {
                int remaining = 0;
                for (int j = i; j < n; ++j)
                    if (tier[j] == c) remaining++;

                const int cells_in_row = remaining < c ? remaining : c;
                const int row_x_offset = (avail - cells_in_row * cell_w) / 2;

                for (int r = 0, k = i; r < cells_in_row && k < n; ++k) {
                    if (tier[k] != c) continue;

                    SDL_Surface *ns = render_text_surface(g_font_sml, names[k], col);
                    if (ns) {
                        SDL_Rect dst;
                        dst.y = cursor_y + (line_h - ns->h) / 2;
                        dst.h = ns->h;

                        if (ns->w <= cell_w) {
                            dst.x = row_x_offset + r * cell_w + (cell_w - ns->w) / 2;
                            dst.w = ns->w;

                            SDL_SetSurfaceBlendMode(ns, SDL_BLENDMODE_BLEND);
                            SDL_BlitSurface(ns, NULL, full, &dst);
                        } else {
                            const float shrink = (float) avail / (float) ns->w;
                            const int th = (int) lroundf((float) ns->h * shrink);

                            dst.x = 0;
                            dst.y = cursor_y + (line_h - th) / 2;
                            dst.w = avail;
                            dst.h = th;

                            SDL_SetSurfaceBlendMode(ns, SDL_BLENDMODE_BLEND);
                            SDL_BlitScaled(ns, NULL, full, &dst);
                        }

                        SDL_FreeSurface(ns);
                    }

                    r++;
                }

                cursor_y += line_h;
            }

            placed++;
        }
    }

    SDL_Texture *tex = SDL_CreateTextureFromSurface(g_renderer, full);
    if (!tex) goto cleanup;

    block_t *b = new_block(blk_names, bg_key);
    if (!block_install_single(b, tex, avail, total_h)) {
        SDL_DestroyTexture(tex);
        --g_block_count;
    }

cleanup:
    if (full) SDL_FreeSurface(full);
    free(widths);
    free(tier);
}

static void relayout_reel(void) {
    int y = 0;

    for (int i = 0; i < g_block_count; ++i) {
        g_blocks[i].y_top = y;
        y += g_blocks[i].height;
    }

    g_reel_height = y;
}

static int replace_quote_block(block_t *b, const char *quote) {
    if (!quote || !*quote) return 0;

    char *text = format_quote_text(quote);
    if (!text) return 0;

    const SDL_Color c_title = {COL_TITLE_R, COL_TITLE_G, COL_TITLE_B, 255};

    const int page_pad = (int) ((float) g_screen_w * PAGE_PAD_FRAC);
    const int wrap = g_screen_w - 2 * page_pad;
    int w = 0, h = 0;

    SDL_Texture *t = render_text_wrapped(g_font_med, text, c_title, wrap, &w, &h);
    free(text);

    if (!t) return 0;

    block_free_lines(b);

    if (!block_install_single(b, t, w, h)) {
        SDL_DestroyTexture(t);
        return 0;
    }

    return 1;
}

static void refresh_quote_block(void) {
    if (!g_quote_block) return;

    char *quote = pick_random_quote_excluding(g_quote_raw);
    if (!quote) return;

    if (replace_quote_block(g_quote_block, quote)) {
        free(g_quote_raw);
        g_quote_raw = quote;
        relayout_reel();
        return;
    }

    free(quote);
}

static void build_reel(void) {
    const SDL_Color c_title = {COL_TITLE_R, COL_TITLE_G, COL_TITLE_B, 255};
    const SDL_Color c_body = {COL_BODY_R, COL_BODY_G, COL_BODY_B, 255};
    const SDL_Color c_cmd = {COL_CMD_R, COL_CMD_G, COL_CMD_B, 255};
    const SDL_Color c_enf = {COL_ENF_R, COL_ENF_G, COL_ENF_B, 255};
    const SDL_Color c_wiz = {COL_WIZ_R, COL_WIZ_G, COL_WIZ_B, 255};
    const SDL_Color c_hero = {COL_HERO_R, COL_HERO_G, COL_HERO_B, 255};
    const SDL_Color c_knt = {COL_KNIGHT_R, COL_KNIGHT_G, COL_KNIGHT_B, 255};
    const SDL_Color c_con = {COL_CON_R, COL_CON_G, COL_CON_B, 255};

    const int big_gap = sx(70);
    const int sec_gap = sx(44);
    const int sml_gap = sx(18);

    const int wrap_head = sx(50);
    const int wrap_tail = sx(60);

    add_spacer(wrap_head, "intro");

    add_logo();
    add_spacer(sec_gap, "intro");
    add_title(g_font_huge, LANG_THANKS, c_title, "intro");
    add_spacer(sml_gap, "intro");
    add_paragraph(LANG_MESSAGE, c_body, "intro");
    add_spacer(big_gap, "intro");

    add_title(g_font_big, "Commanders", c_cmd, "commanders");
    add_spacer(sml_gap, "commanders");
    ADD_NAMES(commanders, c_cmd, "commanders", 3);
    add_spacer(sec_gap, "commanders");

    add_title(g_font_big, "Enforcers", c_enf, "commanders");
    add_spacer(sml_gap, "commanders");
    ADD_NAMES(enforcers, c_enf, "commanders", 3);
    add_spacer(big_gap, "commanders");

    add_title(g_font_big, "Wizards", c_wiz, "wizards");
    add_spacer(sml_gap, "wizards");
    ADD_NAMES(wizards, c_wiz, "wizards", 3);
    add_spacer(big_gap, "wizards");

    add_title(g_font_big, "Heroes", c_hero, "heroes");
    add_spacer(sml_gap, "heroes");
    ADD_NAMES(heroes, c_hero, "heroes", 3);
    add_spacer(big_gap, "heroes");

    add_title(g_font_big, "Knights", c_knt, "knights");
    add_spacer(sml_gap, "knights");
    ADD_NAMES(knights, c_knt, "knights", 3);
    add_spacer(big_gap, "knights");

    char ctitle[128];
    char ver[64] = "MustardOS";
    snprintf(ver, sizeof(ver), "%.63s", config.system.version);

    for (char *p = ver; *p; ++p)
        if (*p == '_') *p = ' ';
    snprintf(ctitle, sizeof(ctitle), "%s Contributors", ver);

    add_title(g_font_big, ctitle, c_con, "contributors");
    add_spacer(sml_gap, "contributors");
    ADD_NAMES(contributors, c_con, "contributors", 3);
    add_spacer(big_gap, "contributors");

    add_title(g_font_big, LANG_SPECIAL, c_con, "special");
    add_spacer(sml_gap, "special");
    add_paragraph(LANG_EVERYONE, c_con, "special");
    add_spacer(sec_gap, "special");

    add_title(g_font_big, LANG_SHOUTS, c_con, "special");
    add_spacer(sml_gap, "special");
    add_paragraph(LANG_AWESOME, c_con, "special");
    add_spacer(sec_gap, "special");

    add_title(g_font_big, LANG_SUPPORT, c_con, "special");
    add_spacer(sml_gap, "special");
    add_paragraph(LANG_BONGLE, c_con, "special");
    add_spacer(big_gap, "special");

    add_title(g_font_huge, LANG_THANKS, c_title, "kofi");
    add_spacer(sml_gap, "kofi");
    add_paragraph(LANG_DONATE, c_body, "kofi");
    add_spacer(sec_gap, "kofi");
    add_paragraph(LANG_QRCODE, c_body, "kofi");
    add_spacer(sml_gap + sx(QR_EXTRA_PAD_TOP_PX), "kofi");
    add_kofi_qr();
    add_spacer(big_gap + sx(QR_EXTRA_PAD_BOT_PX), "kofi");

    add_title(g_font_big, SONG_TITLE, c_title, "music");
    add_spacer(sml_gap, "music");

    char buf[256];
    snprintf(buf, sizeof(buf), "Track \u2014 %s", SONG_TRACK);
    add_paragraph(buf, c_body, "music");

    snprintf(buf, sizeof(buf), "Artist \u2014 %s", SONG_ARTIST);
    add_paragraph(buf, c_body, "music");

    add_spacer(sec_gap, "music");

    const char *signoff = config.boot.factory_reset ? SONG_REBOOT : SONG_BLESSED;
    add_title(g_font_big, signoff, c_title, "music");

    char *quote = pick_random_quote();
    if (quote) {
        add_spacer(big_gap, "music");

        char *qbuf = format_quote_text(quote);
        if (qbuf) {
            g_quote_block = add_paragraph(qbuf, c_title, "music");
            free(qbuf);
        }

        if (g_quote_block) {
            free(g_quote_raw);
            g_quote_raw = quote;
        } else {
            free(quote);
        }
    }

    add_spacer(wrap_tail, "music");
    relayout_reel();
}

/* ========================================================================= */
/* PERSPECTIVE-AWARE TEXTURE RENDERING                                       */
/* ========================================================================= */

static void render_texture_perspective(
    SDL_Texture *tex, const int tex_w, const int tex_h, const float world_y_top, const float scroll_top,
    const int preserve_square
) {
    if (!tex || tex_w <= 0 || tex_h <= 0) return;

    if (preserve_square) {
        /* Render un-skewed 1:1 square centered at perspective projection point */
        const float wy_mid = world_y_top + (float) tex_h * 0.5f;
        const float sy_mid = world_to_screen_y(wy_mid - scroll_top);

        const float s = get_perspective_scale(sy_mid);
        const float dw = (float) tex_w * s;
        const float dh = (float) tex_h * s;

        SDL_FRect dst;
        dst.x = ((float) g_screen_w - dw) * 0.5f;
        dst.y = sy_mid - dh * 0.5f;
        dst.w = dw;
        dst.h = dh;

        /* Cull if completely off-screen */
        if (dst.y + dst.h < 0.0f || dst.y > (float) g_screen_h) return;

        /* Calculate alpha based on visible edges entering/exiting the screen */
        const float H = (float) g_screen_h;
        const float top_fade = H * PERSPECTIVE_FADE_TOP_FRAC;
        const float bot_fade = H * PERSPECTIVE_FADE_BOT_FRAC;

        float a = 1.0f;
        if (dst.y + dst.h < top_fade) {
            a = (top_fade > 0.0001f) ? ((dst.y + dst.h) / top_fade) : 0.0f;
        } else if (dst.y > H - bot_fade) {
            a = (bot_fade > 0.0001f) ? ((H - dst.y) / bot_fade) : 0.0f;
        }

        if (a < 0.0f) a = 0.0f;
        if (a > 1.0f) a = 1.0f;

        SDL_SetTextureAlphaMod(tex, (Uint8) lroundf(a * 255.0f));
        SDL_RenderCopyF(g_renderer, tex, NULL, &dst);
        return;
    }

    /* Strip slice perspective rasterization */
    const int slice_step = PERSPECTIVE_SLICE_H > 0 ? PERSPECTIVE_SLICE_H : 2;

    for (int v = 0; v < tex_h; v += slice_step) {
        int v_next = v + slice_step;
        if (v_next > tex_h) v_next = tex_h;

        const float strip_wy0 = world_y_top + (float) v;
        const float strip_wy1 = world_y_top + (float) v_next;

        const float sy0 = world_to_screen_y(strip_wy0 - scroll_top);
        const float sy1 = world_to_screen_y(strip_wy1 - scroll_top);

        if (sy1 < -1.0f || sy0 > (float) g_screen_h + 1.0f) continue;

        const float mid_y = (sy0 + sy1) * 0.5f;
        const float scale = get_perspective_scale(mid_y);
        const float sw = (float) tex_w * scale;
        const float sh = (sy1 - sy0) + 0.35f; // Subpixel seam bridge

        SDL_Rect src;
        src.x = 0;
        src.y = v;
        src.w = tex_w;
        src.h = v_next - v;

        SDL_FRect dst;
        dst.x = ((float) g_screen_w - sw) * 0.5f;
        dst.y = sy0;
        dst.w = sw;
        dst.h = sh;

        const float a = get_perspective_alpha(mid_y);
        SDL_SetTextureAlphaMod(tex, (Uint8) lroundf(a * 255.0f));
        SDL_RenderCopyF(g_renderer, tex, &src, &dst);
    }
}

static void render_block_perspective(const block_t *b, const float world_y_top, const float scroll_top) {
    switch (b->kind) {
        case blk_qr: {
            if (b->image) {
                const int keep_sq = (QR_KEEP_SQUARE && (b->bg_key && strcmp(b->bg_key, "kofi") == 0));
                render_texture_perspective(b->image, b->img_w, b->img_h, world_y_top, scroll_top, keep_sq);
            }
            break;
        }
        case blk_spacer:
            break;
        default: {
            float y = world_y_top;
            for (int i = 0; i < b->line_count; ++i) {
                if (b->lines[i]) {
                    render_texture_perspective(b->lines[i], b->line_w[i], b->line_h[i], y, scroll_top, 0);
                }
                y += (float) b->line_h[i];
            }
            break;
        }
    }
}

static void render_reel_pass(const float top, const float bottom, const int reel_offset, const char **want_bg) {
    const float centre_world = top + screen_to_world_y((float) g_screen_h * 0.5f);

    for (int i = 0; i < g_block_count; ++i) {
        const block_t *b = &g_blocks[i];
        const float by = (float) (b->y_top + reel_offset);
        const float bh = (float) b->height;
        if (by + bh < top) continue;
        if (by > bottom) break;

        render_block_perspective(b, by, top);

        if (!*want_bg && by <= centre_world && by + bh >= centre_world) *want_bg = b->bg_key;
    }
}

static void render_reel(void) {
    const float top = g_scroll_y;
    const float bottom = top + screen_to_world_y((float) g_screen_h);

    const char *want_bg = NULL;

    render_reel_pass(top, bottom, 0, &want_bg);

    if (!config.boot.factory_reset) {
        render_reel_pass(top, bottom, g_reel_height, &want_bg);
        if (g_first_pass_done) render_reel_pass(top, bottom, -g_reel_height, &want_bg);
    }

    if (!want_bg) {
        for (int i = 0; i < g_block_count; ++i) {
            const block_t *b = &g_blocks[i];
            if ((float) (b->y_top + b->height) >= top) {
                want_bg = b->bg_key;
                break;
            }
        }
    }

    if (want_bg) bg_set_active(want_bg);
}

static int g_audio_open = 0;

static void try_start_music(void) {
    if (!g_audio_open) return;
    static const char *exts[] = {"ogg", "mp3", "wav", NULL};
    for (int i = 0; exts[i]; ++i) {
        char path[512];
        snprintf(path, sizeof(path), "%s/music.%s", MEDIA_DIR, exts[i]);
        g_music = Mix_LoadMUS(path);
        if (g_music) break;
    }
    if (g_music) {
        Mix_VolumeMusic(MIX_MAX_VOLUME * 3 / 4);
        Mix_FadeInMusic(g_music, -1, (int) (MUSIC_FADE_IN_S * 1000));
    }
}

static void finish_credits(void) {
    if (!config.boot.factory_reset) {
        write_text_to_file(MUOS_PDI_LOAD, "w", CHAR, "credit");
        write_text_to_file(MUOS_ACT_LOAD, "w", CHAR, "info");
    }

    g_running = 0;
}

static void quit_credits(void) {
    if (g_quit_requested) return;

    g_quit_requested = 1;
    g_quit_fade = 0.0f;

    if (config.boot.factory_reset) write_text_to_file(FACTORY_COMPLETE_FILE, "w", CHAR, "1");

    if (g_music && Mix_PlayingMusic()) Mix_FadeOutMusic((int) (QUIT_FADE_S * 1000.0f));
}

static void render_quit_fade(const float dt) {
    if (!g_quit_requested) return;

    g_quit_fade += dt / QUIT_FADE_S;
    if (g_quit_fade > 1.0f) g_quit_fade = 1.0f;

    const float eased = sdl_smoothstep01(g_quit_fade);
    const Uint8 alpha = (Uint8) lroundf(eased * 255.0f);

    SDL_SetRenderDrawBlendMode(g_renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(g_renderer, 0, 0, 0, alpha);

    const SDL_Rect full = {0, 0, g_screen_w, g_screen_h};
    SDL_RenderFillRect(g_renderer, &full);

    if (g_quit_fade >= 1.0f) finish_credits();
}

static void handle_event(const SDL_Event *ev) {
    if (ev->type == SDL_QUIT) {
        if (config.boot.factory_reset && !g_first_pass_done) return;
        quit_credits();
        return;
    }

    if (ev->type == SDL_KEYDOWN || ev->type == SDL_JOYBUTTONDOWN || ev->type == SDL_CONTROLLERBUTTONDOWN) {
        if (config.boot.factory_reset) return;
        g_skip_requested = 1;
    }
}

static void init_sdl(void) {
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER) < 0)
        sdl_text_die("SDL_Init");
    if (TTF_Init() < 0) sdl_text_die("TTF_Init");

    const int img_flags = IMG_INIT_PNG | IMG_INIT_JPG;
    if ((IMG_Init(img_flags) & img_flags) != img_flags) LOG_WARN(mux_module, "IMG_Init partial: %s", IMG_GetError());

    if (Mix_OpenAudio(44100, MIX_DEFAULT_FORMAT, 2, 1024) < 0) {
        LOG_WARN(mux_module, "Mix_OpenAudio failed: %s", Mix_GetError());
        g_audio_open = 0;
    } else {
        g_audio_open = 1;
    }

    g_window = SDL_CreateWindow(
        mux_module, SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, 0, 0,
        SDL_WINDOW_FULLSCREEN_DESKTOP | SDL_WINDOW_BORDERLESS
    );

    if (!g_window) sdl_text_die("SDL_CreateWindow");

    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");

    g_renderer = SDL_CreateRenderer(g_window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!g_renderer) g_renderer = SDL_CreateRenderer(g_window, -1, SDL_RENDERER_SOFTWARE);
    if (!g_renderer) sdl_text_die("SDL_CreateRenderer");

    SDL_GetRendererOutputSize(g_renderer, &g_screen_w, &g_screen_h);
    g_scale = (float) g_screen_h / (float) REF_H;

    recompute_text_shadow_offset();

    SDL_SetRenderDrawBlendMode(g_renderer, SDL_BLENDMODE_BLEND);
    SDL_ShowCursor(SDL_DISABLE);

    const int n = SDL_NumJoysticks();
    for (int i = 0; i < n; ++i)
        SDL_JoystickOpen(i);
}

static void load_fonts(void) {
    const int s_huge = sx(44);
    const int s_big = sx(32);
    const int s_med = sx(24);
    const int s_sml = sx(22);

    g_font_huge = TTF_OpenFont(FONT_FILE, s_huge);
    g_font_big = TTF_OpenFont(FONT_FILE, s_big);
    g_font_med = TTF_OpenFont(FONT_FILE, s_med);
    g_font_sml = TTF_OpenFont(FONT_FILE, s_sml);

    if (!g_font_huge || !g_font_big || !g_font_med || !g_font_sml) sdl_text_die("TTF_OpenFont");
}

static void main_loop(void) {
    Uint64 prev = SDL_GetPerformanceCounter();
    const double freq = (double) SDL_GetPerformanceFrequency();

    g_scroll_y = -screen_to_world_y((float) g_screen_h);

    float intro_hold = INTRO_HOLD_S;

    while (1) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev))
            handle_event(&ev);

        if (!g_running) break;

        bg_upload_next();

        const Uint64 now = SDL_GetPerformanceCounter();
        float dt = (float) ((double) (now - prev) / freq);
        prev = now;
        if (dt > 0.1f) dt = 0.1f;

        const float scroll_speed = SCROLL_PX_PER_S * g_scale * PERSPECTIVE_SPEED_MULT;

        if (!g_quit_requested) {
            if (intro_hold > 0.0f) {
                intro_hold -= dt;
            } else if (config.boot.factory_reset) {
                g_scroll_y += scroll_speed * dt;

                const float end_y = (float) g_reel_height;
                const float fade_trigger_y = end_y - scroll_speed * OUTRO_HOLD_S;

                if (!g_factory_music_fading && g_scroll_y >= fade_trigger_y) {
                    g_factory_music_fading = 1;
                    if (g_music && Mix_PlayingMusic()) Mix_FadeOutMusic((int) (OUTRO_HOLD_S * 1000.0f));
                }

                if (g_scroll_y >= end_y) {
                    g_scroll_y = end_y;
                    g_first_pass_done = 1;
                    quit_credits();
                }
            } else {
                g_scroll_y += scroll_speed * dt;
                if (g_scroll_y >= (float) g_reel_height) {
                    const float previous_reel_height = (float) g_reel_height;

                    g_scroll_y -= previous_reel_height;
                    g_first_pass_done = 1;

                    refresh_quote_block();
                }
            }

            if (g_skip_requested && !config.boot.factory_reset) quit_credits();
        }

        render_backgrounds(dt);
        render_reel();
        render_quit_fade(dt);
        SDL_RenderPresent(g_renderer);
    }
}

static void cleanup(void) {
    for (int i = 0; i < g_block_count; ++i) {
        const block_t *b = &g_blocks[i];
        if (b->image) SDL_DestroyTexture(b->image);
        for (int j = 0; j < b->line_count; ++j) {
            if (b->lines[j]) SDL_DestroyTexture(b->lines[j]);
        }
        free(b->lines);
        free(b->line_w);
        free(b->line_h);
    }

    g_block_count = 0;

    if (g_bg_thread_on) {
        pthread_mutex_lock(&g_bg_lock);
        g_bg_stop = 1;
        pthread_mutex_unlock(&g_bg_lock);
        pthread_join(g_bg_thread, NULL);
        g_bg_thread_on = 0;
    }

    for (int i = 0; i < g_bg_count; ++i) {
        if (g_bgs[i].tex) SDL_DestroyTexture(g_bgs[i].tex);
        if (g_bgs[i].surf) SDL_FreeSurface(g_bgs[i].surf);
    }

    g_bg_count = 0;

    if (g_font_huge) TTF_CloseFont(g_font_huge);
    if (g_font_big) TTF_CloseFont(g_font_big);
    if (g_font_med) TTF_CloseFont(g_font_med);
    if (g_font_sml) TTF_CloseFont(g_font_sml);

    if (g_music) {
        Mix_HaltMusic();
        Mix_FreeMusic(g_music);
    }

    if (g_audio_open) Mix_CloseAudio();

    if (g_renderer) SDL_DestroyRenderer(g_renderer);
    if (g_window) SDL_DestroyWindow(g_window);

    free(g_quote_raw);
    g_quote_raw = NULL;
    g_quote_block = NULL;

    IMG_Quit();
    TTF_Quit();
    Mix_Quit();
    SDL_Quit();
}

int main(void) {
    init_module("mucredits");
    load_device(&device);
    load_config(&config);

    init_sdl();

    SDL_SetRenderDrawColor(g_renderer, 0, 0, 0, 255);
    SDL_RenderClear(g_renderer);
    SDL_RenderPresent(g_renderer);

    load_fonts();
    build_reel();
    prewarm_backgrounds();
    try_start_music();

    main_loop();

    cleanup();
    return 0;
}
