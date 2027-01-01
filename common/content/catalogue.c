#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <common/runtime/init.h>
#include <common/runtime/perf.h>
#include <common/runtime/log.h>
#include <common/config/capability.h>
#include <common/config/config.h>
#include <common/display/theme.h>
#include <common/storage/fileio.h>
#include <common/display/image.h>

#define CAT_DIR_CACHE_MAX 256

static const char *catalogue_video_exts[] = {"mp4"};

typedef struct cat_dir_entry {
    char path[MAX_BUFFER_SIZE];
    char **files;
    int count;
} cat_dir_entry;

static cat_dir_entry cat_dir_cache[CAT_DIR_CACHE_MAX];
static int cat_dir_cache_n;
static char cat_theme_path_snapshot[MAX_BUFFER_SIZE];

static int cat_file_cmp(const void *a, const void *b) {
    return strcasecmp(*(const char **) a, *(const char **) b);
}

static void cat_dir_free_all(void) {
    for (int i = 0; i < cat_dir_cache_n; i++) {
        for (int j = 0; j < cat_dir_cache[i].count; j++) {
            free(cat_dir_cache[i].files[j]);
        }

        free(cat_dir_cache[i].files);

        cat_dir_cache[i].files = NULL;
        cat_dir_cache[i].count = 0;
    }

    cat_dir_cache_n = 0;
}

void invalidate_catalogue_cache(void) {
    cat_dir_free_all();
    cat_theme_path_snapshot[0] = '\0';
}

static cat_dir_entry *cat_dir_lookup(const char *dir_path) {
    if (strcmp(config.theme.theme_cat_path, cat_theme_path_snapshot) != 0) {
        cat_dir_free_all();
        snprintf(cat_theme_path_snapshot, sizeof(cat_theme_path_snapshot), "%s", config.theme.theme_cat_path);
    }

    for (int i = 0; i < cat_dir_cache_n; i++) {
        if (strcmp(cat_dir_cache[i].path, dir_path) == 0) return &cat_dir_cache[i];
    }

    if (cat_dir_cache_n >= CAT_DIR_CACHE_MAX) return NULL;

    cat_dir_entry *e = &cat_dir_cache[cat_dir_cache_n++];
    snprintf(e->path, sizeof(e->path), "%s", dir_path);

    e->files = NULL;
    e->count = 0;

    DIR *d = opendir(dir_path);
    if (!d) return e;

    int cap = 64;
    e->files = malloc((size_t) cap * sizeof(char *));
    if (!e->files) {
        closedir(d);
        return e;
    }

    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        const char *dot = strrchr(ent->d_name, '.');

        if (!dot) continue;
        const char *ext = dot + 1;

        if (!is_image_ext(ext) && (strcasecmp(ext, "mp4") != 0 || !capable(cap_video))) continue;

        if (e->count >= cap) {
            const int new_cap = cap * 2;
            char **tmp = realloc(e->files, (size_t) new_cap * sizeof(char *));
            if (!tmp) break;

            e->files = tmp;
            cap = new_cap;
        }

        e->files[e->count] = strdup(ent->d_name);
        if (e->files[e->count]) e->count++;
    }
    closedir(d);

    if (e->count > 0) qsort(e->files, (size_t) e->count, sizeof(char *), cat_file_cmp);

    return e;
}

static const char *cat_dir_find_file(cat_dir_entry *e, const char *filename) {
    if (!e || e->count == 0) return NULL;

    char **match = bsearch(&filename, e->files, (size_t) e->count, sizeof(char *), cat_file_cmp);
    return match ? *match : NULL;
}

int is_supported_theme_catalogue(const char *catalogue_name, const char *image_type) {
    if (!catalogue_name || !image_type) return 0;

    return (strcmp(catalogue_name, "Application") == 0 && strcmp(image_type, "box") == 0)
           || (strcmp(catalogue_name, "Application") == 0 && strcmp(image_type, "grid") == 0)
           || (strcmp(catalogue_name, "Collection") == 0 && strcmp(image_type, "box") == 0)
           || (strcmp(catalogue_name, "Collection") == 0 && strcmp(image_type, "grid") == 0)
           || (strcmp(catalogue_name, "Folder") == 0 && strcmp(image_type, "box") == 0)
           || (strcmp(catalogue_name, "Folder") == 0 && strcmp(image_type, "grid") == 0);
}

