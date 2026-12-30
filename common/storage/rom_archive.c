#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <common/base/options.h>
#include <common/base/strutil.h>
#include <common/config/config.h>
#include <common/content/core/common.h>
#include <common/runtime/log.h>
#include <common/storage/union.h>
#include <common/storage/rom_archive.h>

#define ROM_ARCHIVE_TOOL  OPT_PATH "frontend/tool/muarchive"
#define ROM_ARCHIVE_CACHE RUN_PATH "archive"

extern char **environ;

static const char *const rom_archive_exts[] = {".zip", ".7z"};

static struct {
    char archive[PATH_MAX];
    long long size;
    long long mtime;
    char **lines;
    int count;
} listing;

int rom_archive_is_name(const char *name) {
    const char *dot = name ? strrchr(name, '.') : NULL;
    if (!dot || dot == name) return 0;

    for (size_t i = 0; i < A_SIZE(rom_archive_exts); i++) {
        if (strcasecmp(dot, rom_archive_exts[i]) == 0) return 1;
    }

    return 0;
}

void rom_archive_strip_name(const char *name, char *out, const size_t out_size) {
    snprintf(out, out_size, "%s", name ? name : "");
    if (!rom_archive_is_name(out)) return;

    char *dot = strrchr(out, '.');
    if (dot) *dot = '\0';
}

int rom_archive_is_system_name(const char *name) {
    return rom_archive_is_name(name) && core_system_known(name);
}

static int is_system_archive(const char *path) {
    if (!rom_archive_is_name(path)) return 0;

    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) return 0;

    char parent[PATH_MAX];
    snprintf(parent, sizeof(parent), "%s", path);

    char *slash = strrchr(parent, '/');
    if (!slash) return 0;
    *slash = '\0';

    char rel[PATH_MAX];
    union_get_relative_path(parent, rel, sizeof(rel));

    return strcasecmp(rel, MAIN_ROM_DIR) == 0 && rom_archive_is_system_name(slash + 1);
}

int rom_archive_split(
    const char *path, char *archive, const size_t archive_size, char *inner, const size_t inner_size
) {
    if (!path || !*path) return 0;

    char work[PATH_MAX];
    if (snprintf(work, sizeof(work), "%s", path) >= (int) sizeof(work)) return 0;

    size_t len = strlen(work);
    while (len > 1 && work[len - 1] == '/')
        work[--len] = '\0';

    for (char *p = work + 1;; p++) {
        if (*p != '/' && *p != '\0') continue;

        const char end = *p;
        *p = '\0';
        const int found = rom_archive_is_name(work) && is_system_archive(work);

        if (found) {
            snprintf(archive, archive_size, "%s", work);
            snprintf(inner, inner_size, "%s", end ? p + 1 : "");
            return 1;
        }

        *p = end;
        if (!end) break;
    }

    return 0;
}

static void listing_free(void) {
    for (int i = 0; i < listing.count; i++)
        free(listing.lines[i]);
    free(listing.lines);

    listing.lines = NULL;
    listing.count = 0;
    listing.archive[0] = '\0';
}

static uint32_t path_hash(const char *s) {
    uint32_t h = 2166136261u;
    for (; *s; s++)
        h = (h ^ (unsigned char) *s) * 16777619u;
    return h;
}

static int cache_current(const char *cache_file, const long long size, const long long mtime) {
    FILE *fp = fopen(cache_file, "r");
    if (!fp) return 0;

    long long cached_size = -1;
    long long cached_mtime = -1;
    const int ok = fscanf(fp, "#%lld %lld", &cached_size, &cached_mtime) == 2;
    fclose(fp);

    return ok && cached_size == size && cached_mtime == mtime;
}

static int run_list_tool(const char *archive, const char *cache_file) {
    mkdir(ROM_ARCHIVE_CACHE, 0755);

    char *const args[] = {ROM_ARCHIVE_TOOL, "list", (char *) archive, (char *) cache_file, NULL};

    pid_t pid;
    if (posix_spawn(&pid, ROM_ARCHIVE_TOOL, NULL, NULL, args, environ) != 0) {
        LOG_ERROR("archive", "Could not start %s", ROM_ARCHIVE_TOOL);
        return 0;
    }

    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) return 0;
    }

    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

