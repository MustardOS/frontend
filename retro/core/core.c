#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <common/storage/fileio.h>
#include <common/base/function_pointer.h>
#include <common/runtime/init.h>
#include <common/platform/device.h>
#include <common/display/language.h>
#include <libarchive/archive.h>
#include <libarchive/archive_entry.h>
#include <common/runtime/log.h>
#include <common/base/strutil.h>
#include <common/storage/union.h>
#include "muxretro.h"
#include "clock.h"
#include "core.h"
#include "perf_interface.h"
#include "subsystem.h"
#include "paths.h"
#include "../input/core_input_meta.h"
#include "../state/patch.h"
#include "../state/vfs.h"
#include "../cheevo/cheevo.h"
#include "../video/hw_render.h"

struct core_cbs current_core = {0};
char core_content_path[PATH_MAX] = "";
char core_content_load_method[32] = "";
char core_resolved_content_path[PATH_MAX] = "";
char core_active_patches[1024] = "";
int core_active_patch_count = 0;
char core_file_path[PATH_MAX] = "";
int core_restart_requested = 0;

struct content_block {
    void *data;
    size_t size;
    size_t mapped;
};

static struct content_block content_held[SUBSYSTEM_ROM_MAX + 1];
static int content_held_count = 0;

static void content_drop(const struct content_block *block) {
    if (block->mapped) {
        munmap(block->data, block->mapped);
    } else {
        free(block->data);
    }
}

static void content_hold(const struct content_block *block) {
    if (!block->data) return;
    if (content_held_count >= (int) A_SIZE(content_held)) {
        content_drop(block);
        return;
    }
    content_held[content_held_count++] = *block;
}

static void content_release(void) {
    for (int i = 0; i < content_held_count; i++)
        content_drop(&content_held[i]);
    content_held_count = 0;
}

struct core_information_cache {
    struct retro_system_info system;
    struct retro_system_av_info av;
    char library_name[128];
    char library_version[128];
    char valid_extensions[1024];
    unsigned api_version;
    size_t save_memory_size;
    int disc_count;
    int system_valid;
    int av_valid;
    int api_valid;
};

static struct core_information_cache information_cache;
static struct retro_game_info_ext game_info_ext;
static char game_info_full_path[PATH_MAX];
static char game_info_archive_path[PATH_MAX];
static char game_info_archive_file[PATH_MAX];
static char game_info_dir[PATH_MAX];
static char game_info_name[PATH_MAX];
static char game_info_extension[64];

static void cache_system_info(const struct retro_system_info *info) {
    if (!info) return;

    snprintf(
        information_cache.library_name, sizeof(information_cache.library_name), "%s",
        info->library_name ? info->library_name : ""
    );
    snprintf(
        information_cache.library_version, sizeof(information_cache.library_version), "%s",
        info->library_version ? info->library_version : ""
    );
    snprintf(
        information_cache.valid_extensions, sizeof(information_cache.valid_extensions), "%s",
        info->valid_extensions ? info->valid_extensions : ""
    );

    information_cache.system = *info;
    information_cache.system.library_name = information_cache.library_name;
    information_cache.system.library_version = information_cache.library_version;
    information_cache.system.valid_extensions = information_cache.valid_extensions;
    information_cache.system_valid = 1;
}