static int load_image_catalogue_exts(
    const char *catalogue_name, const char *program, const char *program_alt, const char *program_default,
    const char *mux_dim, const char *image_type, const char **extensions, const int ext_count, char *image_path,
    const size_t path_size
) {
    enum catalogue_kind { cat_theme, cat_info };

    const struct {
        enum catalogue_kind kind;
        const char *catalogue_path;
        const char *dimension;
        const char *program;
    } args[] = {
        {cat_theme, config.theme.theme_cat_path, mux_dim, program},
        {cat_theme, config.theme.theme_cat_path, mux_dim, program_alt},
        {cat_theme, config.theme.theme_cat_path, "", program},
        {cat_theme, config.theme.theme_cat_path, "", program_alt},

        {cat_info, INFO_CAT_PATH, mux_dim, program},
        {cat_info, INFO_CAT_PATH, mux_dim, program_alt},
        {cat_info, INFO_CAT_PATH, "", program},
        {cat_info, INFO_CAT_PATH, "", program_alt},

        {cat_theme, config.theme.theme_cat_path, mux_dim, program_default},
        {cat_theme, config.theme.theme_cat_path, "", program_default},

        {cat_info, INFO_CAT_PATH, mux_dim, program_default},
        {cat_info, INFO_CAT_PATH, "", program_default},
    };

    if (image_path && path_size > 0) image_path[0] = '\0';

    if (!catalogue_name || !catalogue_name[0] || !image_type || !image_type[0] || !extensions || ext_count <= 0
        || !image_path || path_size == 0) {
        return 0;
    }

    const int skip_theme = !is_supported_theme_catalogue(catalogue_name, image_type);

    const uint64_t catalogue_start = fe_perf_begin();

    for (size_t i = 0; i < A_SIZE(args); i++) {
        if ((args[i].kind == cat_theme && skip_theme) || !args[i].catalogue_path || !args[i].catalogue_path[0]
            || !args[i].program || !args[i].program[0]) {
            continue;
        }

        char base_dir[MAX_BUFFER_SIZE];
        const int bw =
            snprintf(base_dir, sizeof(base_dir), "%s/%s/%s", args[i].catalogue_path, catalogue_name, image_type);
        if (bw < 0 || (size_t) bw >= sizeof(base_dir)) continue;

        char dim_clean[MAX_BUFFER_SIZE];
        dim_clean[0] = '\0';

        if (args[i].dimension && args[i].dimension[0]) {
            snprintf(dim_clean, sizeof(dim_clean), "%s", args[i].dimension);

            size_t len = strlen(dim_clean);
            while (len > 0 && dim_clean[len - 1] == '/') {
                dim_clean[--len] = '\0';
            }
        }

        char dir[MAX_BUFFER_SIZE];
        const int dw = dim_clean[0] ? snprintf(dir, sizeof(dir), "%s/%s", base_dir, dim_clean)
                                    : snprintf(dir, sizeof(dir), "%s", base_dir);

        if (dw < 0 || (size_t) dw >= sizeof(dir)) continue;

        cat_dir_entry *e = cat_dir_lookup(dir);
        if (e && e->count == 0) continue;

        for (int j = 0; j < ext_count; j++) {
            char filename[MAX_BUFFER_SIZE];
            const int fw = snprintf(filename, sizeof(filename), "%s.%s", args[i].program, extensions[j]);
            if (fw < 0 || (size_t) fw >= sizeof(filename)) continue;

            char full_path[MAX_BUFFER_SIZE];
            const int pw = snprintf(full_path, sizeof(full_path), "%s/%s", dir, filename);
            if (pw < 0 || (size_t) pw >= sizeof(full_path)) continue;

            if (e) {
                const char *matched_name = cat_dir_find_file(e, filename);
                if (!matched_name) continue;
                const int matched_length = snprintf(full_path, sizeof(full_path), "%s/%s", dir, matched_name);
                if (matched_length < 0 || (size_t) matched_length >= sizeof(full_path)) continue;
            } else if (!file_exist_nocase(full_path, full_path, sizeof(full_path))) {
                continue;
            }

            snprintf(image_path, path_size, "%s", full_path);
            LOG_DEBUG(mux_module, "Catalogue image found: %s", image_path);
            fe_perf_end(fe_perf_stage_catalogue, catalogue_start);
            return 1;
        }
    }

    fe_perf_end(fe_perf_stage_catalogue, catalogue_start);
    return 0;
}

int load_image_catalogue(
    const char *catalogue_name, const char *program, const char *program_alt, const char *program_default,
    const char *mux_dim, const char *image_type, char *image_path, const size_t path_size
) {
    int ext_count;
    const char **extensions = image_ext_list(&ext_count);

    return load_image_catalogue_exts(
        catalogue_name, program, program_alt, program_default, mux_dim, image_type, extensions, ext_count, image_path,
        path_size
    );
}

