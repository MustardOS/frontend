#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdatomic.h>
#include <pthread.h>
#include <sys/stat.h>
#include <common/runtime/init.h>
#include <common/runtime/perf.h>
#include <common/ui/common.h>
#include <common/ui/image.h>
#include <common/ui/cache.h>
#include <common/platform/video.h>
#include <common/config/config.h>
#include <common/platform/device.h>
#include <common/display/picture_load.h>
#include <common/display/theme.h>
#include <common/base/image_ext.h>
#include <module/muxshare.h>
#include <common/ui/nav/menu_style.h>

char current_wall[MAX_BUFFER_SIZE];
static int wallpaper_generation;

static void read_image_dims(const char *path, int *w, int *h);
static void free_raster(mux_bitmap_t *raster);

#define IMAGE_JOB_CAPACITY 16
#define IMAGE_CACHE_COUNT  6
#define IMAGE_CACHE_BUDGET (24u * 1024u * 1024u)

typedef struct {
    mux_item_t *item;
    uint64_t generation;
    char path[MAX_BUFFER_SIZE];
    int tw, th, align, pad_l, pad_r, pad_t, pad_b;
} image_job_t;

typedef struct {
    _Atomic unsigned refs;
    size_t bytes;
    uint8_t pixels[];
} image_buffer_t;

typedef struct {
    image_job_t job;
    image_buffer_t *buffer;
    double work_ms;
} image_result_t;

typedef struct image_registration {
    struct image_registration *next;
    mux_item_t *item;
    uint64_t generation;
} image_registration_t;

typedef struct {
    char path[MAX_BUFFER_SIZE];
    int tw, th;
    off_t file_size;
    time_t mtime;
    image_buffer_t *buffer;
    uint64_t used;
} image_cache_t;

static pthread_mutex_t image_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t image_cond = PTHREAD_COND_INITIALIZER;
static pthread_t image_thread;
static int image_thread_started;
static int image_thread_stop;
static image_job_t image_jobs[IMAGE_JOB_CAPACITY];
static int image_job_count;
static image_result_t image_results[IMAGE_JOB_CAPACITY];
static int image_result_count;
static image_registration_t *image_registrations;
static uint64_t image_generation_serial;
static image_cache_t image_cache[IMAGE_CACHE_COUNT];
static size_t image_cache_bytes;
static uint64_t image_cache_serial;

static image_buffer_t *image_buffer_alloc(const size_t bytes) {
    if (bytes > SIZE_MAX - sizeof(image_buffer_t)) return NULL;
    image_buffer_t *buffer = malloc(sizeof(*buffer) + bytes);
    if (!buffer) return NULL;
    atomic_init(&buffer->refs, 1);
    buffer->bytes = bytes;
    return buffer;
}

static void image_buffer_retain(image_buffer_t *buffer) {
    if (buffer) atomic_fetch_add_explicit(&buffer->refs, 1, memory_order_relaxed);
}

static void image_buffer_release(image_buffer_t *buffer) {
    if (buffer && atomic_fetch_sub_explicit(&buffer->refs, 1, memory_order_acq_rel) == 1) free(buffer);
}

/* Lookups are by item pointer; the global serial keeps a reused pointer from matching a stale job. */
static image_registration_t *image_registration_find(mux_item_t *item) {
    for (image_registration_t *entry = image_registrations; entry; entry = entry->next)
        if (entry->item == item) return entry;
    return NULL;
}

static void image_registration_removed(mux_signal_t *e) {
    mux_item_t *item = e->data;

    pthread_mutex_lock(&image_lock);
    image_registration_t **link = &image_registrations;
    while (*link && (*link)->item != item)
        link = &(*link)->next;
    if (*link) {
        image_registration_t *entry = *link;
        *link = entry->next;
        free(entry);
    }
    pthread_mutex_unlock(&image_lock);
    clear_image(item);
}

/* Registers the item once and returns a fresh global serial; 0 means untracked. */
static uint64_t image_next_generation(mux_item_t *item) {
    if (!item) return 0;

    pthread_mutex_lock(&image_lock);
    image_registration_t *entry = image_registration_find(item);
    if (image_generation_serial == UINT64_MAX) {
        if (entry) entry->generation = 0;
        pthread_mutex_unlock(&image_lock);
        return 0;
    }
    if (!entry) {
        entry = malloc(sizeof(*entry));
        if (!entry) {
            pthread_mutex_unlock(&image_lock);
            return 0;
        }
        entry->item = item;
        entry->generation = 0;
        entry->next = image_registrations;
        image_registrations = entry;
        mux_listen(item, MUX_ON_REMOVE, image_registration_removed, item);
    }
    const uint64_t generation = ++image_generation_serial;
    entry->generation = generation;
    pthread_mutex_unlock(&image_lock);
    return generation;
}

/* Invalidates in-flight jobs without allocating a registration. */
static void image_generation_invalidate(mux_item_t *item) {
    if (!item) return;

    pthread_mutex_lock(&image_lock);
    image_registration_t *entry = image_registration_find(item);
    if (entry) entry->generation = 0;
    pthread_mutex_unlock(&image_lock);
}

static int image_generation_current(mux_item_t *item, const uint64_t generation) {
    if (!item || !generation) return 0;

    int current = 0;
    pthread_mutex_lock(&image_lock);
    image_registration_t *entry = image_registration_find(item);
    current = entry && entry->generation == generation;
    pthread_mutex_unlock(&image_lock);
    return current;
}

static int raster_fits(const int w, const int h) {
    return w > 0 && h > 0 && w <= 1920 && h <= 1920 && (int64_t) w * h <= 1920 * 1080;
}