static int open_core(const char *corefile) {
    if (current_core.initialised) {
        if (current_core.retro_deinit) current_core.retro_deinit();
    }

    perf_interface_reset();
    if (current_core.handle) dlclose(current_core.handle);
    environment_reset();

    void (*set_environment)(retro_environment_t) = NULL;
    void (*set_video_refresh)(retro_video_refresh_t) = NULL;
    void (*set_audio_sample)(retro_audio_sample_t) = NULL;
    void (*set_audio_sample_batch)(retro_audio_sample_batch_t) = NULL;
    void (*set_input_poll)(retro_input_poll_t) = NULL;
    void (*set_input_state)(retro_input_state_t) = NULL;

    memset(&current_core, 0, sizeof(current_core));
    memset(&information_cache, 0, sizeof(information_cache));
    current_core.handle = dlopen(corefile, RTLD_LAZY);
    if (!current_core.handle) {
        LOG_ERROR(mux_module, "Failed to load core '%s': %s", corefile, dlerror());
        return -1;
    }
    content_clock_register_core(current_core.handle);

    MUOS_FUNCTION_ASSIGN(current_core.retro_init, dlsym(current_core.handle, "retro_init"));
    MUOS_FUNCTION_ASSIGN(current_core.retro_deinit, dlsym(current_core.handle, "retro_deinit"));
    MUOS_FUNCTION_ASSIGN(current_core.retro_api_version, dlsym(current_core.handle, "retro_api_version"));
    MUOS_FUNCTION_ASSIGN(current_core.retro_get_system_info, dlsym(current_core.handle, "retro_get_system_info"));
    MUOS_FUNCTION_ASSIGN(current_core.retro_get_system_av_info, dlsym(current_core.handle, "retro_get_system_av_info"));
    MUOS_FUNCTION_ASSIGN(
        current_core.retro_set_controller_port_device, dlsym(current_core.handle, "retro_set_controller_port_device")
    );
    MUOS_FUNCTION_ASSIGN(current_core.retro_reset, dlsym(current_core.handle, "retro_reset"));
    MUOS_FUNCTION_ASSIGN(current_core.retro_run, dlsym(current_core.handle, "retro_run"));
    MUOS_FUNCTION_ASSIGN(current_core.retro_serialize_size, dlsym(current_core.handle, "retro_serialize_size"));
    MUOS_FUNCTION_ASSIGN(current_core.retro_serialize, dlsym(current_core.handle, "retro_serialize"));
    MUOS_FUNCTION_ASSIGN(current_core.retro_unserialize, dlsym(current_core.handle, "retro_unserialize"));
    MUOS_FUNCTION_ASSIGN(current_core.retro_load_game, dlsym(current_core.handle, "retro_load_game"));
    MUOS_FUNCTION_ASSIGN(current_core.retro_load_game_special, dlsym(current_core.handle, "retro_load_game_special"));
    MUOS_FUNCTION_ASSIGN(current_core.retro_unload_game, dlsym(current_core.handle, "retro_unload_game"));
    MUOS_FUNCTION_ASSIGN(current_core.retro_get_memory_data, dlsym(current_core.handle, "retro_get_memory_data"));
    MUOS_FUNCTION_ASSIGN(current_core.retro_get_memory_size, dlsym(current_core.handle, "retro_get_memory_size"));
    MUOS_FUNCTION_ASSIGN(current_core.retro_cheat_reset, dlsym(current_core.handle, "retro_cheat_reset"));
    MUOS_FUNCTION_ASSIGN(current_core.retro_cheat_set, dlsym(current_core.handle, "retro_cheat_set"));
    MUOS_FUNCTION_ASSIGN(set_environment, dlsym(current_core.handle, "retro_set_environment"));
    MUOS_FUNCTION_ASSIGN(set_video_refresh, dlsym(current_core.handle, "retro_set_video_refresh"));
    MUOS_FUNCTION_ASSIGN(set_audio_sample, dlsym(current_core.handle, "retro_set_audio_sample"));
    MUOS_FUNCTION_ASSIGN(set_audio_sample_batch, dlsym(current_core.handle, "retro_set_audio_sample_batch"));
    MUOS_FUNCTION_ASSIGN(set_input_poll, dlsym(current_core.handle, "retro_set_input_poll"));
    MUOS_FUNCTION_ASSIGN(set_input_state, dlsym(current_core.handle, "retro_set_input_state"));

    if (!current_core.retro_init || !current_core.retro_run || !current_core.retro_load_game
        || !current_core.retro_get_system_av_info || !set_environment || !set_video_refresh || !set_audio_sample_batch
        || !set_input_poll || !set_input_state) {
        LOG_ERROR(mux_module, "Core '%s' is missing required libretro symbols", corefile);
        dlclose(current_core.handle);
        memset(&current_core, 0, sizeof(current_core));
        return -1;
    }

    set_environment(mux_retro_environment_cb);
    current_core.retro_init();
    current_core.initialised = true;

    set_video_refresh(mux_retro_video_refresh_cb);
    if (set_audio_sample) set_audio_sample(mux_retro_audio_sample_cb);
    set_audio_sample_batch(mux_retro_audio_sample_batch_cb);
    set_input_poll(mux_retro_input_poll_cb);
    set_input_state(mux_retro_input_state_cb);

    if (current_core.retro_api_version) {
        information_cache.api_version = current_core.retro_api_version();
        information_cache.api_valid = 1;
    }

    current_core.need_fullpath = true;
    if (current_core.retro_get_system_info) {
        struct retro_system_info info = {0};
        current_core.retro_get_system_info(&info);
        cache_system_info(&info);
        current_core.need_fullpath = info.need_fullpath;
        current_core.block_extract = info.block_extract;
        current_core.valid_extensions = information_cache.valid_extensions;
    }

    LOG_SUCCESS(mux_module, "Core loaded: %s", corefile);
    return 0;
}

int core_open(const char *corefile) {
    if (!str_copy_checked(core_file_path, sizeof(core_file_path), corefile)) {
        LOG_ERROR(mux_module, "Core path is too long");
        return -1;
    }
    return open_core(corefile);
}

const char *core_library_name(void) {
    return information_cache.system_valid ? information_cache.library_name : "";
}

const char *core_library_version(void) {
    return information_cache.system_valid ? information_cache.library_version : "";
}

int core_get_name(const char *core_path, char *out, const size_t out_size) {
    const char *base = strrchr(core_path, '/');
    base = base ? base + 1 : core_path;

    if (!str_copy_checked(out, out_size, base)) return 0;

    char *ext = strstr(out, "_libretro.so");
    if (ext) *ext = '\0';
    return 1;
}

