#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <common/compat/sdl.h>
#include <common/compat/sdl_image.h>
#include <common/compat/sdl_ttf.h>
#include <common/platform/mixer.h>
#include "muxshare.h"
#include <common/base/message.h>
#include <common/display/text.h>

#define SHARE_DIR             "/opt/muos/share/"
#define MEDIA_DIR             SHARE_DIR "media/credits"
#define FONT_FILE             SHARE_DIR "font/mucredits.ttf"
#define FACTORY_COMPLETE_FILE "/tmp/mustardos/mucredits.complete"

#define REF_W 640
#define REF_H 480

#define NAME_COLUMNS  3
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

static const SDL_Color col_title = {247, 227, 24, 255};
static const SDL_Color col_body = {221, 162, 0, 255};
static const SDL_Color col_commander = {255, 0, 0, 255};
static const SDL_Color col_enforcer = {255, 69, 0, 255};
static const SDL_Color col_wizard = {237, 105, 0, 255};
static const SDL_Color col_hero = {255, 221, 34, 255};
static const SDL_Color col_knight = {237, 105, 0, 255};
static const SDL_Color col_contributor = {135, 201, 124, 255};

// clang-format off
static const char *const commanders[] = {
    "antikk", "bitter_bizarro", "corey", "xonglebongle"
};

static const char *const enforcers[] = {
    "acmeplus", "bgelmini", "delibirb77", "duncanyoyo1", "ilfordhp5"
};

static const char *const wizards[] = {
    "aeverdyn", "ajmandourah", "arkun_", "bcat24", ".cebion", "ee1000", "habbening", "imcokeman", "irilivibi",
    "johnnyonflame", "joyrider3774", "kitfox618", "kloptops", "mikhailzrick", "retrogfx_", "shauninman",
    "shengy.", "siliconexarch", "skorpy", "snowram", "spycat88", "stanley_00", "sundownersport",
    "thegammasqueeze", ".tokyovigilante", "trngaje", "vagueparade", "xanxic", "xquader"
};

static const char *const heroes[] = {
    "amildinconvenience.", "amos_06286", "asiaclonk", "bazkart", "brohsnbluffs", "btreecat",
    "chiefwally_73445", ".dririan", "eddie51a15", "foamygames", "fragilesilver133", "hybrid_sith",
    "intelliaim", "ivar2028", "jimmycrackedcorn_4711", "jmtn070", "julas8799", "kaeltis", "kentonftw",
    "kernelkritic", "lmarcomiranda", "losermatic", "luckyphil", "matrioshkabrain", "meanagar", "meowman_",
    "milkworlds", "misfitsorbet", "mrwhistles", "msx6011", ".natsgames", "ownedmumbles", "paletochen",
    "pastapizzamancer", "pr0j3kt2501", "qpla", "rabite890", "regicyde93", "robbiet480", "romus85",
    "rosemelody254", "roundpi", "scy0n", "snesfan1", "spivvmeister", "superzu", "suribii", "techyysean",
    "timecarp", "turner74.", "verctexius", "warlordwossman", "x_tremis", "xakontrack", "xraygoggles",
    ".zerohalo"
};

static const char *const knights[] = {
    "admiralthrawn_1", "allepac", "arkholt", "azlekayn", "billynaing", "clempurp9868", "crusader4hope3222",
    "digdugnate", "drisc", "galloc", "hai6266", "jdanteq_18123", "kevdoy", "kiko_lake", "nuke_67641",
    "rbndr_", "retrogamecorps", "sanelessone", "skyarcher", "smittywerbenjaegermanjensen9250", "stin87",
    "surge_84306", "thewalruzz", "_wizdude", "zauberpony"
};