static int image_cache_make_room(const size_t bytes) {
    for (;;) {
        int empty = -1;
        int oldest = -1;
        for (int i = 0; i < IMAGE_CACHE_COUNT; i++) {
            if (!image_cache[i].buffer) {
                if (empty < 0) empty = i;
            } else if (oldest < 0 || image_cache[i].used < image_cache[oldest].used) {
                oldest = i;
            }
        }
        if (empty >= 0 && (oldest < 0 || image_cache_bytes + bytes <= IMAGE_CACHE_BUDGET)) return empty;

        image_cache_bytes -= image_cache[oldest].buffer->bytes;
        image_buffer_release(image_cache[oldest].buffer);
        memset(&image_cache[oldest], 0, sizeof(image_cache[oldest]));
    }
}

static int image_job_wanted(void *user) {
    const image_job_t *job = user;
    return image_generation_current(job->item, job->generation);
}

static image_buffer_t *image_scale_bgra(const image_job_t *job) {
    if (!image_generation_current(job->item, job->generation)) return NULL;

    struct stat st;
    if (stat(job->path, &st) != 0 || st.st_size <= 0 || st.st_size > 32 * 1024 * 1024) return NULL;
    if (!raster_fits(job->tw, job->th)) return NULL;

    for (int i = 0; i < IMAGE_CACHE_COUNT; i++) {
        image_cache_t *cache = &image_cache[i];
        if (cache->buffer && cache->tw == job->tw && cache->th == job->th && cache->file_size == st.st_size
            && cache->mtime == st.st_mtime && strcmp(cache->path, job->path) == 0) {
            image_buffer_retain(cache->buffer);
            cache->used = ++image_cache_serial;
            return cache->buffer;
        }
    }

    const size_t bytes = (size_t) job->tw * (size_t) job->th * 4u;
    image_buffer_t *buffer = image_buffer_alloc(bytes);
    if (!buffer || !picture_scale(job->path, job->tw, job->th, buffer->pixels, image_job_wanted, (void *) job)) {
        image_buffer_release(buffer);
        return NULL;
    }

    if (bytes <= IMAGE_CACHE_BUDGET / 2u) {
        const int slot = image_cache_make_room(bytes);
        image_buffer_retain(buffer);
        image_cache[slot] = (image_cache_t) {.tw = job->tw,
                                             .th = job->th,
                                             .file_size = st.st_size,
                                             .mtime = st.st_mtime,
                                             .buffer = buffer,
                                             .used = ++image_cache_serial};
        snprintf(image_cache[slot].path, sizeof(image_cache[slot].path), "%s", job->path);
        image_cache_bytes += bytes;
    }
    return buffer;
}

static void *image_worker(void *unused) {
    (void) unused;
    for (;;) {
        pthread_mutex_lock(&image_lock);
        while (!image_thread_stop && image_job_count == 0)
            pthread_cond_wait(&image_cond, &image_lock);
        if (image_thread_stop) {
            pthread_mutex_unlock(&image_lock);
            break;
        }
        const image_job_t job = image_jobs[0];
        memmove(image_jobs, image_jobs + 1, (size_t) (--image_job_count) * sizeof(*image_jobs));
        pthread_mutex_unlock(&image_lock);

        const uint64_t start = SDL_GetPerformanceCounter();
        image_buffer_t *buffer = image_scale_bgra(&job);
        const double work_ms =
            (double) (SDL_GetPerformanceCounter() - start) * 1000.0 / (double) SDL_GetPerformanceFrequency();
        const int current = image_generation_current(job.item, job.generation);

        pthread_mutex_lock(&image_lock);
        while (current && !image_thread_stop && image_result_count == IMAGE_JOB_CAPACITY)
            pthread_cond_wait(&image_cond, &image_lock);
        if (current && !image_thread_stop)
            image_results[image_result_count++] = (image_result_t) {.job = job, .buffer = buffer, .work_ms = work_ms};
        else
            image_buffer_release(buffer);
        pthread_mutex_unlock(&image_lock);
    }
    return NULL;
}

static int image_async_enqueue(const image_job_t *job) {
    if (!job->generation) return 0;
    pthread_mutex_lock(&image_lock);
    if (!image_thread_started) {
        image_thread_stop = 0;
        if (pthread_create(&image_thread, NULL, image_worker, NULL) == 0) image_thread_started = 1;
    }
    if (!image_thread_started) {
        pthread_mutex_unlock(&image_lock);
        return 0;
    }
    for (int i = image_job_count - 1; i >= 0; i--) {
        image_registration_t *entry = image_registration_find(image_jobs[i].item);
        if (image_jobs[i].item != job->item && entry && entry->generation == image_jobs[i].generation) continue;
        memmove(&image_jobs[i], &image_jobs[i + 1], (size_t) (image_job_count - i - 1) * sizeof(*image_jobs));
        image_job_count--;
    }
    if (image_job_count == IMAGE_JOB_CAPACITY) {
        pthread_mutex_unlock(&image_lock);
        return 0;
    }
    image_jobs[image_job_count++] = *job;
    pthread_cond_signal(&image_cond);
    pthread_mutex_unlock(&image_lock);
    return 1;
}