int core_content_rel_dir(const char *content_path, char *out, const size_t out_size) {
    char *content_dir = get_content_path((char *) content_path);
    char rel_path[PATH_MAX];
    union_get_relative_path(content_dir, rel_path, sizeof(rel_path));
    free(content_dir);

    const char *sub = rel_path;
    if (strncasecmp(sub, MAIN_ROM_DIR, strlen(MAIN_ROM_DIR)) == 0) {
        sub += strlen(MAIN_ROM_DIR);
        while (*sub == '/')
            sub++;
    }

    return str_copy_checked(out, out_size, sub);
}

int core_content_save_prefix(const char *core_path_arg, const char *content_path, char *out, const size_t out_size) {
    char core_name[MAX_BUFFER_SIZE];
    if (!core_get_name(core_path_arg, core_name, sizeof(core_name))) return 0;

    char rel_dir[PATH_MAX];
    if (!core_content_rel_dir(content_path, rel_dir, sizeof(rel_dir))) return 0;

    if (*rel_dir) {
        const char *parts[] = {core_name, rel_dir};
        return path_join_checked(out, out_size, parts, A_SIZE(parts));
    }
    return str_copy_checked(out, out_size, core_name);
}

static int reopen_core(void) {
    return open_core(core_file_path);
}

static int find_first_file(const char *dir, char *out_path) {
    DIR *d = opendir(dir);
    if (!d) return -1;

    int found = -1;
    struct dirent *ent;
    while ((ent = readdir(d))) {
        if (ent->d_type != DT_REG) continue;
        const char *parts[] = {dir, ent->d_name};
        if (!path_join_checked(out_path, PATH_MAX, parts, A_SIZE(parts))) break;
        found = 0;
        break;
    }

    closedir(d);
    return found;
}

static int next_entry(struct archive *a, struct archive_entry **entry) {
    const int status = archive_read_next_header(a, entry);
    return status == ARCHIVE_OK || status == ARCHIVE_WARN;
}

static int extract_archive_to_dir(const char *archive_path, const char *output_dir) {
    remove_directory_recursive(output_dir);
    create_directories(output_dir, 0);

    char resolved_output[PATH_MAX];
    if (!realpath(output_dir, resolved_output)) {
        LOG_ERROR(mux_module, "Cannot resolve output path: '%s'", output_dir);
        return -1;
    }
    const size_t resolved_len = strlen(resolved_output);

    struct archive *a = archive_read_new();
    archive_read_support_format_all(a);
    archive_read_support_filter_all(a);

    if (archive_read_open_filename(a, archive_path, 65536) != ARCHIVE_OK) {
        LOG_ERROR(mux_module, "Failed to open archive '%s': %s", archive_path, archive_error_string(a));
        archive_read_free(a);
        return -1;
    }

    struct archive_entry *entry;
    int rc = 0;

    while (next_entry(a, &entry)) {
        const char *name = archive_entry_pathname(entry);
        if (!name) continue;

        int unsafe = name[0] == '/';
        for (const char *component = name; !unsafe && *component;) {
            while (*component == '/')
                component++;
            const char *end = strchr(component, '/');
            const size_t length = end ? (size_t) (end - component) : strlen(component);
            if (length == 2 && component[0] == '.' && component[1] == '.') unsafe = 1;
            component = end ? end + 1 : component + length;
        }
        if (unsafe) {
            LOG_ERROR(mux_module, "Blocked unsafe path in archive: '%s'", name);
            rc = -1;
            break;
        }

        char dest_file[PATH_MAX];
        const char *parts[] = {resolved_output, name};
        if (!path_join_checked(dest_file, sizeof(dest_file), parts, A_SIZE(parts))) {
            LOG_ERROR(mux_module, "Archive output path is too long: '%s'", name);
            rc = -1;
            break;
        }

        if (strncmp(dest_file, resolved_output, resolved_len) != 0
            || (dest_file[resolved_len] != '/' && dest_file[resolved_len] != '\0')) {
            LOG_ERROR(mux_module, "Blocked path escape in archive: '%s'", name);
            rc = -1;
            break;
        }

        if (archive_entry_filetype(entry) == AE_IFDIR) {
            create_directories(dest_file, 0);
            continue;
        }

        if (archive_entry_filetype(entry) != AE_IFREG) {
            archive_read_data_skip(a);
            continue;
        }

        create_directories(dest_file, 1);

        FILE *out = fopen(dest_file, "wb");
        if (!out) {
            LOG_ERROR(mux_module, "Could not create '%s'", dest_file);
            rc = -1;
            break;
        }

        char buf[65536];
        la_ssize_t got;
        int write_failed = 0;
        while ((got = archive_read_data(a, buf, sizeof(buf))) > 0) {
            if (fwrite(buf, 1, (size_t) got, out) != (size_t) got) {
                write_failed = 1;
                break;
            }
        }
        fclose(out);

        if (got < 0 || write_failed) {
            LOG_ERROR(mux_module, "Failed extracting '%s' from archive: %s", name, archive_error_string(a));
            rc = -1;
            break;
        }
    }

    archive_read_free(a);
    return rc;
}