static int listing_load(const char *archive) {
    struct stat st;
    if (stat(archive, &st) != 0) return 0;

    if (listing.lines && strcmp(listing.archive, archive) == 0 && listing.size == (long long) st.st_size
        && listing.mtime == (long long) st.st_mtime)
        return 1;

    listing_free();

    char cache_file[PATH_MAX];
    snprintf(cache_file, sizeof(cache_file), ROM_ARCHIVE_CACHE "/%08x.list", path_hash(archive));

    if (!cache_current(cache_file, (long long) st.st_size, (long long) st.st_mtime)) {
        if (!run_list_tool(archive, cache_file)) {
            LOG_ERROR("archive", "Could not read the contents of %s", archive);
            return 0;
        }
    }

    FILE *fp = fopen(cache_file, "r");
    if (!fp) return 0;

    int capacity = 256;
    listing.lines = malloc((size_t) capacity * sizeof(char *));
    if (!listing.lines) {
        fclose(fp);
        return 0;
    }

    char line[PATH_MAX];
    while (fgets(line, sizeof(line), fp)) {
        line[strcspn(line, "\n")] = '\0';
        if (!line[0] || line[0] == '#') continue;

        if (listing.count == capacity) {
            capacity *= 2;
            char **grown = realloc(listing.lines, (size_t) capacity * sizeof(char *));
            if (!grown) break;
            listing.lines = grown;
        }

        char *copy = strdup(line);
        if (!copy) break;
        listing.lines[listing.count++] = copy;
    }

    fclose(fp);

    snprintf(listing.archive, sizeof(listing.archive), "%s", archive);
    listing.size = (long long) st.st_size;
    listing.mtime = (long long) st.st_mtime;

    return 1;
}

static const char *child_of(const char *line, const char *inner, const size_t inner_len) {
    if (!inner_len) return line;
    if (strncmp(line, inner, inner_len) != 0 || line[inner_len] != '/') return NULL;
    return line + inner_len + 1;
}

static int visible(const char *name, const int is_dir) {
    if (!*name) return 0;
    if (name[0] == '.' && !config.visual.hidden) return 0;
    return config.visual.hidden || !should_skip(name, is_dir);
}

typedef struct {
    char **names;
    int count;
    int capacity;
} name_set;

static int name_set_add(name_set *set, const char *name, const size_t len) {
    for (int i = 0; i < set->count; i++) {
        if (strlen(set->names[i]) == len && strncmp(set->names[i], name, len) == 0) return 0;
    }

    if (set->count == set->capacity) {
        const int capacity = set->capacity ? set->capacity * 2 : 32;
        char **grown = realloc(set->names, (size_t) capacity * sizeof(char *));
        if (!grown) return -1;
        set->names = grown;
        set->capacity = capacity;
    }

    char *copy = strndup(name, len);
    if (!copy) return -1;

    set->names[set->count++] = copy;
    return 1;
}

static void name_set_free(name_set *set) {
    for (int i = 0; i < set->count; i++)
        free(set->names[i]);
    free(set->names);
    set->names = NULL;
    set->count = 0;
    set->capacity = 0;
}

static int count_children(const char *inner) {
    const size_t inner_len = strlen(inner);
    name_set seen = {0};
    int count = 0;

    for (int i = 0; i < listing.count; i++) {
        const char *rest = child_of(listing.lines[i], inner, inner_len);
        if (!rest) continue;

        const char *slash = strchr(rest, '/');
        const size_t len = slash ? (size_t) (slash - rest) : strlen(rest);

        char name[NAME_MAX + 1];
        snprintf(name, sizeof(name), "%.*s", (int) len, rest);
        if (!visible(name, slash != NULL)) continue;

        if (name_set_add(&seen, rest, len) > 0) count++;
    }

    name_set_free(&seen);
    return count;
}