int load_media_catalogue(
    const char *catalogue_name, const char *program, const char *program_alt, const char *program_default,
    const char *mux_dim, const char *image_type, char *image_path, const size_t path_size
) {
    if (capable(cap_video)
        && load_image_catalogue_exts(
            catalogue_name, program, program_alt, program_default, mux_dim, image_type, catalogue_video_exts,
            (int) A_SIZE(catalogue_video_exts), image_path, path_size
        )) {
        return 1;
    }

    int ext_count;
    const char **extensions = image_ext_list(&ext_count);
    return load_image_catalogue_exts(
        catalogue_name, program, program_alt, program_default, mux_dim, image_type, extensions, ext_count, image_path,
        path_size
    );
}

int load_splash_catalogue(
    const char *catalogue_name, const char *program, const char *program_alt, const char *mux_dim, char *image_path,
    const size_t path_size
) {
    if (load_media_catalogue(catalogue_name, program, program_alt, "default", mux_dim, "splash", image_path, path_size))
        return 1;

    const char *roots[] = {INFO_CAT_PATH, theme_base, theme_base};
    const char *parts[] = {"", mux_dim, ""};
    int image_ext_count;
    const char **image_extensions = image_ext_list(&image_ext_count);
    for (size_t root = 0; root < A_SIZE(roots); root++) {
        for (size_t ext = capable(cap_video) ? 0 : A_SIZE(catalogue_video_exts);
             ext < A_SIZE(catalogue_video_exts) + (size_t) image_ext_count; ext++) {
            const char *extension = ext < A_SIZE(catalogue_video_exts)
                                        ? catalogue_video_exts[ext]
                                        : image_extensions[ext - A_SIZE(catalogue_video_exts)];
            const int written =
                root == 0
                    ? snprintf(image_path, path_size, "%s/splash.%s", roots[root], extension)
                    : snprintf(image_path, path_size, "%s/%simage/splash.%s", roots[root], parts[root], extension);
            if (written < 0 || (size_t) written >= path_size) continue;
            if (file_exist_nocase(image_path, image_path, path_size)) return 1;
        }
    }

    if (image_path && path_size) image_path[0] = '\0';
    return 0;
}

int catalogue_media_is_animated(const char *path) {
    const char *extension = strrchr(path ? path : "", '.');
    if (!extension) return 0;
    extension++;
    if (strcasecmp(extension, "mp4") == 0 || strcasecmp(extension, "gif") == 0 || strcasecmp(extension, "apng") == 0)
        return 1;
    if (strcasecmp(extension, "png") != 0) return 0;

    FILE *file = fopen(path, "rb");
    if (!file) return 0;
    unsigned char buffer[65536];
    const size_t length = fread(buffer, 1, sizeof(buffer), file);
    fclose(file);
    if (length < 16) return 0;

    for (size_t i = 8; i + 4 <= length; ++i) {
        if (memcmp(buffer + i, "acTL", 4) == 0) return 1;
        if (memcmp(buffer + i, "IDAT", 4) == 0) return 0;
    }
    return 0;
}

int load_overlay_catalogue(
    const char *catalogue_name, const char *program, const char *program_alt, const char *program_default,
    const char *mux_dim, const char *image_type, char *image_path, const size_t path_size
) {
    int ext_count;
    const char **extensions = overlay_ext_list(&ext_count);

    return load_image_catalogue_exts(
        catalogue_name, program, program_alt, program_default, mux_dim, image_type, extensions, ext_count, image_path,
        path_size
    );
}

int load_manual_catalogue(
    const char *catalogue_name, const char *program, const char *program_alt, char *manual_path, const size_t path_size
) {
    const char *programs[] = {program, program_alt};
    const char *extensions[] = {"pdf", "epub", "cbz", "txt"};

    if (manual_path && path_size > 0) manual_path[0] = '\0';

    if (!catalogue_name || !catalogue_name[0] || !manual_path || path_size == 0) return 0;

    char dir[MAX_BUFFER_SIZE];
    const int dw = snprintf(dir, sizeof(dir), "%s/%s/manual", INFO_CAT_PATH, catalogue_name);
    if (dw < 0 || (size_t) dw >= sizeof(dir)) return 0;

    for (size_t i = 0; i < A_SIZE(programs); i++) {
        if (!programs[i] || programs[i][0] == '\0') continue;

        for (size_t e = 0; e < A_SIZE(extensions); e++) {
            char full_path[MAX_BUFFER_SIZE];
            const int pw = snprintf(full_path, sizeof(full_path), "%s/%s.%s", dir, programs[i], extensions[e]);
            if (pw < 0 || (size_t) pw >= sizeof(full_path)) continue;

            if (!file_exist_nocase(full_path, full_path, sizeof(full_path))) continue;

            snprintf(manual_path, path_size, "%s", full_path);
            LOG_DEBUG(mux_module, "Catalogue manual found: %s", manual_path);
            return 1;
        }
    }

    return 0;
}