static void archive_stem(const char *archive_path, char *out, const size_t out_size) {
    const char *base = strrchr(archive_path, '/');
    snprintf(out, out_size, "%s", base ? base + 1 : archive_path);

    char *dot = strrchr(out, '.');
    if (dot && dot != out) *dot = '\0';
}

static int name_matches_stem(const char *path, const char *stem) {
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;

    const size_t len = strlen(stem);
    return strncasecmp(base, stem, len) == 0 && base[len] == '.' && !strchr(base + len + 1, '.');
}

static int is_patch_name(const char *name) {
    const char *dot = strrchr(name, '.');
    return dot && (strcasecmp(dot, ".ips") == 0 || strcasecmp(dot, ".bps") == 0 || strcasecmp(dot, ".ups") == 0);
}

static int find_content_in_archive(const char *archive_path, char *out_path) {
    if (extract_archive_to_dir(archive_path, RETRO_EXT_PATH) != 0) {
        LOG_ERROR(mux_module, "Failed to extract archive: %s", archive_path);
        return -1;
    }

    if (current_core.valid_extensions && current_core.valid_extensions[0]) {
        char list[512];
        snprintf(list, sizeof(list), "%s", current_core.valid_extensions);

        char *ext_buf[32];
        size_t ext_count = 0;

        char *saveptr = NULL;
        for (char *tok = strtok_r(list, "|", &saveptr); tok && ext_count < 32; tok = strtok_r(NULL, "|", &saveptr)) {
            char with_dot[64];
            snprintf(with_dot, sizeof(with_dot), ".%s", tok);
            char *dup = strdup(with_dot);
            if (dup) ext_buf[ext_count++] = dup;
        }

        const char *dirs[] = {RETRO_EXT_PATH};
        const char *exts[32];
        for (size_t i = 0; i < ext_count; i++)
            exts[i] = ext_buf[i];

        char **results = NULL;
        size_t result_count = 0;
        const int matched =
            scan_directory_list(dirs, exts, &results, 1, ext_count, &result_count) == 0 && result_count > 0;

        if (matched) {
            char stem[PATH_MAX];
            archive_stem(archive_path, stem, sizeof(stem));

            size_t pick = 0;
            for (size_t i = 0; i < result_count; i++) {
                if (name_matches_stem(results[i], stem)) {
                    pick = i;
                    break;
                }
            }

            snprintf(out_path, PATH_MAX, "%s", results[pick]);
        }

        for (size_t i = 0; i < result_count; i++)
            free(results[i]);
        free(results);
        for (size_t i = 0; i < ext_count; i++)
            free(ext_buf[i]);

        if (matched) return 0;
    }

    if (find_first_file(RETRO_EXT_PATH, out_path) == 0) return 0;

    LOG_ERROR(mux_module, "No matching content found inside archive: %s", archive_path);
    return -1;
}

static int find_entry_in_archive(const char *archive_path, char *out_entry) {
    struct archive *a = archive_read_new();
    archive_read_support_format_all(a);
    archive_read_support_filter_all(a);

    if (archive_read_open_filename(a, archive_path, 65536) != ARCHIVE_OK) {
        LOG_ERROR(mux_module, "Failed to open archive '%s': %s", archive_path, archive_error_string(a));
        archive_read_free(a);
        return -1;
    }

    char fallback_entry[256] = "";
    int has_fallback = 0;
    int found = -1;
    int named = 0;

    char stem[PATH_MAX];
    archive_stem(archive_path, stem, sizeof(stem));

    struct archive_entry *entry;
    while (next_entry(a, &entry)) {
        if (archive_entry_filetype(entry) != AE_IFREG) continue;

        const char *name = archive_entry_pathname(entry);
        if (!name) continue;

        if (is_patch_name(name)) {
            archive_read_free(a);
            return -1;
        }

        if (!has_fallback) {
            snprintf(fallback_entry, sizeof(fallback_entry), "%s", name);
            has_fallback = 1;
        }

        const char *dot = strrchr(name, '.');
        if (!dot || !current_core.valid_extensions || !current_core.valid_extensions[0]) continue;

        char list_copy[512];
        snprintf(list_copy, sizeof(list_copy), "%s", current_core.valid_extensions);

        char *saveptr = NULL;
        for (const char *tok = strtok_r(list_copy, "|", &saveptr); tok; tok = strtok_r(NULL, "|", &saveptr)) {
            if (strcasecmp(dot + 1, tok) == 0) {
                const int stem_match = name_matches_stem(name, stem);
                if (found != 0 || (stem_match && !named)) {
                    snprintf(out_entry, PATH_MAX, "%s", name);
                    found = 0;
                    named = stem_match;
                }
                break;
            }
        }
    }

    archive_read_free(a);

    if (found == 0) return 0;

    if (has_fallback) {
        snprintf(out_entry, PATH_MAX, "%s", fallback_entry);
        return 0;
    }

    LOG_ERROR(mux_module, "No files found inside archive: %s", archive_path);
    return -1;
}