void image_async_tick(void) {
    for (;;) {
        pthread_mutex_lock(&image_lock);
        if (!image_result_count) {
            pthread_mutex_unlock(&image_lock);
            break;
        }
        image_result_t result = image_results[0];
        memmove(image_results, image_results + 1, (size_t) (--image_result_count) * sizeof(*image_results));
        pthread_cond_signal(&image_cond);
        pthread_mutex_unlock(&image_lock);

        fe_perf_record(fe_perf_stage_image, result.work_ms);
        if (!image_generation_current(result.job.item, result.job.generation) || !mux_exists(result.job.item)) {
            image_buffer_release(result.buffer);
            continue;
        }
        if (!result.buffer) {
            clear_image(result.job.item);
            continue;
        }

        mux_bitmap_t *look = mux_bitmap_new(result.job.tw, result.job.th, MUX_PIXELS_ALPHA);
        if (!look || result.buffer->bytes != (size_t) result.job.tw * (size_t) result.job.th * MUX_PIXEL_BYTES) {
            if (look) mux_bitmap_free(look);
            image_buffer_release(result.buffer);
            clear_image(result.job.item);
            continue;
        }
        memcpy((void *) look->data, result.buffer->pixels, result.buffer->bytes);
        image_buffer_release(result.buffer);

        mux_bitmap_t *previous = mux_get_data(result.job.item);
        mux_set_data(result.job.item, look);
        mux_image_set_zoom(result.job.item, MUX_FULL_SIZE);
        if (result.job.align >= 0) mux_set_anchor(result.job.item, result.job.align);
        mux_look_padding_left(result.job.item, result.job.pad_l, MUX_BODY);
        mux_look_padding_right(result.job.item, result.job.pad_r, MUX_BODY);
        mux_look_padding_top(result.job.item, result.job.pad_t, MUX_BODY);
        mux_look_padding_bottom(result.job.item, result.job.pad_b, MUX_BODY);
        mux_image_set(result.job.item, look);
        free_raster(previous);
        mux_to_front(result.job.item);
    }
}

void image_async_shutdown(void) {
    pthread_mutex_lock(&image_lock);
    const int join = image_thread_started;
    image_thread_stop = 1;
    pthread_cond_signal(&image_cond);
    pthread_mutex_unlock(&image_lock);

    if (join) pthread_join(image_thread, NULL);

    pthread_mutex_lock(&image_lock);
    for (int i = 0; i < image_result_count; i++)
        image_buffer_release(image_results[i].buffer);
    for (int i = 0; i < IMAGE_CACHE_COUNT; i++)
        image_buffer_release(image_cache[i].buffer);
    memset(image_results, 0, sizeof(image_results));
    memset(image_jobs, 0, sizeof(image_jobs));
    memset(image_cache, 0, sizeof(image_cache));
    /* Widgets stay alive with MUX_ON_REMOVE listeners; only invalidate their generations. */
    for (image_registration_t *entry = image_registrations; entry; entry = entry->next)
        entry->generation = 0;
    image_result_count = 0;
    image_job_count = 0;
    image_cache_bytes = 0;
    image_thread_started = 0;
    pthread_mutex_unlock(&image_lock);
}

int load_element_image_specifics(
    const char *mux_dim, const char *program, const char *image_type, const char *element, const char *element_fallback,
    const char *image_extension, char *image_path, const size_t path_size
) {
    const char *curr_lang = config.settings.general.language;

    char cache_key[MAX_BUFFER_SIZE];
    snprintf(
        cache_key, sizeof(cache_key), "img_elem:%s/%s/%s/%s/%s/%s/%s", mux_dim, curr_lang, program, image_type, element,
        element_fallback, image_extension
    );

    const int cached = asset_cache_get(cache_key, image_path, path_size);
    if (cached >= 0) return cached;

    const char *dims[] = {mux_dim, ""};
    const char *elements[] = {element, element_fallback};

    int found = 0;
    for (size_t i = 0; i < A_SIZE(dims) && !found; ++i) {
        const char *paths[] = {"%s/%simage/%s/%s/%s/%s.%s", "%s/%simage/%s/%s/%s.%s"};
        for (size_t j = 0; j < A_SIZE(paths) && !found; ++j) {
            for (size_t k = 0; k < A_SIZE(elements) && !found; ++k) {
                int written;

                switch (j) {
                    case 0:
                        written = snprintf(
                            image_path, path_size, paths[j], theme_base, dims[i], curr_lang, image_type, program,
                            elements[k], image_extension
                        );
                        break;
                    case 1:
                    default:
                        written = snprintf(
                            image_path, path_size, paths[j], theme_base, dims[i], image_type, program, elements[k],
                            image_extension
                        );
                        break;
                }

                if (written >= 0 && file_exist_nocase(image_path, image_path, path_size)) found = 1;
            }
        }
    }

    asset_cache_put(cache_key, image_path, found);
    return found;
}

static int get_random_wallpaper_from_directory(
    const char *directory, const char *filename_prefix, const char *image_extension, char *image_path,
    const size_t path_size
) {
    DIR *dir = opendir(directory);

    if (dir == NULL) {
        return 0;
    }

    struct dirent *entry;
    size_t count = 0;
    char selected_file[NAME_MAX] = {0};

    char expected_prefix[256];
    char expected_suffix[256];

    snprintf(expected_prefix, sizeof(expected_prefix), "%s.", filename_prefix);
    snprintf(expected_suffix, sizeof(expected_suffix), ".%s", image_extension);

    const size_t prefix_length = strlen(expected_prefix);
    const size_t suffix_length = strlen(expected_suffix);

    while ((entry = readdir(dir)) != NULL) {
        const char *filename = entry->d_name;
        const size_t filename_length = strlen(filename);

        // Check prefix
        if (strncmp(filename, expected_prefix, prefix_length) != 0) {
            continue;
        }

        // Check suffix
        if (filename_length <= prefix_length + suffix_length
            || strcmp(filename + filename_length - suffix_length, expected_suffix) != 0) {
            continue;
        }

        // Ensure the middle portion contains only digits
        const char *number = filename + prefix_length;
        const size_t number_length = filename_length - prefix_length - suffix_length;

        int valid = number_length > 0;

        for (size_t i = 0; i < number_length; i++) {
            if (number[i] < '0' || number[i] > '9') {
                valid = 0;
                break;
            }
        }

        if (!valid) {
            continue;
        }

        // Reservoir sampling: randomly select one matching file
        count++;

        if ((size_t) rand() % count == 0) {
            snprintf(selected_file, sizeof(selected_file), "%s", filename);
        }
    }

    closedir(dir);

    if (count == 0) {
        return 0;
    }

    int written = snprintf(image_path, path_size, "%s/%s", directory, selected_file);

    return written >= 0 && (size_t) written < path_size;
}