static const char *const contributors[] = {
    "0xada.3", "adzpm", "antikk", "bitter_bizarro", "ctanas", "imcokeman", "saitamasahil", "websanya",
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
    "A heartfelt thanks to the testers, artificers, druids, porters, "                                                 \
    "theme creators and translators who have helped shape MustardOS. Your "                                            \
    "dedication, creativity and care have enriched this project in so "                                                \
    "many ways.\n\n"                                                                                                   \
    "To Egg, thank you for the warm and positive energy you bring to our "                                             \
    "community, for greeting new people and for always sharing good vibes.\n\n"                                        \
    "To Mrs. Bongle, thank you for the support, guidance and patience that "                                           \
    "helped make this adventure possible.\n\n"                                                                         \
    "I am truly grateful to every one of you."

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

typedef struct {
    const char *bg_key;
    SDL_Texture *tex;
    int w, h;
    int y_top;
    int upright;
} block_t;

#define MAX_BLOCKS 64
#define MAX_SLICES 256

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

static mux_music *g_music = NULL;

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

static char *pick_random_quote(const char *exclude) {
    message_set set;
    if (!message_load(MESSAGE_FILE, &set)) return NULL;

    const int pick = (int) (SDL_GetPerformanceCounter() % (Uint64) set.count);
    char *result = strdup(set.lines[message_index(&set, pick, exclude)]);
    message_free(&set);

    return result;
}

static SDL_Surface *bg_decode(const char *key, const int target_h) {
    static const char *exts[] = {"png", "jpg", "jpeg", NULL};
    for (int i = 0; exts[i]; ++i) {
        char path[512];
        snprintf(path, sizeof(path), "%s/%s.%s", MEDIA_DIR, key, exts[i]);
        SDL_Surface *surf = IMG_Load(path);
        if (!surf) continue;
        if (target_h <= 0 || surf->h <= target_h) return surf;

        SDL_Surface *rgba = SDL_ConvertSurface(surf, SDL_PIXELFORMAT_RGBA32);
        const int target_w = (int) lroundf((float) surf->w * (float) target_h / (float) surf->h);
        SDL_Surface *scaled = rgba ? SDL_CreateSurface(target_w, target_h, SDL_PIXELFORMAT_RGBA32) : NULL;
        if (scaled && SDL_StretchSurface(rgba, NULL, scaled, NULL, SDL_SCALEMODE_LINEAR)) {
            SDL_DestroySurface(rgba);
            SDL_DestroySurface(surf);
            return scaled;
        }
        if (scaled) SDL_DestroySurface(scaled);
        if (rgba) SDL_DestroySurface(rgba);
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
        SDL_SetTextureScaleMode(slot->tex, SDL_SCALEMODE_LINEAR);
        SDL_SetTextureBlendMode(slot->tex, SDL_BLENDMODE_BLEND);
    }
    SDL_DestroySurface(surf);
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
    SDL_RenderTexture(g_renderer, bg->tex, MU_FRECT(&src), &dst);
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

static int shadow_offset(void) {
    const int v = sx(1);
    return v < 1 ? 1 : v;
}

static int page_width(void) {
    return g_screen_w - 2 * (int) ((float) g_screen_w * PAGE_PAD_FRAC);
}

static block_t *add_block(SDL_Texture *tex, const int w, const int h, const char *bg_key) {
    if (g_block_count >= MAX_BLOCKS) {
        fprintf(stderr, "%s: too many blocks\n", mux_module);
        exit(1);
    }

    block_t *b = &g_blocks[g_block_count++];
    *b = (block_t) {.bg_key = bg_key, .tex = tex, .w = w, .h = h};

    return b;
}

static void add_spacer(const int px, const char *bg_key) {
    add_block(NULL, 0, px, bg_key);
}

static block_t *add_image(const char *name, const int box_w, const int box_h, const char *bg_key) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s.png", MEDIA_DIR, name);

    SDL_Surface *surf = IMG_Load(path);
    if (!surf) return NULL;

    const float fit = fminf((float) box_w / (float) surf->w, (float) box_h / (float) surf->h);
    const int w = (int) lroundf((float) surf->w * fit);
    const int h = (int) lroundf((float) surf->h * fit);

    SDL_Texture *tex = SDL_CreateTextureFromSurface(g_renderer, surf);
    SDL_DestroySurface(surf);

    return tex ? add_block(tex, w, h, bg_key) : NULL;
}

static void add_text(TTF_Font *font, const char *text, const SDL_Color col, const char *bg_key) {
    int w = 0, h = 0;
    SDL_Texture *tex = sdl_render_text_wrapped(g_renderer, font, text, col, page_width(), shadow_offset(), &w, &h);
    if (tex) add_block(tex, w, h, bg_key);
}

static int last_row(SDL_Surface *const *cells, const int left, const int width, int *columns) {
    *columns = NAME_COLUMNS;
    while (*columns > 1 && cells[left - 1]->w > width / *columns - sx(10))
        --*columns;

    if (*columns > 2 && left == *columns + 1) return *columns - 1;

    return left < *columns ? left : *columns;
}

static void add_names(const char *const *names, const int count, const SDL_Color col, const char *bg_key) {
    SDL_Surface **cells = calloc((size_t) count, sizeof(*cells));
    if (!cells) return;

    int total = 0;
    for (int i = 0; i < count; ++i) {
        SDL_Surface *cell = sdl_render_text_surface(g_font_sml, names[i], col, shadow_offset());
        if (!cell) continue;

        int at = total++;
        for (; at > 0 && cells[at - 1]->w > cell->w; --at)
            cells[at] = cells[at - 1];
        cells[at] = cell;
    }

    const int width = page_width();
    const int line_h = TTF_GetFontHeight(g_font_sml) + sx(6) + shadow_offset();

    int rows = 0;
    int columns = 0;
    for (int left = total; left > 0; left -= last_row(cells, left, width, &columns))
        rows++;

    SDL_Surface *grid = SDL_CreateSurface(width, rows * line_h, SDL_PIXELFORMAT_RGBA32);

    for (int left = total, y = (rows - 1) * line_h; grid && left > 0; y -= line_h) {
        const int used = last_row(cells, left, width, &columns);
        const int cell_w = width / columns;
        const int start = (width - used * cell_w) / 2;

        left -= used;

        for (int i = 0; i < used; ++i) {
            SDL_Surface *cell = cells[left + i];
            const int w = cell->w < cell_w ? cell->w : cell_w;
            const int h = cell->h * w / cell->w;
            SDL_Rect dst = {start + i * cell_w + (cell_w - w) / 2, y + (line_h - h) / 2, w, h};

            SDL_BlitSurfaceScaled(cell, NULL, grid, &dst, SDL_SCALEMODE_NEAREST);
        }
    }

    SDL_Texture *tex = grid ? SDL_CreateTextureFromSurface(g_renderer, grid) : NULL;
    if (tex) add_block(tex, grid->w, grid->h, bg_key);

    SDL_DestroySurface(grid);
    for (int i = 0; i < total; ++i)
        SDL_DestroySurface(cells[i]);
    free(cells);
}

static void relayout_reel(void) {
    int y = 0;

    for (int i = 0; i < g_block_count; ++i) {
        g_blocks[i].y_top = y;
        y += g_blocks[i].h;
    }

    g_reel_height = y;
}

static void refresh_quote(void) {
    char *quote = pick_random_quote(g_quote_raw);
    if (!quote) return;

    char *text = NULL;
    if (asprintf(&text, "\u201C%s\u201D", quote) < 0) text = NULL;

    int w = 0, h = 0;
    SDL_Texture *tex =
        sdl_render_text_wrapped(g_renderer, g_font_med, text, col_title, page_width(), shadow_offset(), &w, &h);
    free(text);

    if (!tex) {
        free(quote);
        return;
    }

    if (g_quote_block->tex) SDL_DestroyTexture(g_quote_block->tex);
    g_quote_block->tex = tex;
    g_quote_block->w = w;
    g_quote_block->h = h;

    free(g_quote_raw);
    g_quote_raw = quote;
}

static void add_section(const char *title, const SDL_Color col, const char *bg_key) {
    add_text(g_font_big, title, col, bg_key);
    add_spacer(sx(18), bg_key);
}

#define ADD_NAMES(title, names, col, bg_key, gap)                                                                      \
    do {                                                                                                               \
        add_section((title), (col), (bg_key));                                                                         \
        add_names((names), (int) A_SIZE(names), (col), (bg_key));                                                      \
        add_spacer((gap), (bg_key));                                                                                   \
    } while (0)

static void build_reel(void) {
    const int big_gap = sx(70);
    const int sec_gap = sx(44);
    const int sml_gap = sx(18);

    add_spacer(sx(50), "intro");
    add_image("logo", page_width(), (int) ((float) g_screen_h * 0.30f), "intro");
    add_spacer(sec_gap, "intro");
    add_text(g_font_huge, LANG_THANKS, col_title, "intro");
    add_spacer(sml_gap, "intro");
    add_text(g_font_med, LANG_MESSAGE, col_body, "intro");
    add_spacer(big_gap, "intro");

    ADD_NAMES("Commanders", commanders, col_commander, "commanders", sec_gap);
    ADD_NAMES("Enforcers", enforcers, col_enforcer, "commanders", big_gap);
    ADD_NAMES("Wizards", wizards, col_wizard, "wizards", big_gap);
    ADD_NAMES("Heroes", heroes, col_hero, "heroes", big_gap);
    ADD_NAMES("Knights", knights, col_knight, "knights", big_gap);

    char title[128];
    snprintf(title, sizeof(title), "%.63s Contributors", config.system.version);
    for (char *p = title; *p; ++p)
        if (*p == '_') *p = ' ';

    ADD_NAMES(title, contributors, col_contributor, "contributors", big_gap);

    add_section(LANG_SPECIAL, col_contributor, "special");
    add_text(g_font_med, LANG_EVERYONE, col_contributor, "special");
    add_spacer(big_gap, "special");

    add_text(g_font_huge, LANG_THANKS, col_title, "kofi");
    add_spacer(sml_gap, "kofi");
    add_text(g_font_med, LANG_DONATE, col_body, "kofi");
    add_spacer(sec_gap, "kofi");
    add_text(g_font_med, LANG_QRCODE, col_body, "kofi");
    add_spacer(sml_gap + sx(QR_EXTRA_PAD_TOP_PX), "kofi");

    const int qr_size = (int) ((float) g_screen_h * 0.42f);
    block_t *qr = add_image("kofi_qr", qr_size, qr_size, "kofi");
    if (qr) qr->upright = QR_KEEP_SQUARE;
    add_spacer(big_gap + sx(QR_EXTRA_PAD_BOT_PX), "kofi");

    add_section(SONG_TITLE, col_title, "music");
    add_text(g_font_med, "Track \u2014 " SONG_TRACK, col_body, "music");
    add_text(g_font_med, "Artist \u2014 " SONG_ARTIST, col_body, "music");
    add_spacer(sec_gap, "music");
    add_text(g_font_big, config.boot.factory_reset ? SONG_REBOOT : SONG_BLESSED, col_title, "music");
    add_spacer(big_gap, "music");

    g_quote_block = add_block(NULL, 0, 0, "music");
    refresh_quote();
    add_spacer(sx(60), "music");

    relayout_reel();
}

/* ========================================================================= */
/* PERSPECTIVE-AWARE TEXTURE RENDERING                                       */
/* ========================================================================= */

static void render_upright(const block_t *b, const float wy) {
    const float mid = world_to_screen_y(wy + (float) b->h * 0.5f);
    const float scale = get_perspective_scale(mid);
    const float w = (float) b->w * scale;
    const float h = (float) b->h * scale;
    const SDL_FRect dst = {((float) g_screen_w - w) * 0.5f, mid - h * 0.5f, w, h};

    const float top_fade = (float) g_screen_h * PERSPECTIVE_FADE_TOP_FRAC;
    const float bot_fade = (float) g_screen_h * PERSPECTIVE_FADE_BOT_FRAC;

    float a = fminf((dst.y + h) / fmaxf(top_fade, 1.0f), ((float) g_screen_h - dst.y) / fmaxf(bot_fade, 1.0f));
    if (a <= 0.0f) return;
    if (a > 1.0f) a = 1.0f;

    SDL_SetTextureAlphaMod(b->tex, (Uint8) lroundf(a * 255.0f));
    SDL_RenderTexture(g_renderer, b->tex, NULL, &dst);
}

static void render_projected(const block_t *b, const float wy, const float view_h) {
    static SDL_Vertex verts[(MAX_SLICES + 1) * 2];
    static int indices[MAX_SLICES * 6];

    if (!indices[1]) {
        for (int i = 0; i < MAX_SLICES; ++i) {
            const int v = i * 2;
            const int quad[6] = {v, v + 1, v + 2, v + 1, v + 3, v + 2};
            memcpy(&indices[i * 6], quad, sizeof(quad));
        }
    }

    const float centre = (float) g_screen_w * 0.5f;
    const int end = (int) fminf((float) b->h, ceilf(view_h - wy));
    int y = wy < 0.0f ? (int) -wy : 0;
    y -= y % PERSPECTIVE_SLICE_H;

    while (y < end) {
        int slices = 0;

        for (;;) {
            const float sy = world_to_screen_y(wy + (float) y);
            const float half = (float) b->w * get_perspective_scale(sy) * 0.5f;
            const float v = (float) y / (float) b->h;
            const SDL_Color tint = {255, 255, 255, (Uint8) lroundf(get_perspective_alpha(sy) * 255.0f)};

            SDL_Vertex *row = &verts[slices * 2];
            row[0].position = (SDL_FPoint) {centre - half, sy};
            row[1].position = (SDL_FPoint) {centre + half, sy};
            row[0].tex_coord = (SDL_FPoint) {0.0f, v};
            row[1].tex_coord = (SDL_FPoint) {1.0f, v};
            row[0].color = row[1].color = mu_vertex_colour(tint);

            if (y >= end || slices == MAX_SLICES) break;

            y += PERSPECTIVE_SLICE_H;
            if (y > end) y = end;
            slices++;
        }

        SDL_RenderGeometry(g_renderer, b->tex, verts, (slices + 1) * 2, indices, slices * 6);
    }
}

static void render_reel_pass(const float top, const float view_h, const int reel_offset, const char **want_bg) {
    const float centre = screen_to_world_y((float) g_screen_h * 0.5f);

    for (int i = 0; i < g_block_count; ++i) {
        const block_t *b = &g_blocks[i];
        const float wy = (float) (b->y_top + reel_offset) - top;
        const float wy_end = wy + (float) b->h;
        if (wy_end < 0.0f) continue;
        if (wy > view_h) break;

        if (b->tex && b->upright) {
            render_upright(b, wy);
        } else if (b->tex) {
            render_projected(b, wy, view_h);
        }

        if (!*want_bg && wy <= centre && wy_end >= centre) *want_bg = b->bg_key;
    }
}

static void render_reel(void) {
    const float top = g_scroll_y;
    const float view_h = screen_to_world_y((float) g_screen_h);

    const char *want_bg = NULL;

    render_reel_pass(top, view_h, 0, &want_bg);
    if (!config.boot.factory_reset) render_reel_pass(top, view_h, g_reel_height, &want_bg);

    if (!want_bg) {
        for (int i = 0; i < g_block_count; ++i) {
            const block_t *b = &g_blocks[i];
            if ((float) (b->y_top + b->h) >= top) {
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
        g_music = mux_music_load(path);
        if (g_music) break;
    }
    if (g_music) {
        mux_music_volume(MUX_MIX_MAX_VOLUME * 3 / 4);
        mux_music_fade_in(g_music, -1, (int) (MUSIC_FADE_IN_S * 1000));
    } else {
        LOG_WARN(mux_module, "Credits music could not be loaded: %s", SDL_GetError());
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

    if (g_music && mux_music_playing()) mux_music_fade_out((int) (QUIT_FADE_S * 1000.0f));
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
    SDL_RenderFillRect(g_renderer, MU_FRECT(&full));

    if (g_quit_fade >= 1.0f) finish_credits();
}

static void handle_event(const SDL_Event *ev) {
    if (ev->type == SDL_EVENT_QUIT) {
        if (config.boot.factory_reset && !g_first_pass_done) return;
        quit_credits();
        return;
    }

    if (ev->type == SDL_EVENT_KEY_DOWN || ev->type == SDL_EVENT_JOYSTICK_BUTTON_DOWN
        || ev->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
        if (config.boot.factory_reset) return;
        g_skip_requested = 1;
    }
}

static void init_sdl(void) {
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_JOYSTICK | SDL_INIT_GAMEPAD)) sdl_text_die("SDL_Init");
    if (!TTF_Init()) sdl_text_die("TTF_Init");

    mux_mix_init();
    if (!mux_mix_open(44100, SDL_AUDIO_S16, 2, 1024)) {
        LOG_WARN(mux_module, "Audio open failed: %s", SDL_GetError());
        g_audio_open = 0;
    } else {
        g_audio_open = 1;
    }

    g_window = SDL_CreateWindow(mux_module, 0, 0, MU_WINDOW_FULLSCREEN_DESKTOP | SDL_WINDOW_BORDERLESS);

    if (!g_window) sdl_text_die("SDL_CreateWindow");

    g_renderer = SDL_CreateRenderer(g_window, NULL);
    if (!g_renderer) g_renderer = SDL_CreateRenderer(g_window, SDL_SOFTWARE_RENDERER);
    if (!g_renderer) sdl_text_die("SDL_CreateRenderer");
    SDL_SetRenderVSync(g_renderer, 1);
    SDL_SetDefaultTextureScaleMode(g_renderer, SDL_SCALEMODE_LINEAR);

    SDL_GetCurrentRenderOutputSize(g_renderer, &g_screen_w, &g_screen_h);
    g_scale = fminf((float) g_screen_w / (float) REF_W, (float) g_screen_h / (float) REF_H);

    SDL_SetRenderDrawBlendMode(g_renderer, SDL_BLENDMODE_BLEND);
    SDL_HideCursor();

    int n = 0;
    SDL_JoystickID *ids = SDL_GetJoysticks(&n);
    for (int i = 0; ids && i < n; ++i)
        SDL_OpenJoystick(ids[i]);
    SDL_free(ids);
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
                    if (g_music && mux_music_playing()) mux_music_fade_out((int) (OUTRO_HOLD_S * 1000.0f));
                }

                if (g_scroll_y >= end_y) {
                    g_scroll_y = end_y;
                    g_first_pass_done = 1;
                    quit_credits();
                }
            } else {
                g_scroll_y += scroll_speed * dt;
                if (g_scroll_y >= (float) g_reel_height) {
                    g_scroll_y -= (float) g_reel_height;
                    g_first_pass_done = 1;

                    refresh_quote();
                    relayout_reel();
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
        if (g_blocks[i].tex) SDL_DestroyTexture(g_blocks[i].tex);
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
        if (g_bgs[i].surf) SDL_DestroySurface(g_bgs[i].surf);
    }

    g_bg_count = 0;

    if (g_font_huge) TTF_CloseFont(g_font_huge);
    if (g_font_big) TTF_CloseFont(g_font_big);
    if (g_font_med) TTF_CloseFont(g_font_med);
    if (g_font_sml) TTF_CloseFont(g_font_sml);

    if (g_music) {
        mux_music_halt();
        mux_music_free(g_music);
    }

    if (g_audio_open) mux_mix_close();

    if (g_renderer) SDL_DestroyRenderer(g_renderer);
    if (g_window) SDL_DestroyWindow(g_window);

    free(g_quote_raw);
    g_quote_raw = NULL;
    g_quote_block = NULL;

    TTF_Quit();
    mux_mix_quit();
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