static int read_whole_file(const char *path, void **out_data, size_t *out_size) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        LOG_ERROR(mux_module, "Failed to open extracted content: %s", path);
        return -1;
    }

    fseek(f, 0, SEEK_END);
    const long size = ftell(f);
    fseek(f, 0, SEEK_SET);

    if (size <= 0) {
        fclose(f);
        LOG_ERROR(mux_module, "Extracted content is empty: %s", path);
        return -1;
    }

    void *data = malloc((size_t) size);
    if (!data || fread(data, 1, (size_t) size, f) != (size_t) size) {
        fclose(f);
        free(data);
        LOG_ERROR(mux_module, "Failed to read extracted content: %s", path);
        return -1;
    }
    fclose(f);

    *out_data = data;
    *out_size = (size_t) size;
    return 0;
}

static int read_through(const int fd, const size_t size) {
    static char chunk[65536];
    size_t done = 0;

    while (done < size) {
        const ssize_t got = read(fd, chunk, sizeof(chunk));
        if (got <= 0) return 0;
        done += (size_t) got;
    }

    return 1;
}

static int map_whole_file(const char *path, struct content_block *block) {
    const int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;

    struct stat info;
    if (fstat(fd, &info) != 0 || info.st_size <= 0 || !read_through(fd, (size_t) info.st_size)) {
        close(fd);
        return -1;
    }

    const size_t page = (size_t) sysconf(_SC_PAGESIZE);
    const size_t size = (size_t) info.st_size;
    const size_t mapped = ((size + page - 1) & ~(page - 1)) + page;

    void *data = mmap(NULL, mapped, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (data == MAP_FAILED) {
        close(fd);
        return -1;
    }

    const int ok = mmap(data, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_FIXED, fd, 0) != MAP_FAILED;
    close(fd);

    if (!ok) {
        munmap(data, mapped);
        return -1;
    }

    *block = (struct content_block) {.data = data, .size = size, .mapped = mapped};
    return 0;
}

static int open_whole_file(const char *path, struct content_block *block) {
    if (map_whole_file(path, block) == 0) return 0;

    *block = (struct content_block) {0};
    return read_whole_file(path, &block->data, &block->size);
}

static int write_whole_file(const char *path, const void *data, const size_t size) {
    FILE *f = fopen(path, "wb");
    if (!f) {
        LOG_ERROR(mux_module, "Failed to create patched content file: %s", path);
        return -1;
    }

    const int ok = fwrite(data, 1, size, f) == size;
    fclose(f);

    if (!ok) {
        LOG_ERROR(mux_module, "Failed to write patched content: %s", path);
        return -1;
    }

    return 0;
}

static int write_patched_content(const void *data, const size_t size, const char *orig_path, char *out_path) {
    create_directories(RETRO_PAT_PATH, 0);

    const char *name = strrchr(orig_path, '/');
    name = name ? name + 1 : orig_path;
    const char *parts[] = {RETRO_PAT_PATH, name};
    if (!path_join_checked(out_path, PATH_MAX, parts, A_SIZE(parts))) return -1;

    return write_whole_file(out_path, data, size);
}

static int extension_list_contains(const char *extensions, const char *extension) {
    if (!extensions || !extension || !*extension) return 0;

    const char *entry = extensions;
    while (*entry) {
        const char *end = strchr(entry, '|');
        const size_t length = end ? (size_t) (end - entry) : strlen(entry);
        if (strlen(extension) == length && strncasecmp(entry, extension, length) == 0) return 1;
        if (!end) break;
        entry = end + 1;
    }

    return 0;
}

static int content_needs_fullpath(const char *path) {
    const char *extension = strrchr(path, '.');
    if (!extension || !extension[1] || !current_core.content_info_overrides) return current_core.need_fullpath;
    extension++;

    for (const struct retro_system_content_info_override *override = current_core.content_info_overrides;
         override->extensions; override++) {
        if (extension_list_contains(override->extensions, extension)) return override->need_fullpath;
    }

    return current_core.need_fullpath;
}

static int load_game_with_info(
    const struct retro_game_info *game, const char *full_path, const char *archive_path, const char *archive_file
) {
    memset(&game_info_ext, 0, sizeof(game_info_ext));
    game_info_full_path[0] = '\0';
    game_info_archive_path[0] = '\0';
    game_info_archive_file[0] = '\0';
    game_info_dir[0] = '\0';
    game_info_name[0] = '\0';
    game_info_extension[0] = '\0';

    const int in_archive = archive_path && *archive_path && archive_file && *archive_file;
    const char *identity_path = in_archive ? archive_file : full_path;
    const char *directory_path = in_archive ? archive_path : full_path;

    if (full_path && *full_path && !in_archive) {
        str_copy_checked(game_info_full_path, sizeof(game_info_full_path), full_path);
        game_info_ext.full_path = game_info_full_path;
    }
    if (in_archive) {
        str_copy_checked(game_info_archive_path, sizeof(game_info_archive_path), archive_path);
        str_copy_checked(game_info_archive_file, sizeof(game_info_archive_file), archive_file);
        game_info_ext.archive_path = game_info_archive_path;
        game_info_ext.archive_file = game_info_archive_file;
    }

    if (directory_path && *directory_path) {
        str_copy_checked(game_info_dir, sizeof(game_info_dir), directory_path);
        char *slash = strrchr(game_info_dir, '/');
        if (slash)
            *slash = '\0';
        else
            snprintf(game_info_dir, sizeof(game_info_dir), ".");
    }

    if (identity_path && *identity_path) {
        const char *base = strrchr(identity_path, '/');
        base = base ? base + 1 : identity_path;
        str_copy_checked(game_info_name, sizeof(game_info_name), base);
        char *dot = strrchr(game_info_name, '.');
        if (dot && dot[1]) {
            snprintf(game_info_extension, sizeof(game_info_extension), "%s", dot + 1);
            for (char *cursor = game_info_extension; *cursor; cursor++)
                if (*cursor >= 'A' && *cursor <= 'Z') *cursor = (char) (*cursor - 'A' + 'a');
            *dot = '\0';
        }
    }

    game_info_ext.dir = game_info_dir;
    game_info_ext.name = game_info_name;
    game_info_ext.ext = game_info_extension;
    game_info_ext.data = game->data;
    game_info_ext.size = game->size;
    game_info_ext.file_in_archive = in_archive;
    game_info_ext.persistent_data = false;

    current_core.game_info_ext = &game_info_ext;
    const int loaded = current_core.retro_load_game(game);
    current_core.game_info_ext = NULL;
    return loaded;
}

int core_load_content(const char *content_path) {
    if (!str_copy_checked(core_content_path, sizeof(core_content_path), content_path)
        || !str_copy_checked(core_resolved_content_path, sizeof(core_resolved_content_path), content_path)) {
        LOG_ERROR(mux_module, "Content path is too long");
        return -1;
    }
    core_active_patches[0] = '\0';
    core_active_patch_count = 0;
    if (dir_exist(RETRO_EXT_PATH)) remove_directory_recursive(RETRO_EXT_PATH);
    if (dir_exist(RETRO_PAT_PATH)) remove_directory_recursive(RETRO_PAT_PATH);

    // These archive extensions should be plenty but libarchive supports a
    // heck of a lot more than these, unfortunately no arj or ace!
    static const char *archive_exts[] = {".zip", ".7z", ".gz", ".tar", ".rar"};

    const char *ext = strrchr(content_path, '.');
    const int need_fullpath = content_needs_fullpath(content_path);
    int is_archive = 0;
    if (ext) {
        for (size_t i = 0; i < A_SIZE(archive_exts); i++) {
            if (strcasecmp(ext, archive_exts[i]) == 0) {
                is_archive = 1;
                break;
            }
        }
    }

    if (!is_archive || current_core.block_extract) {
        if (patch_exists(content_path)) {
            void *data = NULL;
            size_t size = 0;
            if (read_whole_file(content_path, &data, &size) != 0) return -1;

            core_active_patch_count =
                patch_apply(content_path, &data, &size, core_active_patches, sizeof(core_active_patches));

            struct retro_game_info game_info = {0};
            char patched_path[PATH_MAX] = "";

            if (need_fullpath) {
                if (write_patched_content(data, size, content_path, patched_path) != 0) {
                    free(data);
                    return -1;
                }
                game_info.path = patched_path;
            } else {
                game_info.data = data;
                game_info.size = size;
                game_info.path = content_path;
            }

            const int ok = load_game_with_info(&game_info, game_info.path, NULL, NULL);
            if (ok && !need_fullpath) {
                content_hold(&(struct content_block) {.data = data, .size = size});
            } else {
                free(data);
            }

            if (!ok) {
                LOG_ERROR(mux_module, "Core rejected patched content: %s", content_path);
                return -1;
            }

            snprintf(
                core_content_load_method, sizeof(core_content_load_method), "%s",
                lang.muxretro.information_screen.direct
            );
            LOG_SUCCESS(mux_module, "Content loaded (patched): %s", content_path);
            return 0;
        }

        if (subsystem_pending_count() > 0) {
            const int loaded = core_load_subsystem_content();
            if (loaded <= 0) return loaded;
        }

        struct retro_game_info game_info = {.path = content_path};
        struct content_block direct = {0};

        if (!need_fullpath) {
            if (open_whole_file(content_path, &direct) != 0) return -1;
            game_info.data = direct.data;
            game_info.size = direct.size;
        }

        const int ok = load_game_with_info(&game_info, content_path, NULL, NULL);
        if (ok) {
            content_hold(&direct);
        } else {
            content_drop(&direct);
        }

        if (!ok) {
            LOG_ERROR(mux_module, "Core rejected content: %s", content_path);
            if (environment_hw_render_refused())
                LOG_ERROR(mux_module, "This core has no software renderer, set Game Renderer back to Hardware");
            return -1;
        }
        snprintf(
            core_content_load_method, sizeof(core_content_load_method), "%s", lang.muxretro.information_screen.direct
        );
        LOG_SUCCESS(mux_module, "Content loaded: %s", content_path);
        return 0;
    }

    const int has_patch = patch_exists(content_path);
    char resolved_path[PATH_MAX] = "";

    if (!has_patch && need_fullpath && vfs_bridge_is_active()) {
        char entry_name[PATH_MAX];
        if (find_entry_in_archive(content_path, entry_name) == 0) {
            if (!str_format_checked(resolved_path, sizeof(resolved_path), "%s#%s", content_path, entry_name)) {
                LOG_ERROR(mux_module, "Archive entry path is too long");
                return -1;
            }

            const struct retro_game_info game_info = {.path = resolved_path};
            if (load_game_with_info(&game_info, NULL, content_path, entry_name)) {
                const char *method = vfs_bridge_archive_mode() == vfs_archive_streamed
                                         ? lang.muxretro.information_screen.vfs_stream
                                         : lang.muxretro.information_screen.extracted;

                snprintf(core_content_load_method, sizeof(core_content_load_method), "%s", method);
                if (!str_copy_checked(core_resolved_content_path, sizeof(core_resolved_content_path), resolved_path))
                    return -1;
                LOG_SUCCESS(mux_module, "Content loaded: %s", content_path);
                return 0;
            }

            LOG_WARN(mux_module, "Core rejected VFS-streamed archive, falling back to extraction: %s", content_path);
            resolved_path[0] = '\0';

            if (reopen_core() != 0) return -1;
        }
    }

    if (find_content_in_archive(content_path, resolved_path) != 0) return -1;

    const char *patch_base = has_patch ? content_path : resolved_path;
    const int use_patch = has_patch || patch_exists(resolved_path);

    struct retro_game_info game_info = {0};
    struct content_block unpacked = {0};

    if (use_patch) {
        if (read_whole_file(resolved_path, &unpacked.data, &unpacked.size) != 0) return -1;
        core_active_patch_count =
            patch_apply(patch_base, &unpacked.data, &unpacked.size, core_active_patches, sizeof(core_active_patches));
    } else if (!need_fullpath) {
        if (open_whole_file(resolved_path, &unpacked) != 0) return -1;
    }

    if (need_fullpath) {
        if (use_patch) {
            const int written = write_whole_file(resolved_path, unpacked.data, unpacked.size);
            content_drop(&unpacked);
            if (written != 0) return -1;
            unpacked = (struct content_block) {0};
        }
        game_info.path = resolved_path;
    } else {
        game_info.data = unpacked.data;
        game_info.size = unpacked.size;
        game_info.path = resolved_path;
    }

    const int ok = load_game_with_info(&game_info, resolved_path, NULL, NULL);

    // Achievements identify what is actually running, and a patched ROM only exists in memory
    if (ok && use_patch && unpacked.data && device.board.has_network) {
        cheevo_set_content_data(unpacked.data, unpacked.size);
        unpacked = (struct content_block) {0};
    }
    if (ok && !need_fullpath) {
        content_hold(&unpacked);
    } else {
        content_drop(&unpacked);
    }

    if (!ok) {
        LOG_ERROR(mux_module, "Core rejected content: %s", content_path);
        if (environment_hw_render_refused())
            LOG_ERROR(mux_module, "This core has no software renderer, set Game Renderer back to Hardware");
        return -1;
    }

    snprintf(
        core_content_load_method, sizeof(core_content_load_method), "%s", lang.muxretro.information_screen.extracted
    );
    if (!str_copy_checked(core_resolved_content_path, sizeof(core_resolved_content_path), resolved_path)) return -1;
    LOG_SUCCESS(mux_module, "Content loaded: %s", content_path);
    return 0;
}

int core_cached_system_info(struct retro_system_info *info) {
    if (!info || !information_cache.system_valid) return 0;
    *info = information_cache.system;
    return 1;
}

int core_cached_system_av_info(struct retro_system_av_info *info) {
    if (!info || !information_cache.av_valid) return 0;
    *info = information_cache.av;
    return 1;
}

int core_cached_api_version(unsigned *version) {
    if (!version || !information_cache.api_valid) return 0;
    *version = information_cache.api_version;
    return 1;
}

void core_cache_system_av_info(const struct retro_system_av_info *info) {
    if (!info) return;
    information_cache.av = *info;
    information_cache.av_valid = 1;
}

void core_cache_save_memory_size(const size_t size) {
    information_cache.save_memory_size = size;
}

size_t core_cached_save_memory_size(void) {
    return information_cache.save_memory_size;
}

void core_cache_disc_count(const int count) {
    information_cache.disc_count = count > 0 ? count : 0;
}

int core_cached_disc_count(void) {
    return information_cache.disc_count;
}

void core_prepare_content_unload(void) {
    if (!current_core.handle || strcmp(information_cache.library_name, "PPSSPP") != 0) return;

    const unsigned char *use_emu_thread = dlsym(current_core.handle, "_ZN8Libretro12useEmuThreadE");
    const int *emu_thread_state = dlsym(current_core.handle, "_ZN8Libretro14emuThreadStateE");
    void (*emu_thread_start)(void) = NULL;
    void (*emu_thread_stop)(void) = NULL;
    MUOS_FUNCTION_ASSIGN(emu_thread_start, dlsym(current_core.handle, "_ZN8Libretro14EmuThreadStartEv"));
    MUOS_FUNCTION_ASSIGN(emu_thread_stop, dlsym(current_core.handle, "_ZN8Libretro13EmuThreadStopEv"));

    if (!use_emu_thread || !*use_emu_thread || !emu_thread_state || !emu_thread_start || !emu_thread_stop) return;

    enum {
        ppsspp_thread_disabled,
        ppsspp_thread_start_requested,
        ppsspp_thread_running,
        ppsspp_thread_pause_requested,
        ppsspp_thread_paused,
        ppsspp_thread_quit_requested,
        ppsspp_thread_stopped,
    };

    int resumed = 0;
    LOG_DEBUG(mux_module, "PPSSPP worker unload state=%d", __atomic_load_n(emu_thread_state, __ATOMIC_ACQUIRE));
    for (int wait_ms = 0; wait_ms < 100; wait_ms++) {
        const int state = __atomic_load_n(emu_thread_state, __ATOMIC_ACQUIRE);
        if (state == ppsspp_thread_running) {
            hw_render_bridge_enter_core_call();
            emu_thread_stop();
            hw_render_bridge_exit_core_call();
            LOG_DEBUG(mux_module, "PPSSPP worker joined before content unload");
            return;
        }
        if (state == ppsspp_thread_paused && !resumed) {
            hw_render_bridge_enter_core_call();
            emu_thread_start();
            hw_render_bridge_exit_core_call();
            resumed = 1;
        } else if (state == ppsspp_thread_disabled || state == ppsspp_thread_stopped) {
            return;
        } else if (state != ppsspp_thread_start_requested && state != ppsspp_thread_pause_requested
                   && state != ppsspp_thread_quit_requested) {
            LOG_WARN(mux_module, "PPSSPP worker has unknown unload state %d", state);
            return;
        }
        usleep(1000);
    }

    LOG_WARN(mux_module, "PPSSPP worker did not reach a stoppable state before unload");
}

void core_unload_content(void) {
    environment_disable_audio_callback();
    if (current_core.retro_unload_game) {
        hw_render_bridge_enter_core_call();
        current_core.retro_unload_game();
        hw_render_bridge_exit_core_call();
    }
    environment_clear_audio_callback();
    core_input_meta_clear();
    content_release();
}

void core_unload(void) {
    if (!current_core.initialised) return;

    if (current_core.retro_deinit) current_core.retro_deinit();
    perf_interface_reset();
    if (current_core.handle) dlclose(current_core.handle);

    memset(&current_core, 0, sizeof(current_core));
    core_input_meta_clear();
}

int core_load_subsystem_content(void) {
    const int entry = subsystem_pending_entry();
    const int count = subsystem_pending_count();

    if (entry < 0 || count <= 0) return 0;
    if (!current_core.retro_load_game_special) {
        LOG_ERROR(mux_module, "Core has no subsystem support but a subsystem launch was requested");
        return -1;
    }

    const struct subsystem_entry *chosen = &subsystem_list[entry];

    struct retro_game_info info[SUBSYSTEM_ROM_MAX] = {0};
    struct content_block data[SUBSYSTEM_ROM_MAX] = {0};

    for (int i = 0; i < count; i++) {
        info[i].path = subsystem_pending_path(i);

        if (current_core.need_fullpath) continue;

        if (open_whole_file(info[i].path, &data[i]) != 0) {
            LOG_ERROR(mux_module, "Could not read subsystem file: %s", info[i].path);
            for (int f = 0; f < i; f++)
                content_drop(&data[f]);
            return -1;
        }

        info[i].data = data[i].data;
        info[i].size = data[i].size;
    }

    const int ok = current_core.retro_load_game_special(chosen->id, info, (size_t) count);

    for (int i = 0; i < count; i++) {
        if (ok) {
            content_hold(&data[i]);
        } else {
            content_drop(&data[i]);
        }
    }

    if (!ok) {
        LOG_ERROR(mux_module, "Core rejected the '%s' subsystem content", chosen->ident);
        return -1;
    }

    LOG_INFO(mux_module, "Loaded %d file(s) through the '%s' subsystem", count, chosen->ident);
    return 1;
}