static int get_random_wallpaper_path(
    const char *mux_dim, const char *program, const char *image_type, const char *image_extension, char *image_path,
    const size_t path_size
) {
    if (strcmp(image_type, "wall") != 0) {
        return 0;
    }

    char directory[512];

    // Priority 1: dimension-specific mux program wallpapers
    snprintf(directory, sizeof(directory), "%s/%simage/%s", theme_base, mux_dim, image_type);

    if (get_random_wallpaper_from_directory(directory, program, image_extension, image_path, path_size)) {
        return 1;
    }

    // Priority 2: dimension-specific default wallpapers
    if (get_random_wallpaper_from_directory(directory, "default", image_extension, image_path, path_size)) {
        return 1;
    }

    // Priority 3: mux program wallpapers
    snprintf(directory, sizeof(directory), "%s/image/%s", theme_base, image_type);

    if (get_random_wallpaper_from_directory(directory, program, image_extension, image_path, path_size)) {
        return 1;
    }

    // Priority 4: default wallpapers
    if (get_random_wallpaper_from_directory(directory, "default", image_extension, image_path, path_size)) {
        return 1;
    }

    return 0;
}

int load_image_specifics(
    const char *mux_dim, const char *program, const char *image_type, const char *image_extension, char *image_path,
    const size_t path_size
) {
    if (theme.misc.random_background == 1 && strcmp(current_wall, "") != 0) {
        snprintf(image_path, path_size, "%s", current_wall);
        LOG_INFO(mux_module, "Random background wallpaper already displayed for current screen.");
        return 1;
    }
    if (theme.misc.random_background == 1
        && get_random_wallpaper_path(mux_dim, program, image_type, image_extension, image_path, path_size)) {
        LOG_INFO(mux_module, "Random Wallpaper chosen: %s", image_path);
        return 1;
    }
    const char *curr_lang = config.settings.general.language;

    char cache_key[MAX_BUFFER_SIZE];
    snprintf(
        cache_key, sizeof(cache_key), "img:%s/%s/%s/%s/%s", mux_dim, curr_lang, program, image_type, image_extension
    );

    const int cached = asset_cache_get(cache_key, image_path, path_size);
    if (cached >= 0) return cached;

    const char *paths[] = {
        "%s/%simage/%s.%s", "%s/%simage/%s/%s/%s.%s", "%s/%simage/%s/%s.%s", "%s/%simage/%s/%s/default.%s",
        "%s/%simage/%s/default.%s"
    };

    int found = 0;
    for (size_t i = 0; i < A_SIZE(paths) && !found; ++i) {
        int written;

        switch (i) {
            case 0:
                written = snprintf(image_path, path_size, paths[i], theme_base, mux_dim, image_type, image_extension);
                break;
            case 1:
                written = snprintf(
                    image_path, path_size, paths[i], theme_base, mux_dim, curr_lang, image_type, program,
                    image_extension
                );
                break;
            case 2:
                written = snprintf(
                    image_path, path_size, paths[i], theme_base, mux_dim, image_type, program, image_extension
                );
                break;
            case 3:
                written = snprintf(
                    image_path, path_size, paths[i], theme_base, mux_dim, curr_lang, image_type, image_extension
                );
                break;
            case 4:
            default:
                written = snprintf(image_path, path_size, paths[i], theme_base, mux_dim, image_type, image_extension);
                break;
        }

        if (written >= 0 && file_exist_nocase(image_path, image_path, path_size)) found = 1;
    }

    asset_cache_put(cache_key, image_path, found);
    return found;
}

static const char *launch_art_element(const char *program, const char *element) {
    return strcmp(program, "muxlaunch") == 0 && !menu_style_active() ? element : "default";
}

static int override_wallpaper(const char *program, const char *element, char *path, const size_t size) {
    const char *dims[] = {mux_dim, ""};
    const char *exts[] = {"mp4", "png", "svg"};
    const char *names[] = {element, ""};

    for (size_t d = 0; d < A_SIZE(dims); d++) {
        for (size_t n = 0; n < A_SIZE(names); n++) {
            if (!n && (!element || !*element)) continue;

            for (size_t e = config.visual.video_wallpaper ? 0 : 1; e < A_SIZE(exts); e++) {
                const int written =
                    n ? snprintf(path, size, RUN_STORAGE_PATH "theme/override/%s%s.%s", dims[d], program, exts[e])
                      : snprintf(
                            path, size, RUN_STORAGE_PATH "theme/override/%s%s/%s.%s", dims[d], program, names[n],
                            exts[e]
                        );
                if (written > 0 && (size_t) written < size && file_exist_nocase(path, path, size)) return 1;
            }
        }
    }

    return 0;
}