int rom_archive_count(const char *archive, const char *inner) {
    if (!listing_load(archive)) return 0;
    return count_children(inner ? inner : "");
}

int rom_archive_exists(const char *path, int *is_dir) {
    char archive[PATH_MAX];
    char inner[PATH_MAX];

    if (!rom_archive_split(path, archive, sizeof(archive), inner, sizeof(inner))) return 0;

    if (!inner[0]) {
        if (is_dir) *is_dir = 1;
        return 1;
    }

    if (!listing_load(archive)) return 0;

    const size_t inner_len = strlen(inner);
    for (int i = 0; i < listing.count; i++) {
        const char *line = listing.lines[i];

        if (strcmp(line, inner) == 0) {
            if (is_dir) *is_dir = 0;
            return 1;
        }

        if (strncmp(line, inner, inner_len) == 0 && line[inner_len] == '/') {
            if (is_dir) *is_dir = 1;
            return 1;
        }
    }

    return 0;
}

static char *join_path(const char *archive, const char *inner, const char *name) {
    char path[PATH_MAX];
    snprintf(path, sizeof(path), "%s/%s%s%s", archive, inner, *inner ? "/" : "", name);
    return strdup(path);
}

static int push(char ***names, char ***paths, int *count, int *capacity, char *name, char *path) {
    if (!name || !path) {
        free(name);
        free(path);
        return 0;
    }

    if (*count == *capacity) {
        const int grown_capacity = *capacity ? *capacity * 2 : 64;
        char **grown_names = realloc(*names, (size_t) grown_capacity * sizeof(char *));
        if (!grown_names) {
            free(name);
            free(path);
            return 0;
        }
        *names = grown_names;

        char **grown_paths = realloc(*paths, (size_t) grown_capacity * sizeof(char *));
        if (!grown_paths) {
            free(name);
            free(path);
            return 0;
        }
        *paths = grown_paths;
        *capacity = grown_capacity;
    }

    (*names)[*count] = name;
    (*paths)[*count] = path;
    (*count)++;
    return 1;
}

int rom_archive_collect(
    const char *archive, const char *inner, char ***dir_names, char ***dir_paths, int *dir_count, char ***file_names,
    char ***file_paths, int *file_count, int **dir_item_counts
) {
    *dir_names = NULL;
    *dir_paths = NULL;
    *file_names = NULL;
    *file_paths = NULL;
    *dir_count = 0;
    *file_count = 0;
    if (dir_item_counts) *dir_item_counts = NULL;

    if (!listing_load(archive)) return 0;

    const size_t inner_len = strlen(inner);
    name_set dirs = {0};
    int dir_capacity = 0;
    int file_capacity = 0;

    for (int i = 0; i < listing.count; i++) {
        const char *rest = child_of(listing.lines[i], inner, inner_len);
        if (!rest || !*rest) continue;

        const char *slash = strchr(rest, '/');

        if (slash) {
            const size_t len = (size_t) (slash - rest);
            char name[NAME_MAX + 1];
            snprintf(name, sizeof(name), "%.*s", (int) len, rest);

            if (!visible(name, 1) || name_set_add(&dirs, rest, len) <= 0) continue;
            push(dir_names, dir_paths, dir_count, &dir_capacity, strdup(name), join_path(archive, inner, name));
        } else if (visible(rest, 0)) {
            push(file_names, file_paths, file_count, &file_capacity, strdup(rest), join_path(archive, inner, rest));
        }
    }

    name_set_free(&dirs);

    if (dir_item_counts && *dir_count > 0) {
        *dir_item_counts = malloc((size_t) *dir_count * sizeof(int));
        if (*dir_item_counts) {
            for (int i = 0; i < *dir_count; i++) {
                char child[PATH_MAX];
                snprintf(child, sizeof(child), "%s%s%s", inner, inner_len ? "/" : "", (*dir_names)[i]);
                (*dir_item_counts)[i] = count_children(child);
            }
        }
    }

    return *dir_count + *file_count;
}