char *get_wallpaper_path(mux_item_t *ui_screen, mux_focus_list_t *ui_group, const int wall_type) {
    const char *program = mux_get_data(ui_screen);

    static char wall_image_path[MAX_BUFFER_SIZE];
    static char wall_image_embed[MAX_BUFFER_SIZE];

    const char *element = "";
    if (ui_group != NULL && mux_focus_list_count(ui_group) > 0) {
        mux_item_t *e_focused = mux_get_focused(ui_group);
        if (e_focused != NULL) {
            const char *ud = mux_get_data(e_focused);
            if (ud) element = ud;
        }
    }

    static char cached_theme_base[MAX_BUFFER_SIZE];
    static int cached_wall_type = -1;
    static int cached_generation = -1;
    static int cached_video_wallpaper = -1;
    static char cached_program[MAX_BUFFER_SIZE];
    static char cached_element[MAX_BUFFER_SIZE];
    static char cached_alternate[MAX_BUFFER_SIZE];

    char alternate[MAX_BUFFER_SIZE];
    if (!get_active_alternate(alternate, sizeof(alternate))) alternate[0] = '\0';

    if (strcmp(theme_base, cached_theme_base) == 0 && wall_type == cached_wall_type
        && cached_generation == wallpaper_generation && config.visual.video_wallpaper == cached_video_wallpaper
        && strcmp(program, cached_program) == 0 && strcmp(element, cached_element) == 0
        && strcmp(alternate, cached_alternate) == 0) {
        return wall_image_embed;
    }

    snprintf(cached_alternate, sizeof(cached_alternate), "%s", alternate);

    snprintf(cached_theme_base, sizeof(cached_theme_base), "%s", theme_base);
    cached_wall_type = wall_type;
    cached_generation = wallpaper_generation;
    cached_video_wallpaper = config.visual.video_wallpaper;
    snprintf(cached_program, sizeof(cached_program), "%s", program);
    snprintf(cached_element, sizeof(cached_element), "%s", element);
    wall_image_embed[0] = '\0';

#define TRY_EMBED(path_buf)                                                                                            \
    do {                                                                                                               \
        int embed_len = snprintf(wall_image_embed, sizeof(wall_image_embed), "%s", (path_buf));                        \
        if (embed_len < 0 || (size_t) embed_len >= sizeof(wall_image_embed)) wall_image_embed[0] = '\0';               \
    } while (0)

    if (override_wallpaper(program, element, wall_image_path, sizeof(wall_image_path))) {
        TRY_EMBED(wall_image_path);
        return wall_image_embed;
    }

    {
        const char *ad_dims[] = {mux_dim, ""};

        char alt_base[MAX_BUFFER_SIZE];
        if (get_alt_base_path(alt_base, sizeof(alt_base))) {
            const char *alt_files[] = {"image/wall/%s.mp4", "image/background.mp4"};
            for (size_t dim_idx = 0; dim_idx < 2; dim_idx++) {
                for (size_t f = 0; f < A_SIZE(alt_files); f++) {
                    char leaf[MAX_BUFFER_SIZE];
                    snprintf(leaf, sizeof(leaf), alt_files[f], program);
                    const int alt_w =
                        snprintf(wall_image_path, sizeof(wall_image_path), "%s/%s%s", alt_base, ad_dims[dim_idx], leaf);
                    if (alt_w > 0 && (size_t) alt_w < sizeof(wall_image_path)
                        && file_exist_nocase(wall_image_path, wall_image_path, sizeof(wall_image_path))) {
                        if (config.visual.video_wallpaper) TRY_EMBED(wall_image_path);
                        return wall_image_embed;
                    }
                }
            }
        }

        for (size_t dim_idx = 0; dim_idx < 2; dim_idx++) {
            int mp4_w;
            mp4_w = snprintf(
                wall_image_path, sizeof(wall_image_path), "%s/%simage/wall/%s.mp4", theme_base, ad_dims[dim_idx],
                program
            );
            if (mp4_w > 0 && (size_t) mp4_w < sizeof(wall_image_path)
                && file_exist_nocase(wall_image_path, wall_image_path, sizeof(wall_image_path))) {
                if (config.visual.video_wallpaper) TRY_EMBED(wall_image_path);
                return wall_image_embed;
            }
            mp4_w = snprintf(
                wall_image_path, sizeof(wall_image_path), "%s/%simage/background.mp4", theme_base, ad_dims[dim_idx]
            );
            if (mp4_w > 0 && (size_t) mp4_w < sizeof(wall_image_path)
                && file_exist_nocase(wall_image_path, wall_image_path, sizeof(wall_image_path))) {
                if (config.visual.video_wallpaper) TRY_EMBED(wall_image_path);
                return wall_image_embed;
            }
        }
    }

    if (ui_group != NULL && mux_focus_list_count(ui_group) > 0) {
        const char *catalogue = NULL;
        switch (wall_type) {
            case wall_application:
                catalogue = "Application";
                break;
            case wall_archive:
                catalogue = "Archive";
                break;
            case wall_task:
                catalogue = "Task";
                break;
            default:
                break;
        }
        if (catalogue
            && load_image_catalogue(
                catalogue, element, "", "default", mux_dim, "wall", wall_image_path, sizeof(wall_image_path)
            )) {
            TRY_EMBED(wall_image_path);
            return wall_image_embed;
        }

        if (load_element_image_specifics(
                mux_dim, program, "wall", launch_art_element(program, element), "default", "png", wall_image_path,
                sizeof(wall_image_path)
            )) {
            TRY_EMBED(wall_image_path);
            return wall_image_embed;
        }
    }

    if (load_image_specifics(mux_dim, program, "wall", "png", wall_image_path, sizeof(wall_image_path))
        || load_image_specifics("", program, "wall", "png", wall_image_path, sizeof(wall_image_path))) {
        TRY_EMBED(wall_image_path);
    } else {
        if (load_image_specifics(mux_dim, program, "wall", "svg", wall_image_path, sizeof(wall_image_path))
            || load_image_specifics("", program, "wall", "svg", wall_image_path, sizeof(wall_image_path))) {
            TRY_EMBED(wall_image_path);
        }
    }

#undef TRY_EMBED

    return wall_image_embed;
}

void load_wallpaper(mux_item_t *ui_screen, mux_focus_list_t *ui_group, mux_item_t *ui_img_wall, const int wall_type) {
    static char new_wall[MAX_BUFFER_SIZE];
    snprintf(new_wall, sizeof(new_wall), "%s", get_wallpaper_path(ui_screen, ui_group, wall_type));

    if (strcasecmp(new_wall, current_wall) != 0) {
        snprintf(current_wall, sizeof(current_wall), "%s", new_wall);
        if (new_wall[0]) {
            const size_t wall_len = strlen(new_wall);
            const int wall_is_mp4 = wall_len > 6 && strcasecmp(new_wall + wall_len - 4, ".mp4") == 0;
            if (wall_is_mp4) {
                LOG_DEBUG(mux_module, "Wallpaper video chosen: %s", new_wall);
                video_wallpaper_play_still(new_wall, config.visual.video_wallpaper == 2);
                mux_image_set(ui_img_wall, &ui_img_blank);
                mux_look_back_alpha(ui_screen_container, MUX_ALPHA_NONE, MUX_BODY);
                set_video_wallpaper_background(video_wallpaper_active());
            } else {
                if (video_wallpaper_active()) video_wallpaper_stop();
                set_gradient_visible(1);
                set_video_wallpaper_background(0);
                const size_t wlen = strlen(new_wall);
                if (wlen > 4 && strcmp(new_wall + wlen - 4, ".svg") == 0) {
                    char svg_wall[MAX_BUFFER_SIZE];
                    snprintf(svg_wall, sizeof(svg_wall), "%s?%dx%d", new_wall, device.mux.width, device.mux.height);
                    mux_image_set(ui_img_wall, svg_wall);
                } else {
                    mux_image_set_zoom(ui_img_wall, MUX_FULL_SIZE);
                    mux_image_set(ui_img_wall, new_wall);
                    if (config.visual.background_scale > 0) {
                        int iw = 0, ih = 0;
                        read_image_dims(new_wall, &iw, &ih);
                        if (iw > 0 && ih > 0) {
                            const float wr = (float) device.mux.width / (float) iw;
                            const float hr = (float) device.mux.height / (float) ih;
                            const float zr = config.visual.background_scale == 2 ? (wr > hr ? wr : hr)
                                             : wr < hr                           ? wr
                                                                                 : hr;
                            uint16_t zoom = (uint16_t) (zr * (float) MUX_FULL_SIZE);
                            if (zoom < 1) zoom = 1;
                            mux_image_set_zoom(ui_img_wall, zoom);
                            mux_image_set_pivot(ui_img_wall, iw / 2, ih / 2);
                            mux_place(ui_img_wall, MUX_AT_CENTRE, 0, 0);
                        }
                    }
                }
            }
        } else {
            if (video_wallpaper_active()) video_wallpaper_stop();
            set_gradient_visible(1);
            set_video_wallpaper_background(0);
            mux_image_set(ui_img_wall, &ui_img_blank);
        }
    }
}

char *load_static_image(mux_item_t *ui_screen, mux_focus_list_t *ui_group, const int wall_type) {
    const char *program = mux_get_data(ui_screen);

    static char static_image_path[MAX_BUFFER_SIZE];
    static char static_image_embed[MAX_BUFFER_SIZE];

    if (mux_focus_list_count(ui_group) > 0) {
        const char *element = mux_get_data(mux_get_focused(ui_group));
        switch (wall_type) {
            case wall_application:
                if (grid_mode_enabled && config.visual.box_art_hide) {
                    return "";
                }
                if (load_image_catalogue(
                        "Application", element, "", "default", mux_dim, "box", static_image_path,
                        sizeof(static_image_path)
                    )) {
                    const int written =
                        snprintf(static_image_embed, sizeof(static_image_embed), "%s", static_image_path);
                    if (written < 0 || (size_t) written >= sizeof(static_image_embed)) return "";
                    return static_image_embed;
                }
                break;
            case wall_archive:
                if (load_image_catalogue(
                        "Archive", element, "", "default", mux_dim, "box", static_image_path, sizeof(static_image_path)
                    )) {
                    const int written =
                        snprintf(static_image_embed, sizeof(static_image_embed), "%s", static_image_path);
                    if (written < 0 || (size_t) written >= sizeof(static_image_embed)) return "";
                    return static_image_embed;
                }
                break;
            case wall_task:
                if (load_image_catalogue(
                        "Task", element, "", "default", mux_dim, "box", static_image_path, sizeof(static_image_path)
                    )) {
                    const int written =
                        snprintf(static_image_embed, sizeof(static_image_embed), "%s", static_image_path);
                    if (written < 0 || (size_t) written >= sizeof(static_image_embed)) return "";
                    return static_image_embed;
                }
                break;
            case wall_general:
            default:
                if (menu_style_active()) break;
                if (load_element_image_specifics(
                        mux_dim, program, "static", launch_art_element(program, element), "default", "png",
                        static_image_path, sizeof(static_image_path)
                    )) {

                    const int written =
                        snprintf(static_image_embed, sizeof(static_image_embed), "%s", static_image_path);
                    if (written < 0 || (size_t) written >= sizeof(static_image_embed)) return "";
                    return static_image_embed;
                }
        }
    }

    return "";
}

int resolve_overlay_pattern_image(const int value, char *path, const size_t path_size) {
    snprintf(path, path_size, "%s/%s%d.png", STORAGE_OVERLAY, mux_dim, value);
    if (!file_exist(path)) {
        snprintf(path, path_size, "%s/standard/%d.png", STORAGE_OVERLAY, value);
    }
    return file_exist(path);
}

static int find_theme_overlay(const char *program, char *path, const size_t path_size) {
    const char *dims[] = {mux_dim, ""};

    int ext_count;
    const char **extensions = overlay_ext_list(&ext_count);

    for (size_t d = 0; d < A_SIZE(dims); d++) {
        for (int i = 0; i < ext_count; i++) {
            if (load_image_specifics(dims[d], program, "overlay", extensions[i], path, path_size)) return 1;
        }
    }

    return 0;
}

void load_overlay_image(mux_item_t *ui_screen, mux_item_t *overlay_image) {
    if (config.visual.overlay_image == 0) return;

    const char *program = mux_get_data(ui_screen);

    static char static_image_path[MAX_BUFFER_SIZE];
    static char static_image_embed[MAX_BUFFER_SIZE];

    switch (config.visual.overlay_image) {
        case 1:
            if (find_theme_overlay(program, static_image_path, sizeof(static_image_path))) {
                const int written = snprintf(static_image_embed, sizeof(static_image_embed), "%s", static_image_path);
                if (written < 0 || (size_t) written >= sizeof(static_image_embed)) return;
            } else {
                return;
            }
            break;
        default: {
            resolve_overlay_pattern_image(config.visual.overlay_image, static_image_path, sizeof(static_image_path));
            const int written = snprintf(static_image_embed, sizeof(static_image_embed), "%s", static_image_path);
            if (written < 0 || (size_t) written >= sizeof(static_image_embed)) return;
            break;
        }
    }

    if (!file_exist(static_image_path)) return;

    mux_set_size(overlay_image, device.screen.width, device.screen.height);
    mux_set_position(overlay_image, 0, 0);
    mux_look_back_alpha(overlay_image, MUX_ALPHA_NONE, MUX_BODY);
    mux_look_border_width(overlay_image, 0, MUX_BODY);
    mux_look_shadow_blur(overlay_image, 0, MUX_BODY);
    mux_look_padding(overlay_image, 0, MUX_BODY);
    mux_look_back_image(overlay_image, static_image_embed, MUX_BODY);
    mux_look_back_image_tiled(overlay_image, 1, MUX_BODY);
    mux_look_back_image_alpha(overlay_image, config.visual.overlay_transparency, MUX_BODY);
    mu_img_no_shadow(overlay_image);
    mux_to_front(overlay_image);
}

void load_overlay_image_sdl(void) {
    if (config.visual.overlay_image == 0) {
        display_clear_theme_overlay();
        return;
    }

    const char *program = mux_get_data(ui_screen);
    char image_path[MAX_BUFFER_SIZE];

    switch (config.visual.overlay_image) {
        case 1:
            if (!find_theme_overlay(program, image_path, sizeof(image_path))) return;
            break;
        default:
            resolve_overlay_pattern_image(config.visual.overlay_image, image_path, sizeof(image_path));
            break;
    }

    if (!file_exist(image_path)) return;

    SDL_Texture *tex = display_load_image_texture(image_path);
    if (tex) display_set_theme_overlay(tex, (uint8_t) config.visual.overlay_transparency);
}

void load_kiosk_image(mux_item_t *ui_screen, mux_item_t *kiosk_image) {
    const char *program = mux_get_data(ui_screen);

    static char static_image_path[MAX_BUFFER_SIZE];
    static char static_image_embed[MAX_BUFFER_SIZE];

    if (load_image_specifics(mux_dim, program, "kiosk", "png", static_image_path, sizeof(static_image_path))
        || load_image_specifics("", program, "kiosk", "png", static_image_path, sizeof(static_image_path))) {

        const int written = snprintf(static_image_embed, sizeof(static_image_embed), "%s", static_image_path);
        if (written < 0 || (size_t) written >= sizeof(static_image_embed)) return;

        mux_image_set(kiosk_image, static_image_embed);
        mu_img_no_shadow(kiosk_image);
        mux_to_front(kiosk_image);
    }
}

int load_terminal_resource(const char *resource, const char *extension, char *buffer, const size_t size) {
    const char *dims[] = {mux_dim, ""};

    for (size_t i = 0; i < 2; i++) {
        snprintf(buffer, size, "%s/%s%s/muterm.%s", theme_base, dims[i], resource, extension);
        if (file_exist_nocase(buffer, buffer, size)) return 1;
    }

    return 0;
}

void wallpaper_forget(const char *path) {
    wallpaper_generation++;
    current_wall[0] = '\0';
    asset_cache_clear();
    mux_image_forget(path);
}

void image_caches_reset(void) {
    video_wallpaper_forget();
    wallpaper_forget(NULL);
}

void unload_image_animation(void) {
    if (video_wallpaper_active()) {
        video_wallpaper_stop();
        set_gradient_visible(1);
        set_video_wallpaper_background(0);
    }
    current_wall[0] = '\0';
}

static void read_image_dims(const char *path, int *w, int *h) {
    picture_size(path, w, h);
    if (*w <= 0 || *h <= 0) {
        char source[MAX_BUFFER_SIZE];
        mux_image_info_t header;
        const int written = snprintf(source, sizeof(source), "%s", path);
        if (written > 0 && (size_t) written < sizeof(source) && mux_image_probe(source, &header)) {
            *w = header.width;
            *h = header.height;
        }
    }
}

static void free_raster(mux_bitmap_t *raster) {
    if (!raster) return;
    mux_image_forget(raster);
    mux_bitmap_free(raster);
}

static void free_scaled_raster(mux_item_t *ui_img_item) {
    free_raster(mux_get_data(ui_img_item));
    mux_set_data(ui_img_item, NULL);
}

static void canvas_deleted(mux_signal_t *e) {
    mux_bitmap_t *image = e->data;
    mux_image_forget(image);
    free(image);
}

mux_item_t *canvas_create(mux_item_t *parent) {
    mux_item_t *canvas = mux_image_new(parent);
    mux_bitmap_t *image = malloc(sizeof(*image));
    *image = ui_img_blank;
    mux_image_set(canvas, image);
    mux_listen(canvas, MUX_ON_REMOVE, canvas_deleted, image);
    return canvas;
}

void canvas_set_pixels(
    mux_item_t *canvas, const void *pixels, const int width, const int height, const mux_pixels_t format
) {
    mux_bitmap_t *image = (mux_bitmap_t *) mux_image_get(canvas);
    *image = (mux_bitmap_t) {.info = {format, (uint32_t) width, (uint32_t) height},
                             .size = (uint32_t) (width * height * MUX_PIXEL_BYTES),
                             .data = pixels};
    mux_image_forget(image);
    mux_image_set(canvas, image);
}

void canvas_changed(mux_item_t *canvas) {
    mux_image_forget(mux_image_get(canvas));
    mux_repaint(canvas);
}

void image_take_raster(mux_item_t *from, mux_item_t *to) {
    mux_image_set(to, mux_image_get(from));
    mux_set_data(to, mux_get_data(from));
    mux_set_data(from, NULL);
    image_generation_invalidate(from);
    mux_image_set(from, &ui_img_blank);
}

void image_release_raster(mux_item_t *ui_img_item) {
    free_scaled_raster(ui_img_item);
}

void clear_image(mux_item_t *ui_img_item) {
    if (!ui_img_item) return;
    image_generation_invalidate(ui_img_item);
    mux_image_set(ui_img_item, &ui_img_blank);
    free_scaled_raster(ui_img_item);
}

static void scale_and_set_raster(
    mux_item_t *ui_img_item, const char *image_path, const int tw, const int th, const int align, const int pad_l,
    const int pad_r, const int pad_t, const int pad_b
) {
    mux_bitmap_t *scaled = mux_bitmap_new(tw, th, MUX_PIXELS_ALPHA);
    if (!scaled) return;
    if (!picture_scale(image_path, tw, th, (uint8_t *) scaled->data, NULL, NULL)) {
        mux_bitmap_free(scaled);
        return;
    }

    mux_set_data(ui_img_item, scaled);
    mux_image_set_zoom(ui_img_item, MUX_FULL_SIZE);

    if (align >= 0) mux_set_anchor(ui_img_item, align);

    mux_look_padding_left(ui_img_item, pad_l, MUX_BODY);
    mux_look_padding_right(ui_img_item, pad_r, MUX_BODY);
    mux_look_padding_top(ui_img_item, pad_t, MUX_BODY);
    mux_look_padding_bottom(ui_img_item, pad_b, MUX_BODY);

    mux_image_set(ui_img_item, scaled);
    mux_to_front(ui_img_item);
}

static void update_image_inner(mux_item_t *ui_img_item, const struct image_settings image_settings) {
    if (config.visual.box_art_transition != TSN_DISABLED) clear_image(ui_img_item);

    if (file_exist(image_settings.image_path)) {
        const size_t plen = strlen(image_settings.image_path);
        const int is_svg = plen > 4 && strcasecmp(image_settings.image_path + plen - 4, ".svg") == 0;

        if (!is_svg) {
            int iw = 0, ih = 0;
            read_image_dims(image_settings.image_path, &iw, &ih);
            int most_w = image_settings.max_width;
            int most_h = image_settings.max_height;
            if (most_w <= 0 && !raster_fits(iw, ih)) {
                most_w = device.mux.width;
                if (most_h <= 0) most_h = device.mux.height;
            }
            const int fit = most_w > 0 && most_h > 0;
            if (picture_size_allowed(iw, ih)) {
                int tw = iw;
                int th = ih;
                if (fit) {
                    const float wr = (float) most_w / (float) iw;
                    const float hr = (float) most_h / (float) ih;
                    const float zr = wr < hr ? wr : hr;
                    tw = (int) ((float) iw * zr);
                    th = (int) ((float) ih * zr);
                }

                if (tw > 0 && th > 0 && (fit || raster_fits(tw, th))) {
                    image_job_t job = {
                        .item = ui_img_item,
                        .generation = image_next_generation(ui_img_item),
                        .tw = tw,
                        .th = th,
                        .align = image_settings.align,
                        .pad_l = image_settings.pad_left,
                        .pad_r = image_settings.pad_right,
                        .pad_t = image_settings.pad_top,
                        .pad_b = image_settings.pad_bottom,
                    };
                    snprintf(job.path, sizeof(job.path), "%s", image_settings.image_path);
                    if (!image_async_enqueue(&job)) {
                        clear_image(ui_img_item);
                        struct stat st;
                        if (raster_fits(tw, th) && stat(image_settings.image_path, &st) == 0 && st.st_size > 0
                            && st.st_size <= 32 * 1024 * 1024) {
                            scale_and_set_raster(
                                ui_img_item, image_settings.image_path, tw, th, image_settings.align,
                                image_settings.pad_left, image_settings.pad_right, image_settings.pad_top,
                                image_settings.pad_bottom
                            );
                        }
                    }
                    return;
                }
            }
        }

        clear_image(ui_img_item);

        char image_path[MAX_BUFFER_SIZE];
        if (is_svg && image_settings.max_width > 0 && image_settings.max_height > 0) {
            build_embed_path(
                image_path, sizeof(image_path), image_settings.image_path, image_settings.max_width,
                image_settings.max_height
            );
        } else {
            snprintf(image_path, sizeof(image_path), "%s", image_settings.image_path);
        }

        mux_image_set_zoom(ui_img_item, MUX_FULL_SIZE);

        if (image_settings.align >= 0) mux_set_anchor(ui_img_item, image_settings.align);
        mux_look_padding_left(ui_img_item, image_settings.pad_left, MUX_BODY);
        mux_look_padding_right(ui_img_item, image_settings.pad_right, MUX_BODY);
        mux_look_padding_top(ui_img_item, image_settings.pad_top, MUX_BODY);
        mux_look_padding_bottom(ui_img_item, image_settings.pad_bottom, MUX_BODY);

        mux_image_set(ui_img_item, image_path);
        mux_to_front(ui_img_item);
        return;
    }

    clear_image(ui_img_item);
}

void update_image(mux_item_t *ui_img_item, const struct image_settings image_settings) {
    const uint64_t image_start = fe_perf_begin();
    update_image_inner(ui_img_item, image_settings);
    fe_perf_end(fe_perf_stage_image, image_start);
}
