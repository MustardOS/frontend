#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <fnmatch.h>
#include <getopt.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/prctl.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include <sys/vfs.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include <common/base/options.h>
#include <common/base/totp.h>
#include <common/base/image_ext.h>
#include <common/content/core/state_preview.h>
#include <common/content/lookup.h>
#include <common/storage/mount.h>
#include <miniz/miniz.h>
#include <common/storage/fileio.h>

#define MUWEB_VERSION "0.1.0"

#define MUWEB_MAX_CONNECTIONS     24
#define MUWEB_HEADER_LIMIT        (16 * 1024)
#define MUWEB_UPLOAD_LIMIT        (32 * 1024 * 1024)
#define MUWEB_LIVE_MAX            2
#define MUWEB_IDLE_SECONDS        30
#define MUWEB_UPLOAD_IDLE_SECONDS 120
#define MUWEB_SEND_CHUNK          (64 * 1024)
#define MUWEB_SCAN_DEPTH          8

#define MUWEB_CONTENT_SECONDS 60
#define MUWEB_CONTENT_DEPTH   6

#define MUWEB_CONTENT_ROOTS 4
#define MUWEB_FILE_ROOTS    5
#define MUWEB_ARCHIVE_ITEMS 4096
#define MUWEB_ARCHIVE_JOBS  2
#define MUWEB_ARCHIVE_TTL   3600

struct file_root {
    char id[16];
    char label[32];
    char path[PATH_MAX];
    int removable;
    int protected;
};

static struct file_root file_roots[MUWEB_FILE_ROOTS];
static size_t file_root_count = 0;
static size_t file_upload_count = 0;

static const char *const catalogue_types[] = {"box", "grid", "preview", "splash", "text", "manual", "overlay/base"};
#define CATALOGUE_TYPE_COUNT (sizeof(catalogue_types) / sizeof(catalogue_types[0]))
void *mux_malloc(const size_t size) {
    void *memory = malloc(size);
    if (!memory && size) {
        fprintf(stderr, "muweb: out of memory (%zu bytes)\n", size);
        abort();
    }
    return memory;
}

static volatile sig_atomic_t running = 1;

static char web_root[PATH_MAX];
static char catalogue_root[PATH_MAX];
static char pickles_root[PATH_MAX];
static char storage_root[PATH_MAX];
static char share_root[PATH_MAX];
static char info_root[PATH_MAX];
static char history_root[PATH_MAX];
static char screen_script[PATH_MAX];
static char device_script[PATH_MAX];
static char screen_image[PATH_MAX];
static long screen_interval = 0;
static char screen_live[PATH_MAX];
static int screen_live_fps = 0;
static int screen_live_quality = 0;
static pid_t screen_live_pids[MUWEB_LIVE_MAX];
static char screen_audio[PATH_MAX];
static int screen_audio_rate = 24000;
static pid_t screen_audio_pids[MUWEB_LIVE_MAX];
static int screen_public = 0;
static struct timespec screen_requested;
static int screen_wanted;
static int remote_input = 0;
static int remote_input_public = 0;
static int remote_sticks = 0;
static int remote_local_priority = 0;

#define LOCAL_INPUT_ACTIVITY "/run/muinput/local_activity"
#define LOCAL_INPUT_LOCK_MS  1800

static int local_input_active(void) {
    FILE *file = fopen(LOCAL_INPUT_ACTIVITY, "r");
    if (!file) return 0;

    long long activity = 0;
    const int valid = fscanf(file, "%lld", &activity) == 1;
    fclose(file);
    if (!valid) return 0;

    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) return 0;
    const long long current = (long long) now.tv_sec * 1000 + now.tv_nsec / 1000000;
    return activity <= current && current - activity < LOCAL_INPUT_LOCK_MS;
}
static int screen_manual = 0;
static int screen_rotate = 0;
static int remote_socket = -1;
static struct timespec remote_level_at[2];
static char collection_root[PATH_MAX];
static char content_roots[MUWEB_CONTENT_ROOTS][PATH_MAX];
static size_t content_root_count = 0;
static int read_only = 0;
static int public_lists = 0;
static int verbose = 0;

static unsigned char code_secret[TOTP_SECRET_SIZE];
static int code_required = 0;

#define MUWEB_SESSION_SLOTS 4
#define MUWEB_SESSION_IDLE  1800
#define MUWEB_TOKEN_BYTES   16
#define MUWEB_TOKEN_TEXT    (MUWEB_TOKEN_BYTES * 2 + 1)

struct session {
    char token[MUWEB_TOKEN_TEXT];
    time_t expires;
};

static struct session sessions[MUWEB_SESSION_SLOTS];

#define MUWEB_PASS_SECONDS 600

static struct {
    char token[MUWEB_TOKEN_TEXT];
    char path[PATH_MAX];
    time_t expires;
} file_pass;

#define MUWEB_LIMIT_SLOTS     32
#define MUWEB_LIMIT_FAILURES  5
#define MUWEB_LIMIT_GLOBAL    30
#define MUWEB_LIMIT_WINDOW    60
#define MUWEB_LIMIT_LOCK_MAX  900
#define MUWEB_LIMIT_BOOT      50
#define MUWEB_LIMIT_BOOT_PATH "/run/muos/muweb_code_failures"

struct code_limit {
    unsigned char address[16];
    int failures;
    int lockouts;
    time_t window_start;
    time_t locked_until;
    time_t last_seen;
};

static struct code_limit code_limits[MUWEB_LIMIT_SLOTS];
static int code_global_failures = 0;
static time_t code_global_window = 0;
static long code_boot_failures = -1;

static void signal_handler(const int signal_number) {
    (void) signal_number;
    running = 0;
}

static void log_verbose(const char *format, ...) {
    if (!verbose) return;
    va_list arguments;
    va_start(arguments, format);
    vfprintf(stderr, format, arguments);
    va_end(arguments);
    fputc('\n', stderr);
}

struct buffer {
    char *data;
    size_t length;
    size_t capacity;
};

static int buffer_reserve(struct buffer *buffer, const size_t extra) {
    if (extra > SIZE_MAX - buffer->length - 1) return 0;
    if (buffer->length + extra + 1 <= buffer->capacity) return 1;

    size_t capacity = buffer->capacity ? buffer->capacity : 1024;
    while (capacity < buffer->length + extra + 1) {
        if (capacity > SIZE_MAX / 2) return 0;
        capacity *= 2;
    }

    char *data = realloc(buffer->data, capacity);
    if (!data) return 0;

    buffer->data = data;
    buffer->capacity = capacity;
    return 1;
}

static int buffer_append(struct buffer *buffer, const char *text, const size_t length) {
    if (!buffer_reserve(buffer, length)) return 0;
    memcpy(buffer->data + buffer->length, text, length);
    buffer->length += length;
    buffer->data[buffer->length] = '\0';
    return 1;
}

static int buffer_puts(struct buffer *buffer, const char *text) {
    return buffer_append(buffer, text, strlen(text));
}

static int buffer_printf(struct buffer *buffer, const char *format, ...) {
    va_list arguments;
    va_start(arguments, format);
    char stack[512];
    const int needed = vsnprintf(stack, sizeof(stack), format, arguments);
    va_end(arguments);

    if (needed < 0) return 0;
    if ((size_t) needed < sizeof(stack)) return buffer_append(buffer, stack, (size_t) needed);

    if (!buffer_reserve(buffer, (size_t) needed)) return 0;
    va_start(arguments, format);
    vsnprintf(buffer->data + buffer->length, (size_t) needed + 1, format, arguments);
    va_end(arguments);
    buffer->length += (size_t) needed;
    return 1;
}

static void buffer_free(struct buffer *buffer) {
    free(buffer->data);
    buffer->data = NULL;
    buffer->length = 0;
    buffer->capacity = 0;
}

#define MUWEB_CACHE_SECONDS 15

struct cached {
    struct buffer body;
    time_t made;
};

static struct cached catalogue_cache;
static struct cached pickles_cache;
static struct cached content_cache;

static struct cached folder_cache;
static char folder_cached_name[PATH_MAX];

static int cache_fresh(const struct cached *cache) {
    return cache->body.length > 0 && time(NULL) - cache->made < MUWEB_CACHE_SECONDS;
}

static void cache_store(struct cached *cache, const struct buffer *body) {
    cache->body.length = 0;
    if (buffer_append(&cache->body, body->data ? body->data : "", body->length))
        cache->made = time(NULL);
    else
        cache->body.length = 0;
}

static void cache_drop(void) {
    catalogue_cache.body.length = 0;
    pickles_cache.body.length = 0;
    content_cache.body.length = 0;
    folder_cache.body.length = 0;
    folder_cached_name[0] = '\0';
}

static int json_string(struct buffer *buffer, const char *value) {
    if (!buffer_puts(buffer, "\"")) return 0;
    for (const unsigned char *p = (const unsigned char *) (value ? value : ""); *p; ++p) {
        switch (*p) {
            case '"':
                if (!buffer_puts(buffer, "\\\"")) return 0;
                break;
            case '\\':
                if (!buffer_puts(buffer, "\\\\")) return 0;
                break;
            case '\n':
                if (!buffer_puts(buffer, "\\n")) return 0;
                break;
            case '\r':
                if (!buffer_puts(buffer, "\\r")) return 0;
                break;
            case '\t':
                if (!buffer_puts(buffer, "\\t")) return 0;
                break;
            default:
                if (*p < 0x20) {
                    if (!buffer_printf(buffer, "\\u%04x", *p)) return 0;
                } else if (!buffer_append(buffer, (const char *) p, 1)) {
                    return 0;
                }
                break;
        }
    }
    return buffer_puts(buffer, "\"");
}

static int json_field(struct buffer *buffer, const char *key, const char *value) {
    return json_string(buffer, key) && buffer_puts(buffer, ":") && json_string(buffer, value);
}

static int json_number(struct buffer *buffer, const char *key, const long long value) {
    return json_string(buffer, key) && buffer_printf(buffer, ":%lld", value);
}

static int space_json(struct buffer *out, const char *key, const char *path) {
    struct statvfs info;
    if (!path || !path[0] || statvfs(path, &info) < 0) return 1;

    const unsigned long long unit = info.f_frsize ? info.f_frsize : info.f_bsize;
    const unsigned long long total = (unsigned long long) info.f_blocks * unit;
    const unsigned long long free_space = (unsigned long long) info.f_bavail * unit;

    const unsigned long long used = ((unsigned long long) info.f_blocks - info.f_bfree) * unit;

    return buffer_printf(out, "\"%s\":{\"total\":%llu,\"free\":%llu,\"used\":%llu},", key, total, free_space, used);
}

static int string_array_add(char ***items, size_t *count, size_t *capacity, const char *value) {
    if (*count == *capacity) {
        const size_t next = *capacity ? *capacity * 2 : 64;
        char **grown = realloc(*items, next * sizeof(char *));
        if (!grown) return 0;
        *items = grown;
        *capacity = next;
    }

    char *copy = strdup(value);
    if (!copy) return 0;

    (*items)[(*count)++] = copy;
    return 1;
}

static void string_array_free(char **items, const size_t count) {
    for (size_t i = 0; i < count; ++i)
        free(items[i]);
    free(items);
}

static int string_compare(const void *left, const void *right) {
    return strcmp(*(const char *const *) left, *(const char *const *) right);
}

static size_t string_array_dedupe(char **items, const size_t count) {
    if (count < 2) return count;

    qsort(items, count, sizeof(char *), string_compare);

    size_t unique = 1;
    for (size_t i = 1; i < count; ++i) {
        if (strcmp(items[i], items[unique - 1]) == 0) {
            free(items[i]);
            continue;
        }
        items[unique++] = items[i];
    }
    return unique;
}

static void strip_extension(char *name) {
    char *dot = strrchr(name, '.');
    if (dot && dot != name) *dot = '\0';
}

static const char *file_extension(const char *name) {
    const char *dot = strrchr(name, '.');
    return dot && dot != name ? dot + 1 : "";
}

static int url_decode(const char *source, char *out, const size_t out_size) {
    size_t written = 0;
    for (const char *p = source; *p; ++p) {
        if (written + 1 >= out_size) return 0;

        if (*p == '%') {
            if (!p[1] || !p[2] || !isxdigit((unsigned char) p[1]) || !isxdigit((unsigned char) p[2])) return 0;
            const char hex[3] = {p[1], p[2], '\0'};
            const long value = strtol(hex, NULL, 16);
            if (value == 0) return 0;
            out[written++] = (char) value;
            p += 2;
        } else {
            out[written++] = *p;
        }
    }

    out[written] = '\0';
    return 1;
}

static int safe_relative_path(const char *relative) {
    if (!relative || !*relative || *relative == '/') return 0;
    if (strlen(relative) >= PATH_MAX - 1) return 0;

    const char *segment = relative;
    while (*segment) {
        const char *end = strchr(segment, '/');
        const size_t length = end ? (size_t) (end - segment) : strlen(segment);

        if (length == 0 || (length == 1 && segment[0] == '.')
            || (length == 2 && segment[0] == '.' && segment[1] == '.'))
            return 0;
        for (size_t i = 0; i < length; ++i) {
            if (segment[i] == '\\' || (unsigned char) segment[i] < 0x20) return 0;
        }

        if (!end) break;
        segment = end + 1;
    }
    return 1;
}

static int join_path(char *out, const size_t out_size, const char *base, const char *relative) {
    const int written =
        relative && *relative ? snprintf(out, out_size, "%s/%s", base, relative) : snprintf(out, out_size, "%s", base);
    return written > 0 && (size_t) written < out_size;
}

static int resolve_within(const char *root, const char *relative, char *out, const size_t out_size) {
    if (relative && *relative && !safe_relative_path(relative)) return 0;

    char candidate[PATH_MAX];
    if (!join_path(candidate, sizeof(candidate), root, relative)) return 0;

    char resolved[PATH_MAX];
    if (!realpath(candidate, resolved)) return 0;

    char resolved_root[PATH_MAX];
    if (!realpath(root, resolved_root)) return 0;

    const size_t root_length = strlen(resolved_root);
    if (strncmp(resolved, resolved_root, root_length) != 0) return 0;
    if (resolved[root_length] != '\0' && resolved[root_length] != '/') return 0;

    const int written = snprintf(out, out_size, "%s", resolved);
    return written > 0 && (size_t) written < out_size;
}

static int make_directories(const char *path) {
    char working[PATH_MAX];
    const int written = snprintf(working, sizeof(working), "%s", path);
    if (written < 0 || (size_t) written >= sizeof(working)) return 0;

    for (char *p = working + 1; *p; ++p) {
        if (*p != '/') continue;
        *p = '\0';
        if (mkdir(working, 0755) < 0 && errno != EEXIST) return 0;
        *p = '/';
    }
    return mkdir(working, 0755) == 0 || errno == EEXIST;
}

static int make_directories_within(const char *root, const char *relative) {
    char working[PATH_MAX];
    const int written = snprintf(working, sizeof(working), "%s", relative);
    if (written < 1 || (size_t) written >= sizeof(working)) return 0;

    int descriptor = open(root, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (descriptor < 0) return 0;

    char *state = NULL;
    char *segment = strtok_r(working, "/", &state);
    while (segment) {
        if (mkdirat(descriptor, segment, 0755) < 0 && errno != EEXIST) {
            close(descriptor);
            return 0;
        }
        const int child = openat(descriptor, segment, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        close(descriptor);
        if (child < 0) return 0;
        descriptor = child;
        segment = strtok_r(NULL, "/", &state);
    }

    close(descriptor);
    return 1;
}

static int
resolve_target(const char *root, const char *relative, const int create_parents, char *out, const size_t out_size) {
    if (!safe_relative_path(relative)) return 0;

    char parent_relative[PATH_MAX];
    const char *leaf = strrchr(relative, '/');

    if (leaf) {
        const size_t parent_length = (size_t) (leaf - relative);
        if (parent_length >= sizeof(parent_relative)) return 0;
        memcpy(parent_relative, relative, parent_length);
        parent_relative[parent_length] = '\0';
        leaf += 1;
    } else {
        parent_relative[0] = '\0';
        leaf = relative;
    }

    if (create_parents && parent_relative[0] && !make_directories_within(root, parent_relative)) return 0;

    char parent_resolved[PATH_MAX];
    if (!resolve_within(root, parent_relative[0] ? parent_relative : NULL, parent_resolved, sizeof(parent_resolved)))
        return 0;

    const int written = snprintf(out, out_size, "%s/%s", parent_resolved, leaf);
    return written > 0 && (size_t) written < out_size;
}

static void drop_checksum(const char *path) {
    char sum[PATH_MAX];
    if ((size_t) snprintf(sum, sizeof(sum), "%s.sum", path) < sizeof(sum)) unlink(sum);
}

static int write_file_atomic(const char *path, const char *data, const size_t length) {
    char temporary[PATH_MAX];
    const int written = snprintf(temporary, sizeof(temporary), "%s.tmp", path);
    if (written < 0 || (size_t) written >= sizeof(temporary)) return 0;

    unlink(temporary);
    const int descriptor = open(temporary, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0644);
    if (descriptor < 0) return 0;

    mode_t mode = 0644;
    struct stat existing;
    if (lstat(path, &existing) == 0 && S_ISREG(existing.st_mode)) mode = existing.st_mode & 0777;
    if (fchmod(descriptor, mode) < 0) {
        close(descriptor);
        unlink(temporary);
        return 0;
    }

    size_t offset = 0;
    while (offset < length) {
        const ssize_t chunk = write(descriptor, data + offset, length - offset);
        if (chunk <= 0) {
            if (errno == EINTR) continue;
            close(descriptor);
            unlink(temporary);
            return 0;
        }
        offset += (size_t) chunk;
    }

    if (fsync(descriptor) < 0 || close(descriptor) < 0) {
        unlink(temporary);
        return 0;
    }

    if (file_rename(temporary, path) < 0) {
        unlink(temporary);
        return 0;
    }
    return 1;
}

static int read_whole_file(const char *path, struct buffer *out) {
    const int descriptor = open(path, O_RDONLY | O_CLOEXEC);
    if (descriptor < 0) return 0;

    char chunk[65536];
    for (;;) {
        const ssize_t got = read(descriptor, chunk, sizeof(chunk));
        if (got == 0) break;
        if (got < 0) {
            if (errno == EINTR) continue;
            close(descriptor);
            return 0;
        }
        if (out->length + (size_t) got > MUWEB_UPLOAD_LIMIT || !buffer_append(out, chunk, (size_t) got)) {
            close(descriptor);
            return 0;
        }
    }

    close(descriptor);
    return 1;
}

static const char *mime_for(const char *name) {
    static const struct {
        const char *extension;
        const char *type;
    } table[] = {
        {"html", "text/html; charset=utf-8"},
        {"css", "text/css; charset=utf-8"},
        {"js", "text/javascript; charset=utf-8"},
        {"json", "application/json"},
        {"svg", "image/svg+xml"},
        {"png", "image/png"},
        {"apng", "image/apng"},
        {"jpg", "image/jpeg"},
        {"jpeg", "image/jpeg"},
        {"webp", "image/webp"},
        {"woff2", "font/woff2"},
        {"avif", "image/avif"},
        {"qoi", "image/qoi"},
        {"tga", "image/x-targa"},
        {"gif", "image/gif"},
        {"bmp", "image/bmp"},
        {"pcx", "image/x-pcx"},
        {"txt", "text/plain; charset=utf-8"},
        {"conf", "text/plain; charset=utf-8"},
        {"pdf", "application/pdf"},
        {"mp4", "video/mp4"},
        {"webm", "video/webm"},
        {"ini", "text/plain; charset=utf-8"},
        {"state", "application/octet-stream"},
        {"srm", "application/octet-stream"}
    };

    const char *extension = file_extension(name);
    for (size_t i = 0; i < sizeof(table) / sizeof(table[0]); ++i) {
        if (strcasecmp(extension, table[i].extension) == 0) return table[i].type;
    }
    return "application/octet-stream";
}

static int upload_extension_allowed(const char *type, const char *leaf) {
    const char *extension = file_extension(leaf);

    if (strcasecmp(extension, "conf") == 0
        && (strcmp(type, "box") == 0 || strcmp(type, "preview") == 0 || strcmp(type, "splash") == 0)
        && (strncmp(leaf, "_edit/", 6) == 0 || strstr(leaf, "/_edit/") != NULL))
        return 1;
    if (strcasecmp(extension, "mp4") == 0)
        return strcmp(type, "box") == 0 || strcmp(type, "preview") == 0 || strcmp(type, "splash") == 0;

    if (strcmp(type, "text") == 0 || strcmp(type, "manual") == 0) return strcasecmp(extension, "txt") == 0;
    if (strncmp(type, "overlay/", 8) == 0) return is_overlay_ext(extension);
    return is_image_ext(extension);
}

struct content_item {
    char stem[NAME_MAX + 1];
    char catalogue[NAME_MAX + 1];
    int folder;
};

struct content_folder {
    char name[NAME_MAX + 1];
    char catalogue[NAME_MAX + 1];
    struct content_item *items;
    size_t count;
    size_t capacity;
};

static struct content_folder *content_folders = NULL;
static size_t content_folder_count = 0;
static size_t content_folder_capacity = 0;
static time_t content_made = 0;
static const struct content_item **content_lookup = NULL;
static size_t content_lookup_count = 0;

struct assign_entry {
    char key[NAME_MAX + 1];
    char catalogue[NAME_MAX + 1];
};

static struct assign_entry *assign_entries = NULL;
static size_t assign_count = 0;

static char **skip_patterns = NULL;
static size_t skip_pattern_count = 0;
static size_t skip_pattern_capacity = 0;

static void lowercase(char *text) {
    for (; *text; ++text)
        *text = (char) tolower((unsigned char) *text);
}

static void assign_key(const char *name, char *out, const size_t out_size) {
    size_t written = 0;

    for (const char *read = name; *read && written + 1 < out_size; ++read) {
        if (*read == ' ' || *read == '-' || *read == '_' || *read == '+') continue;
        out[written++] = (char) tolower((unsigned char) *read);
    }

    out[written] = '\0';
}

static const char *json_scan_string(const char *cursor, char *out, const size_t out_size) {
    while (*cursor && *cursor != '"') {
        if (*cursor == '}' || *cursor == ']') return NULL;
        ++cursor;
    }
    if (*cursor != '"') return NULL;
    ++cursor;

    size_t written = 0;
    while (*cursor && *cursor != '"') {
        char character = *cursor++;

        if (character == '\\' && *cursor) {
            const char escape = *cursor++;
            switch (escape) {
                case 'n':
                    character = '\n';
                    break;
                case 't':
                    character = '\t';
                    break;
                case 'r':
                    character = '\r';
                    break;
                case 'b':
                    character = '\b';
                    break;
                case 'f':
                    character = '\f';
                    break;
                case 'u': {
                    unsigned value = 0;
                    for (int digit = 0; digit < 4 && isxdigit((unsigned char) *cursor); ++digit) {
                        const char hex = *cursor++;
                        value = value * 16
                                + (unsigned) (isdigit((unsigned char) hex) ? hex - '0'
                                                                           : tolower((unsigned char) hex) - 'a' + 10);
                    }
                    character = value && value < 0x80 ? (char) value : '?';
                    break;
                }
                default:
                    character = escape;
                    break;
            }
        }

        if (written + 1 < out_size) out[written++] = character;
    }

    if (*cursor != '"') return NULL;
    out[written] = '\0';
    return cursor + 1;
}

static void assign_free(void) {
    free(assign_entries);
    assign_entries = NULL;
    assign_count = 0;
}

static void assign_load(void) {
    assign_free();
    if (!info_root[0]) return;

    char path[PATH_MAX];
    if ((size_t) snprintf(path, sizeof(path), "%s/manifest/assign.json", info_root) >= sizeof(path)) return;

    struct buffer text = {0};
    if (!read_whole_file(path, &text) || !text.data) {
        buffer_free(&text);
        return;
    }

    const char *cursor = strchr(text.data, '{');
    size_t capacity = 0;

    while (cursor) {
        char key[NAME_MAX + 1];
        char value[NAME_MAX + 1];

        cursor = json_scan_string(cursor, key, sizeof(key));
        if (!cursor) break;
        cursor = json_scan_string(cursor, value, sizeof(value));
        if (!cursor) break;
        if (!key[0] || !value[0]) continue;

        if (assign_count == capacity) {
            const size_t next = capacity ? capacity * 2 : 32;
            struct assign_entry *grown = realloc(assign_entries, next * sizeof(*grown));
            if (!grown) break;
            assign_entries = grown;
            capacity = next;
        }

        assign_key(key, assign_entries[assign_count].key, sizeof(assign_entries[assign_count].key));
        snprintf(assign_entries[assign_count].catalogue, sizeof(assign_entries[assign_count].catalogue), "%s", value);
        assign_count += 1;
    }

    buffer_free(&text);
    log_verbose("assign.json: %zu directory names mapped", assign_count);
}

static const char *assign_lookup(const char *directory_name) {
    char key[NAME_MAX + 1];
    assign_key(directory_name, key, sizeof(key));

    for (size_t i = 0; i < assign_count; ++i)
        if (strcmp(assign_entries[i].key, key) == 0) return assign_entries[i].catalogue;

    return NULL;
}

static void skip_free(void) {
    string_array_free(skip_patterns, skip_pattern_count);
    skip_patterns = NULL;
    skip_pattern_count = 0;
    skip_pattern_capacity = 0;
}

static void skip_load(void) {
    skip_free();
    if (!info_root[0]) return;

    char path[PATH_MAX];
    if ((size_t) snprintf(path, sizeof(path), "%s/skip.ini", info_root) >= sizeof(path)) return;

    struct buffer text = {0};
    if (!read_whole_file(path, &text) || !text.data) {
        buffer_free(&text);
        return;
    }

    for (char *line = text.data, *next; line && *line; line = next) {
        next = strchr(line, '\n');
        if (next) *next++ = '\0';

        size_t length = strlen(line);
        while (length && (line[length - 1] == '\r' || line[length - 1] == ' '))
            line[--length] = '\0';
        if (!length || line[0] == '#') continue;

        lowercase(line);
        string_array_add(&skip_patterns, &skip_pattern_count, &skip_pattern_capacity, line);
    }

    buffer_free(&text);
    log_verbose("skip.ini: %zu patterns", skip_pattern_count);
}

static int should_skip(const char *name, const int is_directory) {
    char folded[NAME_MAX + 1];
    snprintf(folded, sizeof(folded), "%s", name);
    lowercase(folded);

    for (size_t i = 0; i < skip_pattern_count; ++i) {
        const char *pattern = skip_patterns[i];
        int directory_only = 0;

        if (*pattern == '/') {
            directory_only = 1;
            ++pattern;
            if (!*pattern) continue;
        }

        if (directory_only && !is_directory) continue;
        if (fnmatch(pattern, folded, 0) == 0) return 1;
    }

    return 0;
}

#define CATALOGUE_FOLDER "Folder"

static void content_free(void) {
    for (size_t i = 0; i < content_folder_count; ++i)
        free(content_folders[i].items);

    free(content_folders);
    content_folders = NULL;
    free(content_lookup);
    content_lookup = NULL;
    content_lookup_count = 0;
    content_folder_count = 0;
    content_folder_capacity = 0;
    content_made = 0;
}

static struct content_folder *content_folder_for(const char *name) {
    for (size_t i = 0; i < content_folder_count; ++i)
        if (strcmp(content_folders[i].name, name) == 0) return &content_folders[i];

    if (content_folder_count == content_folder_capacity) {
        const size_t next = content_folder_capacity ? content_folder_capacity * 2 : 16;
        struct content_folder *grown = realloc(content_folders, next * sizeof(*grown));
        if (!grown) return NULL;
        content_folders = grown;
        content_folder_capacity = next;
    }

    struct content_folder *folder = &content_folders[content_folder_count];
    memset(folder, 0, sizeof(*folder));
    snprintf(folder->name, sizeof(folder->name), "%s", name);
    content_folder_count += 1;
    return folder;
}

static int
content_item_add(struct content_folder *folder, const char *stem, const char *catalogue, const int is_folder) {
    for (size_t i = 0; i < folder->count; ++i)
        if (folder->items[i].folder == is_folder && strcmp(folder->items[i].stem, stem) == 0) return 1;

    if (folder->count == folder->capacity) {
        const size_t next = folder->capacity ? folder->capacity * 2 : 32;
        struct content_item *grown = realloc(folder->items, next * sizeof(*grown));
        if (!grown) return 0;
        folder->items = grown;
        folder->capacity = next;
    }

    struct content_item *item = &folder->items[folder->count];
    memset(item, 0, sizeof(*item));
    snprintf(item->stem, sizeof(item->stem), "%s", stem);
    snprintf(item->catalogue, sizeof(item->catalogue), "%s", catalogue ? catalogue : "");
    item->folder = is_folder;
    folder->count += 1;
    return 1;
}

static int read_cfg_line(const char *path, const int line, char *out, const size_t size) {
    FILE *file = fopen(path, "r");
    if (!file) return 0;

    char text[PATH_MAX];
    int at = 0;
    int found = 0;
    while (fgets(text, sizeof(text), file)) {
        if (++at != line) continue;
        text[strcspn(text, "\r\n")] = '\0';
        const size_t length = strlen(text);
        if (length && length < size) {
            memcpy(out, text, length + 1);
            found = 1;
        }
        break;
    }

    fclose(file);
    return found;
}

static int assigned_catalogue(const char *relative, const char *stem, char *out, const size_t size) {
    if (!share_root[0] || !relative || !*relative) return 0;

    char path[PATH_MAX];
    const int written = stem ? snprintf(path, sizeof(path), "%s/info/content/%s/%s.cfg", share_root, relative, stem)
                             : snprintf(path, sizeof(path), "%s/info/content/%s/core.cfg", share_root, relative);
    if (written < 0 || (size_t) written >= sizeof(path)) return 0;

    return read_cfg_line(path, stem ? 4 : 3, out, size);
}

static int item_cfgs_present(const char *relative) {
    if (!share_root[0] || !relative || !*relative) return 0;

    char path[PATH_MAX];
    if ((size_t) snprintf(path, sizeof(path), "%s/info/content/%s", share_root, relative) >= sizeof(path)) return 0;

    DIR *directory = opendir(path);
    if (!directory) return 0;

    int present = 0;
    const struct dirent *entry;
    while (!present && (entry = readdir(directory))) {
        const size_t length = strlen(entry->d_name);
        present = entry->d_name[0] != '.' && length > 4 && strcasecmp(entry->d_name + length - 4, ".cfg") == 0
                  && strcmp(entry->d_name, "core.cfg") != 0;
    }

    closedir(directory);
    return present;
}

static void assignment_latest(const char *path, const int depth, long long *latest) {
    struct stat info;
    if (stat(path, &info) < 0) return;

    const long long stamp = (long long) info.st_mtim.tv_sec * 1000000000LL + info.st_mtim.tv_nsec;
    if (stamp > *latest) *latest = stamp;
    if (depth > MUWEB_CONTENT_DEPTH) return;

    DIR *directory = opendir(path);
    if (!directory) return;

    const struct dirent *entry;
    while ((entry = readdir(directory))) {
        if (entry->d_name[0] == '.' || entry->d_type != DT_DIR) continue;

        char child[PATH_MAX];
        if ((size_t) snprintf(child, sizeof(child), "%s/%s", path, entry->d_name) >= sizeof(child)) continue;
        assignment_latest(child, depth + 1, latest);
    }

    closedir(directory);
}

static void assignment_check(void) {
    static long long seen = 0;
    if (!share_root[0]) return;

    char path[PATH_MAX];
    if ((size_t) snprintf(path, sizeof(path), "%s/info/content", share_root) >= sizeof(path)) return;

    long long latest = 0;
    assignment_latest(path, 0, &latest);
    if (latest == seen) return;

    if (seen) {
        cache_drop();
        content_made = 0;
    }
    seen = latest;
}

static void content_walk(
    const char *root, const char *path, struct content_folder *folder, const char *catalogue, const int depth
) {
    if (depth > MUWEB_CONTENT_DEPTH) return;

    DIR *directory = opendir(path);
    if (!directory) return;

    const size_t root_length = strlen(root);
    const char *relative =
        strncmp(path, root, root_length) == 0 && path[root_length] == '/' ? path + root_length + 1 : "";
    const int item_cfgs = item_cfgs_present(relative);

    const struct dirent *entry;
    while ((entry = readdir(directory))) {
        if (entry->d_name[0] == '.') continue;

        char child[PATH_MAX];
        if ((size_t) snprintf(child, sizeof(child), "%s/%s", path, entry->d_name) >= sizeof(child)) continue;

        int is_directory = entry->d_type == DT_DIR;
        if (entry->d_type == DT_UNKNOWN || entry->d_type == DT_LNK) {
            struct stat info;
            if (stat(child, &info) < 0) continue;
            is_directory = S_ISDIR(info.st_mode);
        }

        if (should_skip(entry->d_name, is_directory)) continue;

        if (is_directory) {
            if (entry->d_type == DT_LNK) {
                char resolved[PATH_MAX];
                const size_t root_length = strlen(root);

                if (!realpath(child, resolved)) continue;
                if (strncmp(resolved, root, root_length) != 0
                    || (resolved[root_length] && resolved[root_length] != '/'))
                    continue;
            }

            content_item_add(folder, entry->d_name, CATALOGUE_FOLDER, 1);

            char assigned_dir[NAME_MAX + 1];
            const char *child_relative = child + root_length + 1;
            const char *assigned = assigned_catalogue(child_relative, NULL, assigned_dir, sizeof(assigned_dir))
                                       ? assigned_dir
                                       : assign_lookup(entry->d_name);
            content_walk(root, child, folder, assigned ? assigned : catalogue, depth + 1);
            continue;
        }

        char stem[NAME_MAX + 1];
        snprintf(stem, sizeof(stem), "%s", entry->d_name);
        strip_extension(stem);

        char assigned_item[NAME_MAX + 1];
        const char *item_catalogue =
            item_cfgs && assigned_catalogue(relative, stem, assigned_item, sizeof(assigned_item)) ? assigned_item
                                                                                                  : catalogue;
        if (stem[0]) content_item_add(folder, stem, item_catalogue, 0);
    }

    closedir(directory);
}

static int content_lookup_order(const struct content_item *item, const char *catalogue, const char *stem) {
    const int order = strcmp(item->catalogue, catalogue);
    return order ? order : strcmp(item->stem, stem);
}

static int content_lookup_compare(const void *left, const void *right) {
    const struct content_item *b = *(const struct content_item *const *) right;
    return content_lookup_order(*(const struct content_item *const *) left, b->catalogue, b->stem);
}

static size_t content_lookup_lower(const char *catalogue, const char *stem) {
    size_t low = 0;
    size_t high = content_lookup_count;
    while (low < high) {
        const size_t middle = low + (high - low) / 2;
        if (content_lookup_order(content_lookup[middle], catalogue, stem) < 0)
            low = middle + 1;
        else
            high = middle;
    }
    return low;
}

static int content_item_compare(const void *left, const void *right) {
    const struct content_item *a = left;
    const struct content_item *b = right;

    if (a->folder != b->folder) return b->folder - a->folder;
    return strcasecmp(a->stem, b->stem);
}

static void content_index_build(void) {
    if (!content_root_count) return;
    assignment_check();
    if (content_made && time(NULL) - content_made < MUWEB_CONTENT_SECONDS) return;

    content_free();
    assign_load();
    skip_load();

    for (size_t root = 0; root < content_root_count; ++root) {
        DIR *directory = opendir(content_roots[root]);
        if (!directory) continue;

        const struct dirent *entry;
        while ((entry = readdir(directory))) {
            if (entry->d_name[0] == '.') continue;

            char child[PATH_MAX];
            if ((size_t) snprintf(child, sizeof(child), "%s/%s", content_roots[root], entry->d_name) >= sizeof(child))
                continue;

            int is_directory = entry->d_type == DT_DIR;
            if (entry->d_type == DT_UNKNOWN || entry->d_type == DT_LNK) {
                struct stat info;
                if (stat(child, &info) < 0) continue;
                is_directory = S_ISDIR(info.st_mode);
            }

            if (!is_directory || should_skip(entry->d_name, 1)) continue;

            if (entry->d_type == DT_LNK) {
                char resolved[PATH_MAX];
                const size_t root_length = strlen(content_roots[root]);

                if (!realpath(child, resolved)) continue;
                if (strncmp(resolved, content_roots[root], root_length) != 0
                    || (resolved[root_length] && resolved[root_length] != '/'))
                    continue;
            }

            struct content_folder *folder = content_folder_for(entry->d_name);
            if (!folder) continue;

            char assigned_dir[NAME_MAX + 1];
            const char *assigned = assigned_catalogue(entry->d_name, NULL, assigned_dir, sizeof(assigned_dir))
                                       ? assigned_dir
                                       : assign_lookup(entry->d_name);
            if (assigned && !folder->catalogue[0])
                snprintf(folder->catalogue, sizeof(folder->catalogue), "%s", assigned);

            content_walk(content_roots[root], child, folder, assigned, 0);
        }

        closedir(directory);
    }

    size_t total = 0;
    for (size_t i = 0; i < content_folder_count; ++i) {
        qsort(content_folders[i].items, content_folders[i].count, sizeof(struct content_item), content_item_compare);
        total += content_folders[i].count;
    }

    content_lookup = total ? malloc(total * sizeof(*content_lookup)) : NULL;
    for (size_t i = 0; content_lookup && i < content_folder_count; ++i)
        for (size_t j = 0; j < content_folders[i].count; ++j)
            content_lookup[content_lookup_count++] = &content_folders[i].items[j];
    qsort(content_lookup, content_lookup_count, sizeof(*content_lookup), content_lookup_compare);

    content_made = time(NULL);
    log_verbose("content: %zu items across %zu folders", total, content_folder_count);
}

static int content_holds(const char *catalogue, const char *stem) {
    content_index_build();

    const size_t found = content_lookup_lower(catalogue, stem);
    return found < content_lookup_count && content_lookup_order(content_lookup[found], catalogue, stem) == 0;
}

static size_t content_count_for(const char *catalogue) {
    content_index_build();

    const size_t start = content_lookup_lower(catalogue, "");
    size_t end = start;
    while (end < content_lookup_count && strcmp(content_lookup[end]->catalogue, catalogue) == 0)
        end += 1;
    return end - start;
}

struct catalogue_file {
    char relative[PATH_MAX];
    char stem[NAME_MAX + 1];
    long long bytes;
    long long modified;
};

struct catalogue_scan {
    struct catalogue_file *files;
    size_t count;
    size_t capacity;
    long long bytes;
};

static int
catalogue_scan_add(struct catalogue_scan *scan, const char *relative, const char *name, const struct stat *info) {
    if (scan->count == scan->capacity) {
        const size_t next = scan->capacity ? scan->capacity * 2 : 64;
        struct catalogue_file *grown = realloc(scan->files, next * sizeof(struct catalogue_file));
        if (!grown) return 0;
        scan->files = grown;
        scan->capacity = next;
    }

    struct catalogue_file *file = &scan->files[scan->count];
    if ((size_t) snprintf(file->relative, sizeof(file->relative), "%s", relative) >= sizeof(file->relative)) return 0;
    if ((size_t) snprintf(file->stem, sizeof(file->stem), "%s", name) >= sizeof(file->stem)) return 0;

    strip_extension(file->stem);
    file->bytes = (long long) info->st_size;
    file->modified = (long long) info->st_mtime;

    scan->bytes += file->bytes;
    scan->count += 1;
    return 1;
}

static int catalogue_file_compare(const void *left, const void *right) {
    const struct catalogue_file *a = left;
    const struct catalogue_file *b = right;
    const int order = strcmp(a->stem, b->stem);
    return order ? order : strcmp(a->relative, b->relative);
}

static const struct catalogue_file *catalogue_scan_find(const struct catalogue_scan *scan, const char *stem) {
    size_t low = 0;
    size_t high = scan->count;
    while (low < high) {
        const size_t middle = low + (high - low) / 2;
        if (strcmp(scan->files[middle].stem, stem) < 0)
            low = middle + 1;
        else
            high = middle;
    }
    return low < scan->count && strcmp(scan->files[low].stem, stem) == 0 ? &scan->files[low] : NULL;
}

static void catalogue_scan_type(const char *type_path, struct catalogue_scan *scan, const int want_sizes) {
    static const struct stat unsized;

    DIR *directory = opendir(type_path);
    if (!directory) return;

    const struct dirent *entry;
    while ((entry = readdir(directory))) {
        if (entry->d_name[0] == '.') continue;

        char child[PATH_MAX];
        if (!join_path(child, sizeof(child), type_path, entry->d_name)) continue;

        struct stat info;
        int kind = entry->d_type;

        if (kind == DT_UNKNOWN || want_sizes) {
            if (stat(child, &info) < 0) continue;
            kind = S_ISDIR(info.st_mode) ? DT_DIR : S_ISREG(info.st_mode) ? DT_REG : DT_UNKNOWN;
        }

        if (kind == DT_REG) {
            catalogue_scan_add(scan, entry->d_name, entry->d_name, want_sizes ? &info : &unsized);
            continue;
        }
        if (kind != DT_DIR || strcmp(entry->d_name, "_edit") == 0) continue;

        DIR *nested = opendir(child);
        if (!nested) continue;

        const struct dirent *nested_entry;
        while ((nested_entry = readdir(nested))) {
            if (nested_entry->d_name[0] == '.') continue;

            struct stat nested_info;
            int nested_kind = nested_entry->d_type;

            if (nested_kind == DT_UNKNOWN || want_sizes) {
                char nested_path[PATH_MAX];
                if (!join_path(nested_path, sizeof(nested_path), child, nested_entry->d_name)) continue;
                if (stat(nested_path, &nested_info) < 0) continue;
                nested_kind = S_ISREG(nested_info.st_mode) ? DT_REG : DT_UNKNOWN;
            }
            if (nested_kind != DT_REG) continue;

            char relative[PATH_MAX];
            if ((size_t) snprintf(relative, sizeof(relative), "%s/%s", entry->d_name, nested_entry->d_name)
                >= sizeof(relative))
                continue;

            catalogue_scan_add(scan, relative, nested_entry->d_name, want_sizes ? &nested_info : &unsized);
        }
        closedir(nested);
    }
    closedir(directory);
    qsort(scan->files, scan->count, sizeof(*scan->files), catalogue_file_compare);
}

static void catalogue_scan_free(struct catalogue_scan *scan) {
    free(scan->files);
    scan->files = NULL;
    scan->count = 0;
    scan->capacity = 0;
    scan->bytes = 0;
}

static int catalogue_types_json(struct buffer *out) {
    if (!buffer_puts(out, "\"types\":[")) return 0;
    for (size_t i = 0; i < CATALOGUE_TYPE_COUNT; ++i) {
        if (i && !buffer_puts(out, ",")) return 0;
        if (!json_string(out, catalogue_types[i])) return 0;
    }
    return buffer_puts(out, "]");
}

static int catalogue_index_json(struct buffer *out) {
    DIR *directory = opendir(catalogue_root);
    if (!directory) return 0;

    char **systems = NULL;
    size_t system_count = 0;
    size_t system_capacity = 0;

    const struct dirent *entry;
    while ((entry = readdir(directory))) {
        if (entry->d_name[0] == '.') continue;

        char path[PATH_MAX];
        if (!join_path(path, sizeof(path), catalogue_root, entry->d_name)) continue;

        struct stat info;
        if (stat(path, &info) < 0 || !S_ISDIR(info.st_mode)) continue;
        string_array_add(&systems, &system_count, &system_capacity, entry->d_name);
    }
    closedir(directory);

    if (system_count > 1) qsort(systems, system_count, sizeof(char *), string_compare);

    if (!buffer_puts(out, "{") || !space_json(out, "space", catalogue_root) || !catalogue_types_json(out)
        || !buffer_puts(out, ",\"systems\":[")) {
        string_array_free(systems, system_count);
        return 0;
    }

    for (size_t i = 0; i < system_count; ++i) {
        char **stems = NULL;
        size_t stem_count = 0;
        size_t stem_capacity = 0;

        if (i && !buffer_puts(out, ",")) break;
        if (!buffer_puts(out, "{") || !json_field(out, "name", systems[i]) || !buffer_puts(out, ",\"counts\":{")) break;

        for (size_t type = 0; type < CATALOGUE_TYPE_COUNT; ++type) {
            char type_path[PATH_MAX];
            struct catalogue_scan scan = {0};

            if (snprintf(type_path, sizeof(type_path), "%s/%s/%s", catalogue_root, systems[i], catalogue_types[type])
                < (int) sizeof(type_path))
                catalogue_scan_type(type_path, &scan, 0);

            for (size_t file = 0; file < scan.count; ++file)
                string_array_add(&stems, &stem_count, &stem_capacity, scan.files[file].stem);

            if (type && !buffer_puts(out, ",")) break;
            json_number(out, catalogue_types[type], (long long) scan.count);
            catalogue_scan_free(&scan);
        }

        stem_count = string_array_dedupe(stems, stem_count);
        string_array_free(stems, stem_count);

        if (!buffer_puts(out, "},") || !json_number(out, "entries", (long long) stem_count) || !buffer_puts(out, ",")
            || !json_number(out, "content", (long long) content_count_for(systems[i])) || !buffer_puts(out, "}"))
            break;
    }

    string_array_free(systems, system_count);
    return buffer_puts(out, "]}");
}

struct catalogue_view {
    struct catalogue_scan scans[CATALOGUE_TYPE_COUNT];
    int loaded;
};

static int catalogue_files_object_json(
    struct buffer *out, const struct catalogue_view *view, const char *stem, long long *bytes, long long *modified
) {
    int ok = buffer_puts(out, "{");
    int first = 1;

    for (size_t type = 0; ok && type < CATALOGUE_TYPE_COUNT; ++type) {
        const struct catalogue_file *held = catalogue_scan_find(&view->scans[type], stem);
        if (!held) continue;

        if (!first && !((ok = buffer_puts(out, ",")))) break;
        ok = json_string(out, catalogue_types[type]) && buffer_puts(out, ":") && json_string(out, held->relative);

        if (bytes) *bytes += held->bytes;
        if (modified && held->modified > *modified) *modified = held->modified;
        first = 0;
    }

    return ok && buffer_puts(out, "}");
}

static int catalogue_system_json(struct buffer *out, const char *system) {
    char system_path[PATH_MAX];
    if (!resolve_within(catalogue_root, system, system_path, sizeof(system_path))) return 0;

    struct catalogue_view view = {0};

    char **stems = NULL;
    size_t stem_count = 0;
    size_t stem_capacity = 0;

    for (size_t type = 0; type < CATALOGUE_TYPE_COUNT; ++type) {
        char type_relative[PATH_MAX];
        char type_path[PATH_MAX];

        if ((size_t) snprintf(type_relative, sizeof(type_relative), "%s/%s", system, catalogue_types[type])
            >= sizeof(type_relative))
            continue;
        if (!resolve_within(catalogue_root, type_relative, type_path, sizeof(type_path))) continue;

        catalogue_scan_type(type_path, &view.scans[type], 1);
        for (size_t file = 0; file < view.scans[type].count; ++file)
            string_array_add(&stems, &stem_count, &stem_capacity, view.scans[type].files[file].stem);
    }

    const size_t held_count = string_array_dedupe(stems, stem_count);
    const int assigned = content_root_count > 0;

    content_index_build();

    stem_count = held_count;
    for (size_t i = 0; i < content_folder_count && assigned; ++i)
        for (size_t j = 0; j < content_folders[i].count; ++j)
            if (strcmp(content_folders[i].items[j].catalogue, system) == 0)
                string_array_add(&stems, &stem_count, &stem_capacity, content_folders[i].items[j].stem);

    stem_count = string_array_dedupe(stems, stem_count);

    int ok = buffer_puts(out, "{") && json_field(out, "name", system) && buffer_puts(out, ",")
             && space_json(out, "space", catalogue_root)
             && buffer_printf(out, "\"assigned\":%s,", assigned ? "true" : "false") && catalogue_types_json(out)
             && buffer_puts(out, ",\"entries\":[");

    for (size_t i = 0; ok && i < stem_count; ++i) {
        long long bytes = 0;
        long long modified = 0;

        if (i && !((ok = buffer_puts(out, ",")))) break;
        ok = buffer_puts(out, "{") && json_field(out, "stem", stems[i]) && buffer_puts(out, ",\"files\":")
             && catalogue_files_object_json(out, &view, stems[i], &bytes, &modified);

        const int on_card = !assigned || content_holds(system, stems[i]);

        ok = ok && buffer_puts(out, ",") && json_number(out, "bytes", bytes) && buffer_puts(out, ",")
             && json_number(out, "modified", modified) && (on_card || buffer_puts(out, ",\"orphan\":true"))
             && buffer_puts(out, "}");
    }

    for (size_t type = 0; type < CATALOGUE_TYPE_COUNT; ++type)
        catalogue_scan_free(&view.scans[type]);
    string_array_free(stems, stem_count);

    return ok && buffer_puts(out, "]}");
}

struct name_entry {
    char key[NAME_MAX + 1];
    char value[256];
};

static struct name_entry *name_entries = NULL;
static size_t name_entry_count = 0;
static char name_source[PATH_MAX];

static struct name_entry *folder_names = NULL;
static size_t folder_name_count = 0;
static int folder_names_loaded = 0;

static size_t name_map_read(const char *path, struct name_entry **into) {
    struct buffer text = {0};
    if (!read_whole_file(path, &text) || !text.data) {
        buffer_free(&text);
        return 0;
    }

    const char *cursor = strchr(text.data, '{');
    size_t count = 0;
    size_t capacity = 0;

    while (cursor) {
        char key[NAME_MAX + 1];
        char value[256];

        cursor = json_scan_string(cursor, key, sizeof(key));
        if (!cursor) break;
        cursor = json_scan_string(cursor, value, sizeof(value));
        if (!cursor) break;
        if (!key[0] || !value[0]) continue;

        if (count == capacity) {
            const size_t next = capacity ? capacity * 2 : 32;
            struct name_entry *grown = realloc(*into, next * sizeof(**into));
            if (!grown) break;
            *into = grown;
            capacity = next;
        }

        snprintf((*into)[count].key, sizeof((*into)[count].key), "%s", key);
        lowercase((*into)[count].key);
        snprintf((*into)[count].value, sizeof((*into)[count].value), "%s", value);
        count += 1;
    }

    buffer_free(&text);
    return count;
}

static const char *name_map_get(const struct name_entry *entries, const size_t count, const char *folded) {
    for (size_t i = 0; i < count; ++i)
        if (strcmp(entries[i].key, folded) == 0) return entries[i].value;

    return NULL;
}

static void names_free(void) {
    free(name_entries);
    name_entries = NULL;
    name_entry_count = 0;
    name_source[0] = '\0';

    free(folder_names);
    folder_names = NULL;
    folder_name_count = 0;
    folder_names_loaded = 0;
}

static void names_load_for(const char *folder) {
    if (!info_root[0]) return;

    enum { root_room = PATH_MAX / 2, name_room = NAME_MAX };

    char path[PATH_MAX];
    if (strlen(info_root) >= root_room || strlen(folder) >= name_room) return;

    snprintf(path, sizeof(path), "%.*s/name/%.*s.json", (int) root_room, info_root, (int) name_room, folder);
    if (access(path, R_OK) != 0) snprintf(path, sizeof(path), "%.*s/name/global.json", (int) root_room, info_root);

    if (strcmp(name_source, path) == 0) return;

    free(name_entries);
    name_entries = NULL;
    name_entry_count = name_map_read(path, &name_entries);
    snprintf(name_source, sizeof(name_source), "%s", path);
}

static const char *friendly_content_name(const char *folder, const char *stem) {
    char folded[NAME_MAX + 1];
    snprintf(folded, sizeof(folded), "%s", stem);
    lowercase(folded);

    names_load_for(folder);

    const char *custom = name_map_get(name_entries, name_entry_count, folded);
    if (custom) return strcmp(custom, stem) == 0 ? NULL : custom;

    const char *known = lookup(stem);
    return known && strcmp(known, stem) != 0 ? known : NULL;
}

static const char *friendly_folder_name(const char *folder) {
    if (!info_root[0]) return NULL;

    if (!folder_names_loaded) {
        char path[PATH_MAX];
        folder_names_loaded = 1;

        if ((size_t) snprintf(path, sizeof(path), "%s/name/folder.json", info_root) < sizeof(path))
            folder_name_count = name_map_read(path, &folder_names);
    }

    char folded[NAME_MAX + 1];
    snprintf(folded, sizeof(folded), "%s", folder);
    lowercase(folded);

    const char *known = name_map_get(folder_names, folder_name_count, folded);
    return known && strcmp(known, folder) != 0 ? known : NULL;
}

static void catalogue_view_load(struct catalogue_view *view, const char *system) {
    memset(view, 0, sizeof(*view));
    if (!system || !*system || !safe_relative_path(system)) return;

    for (size_t type = 0; type < CATALOGUE_TYPE_COUNT; ++type) {
        char relative[PATH_MAX];
        char path[PATH_MAX];

        if ((size_t) snprintf(relative, sizeof(relative), "%s/%s", system, catalogue_types[type]) >= sizeof(relative))
            continue;
        if (!resolve_within(catalogue_root, relative, path, sizeof(path))) continue;

        catalogue_scan_type(path, &view->scans[type], 1);
    }

    view->loaded = 1;
}

static void catalogue_view_free(struct catalogue_view *view) {
    for (size_t type = 0; type < CATALOGUE_TYPE_COUNT; ++type)
        catalogue_scan_free(&view->scans[type]);
    view->loaded = 0;
}

static int catalogue_files_json(
    struct buffer *out, const struct catalogue_view *view, const char *stem, long long *bytes, long long *modified
) {
    return buffer_puts(out, "\"files\":") && catalogue_files_object_json(out, view, stem, bytes, modified);
}

static size_t catalogue_files_held(const struct catalogue_view *view, const char *stem) {
    size_t held = 0;

    for (size_t type = 0; type < CATALOGUE_TYPE_COUNT; ++type) {
        held += catalogue_scan_find(&view->scans[type], stem)
                || ((strcmp(catalogue_types[type], "splash") == 0 || strcmp(catalogue_types[type], "overlay/base") == 0)
                    && catalogue_scan_find(&view->scans[type], "default"));
    }

    return held;
}

static size_t content_folder_missing(const struct content_folder *folder) {
    const size_t required = CATALOGUE_TYPE_COUNT;
    size_t missing = 0;

    for (size_t i = 0; i < folder->count; ++i) {
        const struct content_item *item = &folder->items[i];
        if (item->folder) continue;
        if (!item->catalogue[0]) {
            missing += 1;
            continue;
        }

        int seen = 0;
        for (size_t earlier = 0; earlier < i; ++earlier) {
            const struct content_item *previous = &folder->items[earlier];
            if (!previous->folder && strcmp(previous->catalogue, item->catalogue) == 0) {
                seen = 1;
                break;
            }
        }
        if (seen) continue;

        struct catalogue_view view;
        catalogue_view_load(&view, item->catalogue);
        for (size_t entry = i; entry < folder->count; ++entry) {
            const struct content_item *candidate = &folder->items[entry];
            if (!candidate->folder && strcmp(candidate->catalogue, item->catalogue) == 0
                && catalogue_files_held(&view, candidate->stem) < required)
                missing += 1;
        }
        catalogue_view_free(&view);
    }

    return missing;
}

static const char *catalogue_for_path(const char *relative) {
    const char *found = NULL;
    const char *segment = relative;

    while (segment && *segment) {
        const char *end = strchr(segment, '/');
        const size_t length = end ? (size_t) (end - segment) : strlen(segment);

        char name[NAME_MAX + 1];
        if (length < sizeof(name)) {
            memcpy(name, segment, length);
            name[length] = '\0';

            const char *assigned = assign_lookup(name);
            if (assigned) found = assigned;
        }

        if (!end) break;
        segment = end + 1;
    }

    return found;
}

static const char *path_leaf(const char *relative) {
    const char *slash = strrchr(relative, '/');
    return slash ? slash + 1 : relative;
}

struct child {
    char name[NAME_MAX + 1];
    long long bytes;
    long long modified;
};

struct child_list {
    struct child *items;
    size_t count;
    size_t capacity;
};

static int child_add(struct child_list *list, const char *name, const long long bytes, const long long modified) {
    for (size_t i = 0; i < list->count; ++i)
        if (strcmp(list->items[i].name, name) == 0) return 1;

    if (list->count == list->capacity) {
        const size_t next = list->capacity ? list->capacity * 2 : 64;
        struct child *grown = realloc(list->items, next * sizeof(*grown));
        if (!grown) return 0;
        list->items = grown;
        list->capacity = next;
    }

    struct child *item = &list->items[list->count];
    snprintf(item->name, sizeof(item->name), "%s", name);
    item->bytes = bytes;
    item->modified = modified;
    list->count += 1;
    return 1;
}

static int child_compare(const void *left, const void *right) {
    return strcasecmp(((const struct child *) left)->name, ((const struct child *) right)->name);
}

static void children_of(const char *relative, struct child_list *directories, struct child_list *files) {
    for (size_t root = 0; root < content_root_count; ++root) {
        char path[PATH_MAX];
        if (!resolve_within(content_roots[root], relative, path, sizeof(path))) continue;

        DIR *directory = opendir(path);
        if (!directory) continue;

        const struct dirent *entry;
        while ((entry = readdir(directory))) {
            if (entry->d_name[0] == '.') continue;

            char child[PATH_MAX];
            if ((size_t) snprintf(child, sizeof(child), "%s/%s", path, entry->d_name) >= sizeof(child)) continue;

            int is_directory = entry->d_type == DT_DIR;
            if (entry->d_type == DT_UNKNOWN || entry->d_type == DT_LNK) {
                struct stat info;
                if (stat(child, &info) < 0) continue;
                is_directory = S_ISDIR(info.st_mode);
            }

            if (should_skip(entry->d_name, is_directory)) continue;

            if (is_directory && entry->d_type == DT_LNK) {
                char resolved[PATH_MAX];
                const size_t root_length = strlen(content_roots[root]);

                if (!realpath(child, resolved)) continue;
                if (strncmp(resolved, content_roots[root], root_length) != 0
                    || (resolved[root_length] && resolved[root_length] != '/'))
                    continue;
            }

            if (is_directory) {
                child_add(directories, entry->d_name, 0, 0);
                continue;
            }

            char stem[NAME_MAX + 1];
            snprintf(stem, sizeof(stem), "%s", entry->d_name);
            strip_extension(stem);
            if (!stem[0]) continue;

            struct stat about;
            if (stat(child, &about) == 0)
                child_add(files, stem, (long long) about.st_size, (long long) about.st_mtime);
            else
                child_add(files, stem, 0, 0);
        }

        closedir(directory);
    }

    if (directories->count > 1) qsort(directories->items, directories->count, sizeof(struct child), child_compare);
    if (files->count > 1) qsort(files->items, files->count, sizeof(struct child), child_compare);
}

static void child_list_free(struct child_list *list) {
    free(list->items);
    list->items = NULL;
    list->count = 0;
    list->capacity = 0;
}

static int content_index_json(struct buffer *out) {
    content_index_build();

    struct catalogue_view folders;
    catalogue_view_load(&folders, CATALOGUE_FOLDER);

    int ok = buffer_puts(out, "{") && space_json(out, "space", catalogue_root) && catalogue_types_json(out)
             && buffer_printf(out, ",\"folder\":\"%s\",\"folders\":[", CATALOGUE_FOLDER);

    for (size_t i = 0; ok && i < content_folder_count; ++i) {
        const struct content_folder *folder = &content_folders[i];
        long long bytes = 0;
        long long modified = 0;

        if (i && !((ok = buffer_puts(out, ",")))) break;

        ok = buffer_puts(out, "{") && json_field(out, "name", folder->name) && buffer_puts(out, ",");

        const char *friendly = friendly_folder_name(folder->name);
        if (ok && friendly) ok = json_field(out, "friendly", friendly) && buffer_puts(out, ",");
        if (ok && folder->catalogue[0]) ok = json_field(out, "catalogue", folder->catalogue) && buffer_puts(out, ",");

        size_t held = 0;
        for (size_t item = 0; item < folder->count; ++item)
            if (!folder->items[item].folder) held += 1;

        ok = ok && json_number(out, "content", (long long) held) && buffer_puts(out, ",")
             && json_number(out, "missing", (long long) content_folder_missing(folder)) && buffer_puts(out, ",")
             && catalogue_files_json(out, &folders, folder->name, &bytes, &modified) && buffer_puts(out, ",")
             && json_number(out, "bytes", bytes) && buffer_puts(out, ",") && json_number(out, "modified", modified)
             && buffer_puts(out, "}");
    }

    catalogue_view_free(&folders);
    return ok && buffer_puts(out, "]}");
}

static int content_folder_json(struct buffer *out, const char *relative) {
    struct child_list directories = {0};
    struct child_list files = {0};

    int exists = 0;
    for (size_t root = 0; root < content_root_count && !exists; ++root) {
        char path[PATH_MAX];
        struct stat info;
        if (resolve_within(content_roots[root], relative, path, sizeof(path)) && stat(path, &info) == 0
            && S_ISDIR(info.st_mode))
            exists = 1;
    }
    if (!exists) return 0;

    content_index_build();
    children_of(relative, &directories, &files);

    const char *leaf = path_leaf(relative);
    char assigned_here[NAME_MAX + 1];
    const int assigned_folder = assigned_catalogue(relative, NULL, assigned_here, sizeof(assigned_here));
    const char *catalogue = assigned_folder ? assigned_here : catalogue_for_path(relative);
    const int item_cfgs = item_cfgs_present(relative);

    struct catalogue_view folders;
    struct catalogue_view system;

    catalogue_view_load(&folders, CATALOGUE_FOLDER);
    catalogue_view_load(&system, catalogue);

    int ok = buffer_puts(out, "{") && space_json(out, "space", catalogue_root) && json_field(out, "name", leaf)
             && buffer_puts(out, ",") && json_field(out, "path", relative) && buffer_puts(out, ",")
             && catalogue_types_json(out) && buffer_printf(out, ",\"folder\":\"%s\",", CATALOGUE_FOLDER);

    const char *leaf_friendly = friendly_folder_name(leaf);
    if (ok && leaf_friendly) ok = json_field(out, "friendly", leaf_friendly) && buffer_puts(out, ",");

    if (ok && catalogue) ok = json_field(out, "catalogue", catalogue) && buffer_puts(out, ",");
    ok = ok && buffer_puts(out, "\"entries\":[");

    long long bytes = 0;
    long long modified = 0;

    ok = ok && buffer_puts(out, "{") && json_field(out, "stem", leaf) && buffer_puts(out, ",")
         && (!leaf_friendly || (json_field(out, "friendly", leaf_friendly) && buffer_puts(out, ",")))
         && json_field(out, "catalogue", CATALOGUE_FOLDER) && buffer_puts(out, ",\"folder\":true,\"self\":true,")
         && catalogue_files_json(out, &folders, leaf, &bytes, &modified) && buffer_puts(out, ",")
         && json_number(out, "bytes", bytes) && buffer_puts(out, ",") && json_number(out, "modified", modified)
         && buffer_puts(out, "}");

    for (size_t i = 0; ok && i < files.count; ++i) {
        bytes = 0;
        modified = 0;

        ok = buffer_puts(out, ",{") && json_field(out, "stem", files.items[i].name) && buffer_puts(out, ",");

        const char *friendly = friendly_content_name(leaf, files.items[i].name);
        if (ok && friendly) ok = json_field(out, "friendly", friendly) && buffer_puts(out, ",");

        char assigned_item[NAME_MAX + 1];
        const int own = item_cfgs
                        && assigned_catalogue(relative, files.items[i].name, assigned_item, sizeof(assigned_item))
                        && (!catalogue || strcmp(assigned_item, catalogue) != 0);
        const char *item_catalogue = own ? assigned_item : catalogue;
        struct catalogue_view item_view;
        if (own) catalogue_view_load(&item_view, item_catalogue);

        if (ok && item_catalogue) ok = json_field(out, "catalogue", item_catalogue) && buffer_puts(out, ",");

        const struct catalogue_view *item_catalogue_view = own ? &item_view : catalogue ? &system : &folders;
        ok = ok && catalogue_files_json(out, item_catalogue_view, files.items[i].name, &bytes, &modified);
        if (ok && item_catalogue)
            ok = buffer_puts(out, ",\"defaults\":")
                 && catalogue_files_object_json(out, item_catalogue_view, "default", NULL, NULL);
        ok = ok && buffer_puts(out, ",") && json_number(out, "bytes", files.items[i].bytes) && buffer_puts(out, ",")
             && json_number(out, "modified", files.items[i].modified) && buffer_puts(out, ",")
             && json_number(out, "artBytes", bytes) && buffer_puts(out, ",")
             && json_number(out, "artModified", modified) && buffer_puts(out, "}");
        if (own) catalogue_view_free(&item_view);
    }

    for (size_t i = 0; ok && i < directories.count; ++i) {
        char within[PATH_MAX];
        if ((size_t) snprintf(within, sizeof(within), "%s/%s", relative, directories.items[i].name) >= sizeof(within))
            continue;

        bytes = 0;
        modified = 0;

        const char *sub_friendly = friendly_folder_name(directories.items[i].name);

        ok = buffer_puts(out, ",{") && json_field(out, "stem", directories.items[i].name) && buffer_puts(out, ",")
             && (!sub_friendly || (json_field(out, "friendly", sub_friendly) && buffer_puts(out, ",")))
             && json_field(out, "path", within) && buffer_puts(out, ",")
             && json_field(out, "catalogue", CATALOGUE_FOLDER) && buffer_puts(out, ",\"folder\":true,")
             && catalogue_files_json(out, &folders, directories.items[i].name, &bytes, &modified)
             && buffer_puts(out, ",") && json_number(out, "bytes", bytes) && buffer_puts(out, ",")
             && json_number(out, "modified", modified) && buffer_puts(out, "}");
    }

    const int names_catalogue = catalogue && (assigned_folder || assign_lookup(leaf) != NULL);

    for (size_t type = 0; ok && names_catalogue && type < CATALOGUE_TYPE_COUNT; ++type) {
        for (size_t file = 0; ok && file < system.scans[type].count; ++file) {
            const char *stem = system.scans[type].files[file].stem;

            if (strcmp(stem, "default") == 0) continue;
            int known = content_holds(catalogue, stem);

            for (size_t earlier = 0; !known && earlier < type; ++earlier)
                known = catalogue_scan_find(&system.scans[earlier], stem) != NULL;

            if (file && strcmp(system.scans[type].files[file - 1].stem, stem) == 0) known = 1;

            if (known) continue;

            bytes = 0;
            modified = 0;

            const char *gone_friendly = friendly_content_name(leaf, stem);

            ok = buffer_puts(out, ",{") && json_field(out, "stem", stem) && buffer_puts(out, ",")
                 && (!gone_friendly || (json_field(out, "friendly", gone_friendly) && buffer_puts(out, ",")))
                 && json_field(out, "catalogue", catalogue) && buffer_puts(out, ",\"orphan\":true,")
                 && catalogue_files_json(out, &system, stem, &bytes, &modified) && buffer_puts(out, ",")
                 && json_number(out, "bytes", bytes) && buffer_puts(out, ",") && json_number(out, "modified", modified)
                 && buffer_puts(out, "}");
        }
    }

    ok = ok && buffer_puts(out, "]");
    if (ok && catalogue)
        ok = buffer_puts(out, ",\"defaults\":") && catalogue_files_object_json(out, &system, "default", NULL, NULL);

    catalogue_view_free(&folders);
    catalogue_view_free(&system);
    child_list_free(&directories);
    child_list_free(&files);
    return ok && buffer_puts(out, "}");
}

static long long directory_bytes(const char *path, const int depth) {
    if (depth > MUWEB_SCAN_DEPTH) return 0;

    DIR *directory = opendir(path);
    if (!directory) return 0;

    long long bytes = 0;
    const struct dirent *entry;
    while ((entry = readdir(directory))) {
        if (entry->d_name[0] == '.') continue;

        char child[PATH_MAX];
        if (!join_path(child, sizeof(child), path, entry->d_name)) continue;

        struct stat info;
        if (stat(child, &info) < 0) continue;

        if (S_ISDIR(info.st_mode))
            bytes += directory_bytes(child, depth + 1);
        else if (S_ISREG(info.st_mode))
            bytes += (long long) info.st_size;
    }
    closedir(directory);
    return bytes;
}

static int is_state_directory(const char *path, size_t *slot_count, char *preview, const size_t preview_size) {
    DIR *directory = opendir(path);
    if (!directory) return 0;

    size_t slots = 0;
    if (preview && preview_size) preview[0] = '\0';

    const struct dirent *entry;
    while ((entry = readdir(directory))) {
        if (entry->d_name[0] == '.') continue;

        if (strcasecmp(file_extension(entry->d_name), "state") == 0) {
            slots += 1;
            continue;
        }
    }
    closedir(directory);

    if (preview && preview_size) state_preview_latest(path, preview, preview_size);

    if (slot_count) *slot_count = slots;
    return slots > 0;
}

static int
pickles_walk_states(struct buffer *out, const char *base, const char *relative, const int depth, int *first) {
    if (depth > MUWEB_SCAN_DEPTH) return 1;

    char path[PATH_MAX];
    if (!join_path(path, sizeof(path), base, relative)) return 1;

    DIR *directory = opendir(path);
    if (!directory) return 1;

    int ok = 1;
    const struct dirent *entry;
    while (ok && ((entry = readdir(directory)))) {
        if (entry->d_name[0] == '.') continue;

        char child[PATH_MAX];
        if (!join_path(child, sizeof(child), path, entry->d_name)) continue;

        struct stat info;
        if (stat(child, &info) < 0 || !S_ISDIR(info.st_mode)) continue;

        char child_relative[PATH_MAX];
        if ((size_t) snprintf(
                child_relative, sizeof(child_relative), "%s%s%s", relative, *relative ? "/" : "", entry->d_name
            )
            >= sizeof(child_relative))
            continue;

        size_t slots = 0;
        char preview[NAME_MAX + 1];
        if (is_state_directory(child, &slots, preview, sizeof(preview))) {
            const char *friendly = friendly_content_name(path_leaf(relative), entry->d_name);

            if (!*first) ok = buffer_puts(out, ",");
            ok = ok && buffer_puts(out, "{") && json_field(out, "path", child_relative) && buffer_puts(out, ",")
                 && json_field(out, "name", entry->d_name) && buffer_puts(out, ",")
                 && (!friendly || (json_field(out, "friendly", friendly) && buffer_puts(out, ",")))
                 && json_number(out, "slots", (long long) slots) && buffer_puts(out, ",")
                 && json_number(out, "bytes", directory_bytes(child, 0)) && buffer_puts(out, ",")
                 && json_number(out, "modified", info.st_mtime);
            if (ok && preview[0]) ok = buffer_puts(out, ",") && json_field(out, "preview", preview);
            ok = ok && buffer_puts(out, "}");
            *first = 0;
            continue;
        }

        ok = pickles_walk_states(out, base, child_relative, depth + 1, first);
    }
    closedir(directory);
    return ok;
}

#define SAVE_BACKUP_NONE (-1)
#define SAVE_SKIP        (-2)

// Fairly certain all of the usual suspects are captured, but I'm sure there are more!
static const char *const save_extensions[] = {"srm", "rtc", "sav", "mcd", "mcr", "mpk", "eep", "fla", "dsv",
                                              "brm", "bkr", "vmu", "vms", "gme", "pak", "sgm", "nv"};

static int is_save_extension(const char *name) {
    const char *extension = file_extension(name);
    if (!*extension) return 0;

    for (size_t i = 0; i < sizeof(save_extensions) / sizeof(save_extensions[0]); ++i) {
        if (strcasecmp(extension, save_extensions[i]) == 0) return 1;
    }
    return 0;
}

struct save_file {
    char relative[PATH_MAX];
    char base[PATH_MAX];
    char group[PATH_MAX];
    int backup;
    int save;
    long long bytes;
    long long modified;
};

struct save_scan {
    struct save_file *files;
    size_t count;
    size_t capacity;
};

static int classify_save(const char *name, char *base, const size_t base_size) {
    const size_t length = strlen(name);
    if (length >= 4 && strcasecmp(name + length - 4, ".sum") == 0) return SAVE_SKIP;
    if (strstr(name, ".pending.")) return SAVE_SKIP;

    const char *dot = strrchr(name, '.');
    if (dot && strncasecmp(dot, ".bk", 3) == 0) {
        const char *digits = dot + 3;
        if (*digits) {
            int index = 0;
            for (const char *p = digits; *p; ++p) {
                if (!isdigit((unsigned char) *p))
                    return snprintf(base, base_size, "%s", name) >= 0 ? SAVE_BACKUP_NONE : SAVE_SKIP;
                index = index * 10 + (*p - '0');
            }

            const size_t stem = (size_t) (dot - name);
            if (stem >= base_size) return SAVE_SKIP;
            memcpy(base, name, stem);
            base[stem] = '\0';
            return index;
        }
    }

    return snprintf(base, base_size, "%s", name) < (int) base_size ? SAVE_BACKUP_NONE : SAVE_SKIP;
}

static int save_scan_add(
    struct save_scan *scan, const char *relative, const char *base, const char *group, const int backup, const int save,
    const struct stat *info
) {
    if (scan->count == scan->capacity) {
        const size_t next = scan->capacity ? scan->capacity * 2 : 64;
        struct save_file *grown = realloc(scan->files, next * sizeof(struct save_file));
        if (!grown) return 0;
        scan->files = grown;
        scan->capacity = next;
    }

    struct save_file *file = &scan->files[scan->count];
    if ((size_t) snprintf(file->relative, sizeof(file->relative), "%s", relative) >= sizeof(file->relative)) return 0;
    if ((size_t) snprintf(file->base, sizeof(file->base), "%s", base) >= sizeof(file->base)) return 0;

    if ((size_t) snprintf(file->group, sizeof(file->group), "%s", group) >= sizeof(file->group)) return 0;

    file->backup = backup;
    file->save = save;
    file->bytes = (long long) info->st_size;
    file->modified = (long long) info->st_mtime;
    scan->count += 1;
    return 1;
}

static void save_scan_walk(struct save_scan *scan, const char *root, const char *relative, const int depth) {
    if (depth > MUWEB_SCAN_DEPTH) return;

    char path[PATH_MAX];
    if (!join_path(path, sizeof(path), root, relative)) return;

    DIR *directory = opendir(path);
    if (!directory) return;

    const struct dirent *entry;
    while ((entry = readdir(directory))) {
        if (entry->d_name[0] == '.') continue;

        char child[PATH_MAX];
        if (!join_path(child, sizeof(child), path, entry->d_name)) continue;

        struct stat info;
        if (stat(child, &info) < 0) continue;

        char child_relative[PATH_MAX];
        if ((size_t) snprintf(
                child_relative, sizeof(child_relative), "%s%s%s", relative, *relative ? "/" : "", entry->d_name
            )
            >= sizeof(child_relative))
            continue;

        if (S_ISDIR(info.st_mode)) {
            save_scan_walk(scan, root, child_relative, depth + 1);
            continue;
        }

        if (!S_ISREG(info.st_mode) || info.st_size == 0) continue;

        char base_name[PATH_MAX];
        const int backup = classify_save(entry->d_name, base_name, sizeof(base_name));
        if (backup == SAVE_SKIP) continue;

        char base_relative[PATH_MAX];
        const size_t directory_length = strlen(child_relative) - strlen(entry->d_name);
        if ((size_t) snprintf(
                base_relative, sizeof(base_relative), "%.*s%s", (int) directory_length, child_relative, base_name
            )
            >= sizeof(base_relative))
            continue;

        char group[PATH_MAX];
        const char *slash = strchr(child_relative, '/');
        const size_t group_length = slash ? (size_t) (slash - child_relative) : strlen(child_relative);
        if (group_length >= sizeof(group)) continue;
        memcpy(group, child_relative, group_length);
        group[group_length] = '\0';

        save_scan_add(scan, child_relative, base_relative, group, backup, is_save_extension(base_name), &info);
    }
    closedir(directory);
}

static int save_index_json(struct buffer *out, const char *root) {
    struct save_scan scan = {0};
    save_scan_walk(&scan, root, "", 0);

    int ok = 1;
    int first = 1;

    for (size_t i = 0; ok && i < scan.count; ++i) {
        const struct save_file *save = &scan.files[i];
        if (save->backup != SAVE_BACKUP_NONE || !save->save) continue;

        long long total = save->bytes;
        const char *name = strrchr(save->relative, '/');
        name = name ? name + 1 : save->relative;

        char stem[PATH_MAX];
        char folder[PATH_MAX] = "";

        snprintf(stem, sizeof(stem), "%s", name);
        strip_extension(stem);

        if (name > save->relative) {
            const size_t length = (size_t) (name - save->relative) - 1;
            if (length < sizeof(folder)) {
                memcpy(folder, save->relative, length);
                folder[length] = '\0';
            }
        }

        const char *friendly = friendly_content_name(path_leaf(folder), stem);

        if (!first) ok = buffer_puts(out, ",");
        ok = ok && buffer_puts(out, "{") && json_field(out, "path", save->relative) && buffer_puts(out, ",")
             && json_field(out, "core", save->group) && buffer_puts(out, ",") && json_field(out, "name", name)
             && buffer_puts(out, ",") && (!friendly || (json_field(out, "friendly", friendly) && buffer_puts(out, ",")))
             && json_number(out, "bytes", save->bytes) && buffer_puts(out, ",")
             && json_number(out, "modified", save->modified) && buffer_puts(out, ",\"backups\":[");

        int written = 0;

        for (int index = 0; ok && index < 32; ++index) {
            for (size_t j = 0; j < scan.count; ++j) {
                if (scan.files[j].backup != index) continue;
                if (strcmp(scan.files[j].base, save->relative) != 0) continue;

                total += scan.files[j].bytes;
                if (written && !((ok = buffer_puts(out, ",")))) break;
                ok = buffer_puts(out, "{") && json_number(out, "index", index) && buffer_puts(out, ",")
                     && json_number(out, "bytes", scan.files[j].bytes) && buffer_puts(out, ",")
                     && json_number(out, "modified", scan.files[j].modified) && buffer_puts(out, "}");
                written += 1;
                break;
            }
        }

        ok = ok && buffer_puts(out, "],") && json_number(out, "total", total) && buffer_puts(out, "}");
        first = 0;
    }

    ok = ok && buffer_puts(out, "],\"other\":[");
    first = 1;

    for (size_t i = 0; ok && i < scan.count; ++i) {
        if (scan.files[i].save) continue;

        int seen = 0;
        for (size_t j = 0; j < i; ++j) {
            if (!scan.files[j].save && strcmp(scan.files[j].group, scan.files[i].group) == 0) seen = 1;
        }
        if (seen) continue;

        long long bytes = 0;
        long long modified = 0;
        long long files = 0;

        for (size_t j = 0; j < scan.count; ++j) {
            if (scan.files[j].save || strcmp(scan.files[j].group, scan.files[i].group) != 0) continue;
            bytes += scan.files[j].bytes;
            if (scan.files[j].modified > modified) modified = scan.files[j].modified;
            files += 1;
        }

        if (!first) ok = buffer_puts(out, ",");
        ok = ok && buffer_puts(out, "{") && json_field(out, "group", scan.files[i].group) && buffer_puts(out, ",")
             && json_number(out, "files", files) && buffer_puts(out, ",") && json_number(out, "bytes", bytes)
             && buffer_puts(out, ",") && json_number(out, "modified", modified) && buffer_puts(out, ",\"items\":[");

        int written = 0;
        for (size_t j = 0; ok && j < scan.count && written < 200; ++j) {
            if (scan.files[j].save || strcmp(scan.files[j].group, scan.files[i].group) != 0) continue;

            const char *name = strrchr(scan.files[j].relative, '/');
            name = name ? name + 1 : scan.files[j].relative;

            if (written && !((ok = buffer_puts(out, ",")))) break;
            ok = buffer_puts(out, "{") && json_field(out, "path", scan.files[j].relative) && buffer_puts(out, ",")
                 && json_field(out, "name", name) && buffer_puts(out, ",")
                 && json_number(out, "bytes", scan.files[j].bytes) && buffer_puts(out, ",")
                 && json_number(out, "modified", scan.files[j].modified) && buffer_puts(out, "}");
            written += 1;
        }

        ok = ok && buffer_puts(out, "]}");
        first = 0;
    }

    free(scan.files);
    return ok;
}

static int pickles_index_json(struct buffer *out) {
    char state_base[PATH_MAX];
    char sram_base[PATH_MAX];
    int first = 1;

    if (!buffer_puts(out, "{") || !space_json(out, "space", pickles_root)) return 0;
    if (!buffer_puts(out, "\"content\":[")) return 0;
    if (join_path(state_base, sizeof(state_base), pickles_root, "state"))
        pickles_walk_states(out, state_base, "", 0, &first);

    if (!buffer_puts(out, "],\"sram\":[")) return 0;
    if (join_path(sram_base, sizeof(sram_base), pickles_root, "sram")) {
        if (!save_index_json(out, sram_base)) return 0;
    } else if (!buffer_puts(out, "],\"other\":[")) {
        return 0;
    }

    return buffer_puts(out, "]}");
}

static int
manifest_lookup(const char *manifest_path, const char *group, const char *key, char *out, const size_t out_size) {
    out[0] = '\0';

    FILE *file = fopen(manifest_path, "r");
    if (!file) return 0;

    char line[1024];
    int in_group = 0;
    int found = 0;

    while (fgets(line, sizeof(line), file)) {
        char *text = line;
        while (*text == ' ' || *text == '\t')
            ++text;

        size_t length = strlen(text);
        while (length && (text[length - 1] == '\n' || text[length - 1] == '\r' || text[length - 1] == ' '))
            text[--length] = '\0';

        if (*text == '[') {
            char *close = strchr(text, ']');
            if (!close) continue;
            *close = '\0';
            in_group = strcmp(text + 1, group) == 0;
            continue;
        }

        if (!in_group) continue;

        char *separator = strchr(text, '=');
        if (!separator) continue;
        *separator = '\0';

        if (strcmp(text, key) != 0) continue;
        snprintf(out, out_size, "%s", separator + 1);
        found = 1;
        break;
    }

    fclose(file);
    return found;
}

static int manifest_drop_group(const char *manifest_path, const char *group) {
    FILE *file = fopen(manifest_path, "r");
    if (!file) return 1;

    struct buffer kept = {0};
    char line[1024];
    int skipping = 0;
    int ok = 1;

    while (ok && fgets(line, sizeof(line), file)) {
        char probe[1024];
        snprintf(probe, sizeof(probe), "%s", line);

        char *text = probe;
        while (*text == ' ' || *text == '\t')
            ++text;

        size_t length = strlen(text);
        while (length && (text[length - 1] == '\n' || text[length - 1] == '\r' || text[length - 1] == ' '))
            text[--length] = '\0';

        if (*text == '[') {
            char *close = strchr(text, ']');
            skipping = close && (*close = '\0', strcmp(text + 1, group) == 0);
        }

        if (!skipping) ok = buffer_puts(&kept, line);
    }
    fclose(file);

    if (ok) ok = write_file_atomic(manifest_path, kept.data ? kept.data : "", kept.length);
    buffer_free(&kept);
    return ok;
}

static void manifest_mark_import(const char *save) {
    const char *extension = file_extension(save);
    if (strcasecmp(extension, "srm") != 0 && strcasecmp(extension, "rtc") != 0) return;

    const size_t stem = strlen(save) - strlen(extension) - 1;
    char relative[PATH_MAX];
    char manifest_path[PATH_MAX];
    if ((size_t) snprintf(relative, sizeof(relative), "state/%.*s/states.ini", (int) stem, save) >= sizeof(relative)
        || !resolve_within(pickles_root, relative, manifest_path, sizeof(manifest_path))
        || !manifest_drop_group(manifest_path, "import"))
        return;

    struct buffer current = {0};
    struct buffer marked = {0};
    if (read_whole_file(manifest_path, &current) && buffer_puts(&marked, "[import]\nsource=dashboard\n\n")
        && buffer_puts(&marked, current.data ? current.data : ""))
        write_file_atomic(manifest_path, marked.data, marked.length);
    buffer_free(&current);
    buffer_free(&marked);
}

static int pickles_content_json(struct buffer *out, const char *relative) {
    char content_relative[PATH_MAX];
    if ((size_t) snprintf(content_relative, sizeof(content_relative), "state/%s", relative) >= sizeof(content_relative))
        return 0;

    char content_path[PATH_MAX];
    if (!resolve_within(pickles_root, content_relative, content_path, sizeof(content_path))) return 0;

    char manifest_path[PATH_MAX];
    if (!join_path(manifest_path, sizeof(manifest_path), content_path, "states.ini")) return 0;

    DIR *directory = opendir(content_path);
    if (!directory) return 0;

    char **slots = NULL;
    size_t slot_count = 0;
    size_t slot_capacity = 0;

    const struct dirent *entry;
    while ((entry = readdir(directory))) {
        if (entry->d_name[0] == '.') continue;
        if (strcasecmp(file_extension(entry->d_name), "state") != 0) continue;

        char stem[NAME_MAX + 1];
        snprintf(stem, sizeof(stem), "%s", entry->d_name);
        strip_extension(stem);
        string_array_add(&slots, &slot_count, &slot_capacity, stem);
    }
    closedir(directory);

    if (slot_count > 1) qsort(slots, slot_count, sizeof(char *), string_compare);

    int ok = buffer_puts(out, "{") && json_field(out, "path", relative) && buffer_puts(out, ",\"slots\":[");

    for (size_t i = 0; ok && i < slot_count; ++i) {
        char state_name[PATH_MAX];
        char preview_name[PATH_MAX];
        char state_path[PATH_MAX];
        char preview_path[PATH_MAX];
        char value[512];
        struct stat info;

        snprintf(state_name, sizeof(state_name), "%s.state", slots[i]);
        snprintf(preview_name, sizeof(preview_name), "%s.png", slots[i]);

        if (!join_path(state_path, sizeof(state_path), content_path, state_name)) continue;
        if (!join_path(preview_path, sizeof(preview_path), content_path, preview_name)) continue;
        if (stat(state_path, &info) < 0) continue;

        if (i && !((ok = buffer_puts(out, ",")))) break;

        ok = buffer_puts(out, "{") && json_field(out, "id", slots[i]) && buffer_puts(out, ",")
             && json_field(out, "state", state_name) && buffer_puts(out, ",") && json_number(out, "bytes", info.st_size)
             && buffer_puts(out, ",") && json_number(out, "modified", info.st_mtime);

        if (ok && access(preview_path, R_OK) == 0)
            ok = buffer_puts(out, ",") && json_field(out, "preview", preview_name);

        static const char *const manifest_keys[] = {"name", "crc", "core", "core_version"};
        for (size_t key = 0; ok && key < sizeof(manifest_keys) / sizeof(manifest_keys[0]); ++key) {
            if (!manifest_lookup(manifest_path, slots[i], manifest_keys[key], value, sizeof(value))) continue;
            ok = buffer_puts(out, ",") && json_field(out, manifest_keys[key], value);
        }

        if (ok && manifest_lookup(manifest_path, slots[i], "created", value, sizeof(value)))
            ok = buffer_puts(out, ",") && json_number(out, "created", strtoll(value, NULL, 10));

        ok = ok && buffer_puts(out, "}");
    }

    string_array_free(slots, slot_count);
    return ok && buffer_puts(out, "]}");
}

#define MUWEB_FILE_LOG      256
#define MUWEB_FILE_LOG_DIR  "/opt/muos/log"
#define MUWEB_FILE_LOG_PATH MUWEB_FILE_LOG_DIR "/web_files.tsv"

struct file_log_entry {
    time_t time;
    int status;
    long long size;
    char action[8];
    char root[16];
    char *path;
    char *value;
    char *error;
    char client[INET6_ADDRSTRLEN];
};

static struct file_log_entry file_log[MUWEB_FILE_LOG];
static size_t file_log_next = 0;
static size_t file_log_count = 0;
static size_t file_log_lines = 0;

struct connection {
    int socket;
    time_t deadline;

    struct buffer request;
    size_t header_length;
    size_t content_length;

    struct buffer response;
    size_t sent;

    int body_descriptor;
    long long body_remaining;
    int upload_descriptor;
    int upload_active;
    unsigned long long upload_remaining;
    char upload_temporary[PATH_MAX];
    char upload_target[PATH_MAX];
    char upload_route[2048];
    unsigned long long upload_size;
    int upload_replace;
    int status;
    char message[160];
    int head_only;
    int revalidate;
    int compress;
    int attachment;
    const char *cache_header;
    char if_modified[64];
    char auth_code[16];
    char auth_session[MUWEB_TOKEN_TEXT];
    char system_write[16];
    char archive_format[16];
    unsigned char peer[16];
};

static const char *status_text(const int status) {
    switch (status) {
        case 200:
            return "OK";
        case 204:
            return "No Content";
        case 206:
            return "Partial Content";
        case 304:
            return "Not Modified";
        case 308:
            return "Permanent Redirect";
        case 400:
            return "Bad Request";
        case 401:
            return "Unauthorized";
        case 403:
            return "Forbidden";
        case 404:
            return "Not Found";
        case 405:
            return "Method Not Allowed";
        case 409:
            return "Conflict";
        case 413:
            return "Payload Too Large";
        case 429:
            return "Too Many Requests";
        case 500:
            return "Internal Server Error";
        case 501:
            return "Not Implemented";
        case 507:
            return "Insufficient Storage";
        default:
            return "Error";
    }
}

static void connection_reset_body(struct connection *connection) {
    if (connection->body_descriptor >= 0) close(connection->body_descriptor);
    connection->body_descriptor = -1;
    connection->body_remaining = 0;
}

static struct file_log_entry *file_log_slot(void) {
    struct file_log_entry *entry = &file_log[file_log_next];
    free(entry->path);
    free(entry->value);
    free(entry->error);
    memset(entry, 0, sizeof(*entry));

    file_log_next = (file_log_next + 1) % MUWEB_FILE_LOG;
    if (file_log_count < MUWEB_FILE_LOG) file_log_count++;
    return entry;
}

static void file_log_field_write(FILE *file, const char *value, const char end) {
    for (const char *p = value ? value : ""; *p; ++p) {
        if (*p == '\\' || *p == '\t' || *p == '\n' || *p == '\r') {
            fputc('\\', file);
            fputc(*p == '\t' ? 't' : *p == '\n' ? 'n' : *p == '\r' ? 'r' : '\\', file);
        } else {
            fputc(*p, file);
        }
    }
    fputc(end, file);
}

static char *file_log_field_read(char **cursor) {
    char *start = *cursor;
    char *out = start;
    char *p = start;
    for (; *p && *p != '\t' && *p != '\n'; ++p) {
        if (*p == '\\' && p[1]) {
            ++p;
            *out++ = *p == 't' ? '\t' : *p == 'n' ? '\n' : *p == 'r' ? '\r' : *p;
        } else {
            *out++ = *p;
        }
    }
    *cursor = *p == '\t' ? p + 1 : p;
    *out = '\0';
    return start;
}

static void file_log_entry_write(FILE *file, const struct file_log_entry *entry) {
    fprintf(file, "%lld\t%d\t%lld\t", (long long) entry->time, entry->status, entry->size);
    file_log_field_write(file, entry->action, '\t');
    file_log_field_write(file, entry->root, '\t');
    file_log_field_write(file, entry->client, '\t');
    file_log_field_write(file, entry->path, '\t');
    file_log_field_write(file, entry->value, '\t');
    file_log_field_write(file, entry->error, '\n');
}

static FILE *file_log_open(const char *path, const char *mode) {
    mkdir(MUWEB_FILE_LOG_DIR, 0755);
    const int descriptor = open(path, O_WRONLY | O_CREAT | O_CLOEXEC | (*mode == 'a' ? O_APPEND : O_TRUNC), 0600);
    if (descriptor < 0) return NULL;
    FILE *file = fdopen(descriptor, mode);
    if (!file) close(descriptor);
    return file;
}

static void file_log_close(FILE *file) {
    fflush(file);
    fsync(fileno(file));
    fclose(file);
}

static void file_log_rewrite(void) {
    const char *temporary = MUWEB_FILE_LOG_PATH ".tmp";
    FILE *file = file_log_open(temporary, "w");
    if (!file) return;
    for (size_t i = file_log_count; i > 0; --i)
        file_log_entry_write(file, &file_log[(file_log_next + MUWEB_FILE_LOG - i) % MUWEB_FILE_LOG]);
    file_log_close(file);
    if (file_rename(temporary, MUWEB_FILE_LOG_PATH) == 0)
        file_log_lines = file_log_count;
    else
        unlink(temporary);
}

static void file_log_save(const struct file_log_entry *entry) {
    if (file_log_lines >= MUWEB_FILE_LOG * 2) {
        file_log_rewrite();
        return;
    }
    FILE *file = file_log_open(MUWEB_FILE_LOG_PATH, "a");
    if (!file) {
        log_verbose("could not write %s: %s", MUWEB_FILE_LOG_PATH, strerror(errno));
        return;
    }
    file_log_entry_write(file, entry);
    file_log_close(file);
    file_log_lines++;
}

static void file_log_load(void) {
    FILE *file = fopen(MUWEB_FILE_LOG_PATH, "re");
    if (!file) return;

    char *line = NULL;
    size_t capacity = 0;
    while (getline(&line, &capacity, file) > 0) {
        char *cursor = line;
        char *fields[9];
        for (size_t i = 0; i < 9; ++i)
            fields[i] = file_log_field_read(&cursor);
        if (!*fields[0] || !*fields[3]) continue;

        struct file_log_entry *entry = file_log_slot();
        entry->time = (time_t) strtoll(fields[0], NULL, 10);
        entry->status = (int) strtol(fields[1], NULL, 10);
        entry->size = strtoll(fields[2], NULL, 10);
        snprintf(entry->action, sizeof(entry->action), "%.*s", (int) sizeof(entry->action) - 1, fields[3]);
        snprintf(entry->root, sizeof(entry->root), "%.*s", (int) sizeof(entry->root) - 1, fields[4]);
        snprintf(entry->client, sizeof(entry->client), "%.*s", (int) sizeof(entry->client) - 1, fields[5]);
        entry->path = strdup(fields[6]);
        entry->value = *fields[7] ? strdup(fields[7]) : NULL;
        entry->error = *fields[8] ? strdup(fields[8]) : NULL;
        file_log_lines++;
    }
    free(line);
    fclose(file);
}

static void file_log_add(
    const struct connection *connection, const char *action, const char *root, const char *path, const char *value
) {
    struct file_log_entry *entry = file_log_slot();

    const int ok = connection->status >= 200 && connection->status < 300;
    entry->time = time(NULL);
    entry->status = connection->status;
    entry->size = connection->upload_route[0] ? (long long) connection->upload_size : -1;
    snprintf(entry->action, sizeof(entry->action), "%s", action);
    snprintf(entry->root, sizeof(entry->root), "%.*s", (int) sizeof(entry->root) - 1, root);
    entry->path = strdup(path);
    entry->value = value && *value ? strdup(value) : NULL;
    entry->error = ok ? NULL : strdup(connection->message[0] ? connection->message : "Request failed");

    const unsigned char *peer = connection->peer;
    if (IN6_IS_ADDR_V4MAPPED((const struct in6_addr *) peer))
        inet_ntop(AF_INET, peer + 12, entry->client, sizeof(entry->client));
    else
        inet_ntop(AF_INET6, peer, entry->client, sizeof(entry->client));

    file_log_save(entry);
}

static void file_log_route(const struct connection *connection, const char *route, const char *value) {
    static const char *const logged[] = {"mkdir", "remove", "chmod", "move", "copy", "upload"};

    char copy[2048];
    snprintf(copy, sizeof(copy), "%s", route);
    char *action = strchr(copy, '/');
    if (!action) return;
    *action++ = '\0';
    char *relative = strchr(action, '/');
    if (relative)
        *relative++ = '\0';
    else
        relative = "";

    for (size_t i = 0; i < sizeof(logged) / sizeof(logged[0]); ++i) {
        if (strcmp(action, logged[i]) != 0) continue;
        if (strcmp(action, "upload") == 0 && connection->upload_replace) action = "replace";
        file_log_add(connection, action, copy, relative, value);
        return;
    }
}

static void file_log_upload(struct connection *connection) {
    if (!connection->upload_route[0]) return;
    file_log_route(connection, connection->upload_route, NULL);
    connection->upload_route[0] = '\0';
}

static void connection_reset_upload(struct connection *connection) {
    if (connection->upload_active) {
        connection->status = 500;
        snprintf(connection->message, sizeof(connection->message), "%s", "The upload stopped before it finished");
        file_log_upload(connection);
    }
    if (connection->upload_descriptor >= 0) close(connection->upload_descriptor);
    connection->upload_descriptor = -1;
    if (connection->upload_active && file_upload_count) file_upload_count--;
    connection->upload_active = 0;
    connection->upload_remaining = 0;
    if (connection->upload_temporary[0]) unlink(connection->upload_temporary);
    connection->upload_temporary[0] = '\0';
    connection->upload_target[0] = '\0';
}

static int response_headers(
    struct connection *connection, const int status, const char *content_type, const long long length, const char *extra
) {
    return buffer_printf(
        &connection->response,
        "HTTP/1.1 %d %s\r\n"
        "Server: muweb\r\n"
        "Connection: close\r\n"
        "%s"
        "X-Content-Type-Options: nosniff\r\n"
        "Referrer-Policy: no-referrer\r\n"
        "Permissions-Policy: camera=(), microphone=(), geolocation=()\r\n"
        "Content-Security-Policy: default-src 'self'; connect-src 'self'; img-src 'self' blob:; "
        "media-src 'self' blob:; style-src 'self'; script-src 'self'; frame-ancestors 'none'\r\n"
        "Content-Type: %s\r\n"
        "Content-Length: %lld\r\n"
        "%s"
        "\r\n",
        status, status_text(status),
        connection->cache_header ? connection->cache_header : "Cache-Control: no-store\r\n", content_type, length,
        extra ? extra : ""
    );
}

static void send_text(struct connection *connection, const int status, const char *content_type, const char *body) {
    const size_t length = strlen(body);
    connection->status = status;
    connection->response.length = 0;
    connection_reset_body(connection);

    response_headers(connection, status, content_type, (long long) length, NULL);
    if (!connection->head_only) buffer_append(&connection->response, body, length);
}

static void send_error(struct connection *connection, const int status, const char *message) {
    snprintf(connection->message, sizeof(connection->message), "%s", message);
    struct buffer body = {0};
    buffer_puts(&body, "{\"error\":");
    json_string(&body, message);
    buffer_puts(&body, "}");

    send_text(connection, status, "application/json", body.data ? body.data : "{}");
    buffer_free(&body);
}

static void send_redirect(struct connection *connection, const char *location) {
    char header[PATH_MAX + 16];
    snprintf(header, sizeof(header), "Location: %s\r\n", location);
    connection->response.length = 0;
    connection_reset_body(connection);
    response_headers(connection, 308, "text/plain", 0, header);
}

static void send_json(struct connection *connection, const struct buffer *body) {
    send_text(connection, 200, "application/json", body->data ? body->data : "{}");
}

static int http_date(const time_t when, char *out, const size_t out_size) {
    struct tm parts;
    if (!gmtime_r(&when, &parts)) return 0;
    return strftime(out, out_size, "%a, %d %b %Y %H:%M:%S GMT", &parts) > 0;
}

static int compressed_copy(const char *path, const struct stat *original, struct stat *info) {
    char packed[PATH_MAX];
    if ((size_t) snprintf(packed, sizeof(packed), "%s.gz", path) >= sizeof(packed)) return -1;

    const int descriptor = open(packed, O_RDONLY | O_CLOEXEC);
    if (descriptor < 0) return -1;

    if (fstat(descriptor, info) < 0 || !S_ISREG(info->st_mode) || info->st_mtime < original->st_mtime) {
        close(descriptor);
        return -1;
    }
    return descriptor;
}

static void send_file(struct connection *connection, const char *path, const char *range_header) {
    struct stat info;
    if (stat(path, &info) < 0 || !S_ISREG(info.st_mode)) {
        send_error(connection, 404, "Not found");
        return;
    }

    int descriptor = open(path, O_RDONLY | O_CLOEXEC);
    if (descriptor < 0) {
        send_error(connection, 403, "Cannot read that file");
        return;
    }

    if (fstat(descriptor, &info) < 0 || !S_ISREG(info.st_mode)) {
        close(descriptor);
        send_error(connection, 404, "Not found");
        return;
    }

    char modified[64] = "";
    if (connection->revalidate && http_date(info.st_mtime, modified, sizeof(modified))) {
        connection->cache_header = "Cache-Control: no-cache\r\n";

        if (connection->if_modified[0] && strcmp(connection->if_modified, modified) == 0) {
            connection->response.length = 0;
            connection_reset_body(connection);
            close(descriptor);
            response_headers(connection, 304, "text/plain", 0, NULL);
            return;
        }
    }

    int packed = 0;
    if (connection->compress && !range_header) {
        struct stat packed_info;
        const int packed_descriptor = compressed_copy(path, &info, &packed_info);
        if (packed_descriptor >= 0) {
            close(descriptor);
            descriptor = packed_descriptor;
            info = packed_info;
            packed = 1;
        }
    }

    long long start = 0;
    long long end = (long long) info.st_size - 1;
    int partial = 0;

    if (range_header && strncasecmp(range_header, "bytes=", 6) == 0 && info.st_size > 0) {
        const char *specification = range_header + 6;
        if (*specification == '-') {
            const long long suffix = strtoll(specification + 1, NULL, 10);
            if (suffix > 0) {
                start = suffix >= (long long) info.st_size ? 0 : (long long) info.st_size - suffix;
                partial = 1;
            }
        } else {
            char *cursor = NULL;
            const long long requested = strtoll(specification, &cursor, 10);
            if (cursor && requested >= 0 && requested < (long long) info.st_size) {
                start = requested;
                if (*cursor == '-' && cursor[1]) {
                    const long long requested_end = strtoll(cursor + 1, NULL, 10);
                    if (requested_end >= start && requested_end < (long long) info.st_size) end = requested_end;
                }
                partial = 1;
            }
        }
    }

    if (partial && lseek(descriptor, start, SEEK_SET) < 0) {
        close(descriptor);
        send_error(connection, 500, "Cannot seek that file");
        return;
    }

    char extra[256] = "";
    if (modified[0]) snprintf(extra, sizeof(extra), "Last-Modified: %s\r\n", modified);
    if (connection->attachment) strcat(extra, "Content-Disposition: attachment\r\n");

    const size_t used = strlen(extra);
    if (partial)
        snprintf(
            extra + used, sizeof(extra) - used, "Accept-Ranges: bytes\r\nContent-Range: bytes %lld-%lld/%lld\r\n",
            start, end, (long long) info.st_size
        );
    else if (packed)
        snprintf(extra + used, sizeof(extra) - used, "Content-Encoding: gzip\r\nVary: Accept-Encoding\r\n");
    else
        snprintf(extra + used, sizeof(extra) - used, "Accept-Ranges: bytes\r\n");

    connection->response.length = 0;
    connection_reset_body(connection);
    response_headers(connection, partial ? 206 : 200, mime_for(path), end - start + 1, extra);

    if (connection->head_only) {
        close(descriptor);
        return;
    }

    connection->body_descriptor = descriptor;
    connection->body_remaining = end - start + 1;
}

static const char *header_value(const char *headers, const char *name, char *out, const size_t out_size) {
    const size_t name_length = strlen(name);
    const char *line = headers;

    while (line && *line) {
        if (strncasecmp(line, name, name_length) == 0 && line[name_length] == ':') {
            const char *value = line + name_length + 1;
            while (*value == ' ' || *value == '\t')
                ++value;

            const char *end = strstr(value, "\r\n");
            const size_t length = end ? (size_t) (end - value) : strlen(value);
            if (length >= out_size) return NULL;

            memcpy(out, value, length);
            out[length] = '\0';
            return out;
        }

        line = strstr(line, "\r\n");
        if (line) line += 2;
    }
    return NULL;
}

static int session_valid(const char *token) {
    if (!token || !*token) return 0;

    const time_t now = time(NULL);
    for (size_t i = 0; i < MUWEB_SESSION_SLOTS; ++i) {
        if (!sessions[i].token[0] || sessions[i].expires <= now) continue;
        if (strcmp(sessions[i].token, token) != 0) continue;

        sessions[i].expires = now + MUWEB_SESSION_IDLE;
        return 1;
    }
    return 0;
}

static int random_token(char *out, const size_t out_size) {
    if (!out || out_size < MUWEB_TOKEN_TEXT) return 0;

    unsigned char raw[MUWEB_TOKEN_BYTES];

    const int random = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (random < 0) return 0;

    const ssize_t got = read(random, raw, sizeof(raw));
    close(random);
    if (got != (ssize_t) sizeof(raw)) return 0;

    for (size_t i = 0; i < sizeof(raw); ++i)
        snprintf(out + i * 2, 3, "%02x", raw[i]);

    return 1;
}

static int session_open(char *out, const size_t out_size) {
    char token[MUWEB_TOKEN_TEXT];
    if (!random_token(token, sizeof(token))) return 0;

    size_t slot = 0;
    for (size_t i = 1; i < MUWEB_SESSION_SLOTS; ++i) {
        if (sessions[i].expires < sessions[slot].expires) slot = i;
    }

    snprintf(sessions[slot].token, sizeof(sessions[slot].token), "%s", token);
    sessions[slot].expires = time(NULL) + MUWEB_SESSION_IDLE;

    return (size_t) snprintf(out, out_size, "%s", token) < out_size;
}

static char screen_live_tokens[MUWEB_LIVE_MAX][MUWEB_TOKEN_TEXT];
static char screen_audio_tokens[MUWEB_LIVE_MAX][MUWEB_TOKEN_TEXT];

static void session_close(const char *token) {
    if (!token || !*token) return;

    for (size_t i = 0; i < MUWEB_SESSION_SLOTS; ++i) {
        if (strcmp(sessions[i].token, token) != 0) continue;
        sessions[i].token[0] = '\0';
        sessions[i].expires = 0;
    }

    for (size_t i = 0; i < MUWEB_LIVE_MAX; ++i) {
        if (screen_live_pids[i] <= 0 || strcmp(screen_live_tokens[i], token) != 0) continue;
        kill(screen_live_pids[i], SIGTERM);
        screen_live_pids[i] = 0;
        screen_live_tokens[i][0] = '\0';
    }

    for (size_t i = 0; i < MUWEB_LIVE_MAX; ++i) {
        if (screen_audio_pids[i] <= 0 || strcmp(screen_audio_tokens[i], token) != 0) continue;
        kill(screen_audio_pids[i], SIGTERM);
        screen_audio_pids[i] = 0;
        screen_audio_tokens[i][0] = '\0';
    }
}

static struct code_limit *code_limit_find(const unsigned char *address, const int create) {
    struct code_limit *oldest = &code_limits[0];
    for (size_t i = 0; i < MUWEB_LIMIT_SLOTS; ++i) {
        if (code_limits[i].last_seen && memcmp(code_limits[i].address, address, 16) == 0) return &code_limits[i];
        if (code_limits[i].last_seen < oldest->last_seen) oldest = &code_limits[i];
    }
    if (!create) return NULL;

    memset(oldest, 0, sizeof(*oldest));
    memcpy(oldest->address, address, 16);
    return oldest;
}

static long code_boot_count(void) {
    if (code_boot_failures >= 0) return code_boot_failures;

    char text[32] = "";
    FILE *file = fopen(MUWEB_LIMIT_BOOT_PATH, "r");
    if (file) {
        if (!fgets(text, sizeof(text), file)) text[0] = '\0';
        fclose(file);
    }
    code_boot_failures = strtol(text, NULL, 10);
    if (code_boot_failures < 0) code_boot_failures = 0;
    return code_boot_failures;
}

static int code_check(struct connection *connection) {
    if (!connection->auth_code[0]) return 0;
    if (code_boot_count() >= MUWEB_LIMIT_BOOT) return -2;

    const time_t now = time(NULL);
    if (now - code_global_window >= MUWEB_LIMIT_WINDOW) {
        code_global_window = now;
        code_global_failures = 0;
    }
    if (code_global_failures >= MUWEB_LIMIT_GLOBAL) return -1;

    struct code_limit *limit = code_limit_find(connection->peer, 0);
    if (limit && limit->locked_until > now) return -1;

    if (totp_matches(code_secret, connection->auth_code)) {
        if (limit) memset(limit, 0, sizeof(*limit));
        return 1;
    }

    code_global_failures++;

    char failures[32];
    const int failures_length = snprintf(failures, sizeof(failures), "%ld\n", ++code_boot_failures);
    write_file_atomic(MUWEB_LIMIT_BOOT_PATH, failures, (size_t) failures_length);
    if (code_boot_failures >= MUWEB_LIMIT_BOOT) log_verbose("too many wrong codes since boot, code unlock disabled");

    limit = code_limit_find(connection->peer, 1);
    limit->last_seen = now;
    if (now - limit->window_start >= MUWEB_LIMIT_WINDOW) {
        limit->window_start = now;
        limit->failures = 0;
    }

    if (++limit->failures >= MUWEB_LIMIT_FAILURES) {
        const int shift = limit->lockouts < 4 ? limit->lockouts : 4;
        const time_t lock = (time_t) MUWEB_LIMIT_WINDOW << shift;
        limit->locked_until = now + (lock < MUWEB_LIMIT_LOCK_MAX ? lock : MUWEB_LIMIT_LOCK_MAX);
        limit->lockouts++;
        limit->failures = 0;
        limit->window_start = now;
        log_verbose("too many wrong codes, locking out a client");
    }

    return 0;
}

static int code_refused(struct connection *connection, const int result) {
    if (result >= 0) return 0;
    send_error(
        connection, 429,
        result == -2 ? "Too many wrong codes. Restart the device to unlock the dashboard"
                     : "Too many wrong codes. Wait a minute and try again"
    );
    return 1;
}

static int unlocked(struct connection *connection) {
    if (session_valid(connection->auth_session)) return 1;

    const int code = code_check(connection);
    if (code > 0) return 1;
    if (code_refused(connection, code)) return 0;

    send_error(connection, 401, "Unlock the dashboard with the code from Web Dashboard Code on the device");
    return 0;
}

static int write_allowed(struct connection *connection) {
    if (read_only) {
        send_error(connection, 403, "The dashboard is running read only");
        return 0;
    }
    return !code_required || unlocked(connection);
}

static int body_text(const char *body, size_t length, char *out, size_t size);

static struct file_root *file_root_find(const char *id) {
    for (size_t i = 0; i < file_root_count; ++i)
        if (strcmp(file_roots[i].id, id) == 0) return &file_roots[i];
    return NULL;
}

static int file_root_mounted(const struct file_root *root) {
    return !root->removable || mount_path_active(root->path);
}

static int file_root_available(const struct file_root *root) {
    struct stat info;
    return file_root_mounted(root) && stat(root->path, &info) == 0 && S_ISDIR(info.st_mode);
}

static int file_permissions_supported(const char *path) {
    struct statfs filesystem;
    if (!path || statfs(path, &filesystem) < 0) return 0;

    switch ((unsigned long) filesystem.f_type) {
        case 0x0000EF53UL: /* ext2, ext3, ext4 */
        case 0x01021994UL: /* tmpfs */
        case 0x24051905UL: /* UBIFS */
        case 0x58465342UL: /* XFS */
        case 0x72B6UL:     /* JFFS2 */
        case 0x794C7630UL: /* OverlayFS */
        case 0x858458F6UL: /* ramfs */
        case 0x9123683EUL: /* Btrfs */
        case 0xF2F52010UL: /* F2FS */
            return 1;
        default:
            return 0;
    }
}

static int file_relative_path(const char *relative, const int empty_ok) {
    if (!relative || !*relative) return empty_ok;
    if (*relative == '/' || strlen(relative) >= PATH_MAX - 1) return 0;

    const char *segment = relative;
    while (*segment) {
        const char *end = strchr(segment, '/');
        const size_t length = end ? (size_t) (end - segment) : strlen(segment);
        if (!length || (length == 1 && segment[0] == '.') || (length == 2 && segment[0] == '.' && segment[1] == '.'))
            return 0;
        for (size_t i = 0; i < length; ++i)
            if (segment[i] == '\\' || (unsigned char) segment[i] < 0x20) return 0;
        if (!end) break;
        segment = end + 1;
    }
    return 1;
}

static int path_at_or_below(const char *relative, const char *prefix) {
    const size_t length = strlen(prefix);
    return strncasecmp(relative, prefix, length) == 0 && (relative[length] == '\0' || relative[length] == '/');
}

static int file_sensitive(const struct file_root *root, const char *relative) {
    if (!relative) return 0;
    if (strcmp(root->id, "system") == 0)
        return path_at_or_below(relative, "config/system/landing_secret")
               || path_at_or_below(relative, "config/web/ttyd_pass") || path_at_or_below(relative, "config/network")
               || path_at_or_below(relative, "config/terminal") || path_at_or_below(relative, "log/web_files.tsv");
    return path_at_or_below(relative, "MUOS/network");
}

static int file_private(const char *path) {
    static const char *const names[] = {"emu.cfg", "ppsspp_retroachievements.dat", "scummvm.ini"};
    const char *slash = strrchr(path, '/');
    const char *name = slash ? slash + 1 : path;

    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
        if (strcasecmp(name, names[i]) == 0) return 1;

    const char *dot = strrchr(name, '.');
    if (!dot) return 0;
    return strcasecmp(dot, ".muxbak") == 0 || (strcasecmp(dot, ".cfg") == 0 && strncasecmp(name, "retroarch", 9) == 0);
}

static int file_resolve_existing(const struct file_root *root, const char *relative, char *out, const size_t out_size) {
    if (!file_root_available(root) || !file_relative_path(relative, 1) || file_sensitive(root, relative)) return 0;

    char candidate[PATH_MAX];
    if (!join_path(candidate, sizeof(candidate), root->path, relative)) return 0;

    char resolved[PATH_MAX];
    char resolved_root[PATH_MAX];
    if (!realpath(candidate, resolved) || !realpath(root->path, resolved_root)) return 0;

    const size_t root_length = strlen(resolved_root);
    if (strncmp(resolved, resolved_root, root_length) != 0 || (resolved[root_length] && resolved[root_length] != '/'))
        return 0;

    const char *resolved_relative = resolved[root_length] == '/' ? resolved + root_length + 1 : "";
    if (file_sensitive(root, resolved_relative)) return 0;

    return snprintf(out, out_size, "%s", resolved) > 0 && strlen(resolved) < out_size;
}

static int file_resolve_entry(const struct file_root *root, const char *relative, char *out, const size_t out_size) {
    if (!file_relative_path(relative, 0) || file_sensitive(root, relative)) return 0;

    char parent_relative[PATH_MAX];
    const char *leaf = strrchr(relative, '/');
    if (leaf) {
        const size_t length = (size_t) (leaf - relative);
        if (length >= sizeof(parent_relative)) return 0;
        memcpy(parent_relative, relative, length);
        parent_relative[length] = '\0';
        leaf += 1;
    } else {
        parent_relative[0] = '\0';
        leaf = relative;
    }

    char parent[PATH_MAX];
    if (!file_resolve_existing(root, parent_relative, parent, sizeof(parent))) return 0;
    const int written = snprintf(out, out_size, "%s/%s", parent, leaf);
    if (written < 1 || (size_t) written >= out_size) return 0;

    struct stat info;
    return lstat(out, &info) == 0;
}

static int file_resolve_target(const struct file_root *root, const char *relative, char *out, const size_t out_size) {
    if (!file_root_available(root) || !file_relative_path(relative, 0) || file_sensitive(root, relative)) return 0;
    return resolve_target(root->path, relative, 1, out, out_size);
}

typedef int (*file_tree_visit)(void *context, const char *path, const char *archived, const struct stat *info);

static int file_walk_tree(
    const struct file_root *root, const char *path, const char *archived, const char *source_relative,
    const file_tree_visit visit, void *context
) {
    if (root && file_sensitive(root, source_relative)) return 1;
    struct stat info;
    if (lstat(path, &info) < 0) return 0;
    if (!S_ISREG(info.st_mode) && !S_ISDIR(info.st_mode)) return 1;
    if (!visit(context, path, archived, &info)) return 0;
    if (!S_ISDIR(info.st_mode)) return 1;

    DIR *directory = opendir(path);
    if (!directory) return 0;
    int ok = 1;
    const struct dirent *entry;
    while (ok && (entry = readdir(directory))) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) continue;
        char child[PATH_MAX];
        char child_archived[PATH_MAX];
        char child_relative[PATH_MAX];
        if ((size_t) snprintf(child, sizeof(child), "%s/%s", path, entry->d_name) >= sizeof(child)
            || (size_t) snprintf(child_archived, sizeof(child_archived), "%s/%s", archived, entry->d_name)
                   >= sizeof(child_archived)
            || (size_t) snprintf(child_relative, sizeof(child_relative), "%s/%s", source_relative, entry->d_name)
                   >= sizeof(child_relative)) {
            ok = 0;
            break;
        }
        ok = file_walk_tree(root, child, child_archived, child_relative, visit, context);
    }
    closedir(directory);
    return ok;
}

static int file_visit_size(void *context, const char *path, const char *archived, const struct stat *info) {
    (void) path;
    (void) archived;
    *(long long *) context += (S_ISREG(info->st_mode) ? (long long) info->st_size : 0) + 1024;
    return 1;
}

static int file_visit_zip(void *context, const char *path, const char *archived, const struct stat *info) {
    mz_zip_archive *zip = context;
    if (S_ISREG(info->st_mode)) return mz_zip_writer_add_file(zip, archived, path, NULL, 0, MZ_NO_COMPRESSION) != 0;

    char directory_name[PATH_MAX];
    const int length = snprintf(directory_name, sizeof(directory_name), "%s/", archived);
    return length > 0 && (size_t) length < sizeof(directory_name)
           && mz_zip_writer_add_mem(zip, directory_name, NULL, 0, MZ_NO_COMPRESSION);
}

static int file_visit_list(void *context, const char *path, const char *archived, const struct stat *info) {
    (void) path;
    (void) info;
    return !strchr(archived, '\n') && fprintf(context, "%s\n", archived) > 0;
}

static const struct {
    const char *name;
    const char *suffix;
    const char *compressor;
} file_archive_formats[] = {
    {"zip", ".zip", NULL},
    {"tar.gz", ".tar.gz", "gzip"},
    {"tar.xz", ".tar.xz", "xz"},
};

#define FILE_ARCHIVE_FORMATS (sizeof(file_archive_formats) / sizeof(file_archive_formats[0]))

static int file_archive_format(const char *name) {
    if (!name || !*name) return 0;
    for (size_t i = 0; i < FILE_ARCHIVE_FORMATS; ++i)
        if (strcmp(file_archive_formats[i].name, name) == 0) return (int) i;
    return -1;
}

struct file_archive_item {
    char *source;
    char *relative;
    char *name;
};

static void file_archive_items_free(struct file_archive_item *items, const size_t count) {
    for (size_t i = 0; i < count; ++i) {
        free(items[i].source);
        free(items[i].relative);
        free(items[i].name);
    }
    free(items);
}

static int file_archive_token_valid(const char *token) {
    if (!token || strlen(token) != MUWEB_TOKEN_TEXT - 1) return 0;
    for (const unsigned char *p = (const unsigned char *) token; *p; ++p)
        if (!isxdigit(*p)) return 0;
    return 1;
}

static int file_archive_path(char *out, const size_t out_size, const char *token, const char *suffix) {
    if (!file_archive_token_valid(token)) return 0;
    const int written = snprintf(out, out_size, "/tmp/muweb-archive-%s%s", token, suffix);
    return written > 0 && (size_t) written < out_size;
}

static void file_archive_cleanup(void) {
    DIR *directory = opendir("/tmp");
    if (!directory) return;

    const time_t now = time(NULL);
    const char prefix[] = "muweb-archive-";
    const struct dirent *entry;
    while ((entry = readdir(directory))) {
        if (strncmp(entry->d_name, prefix, sizeof(prefix) - 1) != 0) continue;
        char path[PATH_MAX];
        if ((size_t) snprintf(path, sizeof(path), "/tmp/%s", entry->d_name) >= sizeof(path)) continue;
        struct stat info;
        if (lstat(path, &info) == 0 && now - info.st_mtime > MUWEB_ARCHIVE_TTL) unlink(path);
    }
    closedir(directory);
}

static size_t file_archive_jobs(void) {
    DIR *directory = opendir("/tmp");
    if (!directory) return 0;

    size_t jobs = 0;
    const char prefix[] = "muweb-archive-";
    const char suffix[] = ".work";
    const struct dirent *entry;
    while ((entry = readdir(directory))) {
        const size_t length = strlen(entry->d_name);
        if (length > sizeof(prefix) + sizeof(suffix) - 2 && strncmp(entry->d_name, prefix, sizeof(prefix) - 1) == 0
            && strcmp(entry->d_name + length - (sizeof(suffix) - 1), suffix) == 0)
            jobs += 1;
    }
    closedir(directory);
    return jobs;
}

static int file_archive_status(
    const char *token, const char *state, const char *current, const size_t completed, const size_t total,
    const long long bytes, const char *error
) {
    char status_path[PATH_MAX];
    if (!file_archive_path(status_path, sizeof(status_path), token, ".json")) return 0;

    struct buffer out = {0};
    int ok = buffer_puts(&out, "{") && json_field(&out, "state", state) && buffer_puts(&out, ",")
             && json_field(&out, "current", current ? current : "") && buffer_puts(&out, ",")
             && json_number(&out, "completed", (long long) completed) && buffer_puts(&out, ",")
             && json_number(&out, "total", (long long) total) && buffer_puts(&out, ",")
             && json_number(&out, "bytes", bytes);
    if (ok && error && *error) ok = buffer_puts(&out, ",") && json_field(&out, "error", error);
    ok = ok && buffer_puts(&out, "}") && write_file_atomic(status_path, out.data, out.length);
    buffer_free(&out);
    return ok;
}

static int file_archive_zip(
    const char *token, const struct file_root *root, const struct file_archive_item *items, const size_t count,
    const char *pending
) {
    mz_zip_archive zip;
    mz_zip_zero_struct(&zip);
    int ok = mz_zip_writer_init_file(&zip, pending, 0) != 0;
    for (size_t i = 0; ok && i < count; ++i) {
        file_archive_status(token, "working", items[i].name, i, count, 0, NULL);
        ok = file_walk_tree(root, items[i].source, items[i].name, items[i].relative, file_visit_zip, &zip);
    }
    if (ok) ok = mz_zip_writer_finalize_archive(&zip) != 0;
    mz_zip_writer_end(&zip);
    return ok;
}

static int file_archive_tar(
    const char *token, const struct file_root *root, const struct file_archive_item *items, const size_t count,
    const char *compressor, const char *pending
) {
    char list_path[PATH_MAX];
    char parent[PATH_MAX];
    if (!file_archive_path(list_path, sizeof(list_path), token, ".list")
        || (size_t) snprintf(parent, sizeof(parent), "%s", items[0].source) >= sizeof(parent))
        return 0;
    char *leaf = strrchr(parent, '/');
    if (!leaf) return 0;
    *leaf = '\0';

    FILE *list = fopen(list_path, "w");
    if (!list) return 0;
    int ok = 1;
    for (size_t i = 0; ok && i < count; ++i)
        ok = file_walk_tree(root, items[i].source, items[i].name, items[i].relative, file_visit_list, list);
    if (fclose(list) != 0) ok = 0;

    file_archive_status(token, "working", "", 0, count, 0, NULL);
    const pid_t child = ok ? fork() : -1;
    if (child == 0) {
        execl(
            "/bin/sh", "sh", "-c",
            "set -o pipefail; nice -n 10 tar -c --no-recursion -C \"$1\" -T \"$2\" -f - | nice -n 10 \"$3\" -c >\"$4\"",
            "sh", parent, list_path, compressor, pending, (char *) NULL
        );
        _exit(127);
    }

    int status = 0;
    if (child < 0) ok = 0;
    while (ok && waitpid(child, &status, 0) < 0)
        if (errno != EINTR) ok = 0;
    unlink(list_path);
    return ok && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

static void file_archive_build(
    const char *token, const struct file_root *root, struct file_archive_item *items, const size_t count,
    const int format
) {
    char pending[PATH_MAX];
    char archive[PATH_MAX];
    char working[PATH_MAX];
    if (!file_archive_path(pending, sizeof(pending), token, ".pending")
        || !file_archive_path(archive, sizeof(archive), token, file_archive_formats[format].suffix)
        || !file_archive_path(working, sizeof(working), token, ".work"))
        _exit(1);

    for (int descriptor = 3; descriptor < 1024; ++descriptor)
        close(descriptor);
    signal(SIGCHLD, SIG_DFL);

    long long needed = 32LL * 1024 * 1024;
    for (size_t i = 0; i < count; ++i)
        file_walk_tree(root, items[i].source, items[i].name, items[i].relative, file_visit_size, &needed);

    struct statvfs space;
    const char *error = "Could not prepare that archive";
    int ok = statvfs("/tmp", &space) == 0;
    if (ok && (unsigned long long) needed > (unsigned long long) space.f_bavail * space.f_frsize) {
        error = "Not enough free memory to prepare that archive, download fewer items";
        ok = 0;
    }

    if (ok)
        ok = file_archive_formats[format].compressor
                 ? file_archive_tar(token, root, items, count, file_archive_formats[format].compressor, pending)
                 : file_archive_zip(token, root, items, count, pending);

    struct stat info;
    if (ok) ok = file_rename(pending, archive) == 0 && stat(archive, &info) == 0;
    if (ok)
        file_archive_status(token, "ready", "", count, count, info.st_size, NULL);
    else {
        unlink(pending);
        unlink(archive);
        file_archive_status(token, "failed", "", 0, count, 0, error);
    }
    unlink(working);
    file_archive_items_free(items, count);
    _exit(ok ? 0 : 1);
}

static int file_archive_start(
    struct connection *connection, const struct file_root *root, const char *relative, const char *body,
    const size_t body_length
) {
    if (!write_allowed(connection)) return 0;
    if (!body || !body_length || body_length > MUWEB_UPLOAD_LIMIT) {
        send_error(connection, 400, "Select at least one item");
        return 0;
    }

    const int format = file_archive_format(connection->archive_format);
    if (format < 0) {
        send_error(connection, 400, "Unknown archive format");
        return 0;
    }

    file_archive_cleanup();
    if (file_archive_jobs() >= MUWEB_ARCHIVE_JOBS) {
        send_error(connection, 429, "Too many archives are being prepared");
        return 0;
    }

    char *names = malloc(body_length + 1);
    if (!names) {
        send_error(connection, 500, "Could not prepare that archive");
        return 0;
    }
    memcpy(names, body, body_length);
    names[body_length] = '\0';

    struct file_archive_item *items = NULL;
    size_t count = 0;
    size_t capacity = 0;
    char *position = NULL;
    char *name = strtok_r(names, "\n", &position);
    int valid = 1;
    while (name && count < MUWEB_ARCHIVE_ITEMS) {
        const size_t length = strlen(name);
        if (length && name[length - 1] == '\r') name[length - 1] = '\0';
        if (!*name || strchr(name, '/') || !file_relative_path(name, 0)) {
            valid = 0;
            break;
        }

        int duplicate = 0;
        for (size_t i = 0; i < count; ++i)
            if (strcmp(items[i].name, name) == 0) duplicate = 1;
        if (!duplicate) {
            char selected[PATH_MAX];
            const int written = relative && *relative ? snprintf(selected, sizeof(selected), "%s/%s", relative, name)
                                                      : snprintf(selected, sizeof(selected), "%s", name);
            char source[PATH_MAX];
            struct stat info;
            if (written < 1 || (size_t) written >= sizeof(selected)
                || !file_resolve_entry(root, selected, source, sizeof(source)) || lstat(source, &info) < 0
                || S_ISLNK(info.st_mode)) {
                valid = 0;
                break;
            }
            if (count == capacity) {
                const size_t grown_capacity = capacity ? capacity * 2 : 16;
                struct file_archive_item *grown = realloc(items, grown_capacity * sizeof(*grown));
                if (!grown) {
                    valid = 0;
                    break;
                }
                items = grown;
                capacity = grown_capacity;
            }
            items[count].source = strdup(source);
            items[count].relative = strdup(selected);
            items[count].name = strdup(name);
            if (!items[count].source || !items[count].relative || !items[count].name) {
                free(items[count].source);
                free(items[count].relative);
                free(items[count].name);
                valid = 0;
                break;
            }
            count += 1;
        }
        name = strtok_r(NULL, "\n", &position);
    }
    if (name) valid = 0;
    free(names);

    if (!valid || !count) {
        file_archive_items_free(items, count);
        send_error(connection, 400, count ? "Invalid archive selection" : "Select at least one item");
        return 0;
    }

    char token[MUWEB_TOKEN_TEXT];
    char working[PATH_MAX] = "";
    char status_path[PATH_MAX] = "";
    if (!random_token(token, sizeof(token)) || !file_archive_path(working, sizeof(working), token, ".work")
        || !file_archive_path(status_path, sizeof(status_path), token, ".json") || !write_file_atomic(working, "", 0)
        || !file_archive_status(token, "waiting", "", 0, count, 0, NULL)) {
        if (working[0]) unlink(working);
        if (status_path[0]) unlink(status_path);
        file_archive_items_free(items, count);
        send_error(connection, 500, "Could not prepare that archive");
        return 0;
    }

    const pid_t child = fork();
    if (child < 0) {
        unlink(working);
        unlink(status_path);
        file_archive_items_free(items, count);
        send_error(connection, 500, "Could not prepare that archive");
        return 0;
    }
    if (child == 0) file_archive_build(token, root, items, count, format);

    file_archive_items_free(items, count);
    struct buffer out = {0};
    buffer_puts(&out, "{");
    json_field(&out, "job", token);
    buffer_puts(&out, "}");
    send_json(connection, &out);
    buffer_free(&out);
    return 1;
}

static int file_mutation_allowed(struct connection *connection, const struct file_root *root) {
    if (!write_allowed(connection)) return 0;
    if (!root->protected || strcmp(connection->system_write, "confirm") == 0) return 1;
    send_error(connection, 403, "Confirm write access for this system location");
    return 0;
}

static void file_roots_json(struct connection *connection) {
    struct buffer out = {0};
    buffer_puts(&out, "{\"roots\":[");
    int first = 1;
    for (size_t i = 0; i < file_root_count; ++i) {
        struct file_root *root = &file_roots[i];
        if (!file_root_available(root)) continue;
        if (!first) buffer_puts(&out, ",");
        first = 0;
        buffer_puts(&out, "{");
        json_field(&out, "id", root->id);
        buffer_puts(&out, ",");
        json_field(&out, "label", root->label);
        buffer_puts(&out, ",");
        json_field(&out, "path", root->path);
        buffer_puts(&out, ",");
        json_number(&out, "protected", root->protected);
        buffer_puts(&out, ",");
        json_number(&out, "permissions", file_permissions_supported(root->path));
        buffer_puts(&out, "}");
    }
    buffer_puts(&out, "]}");
    send_json(connection, &out);
    buffer_free(&out);
}

static int file_name_compare(const struct dirent **left, const struct dirent **right) {
    return strcasecmp((*left)->d_name, (*right)->d_name);
}

static void file_directory_json(
    struct connection *connection, const struct file_root *root, const char *relative, const char *directory
) {
    struct dirent **entries = NULL;
    const int count = scandir(directory, &entries, NULL, file_name_compare);
    if (count < 0) {
        send_error(connection, 403, "Cannot read that folder");
        return;
    }

    struct buffer out = {0};
    buffer_puts(&out, "{");
    json_field(&out, "root", root->id);
    buffer_puts(&out, ",");
    json_field(&out, "label", root->label);
    buffer_puts(&out, ",");
    json_field(&out, "path", relative ? relative : "");
    buffer_puts(&out, ",");
    json_number(&out, "protected", root->protected);
    buffer_puts(&out, ",");
    json_number(&out, "permissions", file_permissions_supported(directory));

    struct statvfs space;
    if (statvfs(directory, &space) == 0) {
        const unsigned long long unit = space.f_frsize ? space.f_frsize : space.f_bsize;
        const unsigned long long total = (unsigned long long) space.f_blocks * unit;
        const unsigned long long free_space = (unsigned long long) space.f_bavail * unit;
        buffer_printf(&out, ",\"space\":{\"total\":%llu,\"free\":%llu}", total, free_space);
    }

    buffer_puts(&out, ",\"items\":[");
    int first = 1;
    for (int i = 0; i < count; ++i) {
        struct dirent *entry = entries[i];
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            free(entry);
            continue;
        }

        char item_relative[PATH_MAX];
        const int relative_written =
            relative && *relative ? snprintf(item_relative, sizeof(item_relative), "%s/%s", relative, entry->d_name)
                                  : snprintf(item_relative, sizeof(item_relative), "%s", entry->d_name);
        if (relative_written < 1 || (size_t) relative_written >= sizeof(item_relative)
            || file_sensitive(root, item_relative)) {
            free(entry);
            continue;
        }

        char item_path[PATH_MAX];
        if (!join_path(item_path, sizeof(item_path), directory, entry->d_name)) {
            free(entry);
            continue;
        }

        struct stat info;
        if (lstat(item_path, &info) < 0) {
            free(entry);
            continue;
        }

        if (!first) buffer_puts(&out, ",");
        first = 0;
        buffer_puts(&out, "{");
        json_field(&out, "name", entry->d_name);
        buffer_puts(&out, ",");
        json_number(&out, "directory", S_ISDIR(info.st_mode));
        buffer_puts(&out, ",");
        json_number(&out, "link", S_ISLNK(info.st_mode));
        buffer_puts(&out, ",");
        json_number(&out, "bytes", S_ISREG(info.st_mode) ? (long long) info.st_size : 0);
        buffer_puts(&out, ",");
        json_number(&out, "modified", (long long) info.st_mtime);
        buffer_puts(&out, ",");
        json_number(&out, "mode", (long long) (info.st_mode & 0777));
        buffer_puts(&out, ",");
        json_number(&out, "permissions", S_ISREG(info.st_mode) || S_ISDIR(info.st_mode));
        if (code_required && S_ISREG(info.st_mode) && file_private(entry->d_name)) {
            buffer_puts(&out, ",");
            json_number(&out, "private", 1);
        }
        buffer_puts(&out, "}");
        free(entry);
    }
    free(entries);
    buffer_puts(&out, "]}");
    send_json(connection, &out);
    buffer_free(&out);
}

static int file_remove_tree(const char *path) {
    struct stat info;
    if (lstat(path, &info) < 0) return 0;
    if (!S_ISDIR(info.st_mode) || S_ISLNK(info.st_mode)) return unlink(path) == 0;

    DIR *directory = opendir(path);
    if (!directory) return 0;
    int ok = 1;
    struct dirent *entry;
    while (ok && (entry = readdir(directory))) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) continue;
        char child[PATH_MAX];
        if (!join_path(child, sizeof(child), path, entry->d_name) || !file_remove_tree(child)) ok = 0;
    }
    closedir(directory);
    return ok && rmdir(path) == 0;
}

static int file_copy_regular(const char *source, const char *target) {
    const int input = open(source, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (input < 0) return 0;

    struct stat info;
    if (fstat(input, &info) < 0 || !S_ISREG(info.st_mode)) {
        close(input);
        return 0;
    }

    char temporary[PATH_MAX];
    if (snprintf(temporary, sizeof(temporary), "%s.muweb.XXXXXX", target) < 1) {
        close(input);
        return 0;
    }
    const int output = mkstemp(temporary);
    if (output < 0) {
        close(input);
        return 0;
    }
    mode_t mode = info.st_mode & 0777;
    struct stat existing;
    if (lstat(target, &existing) == 0 && S_ISREG(existing.st_mode)) mode = existing.st_mode & 0777;
    if (fchmod(output, mode) < 0) {
        close(input);
        close(output);
        unlink(temporary);
        return 0;
    }

    int ok = 1;
    char block[MUWEB_SEND_CHUNK];
    ssize_t got;
    while ((got = read(input, block, sizeof(block))) > 0) {
        ssize_t offset = 0;
        while (offset < got) {
            const ssize_t put = write(output, block + offset, (size_t) (got - offset));
            if (put < 0 && errno == EINTR) continue;
            if (put <= 0) {
                ok = 0;
                break;
            }
            offset += put;
        }
        if (!ok) break;
    }
    if (got < 0 || fsync(output) < 0) ok = 0;
    if (close(input) < 0 || close(output) < 0) ok = 0;
    if (ok && file_rename(temporary, target) == 0) return 1;
    unlink(temporary);
    return 0;
}

static int file_copy_tree(const char *source, const char *target) {
    struct stat info;
    if (lstat(source, &info) < 0) return 0;
    if (S_ISREG(info.st_mode)) return file_copy_regular(source, target);
    if (!S_ISDIR(info.st_mode) || S_ISLNK(info.st_mode) || mkdir(target, info.st_mode & 0777) < 0) return 0;

    DIR *directory = opendir(source);
    if (!directory) {
        rmdir(target);
        return 0;
    }

    int ok = 1;
    struct dirent *entry;
    while (ok && (entry = readdir(directory))) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) continue;
        char source_child[PATH_MAX];
        char target_child[PATH_MAX];
        if (!join_path(source_child, sizeof(source_child), source, entry->d_name)
            || !join_path(target_child, sizeof(target_child), target, entry->d_name)
            || !file_copy_tree(source_child, target_child))
            ok = 0;
    }
    closedir(directory);
    if (ok && chmod(target, info.st_mode & 0777) == 0) return 1;
    file_remove_tree(target);
    return 0;
}

static int file_path_within(const char *parent, const char *path) {
    const size_t length = strlen(parent);
    return strncmp(parent, path, length) == 0 && (!path[length] || path[length] == '/');
}

static int file_change_mode(const char *path, const mode_t mode) {
    struct stat info;
    if (lstat(path, &info) < 0 || S_ISLNK(info.st_mode) || (!S_ISREG(info.st_mode) && !S_ISDIR(info.st_mode))) return 0;

    int flags = O_RDONLY | O_CLOEXEC | O_NOFOLLOW;
    if (S_ISDIR(info.st_mode)) flags |= O_DIRECTORY;
    const int descriptor = open(path, flags);
    if (descriptor < 0) return 0;

    const int changed = fchmod(descriptor, mode) == 0;
    close(descriptor);
    return changed;
}

static void file_pass_open(struct connection *connection, const char *path) {
    file_pass.token[0] = '\0';
    if (!random_token(file_pass.token, sizeof(file_pass.token))) {
        send_error(connection, 500, "Could not prepare that download");
        return;
    }
    snprintf(file_pass.path, sizeof(file_pass.path), "%s", path);
    file_pass.expires = time(NULL) + MUWEB_PASS_SECONDS;

    struct buffer out = {0};
    buffer_puts(&out, "{");
    json_field(&out, "pass", file_pass.token);
    buffer_puts(&out, "}");
    send_json(connection, &out);
    buffer_free(&out);
}

static int file_route(char *path, struct file_root **root, char **action, char **relative) {
    if (!path || !*path) return 0;
    char *slash = strchr(path, '/');
    if (!slash) return 0;
    *slash = '\0';
    *root = file_root_find(path);
    if (!*root || !file_root_available(*root)) return 0;

    *action = slash + 1;
    slash = strchr(*action, '/');
    if (slash) {
        *slash = '\0';
        *relative = slash + 1;
    } else {
        *relative = slash ? slash + 1 : (char *) "";
    }
    return 1;
}

static void file_log_json(struct connection *connection) {
    struct buffer out = {0};
    buffer_puts(&out, "{\"entries\":[");
    for (size_t i = 0; i < file_log_count; ++i) {
        const struct file_log_entry *entry = &file_log[(file_log_next + MUWEB_FILE_LOG - 1 - i) % MUWEB_FILE_LOG];
        const struct file_root *root = file_root_find(entry->root);
        if (i) buffer_puts(&out, ",");
        buffer_puts(&out, "{");
        json_number(&out, "time", (long long) entry->time);
        buffer_puts(&out, ",");
        json_field(&out, "action", entry->action);
        buffer_puts(&out, ",");
        buffer_printf(&out, "\"ok\":%s", entry->error ? "false" : "true");
        buffer_puts(&out, ",");
        json_number(&out, "status", entry->status);
        buffer_puts(&out, ",");
        json_field(&out, "root", entry->root);
        buffer_puts(&out, ",");
        json_field(&out, "label", root ? root->label : entry->root);
        buffer_puts(&out, ",");
        json_field(&out, "path", entry->path);
        if (entry->value) {
            buffer_puts(&out, ",");
            json_field(&out, strcmp(entry->action, "chmod") == 0 ? "mode" : "target", entry->value);
        }
        if (entry->size >= 0) {
            buffer_puts(&out, ",");
            json_number(&out, "size", entry->size);
        }
        if (entry->error) {
            buffer_puts(&out, ",");
            json_field(&out, "error", entry->error);
        }
        buffer_puts(&out, ",");
        json_field(&out, "client", entry->client);
        buffer_puts(&out, "}");
    }
    buffer_puts(&out, "]}");
    send_json(connection, &out);
    buffer_free(&out);
}

static void file_log_clear(void) {
    for (size_t i = 0; i < MUWEB_FILE_LOG; ++i) {
        free(file_log[i].path);
        free(file_log[i].value);
        free(file_log[i].error);
    }
    memset(file_log, 0, sizeof(file_log));
    file_log_next = 0;
    file_log_count = 0;
    file_log_lines = 0;
    unlink(MUWEB_FILE_LOG_PATH);
}

static void file_api(
    struct connection *connection, const char *method, char *path, const char *body, const size_t body_length,
    const char *range_header
) {
    if (path && strcmp(path, "log") == 0) {
        if (strcmp(method, "GET") == 0) {
            if (!code_required || unlocked(connection)) file_log_json(connection);
        } else if (strcmp(method, "DELETE") == 0) {
            if (!write_allowed(connection)) return;
            file_log_clear();
            send_text(connection, 200, "application/json", "{\"ok\":true}");
        } else {
            send_error(connection, 405, "Method not allowed");
        }
        return;
    }

    if (!path || !*path) {
        if (strcmp(method, "GET") != 0) {
            send_error(connection, 405, "Method not allowed");
            return;
        }
        file_roots_json(connection);
        return;
    }

    struct file_root *root;
    char *action;
    char *relative;
    if (!file_route(path, &root, &action, &relative)) {
        send_error(connection, 404, "Storage location is not available");
        return;
    }

    if (strcmp(action, "browse") == 0 && strcmp(method, "GET") == 0) {
        char target[PATH_MAX];
        if (!file_resolve_existing(root, relative, target, sizeof(target))) {
            send_error(connection, 404, "Folder not found");
            return;
        }
        struct stat info;
        if (stat(target, &info) < 0 || !S_ISDIR(info.st_mode)) {
            send_error(connection, 400, "That is not a folder");
            return;
        }
        file_directory_json(connection, root, relative, target);
        return;
    }

    if (strcmp(action, "archive") == 0 && strcmp(method, "POST") == 0) {
        file_archive_start(connection, root, relative, body, body_length);
        return;
    }

    if (strcmp(action, "archive-status") == 0 && strcmp(method, "GET") == 0) {
        char status_path[PATH_MAX];
        if (!file_archive_path(status_path, sizeof(status_path), relative, ".json")) {
            send_error(connection, 404, "Archive not found");
            return;
        }
        send_file(connection, status_path, NULL);
        return;
    }

    if (strcmp(action, "archive-download") == 0 && strcmp(method, "GET") == 0) {
        char archive[PATH_MAX] = "";
        char status_path[PATH_MAX];
        int found = 0;
        for (size_t i = 0; !found && i < FILE_ARCHIVE_FORMATS; ++i)
            found = file_archive_path(archive, sizeof(archive), relative, file_archive_formats[i].suffix)
                    && access(archive, R_OK) == 0;
        if (!found || !file_archive_path(status_path, sizeof(status_path), relative, ".json")) {
            send_error(connection, 404, "Archive not found");
            return;
        }
        send_file(connection, archive, NULL);
        unlink(archive);
        unlink(status_path);
        return;
    }

    if (strcmp(action, "pass-download") == 0 && strcmp(method, "GET") == 0) {
        if (!file_archive_token_valid(relative) || strcmp(relative, file_pass.token) != 0
            || file_pass.expires <= time(NULL)) {
            send_error(connection, 404, "File not found");
            return;
        }
        connection->attachment = 1;
        send_file(connection, file_pass.path, range_header);
        return;
    }

    const int pass = strcmp(action, "pass") == 0 && strcmp(method, "POST") == 0;
    if (pass || (strcmp(action, "download") == 0 && strcmp(method, "GET") == 0)) {
        char target[PATH_MAX];
        if (!file_resolve_existing(root, relative, target, sizeof(target))) {
            send_error(connection, 404, "File not found");
            return;
        }
        struct stat info;
        if (stat(target, &info) == 0 && S_ISDIR(info.st_mode)) {
            send_error(connection, 400, "Download folders as an archive");
            return;
        }
        if (code_required && (pass || file_private(relative) || file_private(target)) && !unlocked(connection)) return;
        if (pass) {
            file_pass_open(connection, target);
            return;
        }
        connection->attachment = 1;
        send_file(connection, target, range_header);
        return;
    }

    if (strcmp(action, "upload") == 0 && strcmp(method, "PUT") == 0) {
        send_error(connection, 400, "Upload body was not streamed");
        return;
    }

    if (!file_mutation_allowed(connection, root)) return;

    if (strcmp(action, "mkdir") == 0 && strcmp(method, "POST") == 0) {
        char target[PATH_MAX];
        if (!file_resolve_target(root, relative, target, sizeof(target))) {
            send_error(connection, 400, "Invalid folder name");
            return;
        }
        if (mkdir(target, 0755) < 0) {
            send_error(connection, errno == EEXIST ? 409 : 500, "Could not create that folder");
            return;
        }
        cache_drop();
        send_text(connection, 200, "application/json", "{\"ok\":true}");
        return;
    }

    if (strcmp(action, "remove") == 0 && strcmp(method, "DELETE") == 0) {
        char target[PATH_MAX];
        if (!file_resolve_entry(root, relative, target, sizeof(target)) || !*relative) {
            send_error(connection, 404, "Item not found");
            return;
        }
        if (!file_remove_tree(target)) {
            send_error(connection, 500, "Could not remove that item");
            return;
        }
        cache_drop();
        send_text(connection, 200, "application/json", "{\"ok\":true}");
        return;
    }

    if (strcmp(action, "chmod") == 0 && strcmp(method, "POST") == 0) {
        char mode_text[8];
        if (!body_text(body, body_length, mode_text, sizeof(mode_text)) || strlen(mode_text) != 3) {
            send_error(connection, 400, "Use a three-digit permission mode");
            return;
        }
        for (const char *digit = mode_text; *digit; ++digit) {
            if (*digit < '0' || *digit > '7') {
                send_error(connection, 400, "Permission mode must contain only digits from 0 to 7");
                return;
            }
        }

        char target[PATH_MAX];
        if (!file_resolve_entry(root, relative, target, sizeof(target)) || !*relative) {
            send_error(connection, 404, "Item not found");
            return;
        }
        if (!file_permissions_supported(target)) {
            send_error(connection, 409, "This filesystem does not support Unix permissions");
            return;
        }

        const mode_t mode = (mode_t) strtoul(mode_text, NULL, 8);
        if (!file_change_mode(target, mode)) {
            send_error(connection, 500, "Could not change permissions");
            return;
        }
        send_text(connection, 200, "application/json", "{\"ok\":true}");
        return;
    }

    if ((strcmp(action, "move") == 0 || strcmp(action, "copy") == 0) && strcmp(method, "POST") == 0) {
        char destination_relative[PATH_MAX];
        if (!body_text(body, body_length, destination_relative, sizeof(destination_relative))) {
            send_error(connection, 400, "Invalid destination");
            return;
        }
        char source[PATH_MAX];
        char target[PATH_MAX];
        if (!file_resolve_entry(root, relative, source, sizeof(source))
            || !file_resolve_target(root, destination_relative, target, sizeof(target))) {
            send_error(connection, 400, "Invalid source or destination");
            return;
        }

        const int copied = strcmp(action, "copy") == 0;
        if (copied && file_path_within(source, target)) {
            send_error(connection, 400, "A folder cannot be copied into itself");
            return;
        }
        const int ok = copied ? file_copy_tree(source, target) : file_rename(source, target) == 0;
        if (!ok) {
            send_error(connection, 500, copied ? "Could not copy that item" : "Could not move that item");
            return;
        }
        cache_drop();
        send_text(connection, 200, "application/json", "{\"ok\":true}");
        return;
    }

    send_error(connection, 405, "Method not allowed");
}

static void handle_files_api(
    struct connection *connection, const char *method, char *path, const char *body, const size_t body_length,
    const char *range_header
) {
    char route[2048];
    snprintf(route, sizeof(route), "%s", path ? path : "");
    file_api(connection, method, path, body, body_length, range_header);
    if (strcmp(method, "GET") == 0) return;

    char value[PATH_MAX];
    if (!body_text(body, body_length, value, sizeof(value))) value[0] = '\0';
    file_log_route(connection, route, value);
}

static void handle_catalogue_api(
    struct connection *connection, const char *method, char *path, const char *body, const size_t body_length
) {
    if (!catalogue_root[0]) {
        send_error(connection, 404, "No catalogue is configured");
        return;
    }

    if (strcmp(path, "refresh") == 0 && strcmp(method, "POST") == 0) {
        cache_drop();
        send_text(connection, 200, "application/json", "{\"ok\":true}");
        return;
    }

    if (!*path) {
        if (strcmp(method, "GET") != 0) {
            send_error(connection, 405, "Method not allowed");
            return;
        }

        if (cache_fresh(&catalogue_cache)) {
            send_json(connection, &catalogue_cache.body);
            return;
        }

        struct buffer out = {0};
        if (catalogue_index_json(&out)) {
            cache_store(&catalogue_cache, &out);
            send_json(connection, &out);
        } else {
            send_error(connection, 500, "Could not read the catalogue");
        }
        buffer_free(&out);
        return;
    }

    char *rest = strchr(path, '/');
    if (rest) *rest++ = '\0';
    const char *system = path;

    if (!rest || !*rest) {
        if (strcmp(method, "GET") != 0) {
            send_error(connection, 405, "Method not allowed");
            return;
        }
        if (!safe_relative_path(system)) {
            send_error(connection, 400, "Invalid system name");
            return;
        }

        struct buffer out = {0};
        if (catalogue_system_json(&out, system))
            send_json(connection, &out);
        else
            send_error(connection, 404, "No such system");
        buffer_free(&out);
        return;
    }

    const char *type = NULL;
    const char *leaf = NULL;

    for (size_t i = 0; i < CATALOGUE_TYPE_COUNT; ++i) {
        const size_t length = strlen(catalogue_types[i]);
        if (strncmp(rest, catalogue_types[i], length) != 0 || rest[length] != '/') continue;
        if (type && strlen(type) >= length) continue;

        type = catalogue_types[i];
        leaf = rest + length + 1;
    }

    if (!type || !*leaf || !safe_relative_path(system) || !safe_relative_path(leaf)) {
        send_error(connection, 400, "Unknown catalogue type or name");
        return;
    }

    char relative[PATH_MAX];
    if ((size_t) snprintf(relative, sizeof(relative), "%s/%s/%s", system, type, leaf) >= sizeof(relative)) {
        send_error(connection, 400, "Path too long");
        return;
    }

    if (!write_allowed(connection)) return;

    if (strcmp(method, "POST") == 0) {
        if (!upload_extension_allowed(type, leaf)) {
            send_error(connection, 400, "That file type is not accepted here");
            return;
        }

        char target[PATH_MAX];
        if (!resolve_target(catalogue_root, relative, 1, target, sizeof(target))) {
            send_error(connection, 400, "Invalid destination");
            return;
        }
        if (!write_file_atomic(target, body, body_length)) {
            send_error(connection, 500, "Could not write that file");
            return;
        }
        cache_drop();

        log_verbose("stored %s (%zu bytes)", relative, body_length);
        send_text(connection, 200, "application/json", "{\"ok\":true}");
        return;
    }

    if (strcmp(method, "DELETE") == 0) {
        char target[PATH_MAX];
        if (!resolve_within(catalogue_root, relative, target, sizeof(target))) {
            send_error(connection, 404, "Not found");
            return;
        }
        if (unlink(target) < 0) {
            send_error(connection, 500, "Could not remove that file");
            return;
        }
        cache_drop();

        log_verbose("removed %s", relative);
        send_text(connection, 200, "application/json", "{\"ok\":true}");
        return;
    }

    send_error(connection, 405, "Method not allowed");
}

static const char *const override_kinds[] = {"core", "directory", "content"};

static int override_relative(const char *rest, char *out, const size_t size) {
    const size_t length = strlen(rest);
    if (length < 5 || strcmp(rest + length - 4, ".ini") != 0) return 0;

    for (size_t i = 0; i < sizeof(override_kinds) / sizeof(override_kinds[0]); i++) {
        const size_t kind_length = strlen(override_kinds[i]);
        if (strncmp(rest, override_kinds[i], kind_length) == 0 && rest[kind_length] == '/' && rest[kind_length + 1])
            return (size_t) snprintf(out, size, "settings/%s", rest) < size;
    }
    return 0;
}

static int overrides_walk(
    struct buffer *out, const char *kind, const char *directory, const char *relative, int *first, const int depth
) {
    if (depth > 8) return 1;

    DIR *handle = opendir(directory);
    if (!handle) return 1;

    int ok = 1;
    const struct dirent *entry;
    while (ok && (entry = readdir(handle))) {
        if (entry->d_name[0] == '.') continue;

        char child[PATH_MAX];
        char child_relative[PATH_MAX];
        if ((size_t) snprintf(child, sizeof(child), "%s/%s", directory, entry->d_name) >= sizeof(child)
            || (size_t) snprintf(
                   child_relative, sizeof(child_relative), "%s%s%s", relative, relative[0] ? "/" : "", entry->d_name
               ) >= sizeof(child_relative))
            continue;

        struct stat info;
        if (lstat(child, &info) != 0) continue;
        if (S_ISDIR(info.st_mode)) {
            ok = overrides_walk(out, kind, child, child_relative, first, depth + 1);
            continue;
        }

        const size_t length = strlen(entry->d_name);
        if (!S_ISREG(info.st_mode) || length < 5 || strcmp(entry->d_name + length - 4, ".ini") != 0) continue;

        char path[PATH_MAX];
        if ((size_t) snprintf(path, sizeof(path), "%s/%s", kind, child_relative) >= sizeof(path)) continue;
        ok = buffer_puts(out, *first ? "{" : ",{") && json_field(out, "kind", kind) && buffer_puts(out, ",")
             && json_field(out, "path", path) && buffer_puts(out, ",")
             && json_number(out, "bytes", (long long) info.st_size) && buffer_puts(out, ",")
             && json_number(out, "modified", (long long) info.st_mtime) && buffer_puts(out, "}");
        *first = 0;
    }

    closedir(handle);
    return ok;
}

static int pickles_overrides_json(struct buffer *out) {
    if (!buffer_puts(out, "{\"overrides\":[")) return 0;

    int first = 1;
    for (size_t i = 0; i < sizeof(override_kinds) / sizeof(override_kinds[0]); i++) {
        char directory[PATH_MAX];
        if ((size_t) snprintf(directory, sizeof(directory), "%s/settings/%s", pickles_root, override_kinds[i])
            >= sizeof(directory))
            continue;
        if (!overrides_walk(out, override_kinds[i], directory, "", &first, 0)) return 0;
    }

    return buffer_puts(out, "]}");
}

static void handle_pickles_override(
    struct connection *connection, const char *method, const char *rest, const char *body, const size_t body_length
) {
    char relative[PATH_MAX];
    if (!override_relative(rest, relative, sizeof(relative))) {
        send_error(connection, 400, "That is not a Pickles override");
        return;
    }

    char target[PATH_MAX];
    if (strcmp(method, "GET") == 0) {
        struct buffer content = {0};
        if (!resolve_within(pickles_root, relative, target, sizeof(target)) || !read_whole_file(target, &content)
            || !buffer_append(&content, "", 1)) {
            buffer_free(&content);
            send_error(connection, 404, "No such override");
            return;
        }

        struct buffer out = {0};
        if (buffer_puts(&out, "{") && json_field(&out, "text", content.data) && buffer_puts(&out, "}"))
            send_json(connection, &out);
        else
            send_error(connection, 500, "Could not read that override");
        buffer_free(&out);
        buffer_free(&content);
        return;
    }

    if (strcmp(method, "PUT") == 0 || strcmp(method, "POST") == 0) {
        if (!write_allowed(connection)) return;
        if (body_length > 65536 || memchr(body ? body : "", '\0', body_length)) {
            send_error(connection, 400, "Overrides must be plain text of 64 KB or less");
            return;
        }
        if (!resolve_target(pickles_root, relative, 1, target, sizeof(target))
            || !write_file_atomic(target, body ? body : "", body_length)) {
            send_error(connection, 500, "Could not write that override");
            return;
        }

        log_verbose("saved override %s", rest);
        send_text(connection, 200, "application/json", "{\"ok\":true}");
        return;
    }

    if (strcmp(method, "DELETE") == 0) {
        if (!write_allowed(connection)) return;
        if (!resolve_within(pickles_root, relative, target, sizeof(target)) || unlink(target) < 0) {
            send_error(connection, 404, "No such override");
            return;
        }

        static const char *const sidecars[] = {".known_good", ".launching"};
        for (size_t i = 0; i < sizeof(sidecars) / sizeof(sidecars[0]); i++) {
            char sidecar[PATH_MAX];
            if ((size_t) snprintf(sidecar, sizeof(sidecar), "%s%s", target, sidecars[i]) < sizeof(sidecar))
                unlink(sidecar);
        }

        log_verbose("removed override %s", rest);
        send_text(connection, 200, "application/json", "{\"ok\":true}");
        return;
    }

    send_error(connection, 405, "Method not allowed");
}

static void handle_pickles_api(
    struct connection *connection, const char *method, char *path, const char *body, const size_t body_length
) {
    if (!pickles_root[0]) {
        send_error(connection, 404, "No save tree is configured");
        return;
    }

    if (!*path) {
        if (strcmp(method, "GET") != 0) {
            send_error(connection, 405, "Method not allowed");
            return;
        }

        if (cache_fresh(&pickles_cache)) {
            send_json(connection, &pickles_cache.body);
            return;
        }

        struct buffer out = {0};
        if (pickles_index_json(&out)) {
            cache_store(&pickles_cache, &out);
            send_json(connection, &out);
        } else {
            send_error(connection, 500, "Could not read the save tree");
        }
        buffer_free(&out);
        return;
    }

    if (strcmp(path, "overrides") == 0) {
        if (strcmp(method, "GET") != 0) {
            send_error(connection, 405, "Method not allowed");
            return;
        }

        struct buffer out = {0};
        if (pickles_overrides_json(&out))
            send_json(connection, &out);
        else
            send_error(connection, 500, "Could not read the overrides");
        buffer_free(&out);
        return;
    }

    char *rest = strchr(path, '/');
    if (rest) *rest++ = '\0';
    const char *section = path;

    if (!rest || !*rest || !safe_relative_path(rest)) {
        send_error(connection, 400, "Invalid path");
        return;
    }

    if (strcmp(section, "override") == 0) {
        handle_pickles_override(connection, method, rest, body, body_length);
        return;
    }

    if (strcmp(section, "state") == 0) {
        if (strcmp(method, "GET") == 0) {
            struct buffer out = {0};
            if (pickles_content_json(&out, rest))
                send_json(connection, &out);
            else
                send_error(connection, 404, "No saves for that content");
            buffer_free(&out);
            return;
        }

        if (strcmp(method, "DELETE") == 0) {
            if (!write_allowed(connection)) return;

            char *slot = strrchr(rest, '/');
            if (!slot) {
                send_error(connection, 400, "Expected a slot to remove");
                return;
            }
            *slot++ = '\0';

            char content_relative[PATH_MAX];
            char content_path[PATH_MAX];
            if ((size_t) snprintf(content_relative, sizeof(content_relative), "state/%s", rest)
                    >= sizeof(content_relative)
                || !resolve_within(pickles_root, content_relative, content_path, sizeof(content_path))) {
                send_error(connection, 404, "No saves for that content");
                return;
            }

            char state_path[PATH_MAX];
            char preview_path[PATH_MAX];
            char manifest_path[PATH_MAX];
            char name[NAME_MAX + 1];

            snprintf(name, sizeof(name), "%s.state", slot);
            if (!join_path(state_path, sizeof(state_path), content_path, name)) {
                send_error(connection, 400, "Path too long");
                return;
            }
            snprintf(name, sizeof(name), "%s.png", slot);
            join_path(preview_path, sizeof(preview_path), content_path, name);
            join_path(manifest_path, sizeof(manifest_path), content_path, "states.ini");

            if (unlink(state_path) < 0) {
                send_error(connection, 404, "No such slot");
                return;
            }
            unlink(preview_path);
            manifest_drop_group(manifest_path, slot);
            cache_drop();

            log_verbose("removed slot %s from %s", slot, rest);
            send_text(connection, 200, "application/json", "{\"ok\":true}");
            return;
        }

        send_error(connection, 405, "Method not allowed");
        return;
    }

    if (strcmp(section, "sram") == 0) {
        if (strcmp(method, "POST") != 0) {
            send_error(connection, 405, "Method not allowed");
            return;
        }
        if (!write_allowed(connection)) return;
        if (!is_save_extension(rest)) {
            send_error(connection, 400, "That is not a supported save file");
            return;
        }

        char relative[PATH_MAX];
        char target[PATH_MAX];
        if ((size_t) snprintf(relative, sizeof(relative), "sram/%s", rest) >= sizeof(relative)
            || !resolve_target(pickles_root, relative, 1, target, sizeof(target))) {
            send_error(connection, 400, "Invalid destination");
            return;
        }
        if (!write_file_atomic(target, body, body_length)) {
            send_error(connection, 500, "Could not write that file");
            return;
        }
        drop_checksum(target);
        manifest_mark_import(rest);
        cache_drop();

        log_verbose("restored %s (%zu bytes)", relative, body_length);
        send_text(connection, 200, "application/json", "{\"ok\":true}");
        return;
    }

    if (strcmp(section, "backup") == 0) {
        if (strcmp(method, "POST") != 0) {
            send_error(connection, 405, "Method not allowed");
            return;
        }
        if (!write_allowed(connection)) return;

        char *save = strchr(rest, '/');
        if (!save) {
            send_error(connection, 400, "Expected a save to restore");
            return;
        }
        *save++ = '\0';

        char *end = NULL;
        const long index = strtol(rest, &end, 10);
        if (!end || *end || index < 0 || index > 31 || !*save || !safe_relative_path(save)) {
            send_error(connection, 400, "Invalid backup");
            return;
        }

        char live_relative[PATH_MAX];
        char live[PATH_MAX];
        char backup[PATH_MAX];
        if ((size_t) snprintf(live_relative, sizeof(live_relative), "sram/%s", save) >= sizeof(live_relative)
            || !resolve_within(pickles_root, live_relative, live, sizeof(live))
            || (size_t) snprintf(backup, sizeof(backup), "%s.bk%ld", live, index) >= sizeof(backup)) {
            send_error(connection, 404, "No such save");
            return;
        }

        struct buffer content = {0};
        if (!read_whole_file(backup, &content)) {
            buffer_free(&content);
            send_error(connection, 404, "No such backup");
            return;
        }

        const int stored = write_file_atomic(live, content.data ? content.data : "", content.length);
        const long long restored = (long long) content.length;
        buffer_free(&content);

        if (!stored) {
            send_error(connection, 500, "Could not write that save");
            return;
        }
        drop_checksum(live);
        manifest_mark_import(save);
        cache_drop();

        log_verbose("restored %s from backup %ld", save, index);

        struct buffer out = {0};
        buffer_puts(&out, "{\"ok\":true,");
        json_number(&out, "bytes", restored);
        buffer_puts(&out, "}");
        send_json(connection, &out);
        buffer_free(&out);
        return;
    }

    send_error(connection, 404, "Not found");
}

static void handle_content_api(struct connection *connection, const char *method, char *path) {
    if (!catalogue_root[0] || !content_root_count) {
        send_error(connection, 404, "No content is configured");
        return;
    }

    if (strcmp(method, "GET") != 0) {
        send_error(connection, 405, "Method not allowed");
        return;
    }

    assignment_check();
    struct buffer out = {0};

    if (!*path) {
        if (cache_fresh(&content_cache)) {
            send_json(connection, &content_cache.body);
            return;
        }

        if (content_index_json(&out)) {
            cache_store(&content_cache, &out);
            send_json(connection, &out);
        } else {
            send_error(connection, 500, "Could not read the content");
        }
        buffer_free(&out);
        return;
    }

    const size_t length = strlen(path);
    if (length && path[length - 1] == '/') path[length - 1] = '\0';

    if (!safe_relative_path(path)) {
        send_error(connection, 400, "Invalid folder name");
        return;
    }

    if (cache_fresh(&folder_cache) && strcmp(folder_cached_name, path) == 0) {
        send_json(connection, &folder_cache.body);
        return;
    }

    if (content_folder_json(&out, path)) {
        cache_store(&folder_cache, &out);
        snprintf(folder_cached_name, sizeof(folder_cached_name), "%s", path);
        send_json(connection, &out);
    } else {
        send_error(connection, 404, "No such folder");
    }

    buffer_free(&out);
}

typedef struct {
    char path[PATH_MAX];
    char system[PATH_MAX];
    char name[PATH_MAX];
} pointer_entry;

typedef struct {
    char id[PATH_MAX];
    char sort[PATH_MAX];
    time_t modified;
    pointer_entry entry;
} pointer_item;

static uint32_t pointer_hash(const char *text) {
    uint32_t hash = 2166136261U;
    for (const unsigned char *p = (const unsigned char *) text; *p; ++p) {
        hash ^= *p;
        hash *= 16777619U;
    }
    return hash;
}

static int is_cfg_name(const char *name) {
    const size_t length = strlen(name);
    return name[0] != '.' && length > 4 && strcasecmp(name + length - 4, ".cfg") == 0;
}

static void trim_line(char *line) {
    size_t length = strlen(line);
    while (length && (line[length - 1] == '\n' || line[length - 1] == '\r'))
        line[--length] = '\0';
}

static int pointer_read(const char *file, pointer_entry *entry) {
    memset(entry, 0, sizeof(*entry));

    FILE *stream = fopen(file, "r");
    if (!stream) return 0;

    const int read = fgets(entry->path, sizeof(entry->path), stream) != NULL;
    if (read && fgets(entry->system, sizeof(entry->system), stream) && !fgets(entry->name, sizeof(entry->name), stream))
        entry->name[0] = '\0';
    fclose(stream);

    trim_line(entry->path);
    trim_line(entry->system);
    trim_line(entry->name);
    return read && entry->path[0];
}

static int pointer_write(const char *file, const pointer_entry *entry) {
    struct buffer text = {0};
    const int built = buffer_printf(&text, "%s\n%s\n%s", entry->path, entry->system, entry->name);
    const int written = built && write_file_atomic(file, text.data, text.length);
    buffer_free(&text);
    return written;
}

static void path_stem(const char *path, char *out, const size_t size) {
    const char *base = strrchr(path, '/');
    snprintf(out, size, "%s", base ? base + 1 : path);

    char *dot = strrchr(out, '.');
    if (dot && dot != out) *dot = '\0';
}

static int pointer_file_name(const char *path, char *out, const size_t size) {
    char stem[PATH_MAX];
    path_stem(path, stem, sizeof(stem));

    const int written = snprintf(out, size, "%s-%08X.cfg", stem, pointer_hash(path));
    return written > 0 && (size_t) written < size;
}

typedef struct {
    char source[PATH_MAX];
    char target[PATH_MAX];
    pointer_entry before;
    pointer_entry after;
    struct timespec times[2];
    int had_time;
} pointer_rename_change;

static int pointer_rename_change_add(
    pointer_rename_change **changes, size_t *count, size_t *capacity, const char *file, const char *new_path,
    const char *new_name
) {
    pointer_entry entry;
    if (!pointer_read(file, &entry) || strcmp(entry.path, new_path) == 0) return 1;

    if (*count == *capacity) {
        const size_t grown_capacity = *capacity ? *capacity * 2 : 8;
        pointer_rename_change *grown = realloc(*changes, grown_capacity * sizeof(*grown));
        if (!grown) return 0;
        *changes = grown;
        *capacity = grown_capacity;
    }

    pointer_rename_change *change = &(*changes)[*count];
    memset(change, 0, sizeof(*change));
    snprintf(change->source, sizeof(change->source), "%s", file);
    change->before = entry;
    change->after = entry;
    snprintf(change->after.path, sizeof(change->after.path), "%s", new_path);
    snprintf(change->after.name, sizeof(change->after.name), "%s", new_name);

    char leaf[PATH_MAX];
    const char *slash = strrchr(file, '/');
    if (!slash || !pointer_file_name(new_path, leaf, sizeof(leaf))
        || (size_t) snprintf(change->target, sizeof(change->target), "%.*s/%s", (int) (slash - file), file, leaf)
               >= sizeof(change->target)
        || strcmp(change->source, change->target) == 0)
        return 0;

    struct stat info;
    if (stat(file, &info) == 0) {
        change->times[0] = info.st_atim;
        change->times[1] = info.st_mtim;
        change->had_time = 1;
    }

    *count += 1;
    return 1;
}

static int pointer_rename_scan_folder(
    const char *folder, const char *old_path, const char *new_path, const char *new_name,
    pointer_rename_change **changes, size_t *count, size_t *capacity
) {
    DIR *directory = opendir(folder);
    if (!directory) return errno == ENOENT;

    int ok = 1;
    const struct dirent *entry;
    while (ok && (entry = readdir(directory))) {
        if (!is_cfg_name(entry->d_name)) continue;

        char file[PATH_MAX];
        pointer_entry pointer;
        if ((size_t) snprintf(file, sizeof(file), "%s/%s", folder, entry->d_name) >= sizeof(file)
            || !pointer_read(file, &pointer) || strcmp(pointer.path, old_path) != 0)
            continue;

        ok = pointer_rename_change_add(changes, count, capacity, file, new_path, new_name);
    }
    closedir(directory);
    return ok;
}

static int pointer_rename_scan_root(
    const char *root, const int folders, const char *old_path, const char *new_path, const char *new_name,
    pointer_rename_change **changes, size_t *count, size_t *capacity
) {
    if (!root[0]) return 1;
    if (!pointer_rename_scan_folder(root, old_path, new_path, new_name, changes, count, capacity)) return 0;
    if (!folders) return 1;

    DIR *directory = opendir(root);
    if (!directory) return errno == ENOENT;

    int ok = 1;
    const struct dirent *entry;
    while (ok && (entry = readdir(directory))) {
        if (entry->d_name[0] == '.') continue;

        char folder[PATH_MAX];
        struct stat info;
        if ((size_t) snprintf(folder, sizeof(folder), "%s/%s", root, entry->d_name) >= sizeof(folder)
            || lstat(folder, &info) < 0 || !S_ISDIR(info.st_mode))
            continue;

        ok = pointer_rename_scan_folder(folder, old_path, new_path, new_name, changes, count, capacity);
    }
    closedir(directory);
    return ok;
}

static int pointer_rename_target_seen(const pointer_rename_change *changes, const size_t before, const char *target) {
    for (size_t i = 0; i < before; ++i)
        if (strcmp(changes[i].target, target) == 0) return 1;
    return 0;
}

static void pointer_rename_remove_targets(const pointer_rename_change *changes, const size_t count) {
    for (size_t i = 0; i < count; ++i)
        if (!pointer_rename_target_seen(changes, i, changes[i].target)) unlink(changes[i].target);
}

static void pointer_rename_restore_sources(const pointer_rename_change *changes, const size_t count) {
    for (size_t i = 0; i < count; ++i) {
        if (!pointer_write(changes[i].source, &changes[i].before)) continue;
        if (changes[i].had_time) utimensat(AT_FDCWD, changes[i].source, changes[i].times, 0);
    }
}

static int pointer_content_rename_paths(
    const char *path, const char *name, char *source, const size_t source_size, char *target, const size_t target_size
) {
    char resolved[PATH_MAX];
    if (!realpath(path, resolved)) return 0;

    for (size_t i = 0; i < file_root_count; ++i) {
        const struct file_root *root = &file_roots[i];
        if (root->protected || !file_root_available(root)) continue;

        char resolved_root[PATH_MAX];
        if (!realpath(root->path, resolved_root) || !file_path_within(resolved_root, resolved)) continue;

        const size_t root_length = strlen(resolved_root);
        const char *relative = resolved[root_length] == '/' ? resolved + root_length + 1 : "";
        if (!*relative || !file_resolve_entry(root, relative, source, source_size)) return 0;

        char destination[PATH_MAX];
        const char *slash = strrchr(relative, '/');
        const int written =
            slash ? snprintf(destination, sizeof(destination), "%.*s/%s", (int) (slash - relative), relative, name)
                  : snprintf(destination, sizeof(destination), "%s", name);
        return written > 0 && (size_t) written < sizeof(destination)
               && file_resolve_target(root, destination, target, target_size);
    }
    return 0;
}

static void pointer_json(struct buffer *out, const pointer_item *item) {
    struct stat info;
    const int exists = stat(item->entry.path, &info) == 0 && S_ISREG(info.st_mode);

    buffer_puts(out, "{");
    json_field(out, "id", item->id);
    buffer_puts(out, ",");
    json_field(out, "path", item->entry.path);
    buffer_puts(out, ",");
    json_field(out, "system", item->entry.system);
    buffer_puts(out, ",");
    json_field(out, "name", item->entry.name);
    buffer_puts(out, ",");
    json_number(out, "modified", (long long) item->modified);
    buffer_puts(out, ",");
    json_number(out, "exists", exists);
    buffer_puts(out, "}");
}

static int pointer_newest_first(const void *left, const void *right) {
    const pointer_item *a = left;
    const pointer_item *b = right;
    if (a->modified != b->modified) return a->modified < b->modified ? 1 : -1;
    return strcasecmp(a->sort, b->sort);
}

static int pointer_by_name(const void *left, const void *right) {
    const pointer_item *a = left;
    const pointer_item *b = right;
    const int order = strcasecmp(a->sort, b->sort);
    return order ? order : strcmp(a->id, b->id);
}

static int pointer_scan(const char *root, const char *folder, pointer_item **items, size_t *count) {
    *items = NULL;
    *count = 0;

    char directory_path[PATH_MAX];
    if (!join_path(directory_path, sizeof(directory_path), root, folder)) return 0;

    DIR *directory = opendir(directory_path);
    if (!directory) return 0;

    size_t capacity = 0;
    const struct dirent *entry;
    while ((entry = readdir(directory))) {
        if (!is_cfg_name(entry->d_name)) continue;

        char file[PATH_MAX];
        if ((size_t) snprintf(file, sizeof(file), "%s/%s", directory_path, entry->d_name) >= sizeof(file)) continue;

        struct stat info;
        if (lstat(file, &info) < 0 || !S_ISREG(info.st_mode)) continue;

        if (*count == capacity) {
            const size_t grown_capacity = capacity ? capacity * 2 : 32;
            pointer_item *grown = realloc(*items, grown_capacity * sizeof(*grown));
            if (!grown) break;
            *items = grown;
            capacity = grown_capacity;
        }

        pointer_item *item = &(*items)[*count];
        if (!pointer_read(file, &item->entry)) continue;

        if (folder && *folder)
            snprintf(item->id, sizeof(item->id), "%s/%s", folder, entry->d_name);
        else
            snprintf(item->id, sizeof(item->id), "%s", entry->d_name);

        snprintf(item->sort, sizeof(item->sort), "%s", item->entry.name[0] ? item->entry.name : entry->d_name);
        item->modified = info.st_mtime;
        *count += 1;
    }

    closedir(directory);
    return 1;
}

static void pointer_list_json(struct buffer *out, const pointer_item *items, const size_t count) {
    buffer_puts(out, "[");
    for (size_t i = 0; i < count; ++i) {
        if (i) buffer_puts(out, ",");
        pointer_json(out, &items[i]);
    }
    buffer_puts(out, "]");
}

static int module_open(const char *name) {
    DIR *proc = opendir("/proc");
    if (!proc) return 0;

    int found = 0;
    const struct dirent *entry;
    while (!found && (entry = readdir(proc))) {
        if (!isdigit((unsigned char) entry->d_name[0])) continue;

        char path[64];
        if ((size_t) snprintf(path, sizeof(path), "/proc/%s/comm", entry->d_name) >= sizeof(path)) continue;

        FILE *file = fopen(path, "r");
        if (!file) continue;

        char comm[32] = "";
        if (fgets(comm, sizeof(comm), file)) {
            comm[strcspn(comm, "\n")] = '\0';
            found = strcmp(comm, name) == 0;
        }
        fclose(file);
    }

    closedir(proc);
    return found;
}

static int history_json(struct buffer *out) {
    pointer_item *items = NULL;
    size_t count = 0;
    pointer_scan(history_root, NULL, &items, &count);
    if (count) qsort(items, count, sizeof(*items), pointer_newest_first);

    buffer_puts(out, "{");
    json_number(out, "busy", module_open("muxhistory"));
    buffer_puts(out, ",\"items\":");
    pointer_list_json(out, items, count);
    buffer_puts(out, "}");

    free(items);
    return 1;
}

static int folder_name_compare(const void *left, const void *right) {
    return strcasecmp(*(char *const *) left, *(char *const *) right);
}

static int collection_json(struct buffer *out) {
    pointer_item *items = NULL;
    size_t count = 0;
    pointer_scan(collection_root, NULL, &items, &count);
    if (count) qsort(items, count, sizeof(*items), pointer_by_name);

    buffer_puts(out, "{");
    json_number(out, "busy", module_open("muxcollect"));
    buffer_puts(out, ",\"items\":");
    pointer_list_json(out, items, count);
    free(items);

    char **folders = NULL;
    size_t folder_count = 0;
    size_t folder_capacity = 0;

    DIR *directory = opendir(collection_root);
    if (directory) {
        const struct dirent *entry;
        while ((entry = readdir(directory))) {
            if (entry->d_name[0] == '.' || strcmp(entry->d_name, "kiosk") == 0) continue;

            char full[PATH_MAX];
            if ((size_t) snprintf(full, sizeof(full), "%s/%s", collection_root, entry->d_name) >= sizeof(full))
                continue;

            struct stat info;
            if (lstat(full, &info) < 0 || !S_ISDIR(info.st_mode)) continue;

            if (folder_count == folder_capacity) {
                const size_t grown_capacity = folder_capacity ? folder_capacity * 2 : 16;
                char **grown = realloc(folders, grown_capacity * sizeof(*grown));
                if (!grown) break;
                folders = grown;
                folder_capacity = grown_capacity;
            }

            folders[folder_count] = strdup(entry->d_name);
            if (folders[folder_count]) folder_count += 1;
        }
        closedir(directory);
    }

    if (folder_count) qsort(folders, folder_count, sizeof(*folders), folder_name_compare);

    buffer_puts(out, ",\"collections\":[");
    for (size_t i = 0; i < folder_count; ++i) {
        pointer_scan(collection_root, folders[i], &items, &count);
        if (count) qsort(items, count, sizeof(*items), pointer_by_name);

        if (i) buffer_puts(out, ",");
        buffer_puts(out, "{");
        json_field(out, "name", folders[i]);
        buffer_puts(out, ",\"items\":");
        pointer_list_json(out, items, count);
        buffer_puts(out, "}");

        free(items);
        free(folders[i]);
    }
    buffer_puts(out, "]}");

    free(folders);
    return 1;
}

static int body_text(const char *body, const size_t length, char *out, const size_t size) {
    if (length >= size) return 0;

    memcpy(out, body, length);
    out[length] = '\0';

    size_t used = length;
    while (used && isspace((unsigned char) out[used - 1]))
        out[--used] = '\0';

    for (size_t i = 0; i < used; ++i)
        if ((unsigned char) out[i] < 0x20) return 0;
    return 1;
}

static int single_name(const char *name) {
    return safe_relative_path(name) && !strchr(name, '/');
}

static int split_action(char *path, const char **action) {
    *action = NULL;

    char *slash = strrchr(path, '/');
    if (!slash) return 1;

    const char *last = slash + 1;
    if (strcmp(last, "path") == 0 || strcmp(last, "move") == 0 || strcmp(last, "rename") == 0
        || strcmp(last, "collect") == 0 || strcmp(last, "add") == 0) {
        *slash = '\0';
        *action = last;
    }
    return *path != '\0';
}

static void derive_system(const char *path, char *out, const size_t size) {
    const char *roms = strstr(path, "/ROMS/");
    if (!roms) return;

    roms += 6;
    const char *slash = strrchr(roms, '/');
    if (!slash || slash == roms) return;
    snprintf(out, size, "%.*s", (int) (slash - roms), roms);
}

static int folder_holds_path(const char *folder, const char *path, const char *except) {
    DIR *directory = opendir(folder);
    if (!directory) return 0;

    int found = 0;
    const struct dirent *entry;
    while (!found && (entry = readdir(directory))) {
        if (!is_cfg_name(entry->d_name)) continue;

        char file[PATH_MAX];
        if ((size_t) snprintf(file, sizeof(file), "%s/%s", folder, entry->d_name) >= sizeof(file)) continue;
        if (except && strcmp(file, except) == 0) continue;

        pointer_entry existing;
        found = pointer_read(file, &existing) && strcmp(existing.path, path) == 0;
    }

    closedir(directory);
    return found;
}

static void pointer_update_path(
    struct connection *connection, const char *root, const char *id, const char *body, const size_t body_length
) {
    char file[PATH_MAX];
    if (!is_cfg_name(strrchr(id, '/') ? strrchr(id, '/') + 1 : id) || !resolve_within(root, id, file, sizeof(file))) {
        send_error(connection, 404, "That entry no longer exists");
        return;
    }

    char new_path[PATH_MAX];
    if (!body_text(body, body_length, new_path, sizeof(new_path)) || new_path[0] != '/') {
        send_error(connection, 400, "Enter the full path to the content, starting with /");
        return;
    }

    struct stat info;
    if (stat(new_path, &info) < 0 || !S_ISREG(info.st_mode)) {
        send_error(connection, 400, "There is no file at that path");
        return;
    }

    pointer_entry entry;
    if (!pointer_read(file, &entry)) {
        send_error(connection, 500, "Could not read that entry");
        return;
    }

    struct stat previous;
    const int had_time = stat(file, &previous) == 0;

    char old_stem[PATH_MAX];
    char new_stem[PATH_MAX];
    path_stem(entry.path, old_stem, sizeof(old_stem));
    path_stem(new_path, new_stem, sizeof(new_stem));

    if (!entry.name[0] || strcmp(entry.name, old_stem) == 0) snprintf(entry.name, sizeof(entry.name), "%s", new_stem);
    derive_system(new_path, entry.system, sizeof(entry.system));
    snprintf(entry.path, sizeof(entry.path), "%s", new_path);

    char leaf[PATH_MAX];
    char target[PATH_MAX];
    const char *slash = strrchr(file, '/');
    if (!pointer_file_name(new_path, leaf, sizeof(leaf))
        || (size_t) snprintf(target, sizeof(target), "%.*s/%s", (int) (slash - file), file, leaf) >= sizeof(target)) {
        send_error(connection, 400, "That path is too long");
        return;
    }

    char folder[PATH_MAX];
    snprintf(folder, sizeof(folder), "%.*s", (int) (slash - file), file);
    if ((strcmp(target, file) != 0 && access(target, F_OK) == 0) || folder_holds_path(folder, new_path, file)) {
        send_error(connection, 409, "An entry for that content already exists");
        return;
    }

    if (!pointer_write(target, &entry)) {
        send_error(connection, 500, "Could not save that entry");
        return;
    }
    if (strcmp(target, file) != 0) unlink(file);

    if (had_time) {
        const struct timespec times[2] = {previous.st_atim, previous.st_mtim};
        utimensat(AT_FDCWD, target, times, 0);
    }

    log_verbose("repointed %s to %s", id, new_path);
    send_text(connection, 200, "application/json", "{\"ok\":true}");
}

static void pointer_rename_content(
    struct connection *connection, const char *root, const char *id, const char *body, const size_t body_length
) {
    char file[PATH_MAX];
    if (!is_cfg_name(strrchr(id, '/') ? strrchr(id, '/') + 1 : id) || !resolve_within(root, id, file, sizeof(file))) {
        send_error(connection, 404, "That entry no longer exists");
        return;
    }

    char name[NAME_MAX + 1];
    if (!body_text(body, body_length, name, sizeof(name)) || !single_name(name)) {
        send_error(connection, 400, "Enter a valid file name");
        return;
    }

    pointer_entry entry;
    if (!pointer_read(file, &entry)) {
        send_error(connection, 500, "Could not read that entry");
        return;
    }

    struct stat content;
    if (stat(entry.path, &content) < 0 || !S_ISREG(content.st_mode)) {
        send_error(connection, 404, "That content is no longer available");
        return;
    }

    char source[PATH_MAX];
    char target[PATH_MAX];
    if (!pointer_content_rename_paths(entry.path, name, source, sizeof(source), target, sizeof(target))) {
        send_error(connection, 403, "Content can only be renamed on user storage");
        return;
    }
    if (strcmp(source, target) == 0) {
        send_text(connection, 200, "application/json", "{\"ok\":true}");
        return;
    }
    if (access(target, F_OK) == 0) {
        send_error(connection, 409, "A file with that name already exists");
        return;
    }

    char display_name[PATH_MAX];
    path_stem(target, display_name, sizeof(display_name));

    pointer_rename_change *changes = NULL;
    size_t change_count = 0;
    size_t change_capacity = 0;
    const int scanned =
        pointer_rename_scan_root(
            history_root, 0, entry.path, target, display_name, &changes, &change_count, &change_capacity
        )
        && pointer_rename_scan_root(
            collection_root, 1, entry.path, target, display_name, &changes, &change_count, &change_capacity
        );
    if (!scanned || !change_count) {
        free(changes);
        send_error(connection, 500, "Could not prepare the content rename");
        return;
    }

    for (size_t i = 0; i < change_count; ++i) {
        if (access(changes[i].target, F_OK) == 0) {
            free(changes);
            send_error(connection, 409, "An entry for that file name already exists");
            return;
        }
    }

    size_t written = 0;
    for (; written < change_count; ++written) {
        if (pointer_rename_target_seen(changes, written, changes[written].target)) continue;
        if (!pointer_write(changes[written].target, &changes[written].after)) break;
        if (changes[written].had_time) utimensat(AT_FDCWD, changes[written].target, changes[written].times, 0);
    }
    if (written != change_count) {
        pointer_rename_remove_targets(changes, written);
        free(changes);
        send_error(connection, 500, "Could not update the content entries");
        return;
    }

    if (file_rename(source, target) < 0) {
        pointer_rename_remove_targets(changes, change_count);
        free(changes);
        send_error(connection, 500, "Could not rename the content file");
        return;
    }

    int removed = 1;
    for (size_t i = 0; i < change_count; ++i) {
        if (unlink(changes[i].source) < 0 && errno != ENOENT) removed = 0;
    }
    if (!removed) {
        if (file_rename(target, source) == 0) {
            pointer_rename_remove_targets(changes, change_count);
            pointer_rename_restore_sources(changes, change_count);
        }
        free(changes);
        send_error(connection, 500, "Could not finish the content rename");
        return;
    }

    log_verbose("renamed content %s to %s and updated %zu entries", source, target, change_count);
    free(changes);
    send_text(connection, 200, "application/json", "{\"ok\":true}");
}

static int collection_folder(const char *name, char *out, const size_t size) {
    if (!*name) {
        const int written = snprintf(out, size, "%s", collection_root);
        return written > 0 && (size_t) written < size;
    }
    if (!single_name(name)) return 0;

    struct stat info;
    return resolve_within(collection_root, name, out, size) && stat(out, &info) == 0 && S_ISDIR(info.st_mode);
}

static int lists_open(void) {
    return public_lists && !code_required;
}

static int lists_write_allowed(struct connection *connection) {
    return lists_open() || write_allowed(connection);
}

static void handle_history_api(
    struct connection *connection, const char *method, char *path, const char *body, const size_t body_length
) {
    if (!history_root[0]) {
        send_error(connection, 404, "History is not available");
        return;
    }

    if (!*path) {
        if (strcmp(method, "GET") != 0) {
            send_error(connection, 405, "Method not allowed");
            return;
        }
        struct buffer out = {0};
        history_json(&out);
        send_json(connection, &out);
        buffer_free(&out);
        return;
    }

    const char *action = NULL;
    if (!split_action(path, &action) || !single_name(path) || !is_cfg_name(path)) {
        send_error(connection, 400, "Invalid entry");
        return;
    }

    if (!lists_write_allowed(connection)) return;
    if (module_open("muxhistory")) {
        send_error(connection, 409, "History is open on the device, close it there to make changes");
        return;
    }

    if (!action && strcmp(method, "DELETE") == 0) {
        char file[PATH_MAX];
        if (!resolve_within(history_root, path, file, sizeof(file)) || unlink(file) < 0) {
            send_error(connection, 404, "That entry no longer exists");
            return;
        }
        log_verbose("removed history %s", path);
        send_text(connection, 200, "application/json", "{\"ok\":true}");
        return;
    }

    if (action && strcmp(action, "path") == 0 && strcmp(method, "PUT") == 0) {
        pointer_update_path(connection, history_root, path, body, body_length);
        return;
    }

    if (action && strcmp(action, "rename") == 0 && strcmp(method, "POST") == 0) {
        if (module_open("muxcollect")) {
            send_error(connection, 409, "Collections is open on the device, close it there to rename content");
            return;
        }
        pointer_rename_content(connection, history_root, path, body, body_length);
        return;
    }

    if (action && strcmp(action, "collect") == 0 && strcmp(method, "POST") == 0) {
        if (module_open("muxcollect")) {
            send_error(connection, 409, "Collections is open on the device, close it there to make changes");
            return;
        }
        if (!collection_root[0]) {
            send_error(connection, 404, "Collections are not available");
            return;
        }

        char file[PATH_MAX];
        pointer_entry entry;
        if (!resolve_within(history_root, path, file, sizeof(file)) || !pointer_read(file, &entry)) {
            send_error(connection, 404, "That entry no longer exists");
            return;
        }

        char name[PATH_MAX];
        char folder[PATH_MAX];
        if (!body_text(body, body_length, name, sizeof(name)) || !collection_folder(name, folder, sizeof(folder))) {
            send_error(connection, 400, "Choose an existing collection");
            return;
        }

        char leaf[PATH_MAX];
        char target[PATH_MAX];
        if (!pointer_file_name(entry.path, leaf, sizeof(leaf))
            || (size_t) snprintf(target, sizeof(target), "%s/%s", folder, leaf) >= sizeof(target)) {
            send_error(connection, 400, "That path is too long");
            return;
        }
        if (access(target, F_OK) == 0 || folder_holds_path(folder, entry.path, NULL)) {
            send_error(connection, 409, "That collection already holds this content");
            return;
        }

        path_stem(entry.path, entry.name, sizeof(entry.name));
        if (!pointer_write(target, &entry)) {
            send_error(connection, 500, "Could not add it to the collection");
            return;
        }

        log_verbose("collected %s into '%s'", path, name);
        send_text(connection, 200, "application/json", "{\"ok\":true}");
        return;
    }

    send_error(connection, 405, "Method not allowed");
}

static void handle_collection_api(
    struct connection *connection, const char *method, char *path, const char *body, const size_t body_length
) {
    if (!collection_root[0]) {
        send_error(connection, 404, "Collections are not available");
        return;
    }

    if (!*path) {
        if (strcmp(method, "GET") != 0) {
            send_error(connection, 405, "Method not allowed");
            return;
        }
        struct buffer out = {0};
        collection_json(&out);
        send_json(connection, &out);
        buffer_free(&out);
        return;
    }

    const char *action = NULL;
    if (!split_action(path, &action) || !safe_relative_path(path)) {
        send_error(connection, 400, "Invalid entry");
        return;
    }

    const char *slash = strchr(path, '/');
    const char *leaf = slash ? slash + 1 : path;
    const int is_item = is_cfg_name(leaf) && (!slash || !strchr(leaf, '/'));
    const int is_folder = !is_item && single_name(path);
    if (!is_item && !is_folder) {
        send_error(connection, 400, "Invalid entry");
        return;
    }

    if (!lists_write_allowed(connection)) return;
    if (module_open("muxcollect")) {
        send_error(connection, 409, "Collections is open on the device, close it there to make changes");
        return;
    }

    char name[PATH_MAX];
    if (body_length && !body_text(body, body_length, name, sizeof(name))) {
        send_error(connection, 400, "Invalid name");
        return;
    }
    if (!body_length) name[0] = '\0';

    if (is_folder && !action && strcmp(method, "PUT") == 0) {
        char folder[PATH_MAX];
        if (!join_path(folder, sizeof(folder), collection_root, path) || mkdir(folder, 0755) < 0) {
            send_error(
                connection, errno == EEXIST ? 409 : 500,
                errno == EEXIST ? "That collection already exists" : "Could not create the collection"
            );
            return;
        }
        log_verbose("created collection %s", path);
        send_text(connection, 200, "application/json", "{\"ok\":true}");
        return;
    }

    if (is_folder && action && strcmp(action, "add") == 0 && strcmp(method, "POST") == 0) {
        char content[PATH_MAX];
        struct stat info;
        if (!name[0] || name[0] != '/' || !realpath(name, content) || stat(content, &info) < 0
            || !S_ISREG(info.st_mode)) {
            send_error(connection, 400, "Choose an existing content file");
            return;
        }

        char folder[PATH_MAX];
        if (!collection_folder(path, folder, sizeof(folder))) {
            send_error(connection, 404, "That collection no longer exists");
            return;
        }
        if (folder_holds_path(folder, content, NULL)) {
            send_error(connection, 409, "That collection already holds this content");
            return;
        }

        char leaf[PATH_MAX];
        char target[PATH_MAX];
        pointer_entry entry = {0};
        snprintf(entry.path, sizeof(entry.path), "%s", content);
        derive_system(content, entry.system, sizeof(entry.system));
        path_stem(content, entry.name, sizeof(entry.name));
        if (!pointer_file_name(content, leaf, sizeof(leaf))
            || (size_t) snprintf(target, sizeof(target), "%s/%s", folder, leaf) >= sizeof(target)
            || !pointer_write(target, &entry)) {
            send_error(connection, 500, "Could not add that content");
            return;
        }

        log_verbose("added %s to collection %s", content, path);
        send_text(connection, 200, "application/json", "{\"ok\":true}");
        return;
    }

    if (strcmp(method, "DELETE") == 0 && !action) {
        char target[PATH_MAX];
        if (!resolve_within(collection_root, path, target, sizeof(target))) {
            send_error(connection, 404, "That entry no longer exists");
            return;
        }
        if ((is_folder ? rmdir(target) : unlink(target)) < 0) {
            send_error(
                connection, errno == ENOTEMPTY || errno == EEXIST ? 409 : 500,
                errno == ENOTEMPTY || errno == EEXIST ? "Empty the collection before removing it"
                                                      : "Could not remove that entry"
            );
            return;
        }
        log_verbose("removed collection %s", path);
        send_text(connection, 200, "application/json", "{\"ok\":true}");
        return;
    }

    if (is_item && action && strcmp(action, "path") == 0 && strcmp(method, "PUT") == 0) {
        pointer_update_path(connection, collection_root, path, body, body_length);
        return;
    }

    if (is_item && action && strcmp(action, "rename") == 0 && strcmp(method, "POST") == 0) {
        if (module_open("muxhistory")) {
            send_error(connection, 409, "History is open on the device, close it there to rename content");
            return;
        }
        pointer_rename_content(connection, collection_root, path, body, body_length);
        return;
    }

    if (action && strcmp(method, "POST") == 0
        && ((is_item && strcmp(action, "move") == 0) || (is_folder && strcmp(action, "rename") == 0))) {
        char source[PATH_MAX];
        if (!resolve_within(collection_root, path, source, sizeof(source))) {
            send_error(connection, 404, "That entry no longer exists");
            return;
        }

        char target[PATH_MAX];
        if (is_item) {
            char folder[PATH_MAX];
            if (!collection_folder(name, folder, sizeof(folder))
                || (size_t) snprintf(target, sizeof(target), "%s/%s", folder, strrchr(source, '/') + 1)
                       >= sizeof(target)) {
                send_error(connection, 400, "Choose an existing collection");
                return;
            }

            pointer_entry moving;
            if (strcmp(source, target) != 0 && pointer_read(source, &moving)
                && folder_holds_path(folder, moving.path, source)) {
                send_error(connection, 409, "That collection already holds this content");
                return;
            }
        } else if (!single_name(name) || !join_path(target, sizeof(target), collection_root, name)) {
            send_error(connection, 400, "Enter a name for the collection");
            return;
        }

        if (strcmp(source, target) == 0) {
            send_text(connection, 200, "application/json", "{\"ok\":true}");
            return;
        }
        if (access(target, F_OK) == 0) {
            send_error(
                connection, 409,
                is_item ? "That collection already holds this content" : "A collection with that name already exists"
            );
            return;
        }
        if (file_rename(source, target) < 0) {
            send_error(connection, 500, "Could not move that entry");
            return;
        }

        log_verbose("%s %s to '%s'", is_item ? "moved" : "renamed", path, name);
        send_text(connection, 200, "application/json", "{\"ok\":true}");
        return;
    }

    send_error(connection, 405, "Method not allowed");
}

static int screen_allowed(struct connection *connection) {
    if (!screen_interval || !screen_script[0] || !screen_image[0]) {
        send_error(connection, 404, "Remote View is not available");
        return 0;
    }
    if (screen_public) return 1;
    if (read_only || !code_required) {
        send_error(connection, 403, "Remote View needs Authentication enabled on the device");
        return 0;
    }
    return unlocked(connection);
}

static double seconds_since(const struct timespec *then) {
    if (!then->tv_sec && !then->tv_nsec) return 1e9;

    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double) (now.tv_sec - then->tv_sec) + (double) (now.tv_nsec - then->tv_nsec) / 1e9;
}

static int script_start(const char *script, const char *first, const char *second) {
    const pid_t pid = fork();
    if (pid < 0) return 0;
    if (pid > 0) return 1;

    setsid();
    for (int descriptor = 3; descriptor < 1024; ++descriptor)
        close(descriptor);
    execl("/bin/sh", "sh", script, first, second, (char *) NULL);
    _exit(127);
}

static int screen_capture(const double minimum_gap) {
    if (seconds_since(&screen_requested) < minimum_gap) return 0;
    clock_gettime(CLOCK_MONOTONIC, &screen_requested);
    screen_wanted = !script_start(screen_script, screen_image, screen_public ? "all" : "private");
    return !screen_wanted;
}

static int device_action_valid(const char *action) {
    static const char *const actions[] = {"restart", "shutdown", "report"};
    for (size_t i = 0; i < sizeof(actions) / sizeof(actions[0]); ++i)
        if (strcmp(action, actions[i]) == 0) return 1;
    return 0;
}

static void handle_device_api(struct connection *connection, const char *method, const char *action) {
    if (!device_script[0] || !device_action_valid(action)) {
        send_error(connection, 404, "Not found");
        return;
    }
    if (strcmp(method, "POST") != 0) {
        send_error(connection, 405, "Method not allowed");
        return;
    }
    if (!write_allowed(connection)) return;

    if (!script_start(device_script, action, NULL)) {
        send_error(connection, 500, "The device could not start that");
        return;
    }
    log_verbose("device %s", action);
    send_text(connection, 200, "application/json", "{\"ok\":true}");
}

static void screen_state(char *state, const size_t state_size, int *rotate) {
    snprintf(state, state_size, "ok");
    *rotate = screen_rotate;

    char path[PATH_MAX];
    if ((size_t) snprintf(path, sizeof(path), "%s.state", screen_image) >= sizeof(path)) return;

    FILE *file = fopen(path, "r");
    if (!file) return;

    char word[16] = "";
    int degrees = 0;
    const int fields = fscanf(file, "%15s %d", word, &degrees);
    if (fields >= 1) snprintf(state, state_size, "%s", word);
    if (fields == 2 && degrees >= 0 && degrees < 360 && degrees % 90 == 0) *rotate = degrees;
    fclose(file);
}

static int screen_live_slot(void) {
    for (size_t i = 0; i < MUWEB_LIVE_MAX; ++i) {
        if (screen_live_pids[i] > 0 && kill(screen_live_pids[i], 0) == 0) continue;
        screen_live_pids[i] = 0;
        return (int) i;
    }
    return -1;
}

static void connection_close(struct connection *connection);

static void screen_live_stream(struct connection *connection, const int raw) {
    if (!screen_live[0] || access(screen_live, X_OK) != 0) {
        send_error(connection, 404, "Live Remote View is not available");
        return;
    }

    const int slot = screen_live_slot();
    if (slot < 0) {
        send_error(connection, 503, "Live Remote View is already open in two places");
        return;
    }

    char headers[320];
    const int written = snprintf(
        headers, sizeof(headers),
        "HTTP/1.1 200 OK\r\n"
        "Server: muweb\r\n"
        "Connection: close\r\n"
        "Cache-Control: no-store\r\n"
        "X-Content-Type-Options: nosniff\r\n"
        "Referrer-Policy: no-referrer\r\n"
        "Content-Type: %s\r\n"
        "\r\n",
        raw ? "application/octet-stream" : "multipart/x-mixed-replace; boundary=muframe"
    );
    if (written < 0 || (size_t) written >= sizeof(headers)) {
        send_error(connection, 500, "Could not start Live Remote View");
        return;
    }
    const size_t length = (size_t) written;

    const pid_t pid = fork();
    if (pid < 0) {
        send_error(connection, 500, "Could not start Live Remote View");
        return;
    }

    if (pid == 0) {
        prctl(PR_SET_PDEATHSIG, SIGTERM);
        if (getppid() == 1) _exit(0);
        const int socket_fd = connection->socket;
        fcntl(socket_fd, F_SETFL, fcntl(socket_fd, F_GETFL, 0) & ~O_NONBLOCK);
        if (dup2(socket_fd, STDOUT_FILENO) < 0) _exit(1);
        for (int fd = 3; fd < 1024; ++fd)
            close(fd);

        size_t sent = 0;
        while (sent < length) {
            const ssize_t chunk = write(STDOUT_FILENO, headers + sent, length - sent);
            if (chunk < 0 && errno == EINTR) continue;
            if (chunk <= 0) _exit(1);
            sent += (size_t) chunk;
        }

        signal(SIGPIPE, SIG_DFL);
        char fps[8];
        char quality[8];
        snprintf(fps, sizeof(fps), "%d", screen_live_fps);
        snprintf(quality, sizeof(quality), "%d", screen_live_quality);

        const char *args[8];
        size_t count = 0;
        args[count++] = "muscreen";
        if (screen_live_fps) {
            args[count++] = "-f";
            args[count++] = fps;
        }
        if (screen_live_quality) {
            args[count++] = "-q";
            args[count++] = quality;
        }
        if (screen_public) args[count++] = "--all";
        args[count] = NULL;
        execv(screen_live, (char *const *) args);
        _exit(127);
    }

    screen_live_pids[slot] = pid;
    snprintf(
        screen_live_tokens[slot], sizeof(screen_live_tokens[slot]), "%s",
        session_valid(connection->auth_session) ? connection->auth_session : ""
    );
    log_verbose("started Live Remote View (pid %d)", (int) pid);
    connection_close(connection);
}

static int screen_audio_slot(void) {
    for (size_t i = 0; i < MUWEB_LIVE_MAX; ++i) {
        if (screen_audio_pids[i] > 0 && kill(screen_audio_pids[i], 0) == 0) continue;
        screen_audio_pids[i] = 0;
        return (int) i;
    }
    return -1;
}

static void screen_audio_stream(struct connection *connection) {
    if (!screen_audio[0] || access(screen_audio, X_OK) != 0) {
        send_error(connection, 404, "Live Remote View sound is not available");
        return;
    }

    const int slot = screen_audio_slot();
    if (slot < 0) {
        send_error(connection, 503, "Live Remote View sound is already playing in two places");
        return;
    }

    char headers[384];
    const int written = snprintf(
        headers, sizeof(headers),
        "HTTP/1.1 200 OK\r\n"
        "Server: muweb\r\n"
        "Connection: close\r\n"
        "Cache-Control: no-store\r\n"
        "X-Content-Type-Options: nosniff\r\n"
        "Referrer-Policy: no-referrer\r\n"
        "Content-Type: application/octet-stream\r\n"
        "X-Audio-Format: s16le; rate=%d; channels=2\r\n"
        "\r\n",
        screen_audio_rate
    );
    if (written < 0 || (size_t) written >= sizeof(headers)) {
        send_error(connection, 500, "Could not start Live Remote View sound");
        return;
    }
    const size_t length = (size_t) written;

    const pid_t pid = fork();
    if (pid < 0) {
        send_error(connection, 500, "Could not start Live Remote View sound");
        return;
    }

    if (pid == 0) {
        prctl(PR_SET_PDEATHSIG, SIGTERM);
        if (getppid() == 1) _exit(0);
        const int socket_fd = connection->socket;
        fcntl(socket_fd, F_SETFL, fcntl(socket_fd, F_GETFL, 0) & ~O_NONBLOCK);
        if (dup2(socket_fd, STDOUT_FILENO) < 0) _exit(1);
        for (int fd = 3; fd < 1024; ++fd)
            close(fd);

        size_t sent = 0;
        while (sent < length) {
            const ssize_t chunk = write(STDOUT_FILENO, headers + sent, length - sent);
            if (chunk < 0 && errno == EINTR) continue;
            if (chunk <= 0) _exit(1);
            sent += (size_t) chunk;
        }

        signal(SIGPIPE, SIG_DFL);
        char rate[8];
        snprintf(rate, sizeof(rate), "%d", screen_audio_rate);
        execl("/bin/sh", "sh", screen_audio, rate, (char *) NULL);
        _exit(127);
    }

    screen_audio_pids[slot] = pid;
    snprintf(
        screen_audio_tokens[slot], sizeof(screen_audio_tokens[slot]), "%s",
        session_valid(connection->auth_session) ? connection->auth_session : ""
    );
    log_verbose("started Live Remote View sound (pid %d)", (int) pid);
    connection_close(connection);
}

static void
handle_screen_api(struct connection *connection, const char *method, const char *path, const int peek, const int raw) {
    if (!screen_allowed(connection)) return;

    if (strcmp(path, "audio") == 0) {
        if (strcmp(method, "GET") != 0) {
            send_error(connection, 405, "Method not allowed");
            return;
        }
        screen_audio_stream(connection);
        return;
    }

    if (strcmp(path, "live") == 0) {
        if (strcmp(method, "GET") != 0) {
            send_error(connection, 405, "Method not allowed");
            return;
        }
        screen_live_stream(connection, raw);
        return;
    }

    if (strcmp(path, "image") == 0) {
        if (strcmp(method, "GET") != 0) {
            send_error(connection, 405, "Method not allowed");
            return;
        }
        if (access(screen_image, R_OK) != 0) {
            send_error(connection, 404, "No capture yet");
            return;
        }
        connection->revalidate = 1;
        send_file(connection, screen_image, NULL);
        return;
    }

    if (*path) {
        send_error(connection, 404, "Not found");
        return;
    }

    struct stat info;
    const int captured = stat(screen_image, &info) == 0 && S_ISREG(info.st_mode);
    const time_t now = time(NULL);
    const long age = captured ? (long) (now - info.st_mtime) : -1;

    if (strcmp(method, "POST") == 0) {
        if (!screen_capture(10.0)) screen_wanted = 1;
    } else if (strcmp(method, "GET") == 0) {
        if (screen_wanted)
            screen_capture(10.0);
        else if (!peek && !screen_manual && (!captured || age < 0 || age >= screen_interval))
            screen_capture(5.0);
    } else {
        send_error(connection, 405, "Method not allowed");
        return;
    }

    char state[16];
    int rotate = 0;
    screen_state(state, sizeof(state), &rotate);

    struct buffer out = {0};
    buffer_puts(&out, "{");
    json_number(&out, "captured", captured ? (long long) info.st_mtime : 0);
    buffer_puts(&out, ",");
    json_number(&out, "age", captured && age >= 0 ? age : -1);
    buffer_puts(&out, ",");
    json_number(&out, "interval", screen_interval);
    buffer_puts(&out, ",");
    json_number(&out, "rotate", rotate);
    buffer_puts(&out, ",");
    json_number(&out, "live", screen_live[0] && access(screen_live, X_OK) == 0);
    buffer_puts(&out, ",");
    json_number(&out, "audio", screen_audio[0] && access(screen_audio, X_OK) == 0);
    buffer_puts(&out, ",");
    json_number(&out, "audio_rate", screen_audio_rate);
    buffer_puts(&out, ",");
    json_number(&out, "manual", screen_manual);
    buffer_puts(&out, ",");
    json_field(&out, "state", state);
    buffer_puts(&out, "}");
    send_json(connection, &out);
    buffer_free(&out);
}

#define PLAYER_STATE   "/run/muos/wasabi/now.json"
#define PLAYER_CONTROL "/run/muos/wasabi/control"

static int player_command_valid(const char *command) {
    static const char *const commands[] = {"toggle", "play", "pause", "seek",      "skip",    "next",  "previous",
                                           "volume", "stop", "jump",  "setvolume", "shuffle", "repeat"};
    for (size_t index = 0; index < sizeof(commands) / sizeof(commands[0]); index++) {
        if (strcmp(command, commands[index]) == 0) return 1;
    }
    return 0;
}

#define PLAYER_LIST  "/run/muos/wasabi/list.json"
#define GAME_STATE   "/run/muos/pickles/now.json"
#define GAME_CONTROL "/run/muos/pickles/control"

static int state_fresh(const char *path) {
    struct stat info;
    return stat(path, &info) == 0 && time(NULL) - info.st_mtime <= 10;
}

static void handle_player_api(
    struct connection *connection, const char *method, const char *path, const char *body, const size_t body_length
) {
    if (strcmp(path, "list") == 0) {
        if (strcmp(method, "GET") != 0) {
            send_error(connection, 405, "Method not allowed");
            return;
        }
        connection->revalidate = 1;
        if (!state_fresh(PLAYER_STATE) || access(PLAYER_LIST, R_OK) != 0) {
            send_text(connection, 200, "application/json", "{\"items\":[]}");
            return;
        }
        send_file(connection, PLAYER_LIST, NULL);
        return;
    }

    if (!*path) {
        if (strcmp(method, "GET") != 0) {
            send_error(connection, 405, "Method not allowed");
            return;
        }
        connection->revalidate = 1;
        struct stat info;
        if (stat(PLAYER_STATE, &info) != 0 || time(NULL) - info.st_mtime > 10) {
            send_text(connection, 200, "application/json", "{\"active\":false}");
            return;
        }
        send_file(connection, PLAYER_STATE, NULL);
        return;
    }

    if (strcmp(method, "POST") != 0) {
        send_error(connection, 405, "Method not allowed");
        return;
    }
    if (!player_command_valid(path)) {
        send_error(connection, 404, "Not found");
        return;
    }
    if (!lists_write_allowed(connection)) return;

    double value = 0.0;
    if (body && body_length > 0 && body_length < 32) {
        char number[32];
        memcpy(number, body, body_length);
        number[body_length] = '\0';
        char *end = NULL;
        value = strtod(number, &end);
        if (end == number || value != value || value > 1e7 || value < -1e7) {
            send_error(connection, 400, "Invalid value");
            return;
        }
    }

    const int control = open(PLAYER_CONTROL, O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (control < 0) {
        send_error(connection, 409, "Wasabi is not playing anything");
        return;
    }
    char line[64];
    const int length = snprintf(line, sizeof(line), "%s %.3f\n", path, value);
    const ssize_t written = length > 0 ? write(control, line, (size_t) length) : -1;
    close(control);
    if (written != length) {
        send_error(connection, 503, "Wasabi did not accept that command");
        return;
    }
    send_text(connection, 200, "application/json", "{\"ok\":true}");
}

#define REMOTE_SOCKET    "/run/muinput/remote.sock"
#define REMOTE_KEYS      "/run/muinput/remote.keys"
#define REMOTE_LOCK      "/run/muinput/physical.lock"
#define AUDIO_SCRIPT     "/opt/muos/script/device/audio.sh"
#define BRIGHT_SCRIPT    "/opt/muos/script/device/bright.sh"
#define REMOTE_LEVEL_GAP 0.12

static int remote_button_name(const char *name) {
    const size_t length = strlen(name);
    if (!length || length > 8) return 0;
    for (const char *p = name; *p; ++p) {
        if (!islower((unsigned char) *p) && !isdigit((unsigned char) *p)) return 0;
    }
    return 1;
}

static int remote_send(const char *message) {
    if (remote_socket < 0) {
        remote_socket = socket(AF_UNIX, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
        if (remote_socket < 0) return 0;
    }

    struct sockaddr_un address = {.sun_family = AF_UNIX};
    snprintf(address.sun_path, sizeof(address.sun_path), "%s", REMOTE_SOCKET);
    const ssize_t sent =
        sendto(remote_socket, message, strlen(message), 0, (const struct sockaddr *) &address, sizeof(address));
    return sent == (ssize_t) strlen(message);
}

static int remote_level(const int kind, const char *direction) {
    const char *step = strcmp(direction, "up") == 0 ? "U" : strcmp(direction, "down") == 0 ? "D" : NULL;
    if (!step) return -1;
    if (seconds_since(&remote_level_at[kind]) < REMOTE_LEVEL_GAP) return 1;
    clock_gettime(CLOCK_MONOTONIC, &remote_level_at[kind]);

    const pid_t pid = fork();
    if (pid < 0) return 0;
    if (pid > 0) return 1;

    setsid();
    for (int descriptor = 3; descriptor < 1024; ++descriptor)
        close(descriptor);
    execl("/bin/sh", "sh", kind ? BRIGHT_SCRIPT : AUDIO_SCRIPT, step, (char *) NULL);
    _exit(127);
}

static int remote_stick_axis(const char *name) {
    return strcmp(name, "lx") == 0 || strcmp(name, "ly") == 0 || strcmp(name, "rx") == 0 || strcmp(name, "ry") == 0;
}

static int remote_stick_message(const char *body, const size_t body_length, char *message, const size_t size) {
    char text[128];
    if (!body || !body_length || body_length >= sizeof(text)) return 0;
    memcpy(text, body, body_length);
    text[body_length] = '\0';

    size_t used = 0;
    int pairs = 0;
    char *save = NULL;
    for (char *axis = strtok_r(text, " \r\n", &save); axis; axis = strtok_r(NULL, " \r\n", &save)) {
        char *level_text = strtok_r(NULL, " \r\n", &save);
        if (!level_text || pairs >= 4) return 0;
        if (!remote_stick_axis(axis)) return 0;

        char *end = NULL;
        double level = strtod(level_text, &end);
        if (end == level_text || *end || level != level) return 0;
        if (level < -1.0) level = -1.0;
        if (level > 1.0) level = 1.0;

        const int written = snprintf(message + used, size - used, "%s%s %.3f", pairs ? "\n" : "", axis, level);
        if (written < 0 || (size_t) written >= size - used) return 0;
        used += (size_t) written;
        pairs++;
    }
    return pairs > 0;
}

static void handle_input_api(
    struct connection *connection, const char *method, char *path, const char *body, const size_t body_length
) {
    if (!remote_input) {
        send_error(connection, 404, "Remote controls are not available");
        return;
    }

    if (!*path) {
        if (strcmp(method, "GET") != 0) {
            send_error(connection, 405, "Method not allowed");
            return;
        }

        char keys[256] = "";
        FILE *file = fopen(REMOTE_KEYS, "r");
        if (file) {
            if (!fgets(keys, sizeof(keys), file)) keys[0] = '\0';
            fclose(file);
        }
        keys[strcspn(keys, "\r\n")] = '\0';

        struct buffer out = {0};
        buffer_puts(&out, "{\"buttons\":[");
        int first = 1;
        for (char *word = strtok(keys, " "); word; word = strtok(NULL, " ")) {
            if (!remote_button_name(word)) continue;
            if (!remote_sticks && remote_stick_axis(word)) continue;
            if (!first) buffer_puts(&out, ",");
            buffer_puts(&out, "\"");
            buffer_puts(&out, word);
            buffer_puts(&out, "\"");
            first = 0;
        }
        buffer_puts(&out, "],");
        json_number(&out, "ready", access(REMOTE_SOCKET, F_OK) == 0);
        buffer_puts(&out, ",");
        json_number(&out, "local_active", remote_local_priority && local_input_active());
        buffer_puts(&out, ",");
        json_number(&out, "locked", access(REMOTE_LOCK, F_OK) == 0);
        buffer_puts(&out, "}");
        send_json(connection, &out);
        buffer_free(&out);
        return;
    }

    if (strcmp(method, "POST") != 0) {
        send_error(connection, 405, "Method not allowed");
        return;
    }
    if (!remote_input_public && !write_allowed(connection)) return;

    if (remote_local_priority && strcmp(path, "clear") != 0 && strcmp(path, "lock") != 0 && local_input_active()) {
        send_error(connection, 409, "The device is being controlled locally");
        return;
    }

    if (strcmp(path, "lock") == 0) {
        if (!(body_length == 1 && (body[0] == '0' || body[0] == '1'))) {
            send_error(connection, 400, "Send 1 to lock or 0 to unlock physical controls");
            return;
        }
        if (!remote_send(body[0] == '1' ? "lock 3000" : "lock 0")) {
            send_error(connection, 503, "The device input service is not running");
            return;
        }
        send_text(connection, 200, "application/json", "{\"ok\":true}");
        return;
    }

    char *slash = strchr(path, '/');
    if (slash) {
        *slash = '\0';
        const int kind = strcmp(path, "volume") == 0 ? 0 : strcmp(path, "brightness") == 0 ? 1 : -1;
        const int result = kind < 0 ? -1 : remote_level(kind, slash + 1);
        if (result < 0) {
            send_error(connection, 404, "Not found");
            return;
        }
        if (!result) {
            send_error(connection, 503, "The device did not accept that change");
            return;
        }
        send_text(connection, 200, "application/json", "{\"ok\":true}");
        return;
    }

    if (strcmp(path, "stick") == 0) {
        if (!remote_sticks) {
            send_error(connection, 404, "Remote sticks are not enabled");
            return;
        }
        char message[128];
        if (!remote_stick_message(body, body_length, message, sizeof(message))) {
            send_error(connection, 400, "Send axis and level pairs such as lx -0.5 ly 0.25");
            return;
        }
        if (!remote_send(message)) {
            send_error(connection, 503, "The device input service is not running");
            return;
        }
        send_text(connection, 200, "application/json", "{\"ok\":true}");
        return;
    }

    char message[32];
    if (strcmp(path, "clear") == 0) {
        snprintf(message, sizeof(message), "clear");
    } else {
        if (!remote_button_name(path)) {
            send_error(connection, 404, "Not found");
            return;
        }
        const int pressed = body_length == 1 && body[0] == '1';
        if (!(body_length == 1 && (body[0] == '0' || body[0] == '1'))) {
            send_error(connection, 400, "Send 1 to press or 0 to release");
            return;
        }
        snprintf(message, sizeof(message), "%s %d", path, pressed);
    }

    if (!remote_send(message)) {
        send_error(connection, 503, "The device input service is not running");
        return;
    }
    send_text(connection, 200, "application/json", "{\"ok\":true}");
}

static int game_command_valid(const char *command) {
    static const char *const commands[] = {"pause",     "resume",    "toggle", "fast_forward", "slow_motion",
                                           "quicksave", "quickload", "fps",    "quit"};
    for (size_t index = 0; index < sizeof(commands) / sizeof(commands[0]); index++) {
        if (strcmp(command, commands[index]) == 0) return 1;
    }
    return 0;
}

static void handle_game_api(
    struct connection *connection, const char *method, const char *path, const char *body, const size_t body_length
) {
    if (!*path) {
        if (strcmp(method, "GET") != 0) {
            send_error(connection, 405, "Method not allowed");
            return;
        }
        connection->revalidate = 1;
        if (!state_fresh(GAME_STATE)) {
            send_text(connection, 200, "application/json", "{\"active\":false}");
            return;
        }
        send_file(connection, GAME_STATE, NULL);
        return;
    }

    if (strcmp(method, "POST") != 0) {
        send_error(connection, 405, "Method not allowed");
        return;
    }
    if (!game_command_valid(path)) {
        send_error(connection, 404, "Not found");
        return;
    }
    if (!lists_write_allowed(connection)) return;

    int value = 1;
    if (body && body_length > 0) {
        if (body_length != 1 || (body[0] != '0' && body[0] != '1')) {
            send_error(connection, 400, "Send 1 to turn it on or 0 to turn it off");
            return;
        }
        value = body[0] == '1';
    }

    const int control = open(GAME_CONTROL, O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (control < 0) {
        send_error(connection, 409, "Pickles is not running anything");
        return;
    }
    char line[64];
    const int length = snprintf(line, sizeof(line), "%s %d\n", path, value);
    const ssize_t written = length > 0 ? write(control, line, (size_t) length) : -1;
    close(control);
    if (written != length) {
        send_error(connection, 503, "Pickles did not accept that command");
        return;
    }
    send_text(connection, 200, "application/json", "{\"ok\":true}");
}

static void handle_media(struct connection *connection, char *path, const char *range_header) {
    char *rest = strchr(path, '/');
    if (!rest) {
        send_error(connection, 404, "Not found");
        return;
    }
    *rest++ = '\0';

    const char *root = NULL;
    if (strcmp(path, "catalogue") == 0)
        root = catalogue_root;
    else if (strcmp(path, "pickles") == 0)
        root = pickles_root;

    if (!root) {
        send_error(connection, 404, "Not found");
        return;
    }

    char target[PATH_MAX];
    if (!resolve_within(root, rest, target, sizeof(target))) {
        send_error(connection, 404, "Not found");
        return;
    }
    send_file(connection, target, range_header);
}

static int clean_page_path(const char *path) {
    for (const char *c = path; *c; c++) {
        if (!isalnum((unsigned char) *c) && *c != '-' && *c != '_' && *c != '.' && *c != '/') return 0;
    }
    return 1;
}

static void handle_static(struct connection *connection, const char *path, const char *range_header) {
    const char *relative = !*path || strcmp(path, "/") == 0 ? "index.html" : path;
    const size_t length = strlen(relative);

    char target[PATH_MAX];
    if (length > 11 && strncmp(relative, "tools/", 6) == 0 && strcmp(relative + length - 5, ".html") == 0
        && clean_page_path(relative) && resolve_within(web_root, relative, target, sizeof(target))) {
        char location[PATH_MAX];
        snprintf(location, sizeof(location), "/%.*s", (int) (length - 5), relative);
        send_redirect(connection, location);
        return;
    }

    if (!resolve_within(web_root, relative, target, sizeof(target))) {
        char page[PATH_MAX];
        const int written = snprintf(page, sizeof(page), "%s.html", relative);
        if (written <= 0 || (size_t) written >= sizeof(page)
            || !resolve_within(web_root, page, target, sizeof(target))) {
            send_error(connection, 404, "Not found");
            return;
        }
    }

    struct stat info;
    if (stat(target, &info) == 0 && S_ISDIR(info.st_mode)) {
        send_error(connection, 404, "Not found");
        return;
    }
    send_file(connection, target, range_header);
}

#define TOOLS_LIST_LIMIT 4000
#define TOOLS_LIST_DEPTH 6

struct tool_area {
    const char *name;
    int shared;
    const char *relative;
    const char *extensions;
    int writable;
    int shallow;
};

static const struct tool_area tool_areas[] = {
    {"name", 0, "info/name", "json", 1, 0},
    {"profile", 0, "profile", "conf", 1, 0},
    {"profile-builtin", 1, "profile/accessibility", "conf", 0, 0},
    {"equaliser", 0, "wasabi/equaliser", "eq", 1, 0},
    {"track", 0, "info/track", "json", 1, 0},
    {"bios", 0, "bios", NULL, 0, 0},
    {"theme", 0, "theme", NULL, 0, 1},
};

static int extension_listed(const char *list, const char *name) {
    if (!list) return 1;

    const char *extension = file_extension(name);
    if (!*extension) return 0;

    const size_t length = strlen(extension);
    for (const char *p = list; *p;) {
        const char *end = strchr(p, '|');
        const size_t span = end ? (size_t) (end - p) : strlen(p);
        if (span == length && strncasecmp(p, extension, length) == 0) return 1;
        if (!end) break;
        p = end + 1;
    }
    return 0;
}

static int tool_area_root(const struct tool_area *area, char *out, const size_t out_size) {
    const char *base = area->shared ? share_root : storage_root;
    if (!base[0]) return 0;
    return join_path(out, out_size, base, area->relative);
}

static int tool_hidden_name(const char *name) {
    if (name[0] == '.') return 1;

    const char *extension = file_extension(name);
    return strcasecmp(extension, "bak") == 0 || strcasecmp(extension, "tmp") == 0;
}

static int tool_list_walk(
    struct buffer *out, const char *root, const char *relative, const char *extensions, const int depth, size_t *count,
    int *truncated
) {
    char directory_path[PATH_MAX];
    if (!join_path(directory_path, sizeof(directory_path), root, relative)) return 1;

    DIR *directory = opendir(directory_path);
    if (!directory) return 1;

    struct dirent *entry;
    while ((entry = readdir(directory))) {
        if (tool_hidden_name(entry->d_name)) continue;
        if (*count >= TOOLS_LIST_LIMIT) {
            *truncated = 1;
            break;
        }

        char child_relative[PATH_MAX];
        const int written = relative && *relative
                                ? snprintf(child_relative, sizeof(child_relative), "%s/%s", relative, entry->d_name)
                                : snprintf(child_relative, sizeof(child_relative), "%s", entry->d_name);
        if (written < 0 || (size_t) written >= sizeof(child_relative)) continue;

        char child_path[PATH_MAX];
        if (!join_path(child_path, sizeof(child_path), root, child_relative)) continue;

        struct stat info;
        if (lstat(child_path, &info) < 0) continue;

        if (S_ISDIR(info.st_mode)) {
            if (depth < TOOLS_LIST_DEPTH)
                tool_list_walk(out, root, child_relative, extensions, depth + 1, count, truncated);
            continue;
        }
        if (!S_ISREG(info.st_mode) || !extension_listed(extensions, entry->d_name)) continue;

        if (*count && !buffer_puts(out, ",")) break;
        if (!buffer_puts(out, "{") || !json_field(out, "path", child_relative) || !buffer_puts(out, ",")
            || !json_number(out, "size", (long long) info.st_size) || !buffer_puts(out, ",")
            || !json_number(out, "modified", (long long) info.st_mtime) || !buffer_puts(out, "}"))
            break;
        *count += 1;
    }

    closedir(directory);
    return 1;
}

static int tool_folders_json(struct buffer *out, const char *root) {
    if (!buffer_puts(out, "\"folders\":[")) return 0;

    DIR *directory = opendir(root);
    size_t count = 0;
    struct dirent *entry;
    while (directory && (entry = readdir(directory))) {
        if (tool_hidden_name(entry->d_name) || count >= TOOLS_LIST_LIMIT) continue;

        char child[PATH_MAX];
        struct stat info;
        if (!join_path(child, sizeof(child), root, entry->d_name) || lstat(child, &info) < 0 || !S_ISDIR(info.st_mode))
            continue;

        if ((count && !buffer_puts(out, ",")) || !json_string(out, entry->d_name)) {
            closedir(directory);
            return 0;
        }
        count++;
    }
    if (directory) closedir(directory);
    return buffer_puts(out, "]");
}

static void tool_send_listing(
    struct connection *connection, const char *root, const char *relative, const char *extensions, const int shallow
) {
    struct buffer out = {0};
    size_t count = 0;
    int truncated = 0;

    int ok = buffer_puts(&out, "{\"files\":[");
    if (ok && !shallow) tool_list_walk(&out, root, relative, extensions, 0, &count, &truncated);
    ok = ok && buffer_puts(&out, "],");
    if (ok && shallow) ok = tool_folders_json(&out, root) && buffer_puts(&out, ",");
    if (ok && json_number(&out, "truncated", truncated) && buffer_puts(&out, "}"))
        send_json(connection, &out);
    else
        send_error(connection, 500, "Could not list those files");
    buffer_free(&out);
}

static int copy_to_backup(const char *path) {
    struct stat info;
    if (lstat(path, &info) < 0) return errno == ENOENT;
    if (!S_ISREG(info.st_mode)) return 0;

    FILE *file = fopen(path, "rb");
    if (!file) return 0;

    struct buffer data = {0};
    char chunk[16384];
    size_t read_length;
    int ok = 1;
    while (ok && (read_length = fread(chunk, 1, sizeof(chunk), file)) > 0)
        ok = buffer_append(&data, chunk, read_length);
    if (ferror(file)) ok = 0;
    fclose(file);

    char backup[PATH_MAX];
    if (ok && (size_t) snprintf(backup, sizeof(backup), "%s.bak", path) >= sizeof(backup)) ok = 0;
    if (ok) ok = write_file_atomic(backup, data.data ? data.data : "", data.length);

    buffer_free(&data);
    return ok;
}

static int tool_write(struct connection *connection, const char *target, const char *body, const size_t body_length) {
    if (!copy_to_backup(target)) {
        send_error(connection, 500, "Could not keep a backup of the existing file");
        return 0;
    }
    if (!write_file_atomic(target, body, body_length)) {
        send_error(connection, 500, "Could not write that file");
        return 0;
    }
    return 1;
}

static int json_object_text(const char *text, const size_t length) {
    size_t i = 0;
    if (length >= 3 && (unsigned char) text[0] == 0xef && (unsigned char) text[1] == 0xbb
        && (unsigned char) text[2] == 0xbf)
        i = 3;
    while (i < length && isspace((unsigned char) text[i]))
        i++;
    return i < length && text[i] == '{';
}

#define CORE_TOOL_DIR "info/manifest/core"
#define CORE_TOOL_EXT ".json"

struct core_item {
    char name_space[NAME_MAX + 1];
    char file[NAME_MAX + 1];
    char path[PATH_MAX];
};

static int core_tool_dir(const char *root, char *out, const size_t out_size) {
    return root[0] && join_path(out, out_size, root, CORE_TOOL_DIR);
}

static int core_file_name(const char *name) {
    const size_t length = strlen(name);
    const size_t ext = strlen(CORE_TOOL_EXT);
    return length > ext && name[0] != '.' && !strchr(name, '/') && strcmp(name + length - ext, CORE_TOOL_EXT) == 0
           && strcmp(name, "core.json") != 0;
}

static int core_namespace_name(const char *name) {
    return name[0] && name[0] != '.' && !strchr(name, '/') && strlen(name) <= NAME_MAX;
}

static int core_entry_filter(const struct dirent *entry) {
    return core_file_name(entry->d_name);
}

static int core_namespace_filter(const struct dirent *entry) {
    return core_namespace_name(entry->d_name);
}

static int core_user_valid(const char *path) {
    FILE *file = fopen(path, "rb");
    if (!file) return 0;

    char head[64];
    const size_t length = fread(head, 1, sizeof(head), file);
    fclose(file);
    return json_object_text(head, length);
}

static void core_free_entries(struct dirent **entries, const int count) {
    for (int i = 0; i < count; ++i)
        free(entries[i]);
    free(entries);
}

static int core_collect(const char *root, struct core_item **out) {
    *out = NULL;

    struct dirent **folders = NULL;
    const int folder_count = scandir(root, &folders, core_namespace_filter, file_name_compare);
    if (folder_count < 0) return 0;

    int count = 0;
    for (int f = 0; f < folder_count; ++f) {
        char folder[PATH_MAX];
        struct stat info;
        if (!join_path(folder, sizeof(folder), root, folders[f]->d_name) || stat(folder, &info) < 0
            || !S_ISDIR(info.st_mode))
            continue;

        struct dirent **files = NULL;
        const int file_count = scandir(folder, &files, core_entry_filter, file_name_compare);
        for (int i = 0; i < file_count; ++i) {
            struct core_item *grown = realloc(*out, sizeof(**out) * (size_t) (count + 1));
            if (!grown) break;
            *out = grown;

            struct core_item *item = &(*out)[count];
            snprintf(item->name_space, sizeof(item->name_space), "%s", folders[f]->d_name);
            snprintf(item->file, sizeof(item->file), "%s", files[i]->d_name);
            if (join_path(item->path, sizeof(item->path), folder, files[i]->d_name)) count++;
        }
        if (file_count > 0) core_free_entries(files, file_count);
    }

    core_free_entries(folders, folder_count);
    return count;
}

static const struct core_item *
core_find(const struct core_item *items, const int count, const char *file, const int valid) {
    for (int i = 0; i < count; ++i)
        if (strcmp(items[i].file, file) == 0 && (!valid || core_user_valid(items[i].path))) return &items[i];

    return NULL;
}

static int core_member_key(struct buffer *out, const char *name) {
    char key[PATH_MAX];
    const int written = snprintf(key, sizeof(key), "%.*s", (int) (strlen(name) - strlen(CORE_TOOL_EXT)), name);
    if (written < 0 || (size_t) written >= sizeof(key)) return 0;

    if (out->length && out->data[out->length - 1] != '{' && !buffer_puts(out, ",")) return 0;
    return json_string(out, key) && buffer_puts(out, ":");
}

static int core_visit_source(struct buffer *out, const struct core_item *item, const int user) {
    return core_member_key(out, item->file) && json_string(out, user ? "user" : "standard");
}

static int core_visit_data(struct buffer *out, const struct core_item *item, const int user) {
    (void) user;

    struct buffer data = {0};
    if (!read_whole_file(item->path, &data) || !json_object_text(data.data ? data.data : "", data.length)) {
        buffer_free(&data);
        return 1;
    }

    size_t open = 0;
    while (open < data.length && data.data[open] != '{')
        open++;

    size_t next = open + 1;
    while (next < data.length && isspace((unsigned char) data.data[next]))
        next++;
    const int empty = next < data.length && data.data[next] == '}';

    const int ok = core_member_key(out, item->file) && buffer_puts(out, "{") && json_string(out, "namespace")
                   && buffer_puts(out, ":") && json_string(out, item->name_space) && (empty || buffer_puts(out, ","))
                   && buffer_append(out, data.data + open + 1, data.length - open - 1);
    buffer_free(&data);
    return ok;
}

static int core_walk(
    struct buffer *out, const char *user_dir, const char *bundled_dir,
    int (*visit)(struct buffer *, const struct core_item *, int)
) {
    struct core_item *bundled = NULL;
    const int bundled_count = core_collect(bundled_dir, &bundled);

    struct core_item *user = NULL;
    const int user_count = core_collect(user_dir, &user);

    int ok = 1;
    for (int i = 0; ok && i < bundled_count; ++i) {
        if (core_find(bundled, i, bundled[i].file, 0)) continue;

        const struct core_item *mine = core_find(user, user_count, bundled[i].file, 1);
        ok = visit(out, mine ? mine : &bundled[i], mine != NULL);
    }

    for (int i = 0; ok && i < user_count; ++i) {
        if (core_find(bundled, bundled_count, user[i].file, 0)) continue;
        if (core_find(user, user_count, user[i].file, 1) != &user[i]) continue;
        ok = visit(out, &user[i], 1);
    }

    free(bundled);
    free(user);
    return ok;
}

static int
core_split_target(const char *rest, char *name_space, const size_t ns_size, char *file, const size_t file_size) {
    const char *slash = strchr(rest, '/');
    if (!slash) {
        name_space[0] = '\0';
        if (!core_file_name(rest)) return 0;
        snprintf(file, file_size, "%s", rest);
        return 1;
    }

    const size_t ns_length = (size_t) (slash - rest);
    if (ns_length >= ns_size) return 0;
    memcpy(name_space, rest, ns_length);
    name_space[ns_length] = '\0';
    snprintf(file, file_size, "%s", slash + 1);

    return core_namespace_name(name_space) && core_file_name(file);
}

static int core_remove_user(const char *user_dir, const char *file, const char *keep) {
    struct core_item *user = NULL;
    const int user_count = core_collect(user_dir, &user);

    int ok = 1;
    for (int i = 0; ok && i < user_count; ++i) {
        if (file && strcmp(user[i].file, file) != 0) continue;
        if (keep && strcmp(user[i].path, keep) == 0) continue;
        ok = copy_to_backup(user[i].path) && unlink(user[i].path) == 0;
    }

    free(user);
    return ok;
}

static void handle_core_tool(
    struct connection *connection, const char *method, const char *rest, const char *body, const size_t body_length
) {
    char user_dir[PATH_MAX];
    char bundled_dir[PATH_MAX];
    if (!core_tool_dir(storage_root, user_dir, sizeof(user_dir))
        || !core_tool_dir(share_root, bundled_dir, sizeof(bundled_dir))) {
        send_error(connection, 404, "Core assignments are not configured");
        return;
    }

    if (strcmp(method, "GET") == 0 && (!*rest || strcmp(rest, "core.json") == 0)) {
        const int listing = !*rest;

        struct buffer out = {0};
        if (buffer_puts(&out, listing ? "{\"systems\":{" : "{")
            && core_walk(&out, user_dir, bundled_dir, listing ? core_visit_source : core_visit_data)
            && buffer_puts(&out, listing ? "}}" : "}"))
            send_json(connection, &out);
        else
            send_error(connection, 500, "Could not read core assignments");
        buffer_free(&out);
        return;
    }

    char name_space[NAME_MAX + 1];
    char file[NAME_MAX + 1];
    if (*rest && !core_split_target(rest, name_space, sizeof(name_space), file, sizeof(file))) {
        send_error(connection, 404, "Not found");
        return;
    }

    if (strcmp(method, "GET") == 0) {
        struct core_item *user = NULL;
        const int user_count = core_collect(user_dir, &user);
        struct core_item *bundled = NULL;
        const int bundled_count = core_collect(bundled_dir, &bundled);

        const struct core_item *found = core_find(user, user_count, file, 1);
        if (!found) found = core_find(bundled, bundled_count, file, 0);

        if (found)
            send_file(connection, found->path, NULL);
        else
            send_error(connection, 404, "Not found");

        free(user);
        free(bundled);
        return;
    }

    if (!write_allowed(connection)) return;

    if (*rest && (strcmp(method, "POST") == 0 || strcmp(method, "PUT") == 0)) {
        if (!name_space[0]) {
            send_error(connection, 400, "Save a system as {namespace}/{system}.json");
            return;
        }
        if (!json_object_text(body, body_length)) {
            send_error(connection, 400, "A system definition must be a JSON object");
            return;
        }

        char relative[PATH_MAX];
        char target[PATH_MAX];
        if ((size_t) snprintf(relative, sizeof(relative), "%s/%s/%s", CORE_TOOL_DIR, name_space, file)
                >= sizeof(relative)
            || !resolve_target(storage_root, relative, 1, target, sizeof(target))) {
            send_error(connection, 400, "Invalid destination");
            return;
        }
        if (!tool_write(connection, target, body, body_length)) return;

        if (!core_remove_user(user_dir, file, target)) {
            send_error(connection, 500, "Saved, but an older copy in another namespace could not be removed");
            return;
        }

        log_verbose("stored core definition %s/%s (%zu bytes)", name_space, file, body_length);
        send_text(connection, 200, "application/json", "{\"ok\":true}");
        return;
    }

    if (strcmp(method, "DELETE") == 0) {
        if (!core_remove_user(user_dir, *rest ? file : NULL, NULL)) {
            send_error(connection, 500, "Could not reset core assignments");
            return;
        }

        if (*rest)
            log_verbose("reset core definition %s to the standard file", file);
        else
            log_verbose("reset every core definition to the standard files");
        send_text(connection, 200, "application/json", "{\"ok\":true}");
        return;
    }

    send_error(connection, 405, "Method not allowed");
}

static void handle_content_tool(
    struct connection *connection, const char *method, char *rest, const char *body, const size_t body_length
) {
    if (!*rest) {
        if (strcmp(method, "GET") != 0) {
            send_error(connection, 405, "Method not allowed");
            return;
        }

        struct buffer out = {0};
        int ok = buffer_puts(&out, "{\"roots\":[");
        for (size_t i = 0; ok && i < content_root_count; ++i) {
            ok = (!i || buffer_puts(&out, ",")) && buffer_puts(&out, "{") && json_number(&out, "index", (long long) i)
                 && buffer_puts(&out, ",") && json_field(&out, "path", content_roots[i]) && buffer_puts(&out, "}");
        }
        if (ok && buffer_puts(&out, "]}"))
            send_json(connection, &out);
        else
            send_error(connection, 500, "Could not list content roots");
        buffer_free(&out);
        return;
    }

    char *relative = strchr(rest, '/');
    if (relative) *relative++ = '\0';

    char *end = NULL;
    errno = 0;
    const unsigned long index = strtoul(rest, &end, 10);
    if (errno || !end || *end || index >= content_root_count) {
        send_error(connection, 404, "No such content root");
        return;
    }
    const char *root = content_roots[index];

    const size_t length = relative ? strlen(relative) : 0;
    const int folder = !relative || !length || relative[length - 1] == '/';
    if (folder && length) relative[length - 1] = '\0';

    if (folder) {
        if (strcmp(method, "GET") != 0) {
            send_error(connection, 405, "Method not allowed");
            return;
        }

        char directory_path[PATH_MAX];
        if (!resolve_within(root, relative && *relative ? relative : NULL, directory_path, sizeof(directory_path))) {
            send_error(connection, 404, "No such folder");
            return;
        }

        DIR *directory = opendir(directory_path);
        if (!directory) {
            send_error(connection, 404, "No such folder");
            return;
        }

        struct buffer folders = {0};
        struct buffer files = {0};
        size_t folder_count = 0;
        size_t file_count = 0;
        int ok = 1;

        struct dirent *entry;
        while (ok && (entry = readdir(directory))) {
            if (entry->d_name[0] == '.') continue;
            if (folder_count + file_count >= TOOLS_LIST_LIMIT) break;

            char child[PATH_MAX];
            if (!join_path(child, sizeof(child), directory_path, entry->d_name)) continue;

            struct stat info;
            if (stat(child, &info) < 0) continue;

            if (S_ISDIR(info.st_mode)) {
                ok = (!folder_count || buffer_puts(&folders, ",")) && json_string(&folders, entry->d_name);
                folder_count++;
            } else if (S_ISREG(info.st_mode)) {
                ok = (!file_count || buffer_puts(&files, ",")) && buffer_puts(&files, "{")
                     && json_field(&files, "name", entry->d_name) && buffer_puts(&files, ",")
                     && json_number(&files, "size", (long long) info.st_size) && buffer_puts(&files, "}");
                file_count++;
            }
        }
        closedir(directory);

        struct buffer out = {0};
        if (ok && buffer_puts(&out, "{\"folders\":[")
            && (!folders.length || buffer_append(&out, folders.data, folders.length))
            && buffer_puts(&out, "],\"files\":[") && (!files.length || buffer_append(&out, files.data, files.length))
            && buffer_puts(&out, "]}"))
            send_json(connection, &out);
        else
            send_error(connection, 500, "Could not list that folder");

        buffer_free(&out);
        buffer_free(&folders);
        buffer_free(&files);
        return;
    }

    if (!extension_listed("m3u|m3u8|cue|gdi", relative)) {
        send_error(connection, 400, "Only playlists and disc sheets can be opened here");
        return;
    }

    if (strcmp(method, "GET") == 0) {
        char target[PATH_MAX];
        if (!resolve_within(root, relative, target, sizeof(target))) {
            send_error(connection, 404, "Not found");
            return;
        }
        send_file(connection, target, NULL);
        return;
    }

    if (strcmp(method, "POST") != 0 && strcmp(method, "PUT") != 0) {
        send_error(connection, 405, "Method not allowed");
        return;
    }
    if (!extension_listed("m3u|m3u8", relative)) {
        send_error(connection, 400, "Only playlists can be saved here");
        return;
    }
    if (!write_allowed(connection)) return;

    char target[PATH_MAX];
    if (!resolve_target(root, relative, 0, target, sizeof(target))) {
        send_error(connection, 400, "Invalid destination");
        return;
    }
    if (!tool_write(connection, target, body, body_length)) return;

    log_verbose("stored playlist %s (%zu bytes)", relative, body_length);
    send_text(connection, 200, "application/json", "{\"ok\":true}");
}

static const char *const studio_theme_keys[] = {
    "colour_highlight",
    "colour_highlight_text",
    "colour_highlight_shadow",
    "colour_background",
    "colour_text",
    "colour_text_shadow",
    "colour_glyphs",
    "colour_border",
    "colour_header_background",
    "colour_header_text",
    "colour_status_icons",
    "colour_footer_background",
    "colour_footer_text",
    "colour_dialogue_background",
    "colour_dialogue_text",
    "colour_help_background",
    "colour_help_text",
    "colour_keyboard_background",
    "colour_keyboard_text",
    "colour_progress_bar",
};

static const char *const studio_font_keys[] = {"list_size", "header_size", "footer_size", "panel_size", "scale"};

static const char *const studio_volume_keys[] = {"soundvol", "bgmvol"};

static int studio_key_allowed(const char *key) {
    static const char general_prefix[] = "settings/general/";
    if (strncmp(key, general_prefix, sizeof(general_prefix) - 1) == 0) {
        for (size_t i = 0; i < sizeof(studio_volume_keys) / sizeof(studio_volume_keys[0]); i++)
            if (strcmp(key + sizeof(general_prefix) - 1, studio_volume_keys[i]) == 0) return 1;
        return 0;
    }

    static const char theme_prefix[] = "settings/theme/";
    static const char font_prefix[] = "settings/font/";

    if (strncmp(key, font_prefix, sizeof(font_prefix) - 1) == 0) {
        for (size_t i = 0; i < sizeof(studio_font_keys) / sizeof(studio_font_keys[0]); i++)
            if (strcmp(key + sizeof(font_prefix) - 1, studio_font_keys[i]) == 0) return 1;
        return 0;
    }

    if (strncmp(key, theme_prefix, sizeof(theme_prefix) - 1) == 0) {
        for (size_t i = 0; i < sizeof(studio_theme_keys) / sizeof(studio_theme_keys[0]); i++)
            if (strcmp(key + sizeof(theme_prefix) - 1, studio_theme_keys[i]) == 0) return 1;
        return 0;
    }

    return 0;
}

static int studio_value_valid(const char *value) {
    if (strlen(value) > 32) return 0;
    for (const char *c = value; *c; c++) {
        if (!isalnum((unsigned char) *c) && *c != ':' && *c != '-') return 0;
    }
    return 1;
}

static int studio_read(const char *key, char *out, const size_t size) {
    char path[PATH_MAX];
    snprintf(path, sizeof(path), CONF_CONFIG_PATH "%s", key);

    out[0] = '\0';
    FILE *file = fopen(path, "r");
    if (!file) return 0;

    if (!fgets(out, (int) size, file)) out[0] = '\0';
    fclose(file);
    out[strcspn(out, "\r\n")] = '\0';
    return 1;
}

static int studio_write(const char *key, const char *value) {
    char path[PATH_MAX / 2];
    char temporary[PATH_MAX];
    snprintf(path, sizeof(path), CONF_CONFIG_PATH "%s", key);
    snprintf(temporary, sizeof(temporary), "%s.studio", path);

    FILE *file = fopen(temporary, "w");
    if (!file) return 0;

    const int written = fputs(value, file) >= 0;
    if (fclose(file) != 0 || !written) {
        unlink(temporary);
        return 0;
    }

    return file_rename(temporary, path) == 0;
}

static void studio_value(struct buffer *out, const char *key, int *first) {
    char value[64];
    studio_read(key, value, sizeof(value));
    if (!*first) buffer_puts(out, ",");
    json_field(out, key, value);
    *first = 0;
}

static void studio_pairs(struct buffer *out, const char *path) {
    buffer_puts(out, "{");

    FILE *file = fopen(path, "r");
    if (file) {
        char line[MAX_BUFFER_SIZE];
        int first = 1;
        while (fgets(line, sizeof(line), file)) {
            line[strcspn(line, "\r\n")] = '\0';
            char *equals = strchr(line, '=');
            if (!equals || equals == line) continue;
            *equals = '\0';
            if (!studio_value_valid(equals + 1)) continue;

            if (!first) buffer_puts(out, ",");
            json_field(out, line, equals + 1);
            first = 0;
        }
        fclose(file);
    }

    buffer_puts(out, "}");
}

static void studio_themes(struct buffer *out) {
    buffer_puts(out, "[");

    buffer_puts(out, "{");
    json_field(out, "folder", "MustardOS");
    buffer_puts(out, ",");
    json_number(out, "own", 0);
    buffer_puts(out, "}");
    int first = 0;

    DIR *dir = opendir(RUN_STORAGE_PATH "theme");
    if (dir) {
        const struct dirent *entry;
        while ((entry = readdir(dir)) != NULL) {
            const char *name = entry->d_name;
            if (name[0] == '.' || strcmp(name, "active") == 0 || strcmp(name, "override") == 0) continue;
            if (strcasecmp(name, "MustardOS") == 0) continue;

            char path[PATH_MAX / 2];
            snprintf(path, sizeof(path), RUN_STORAGE_PATH "theme/%s", name);
            struct stat info;
            if (stat(path, &info) != 0 || !S_ISDIR(info.st_mode)) continue;

            char marker[PATH_MAX];
            snprintf(marker, sizeof(marker), "%s/lab.txt", path);

            if (!first) buffer_puts(out, ",");
            buffer_puts(out, "{");
            json_field(out, "folder", name);
            buffer_puts(out, ",");
            json_number(out, "own", access(marker, F_OK) == 0);
            buffer_puts(out, "}");
            first = 0;
        }
        closedir(dir);
    }

    buffer_puts(out, "]");
}

static const char *const studio_wall_slots[] = {
    "default", "muxlaunch", "muxplore", "muxcollect", "muxhistory", "muxapp",      "muxconfig",
    "muxinfo", "muxcharge", "bootlogo", "reboot",     "shutdown",   "screensaver", "kiosk",
};

static int studio_lab_file(const char *name) {
    static const char *const exts[] = {"png", "jpg", "jpeg", "bmp", "gif", "webp", "svg", "mp4"};
    const char *dot = strrchr(name, '.');
    if (name[0] == '.' || !dot) return 0;

    for (size_t i = 0; i < sizeof(exts) / sizeof(exts[0]); i++) {
        if (strcasecmp(dot + 1, exts[i]) == 0) return 1;
    }
    return 0;
}

static void studio_real_path(const char *path, char *out, const size_t size) {
    snprintf(out, size, "%s", path);

    FILE *map = fopen(RUN_STORAGE_PATH "bindmap", "r");
    if (!map) return;

    char line[PATH_MAX / 2];
    while (fgets(line, sizeof(line), map)) {
        line[strcspn(line, "\r\n")] = '\0';
        char *bar = strchr(line, '|');
        const char *source = strrchr(line, '|');
        if (!bar || !source) continue;
        *bar = '\0';

        char prefix[PATH_MAX];
        snprintf(prefix, sizeof(prefix), RUN_STORAGE_PATH "%s", line);
        const size_t length = strlen(prefix);
        if (strncmp(path, prefix, length) == 0 && (path[length] == '/' || path[length] == '\0')) {
            snprintf(out, size, "%s%s", source + 1, path + length);
            break;
        }
    }
    fclose(map);
}

static int studio_root_of(const char *path, const char **root_id, const char **relative) {
    static char real[PATH_MAX];
    studio_real_path(path, real, sizeof(real));

    for (size_t i = 0; i < file_root_count; i++) {
        const size_t length = strlen(file_roots[i].path);
        if (strncmp(real, file_roots[i].path, length) == 0 && real[length] == '/') {
            *root_id = file_roots[i].id;
            *relative = real + length + 1;
            return 1;
        }
    }

    *root_id = "";
    *relative = "";
    return 0;
}

static void studio_dim(char *out, size_t size);

static void studio_line(const char *path, char *out, const size_t size) {
    out[0] = '\0';
    FILE *file = fopen(path, "r");
    if (!file) return;
    if (fgets(out, (int) size, file)) out[strcspn(out, "\r\n")] = '\0';
    fclose(file);
}

static void studio_json_value(const char *path, const char *key, char *out, const size_t size) {
    out[0] = '\0';
    FILE *file = fopen(path, "r");
    if (!file) return;

    char text[2048];
    const size_t got = fread(text, 1, sizeof(text) - 1, file);
    fclose(file);
    text[got] = '\0';

    char quoted[64];
    snprintf(quoted, sizeof(quoted), "\"%s\"", key);
    const char *at = strstr(text, quoted);
    if (!at) return;
    at = strchr(at + strlen(quoted), ':');
    if (!at) return;
    at++;
    while (isspace((unsigned char) *at) || *at == '"')
        at++;

    size_t length = 0;
    while (at[length] && at[length] != '"' && at[length] != ',' && at[length] != '}'
           && !isspace((unsigned char) at[length]))
        length++;
    snprintf(out, size, "%.*s", (int) (length < size ? length : size - 1), at);
}

static int studio_variant_name(const char *filename, char *name, const size_t size) {
    static const char *const exts[] = {".json", ".ini", ".muxalt"};
    static const char *const splashes[] = {"_bootlogo", "_reboot", "_shutdown"};
    const char *dot = strrchr(filename, '.');
    if (filename[0] == '.' || !dot || dot == filename) return 0;

    int known = 0;
    for (size_t i = 0; i < sizeof(exts) / sizeof(exts[0]); i++)
        known |= strcasecmp(dot, exts[i]) == 0;
    if (!known) return 0;

    const size_t length = (size_t) (dot - filename);
    for (size_t i = 0; strcasecmp(dot, ".json") == 0 && i < sizeof(splashes) / sizeof(splashes[0]); i++) {
        const size_t suffix = strlen(splashes[i]);
        if (length > suffix && strncasecmp(filename + length - suffix, splashes[i], suffix) == 0) return 0;
    }

    snprintf(name, size, "%.*s", (int) length, filename);
    return 1;
}

static int studio_variant_exists(const char *theme, const char *name) {
    static const char *const exts[] = {"json", "ini", "muxalt"};
    for (size_t i = 0; i < sizeof(exts) / sizeof(exts[0]); i++) {
        char path[PATH_MAX];
        char leaf[NAME_MAX + 1];
        char found[NAME_MAX + 1];
        snprintf(leaf, sizeof(leaf), "%s.%s", name, exts[i]);
        snprintf(path, sizeof(path), "%s/alternate/%s", theme, leaf);
        if (studio_variant_name(leaf, found, sizeof(found)) && access(path, F_OK) == 0) return 1;
    }
    return 0;
}

static int studio_count_inis(const char *folder, const int depth) {
    DIR *dir = opendir(folder);
    if (!dir) return 0;

    int count = 0;
    const struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (entry->d_name[0] == '.') continue;

        char path[PATH_MAX];
        snprintf(path, sizeof(path), "%s/%s", folder, entry->d_name);
        const char *dot = strrchr(entry->d_name, '.');
        if (dot && strcasecmp(dot, ".ini") == 0) {
            count++;
        } else if (depth > 0) {
            struct stat st;
            if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) count += studio_count_inis(path, depth - 1);
        }
    }
    closedir(dir);
    return count;
}

static void studio_variants(struct buffer *out, const char *active) {
    char theme[PATH_MAX / 2] = "";
    if (active[0] && !strchr(active, '/')) snprintf(theme, sizeof(theme), RUN_STORAGE_PATH "theme/%s", active);

    char path[PATH_MAX];
    char current[NAME_MAX + 1] = "";
    if (theme[0]) {
        snprintf(path, sizeof(path), "%s/active.txt", theme);
        studio_line(path, current, sizeof(current));
        if (!current[0] || strchr(current, '/') || !studio_variant_exists(theme, current)) current[0] = '\0';
    }

    char inis[32];
    snprintf(inis, sizeof(inis), ",\"inis\":%d", theme[0] ? studio_count_inis(theme, 4) : 0);
    buffer_puts(out, inis);

    buffer_puts(out, ",\"dims\":[");
    DIR *dims = theme[0] ? opendir(theme) : NULL;
    if (dims) {
        int first = 1;
        const struct dirent *entry;
        while ((entry = readdir(dims)) != NULL) {
            int width = 0;
            int height = 0;
            char tail = '\0';
            if (sscanf(entry->d_name, "%dx%d%c", &width, &height, &tail) != 2 || width <= 0 || height <= 0) continue;
            if (!first) buffer_puts(out, ",");
            json_string(out, entry->d_name);
            first = 0;
        }
        closedir(dims);
    }
    const char *theme_root = "";
    const char *theme_path = "";
    if (theme[0]) studio_root_of(theme, &theme_root, &theme_path);
    buffer_puts(out, "],");
    json_field(out, "themeroot", theme_root);
    buffer_puts(out, ",");
    json_field(out, "themepath", theme_path);

    char device_dim[MAX_BUFFER_SIZE];
    studio_dim(device_dim, sizeof(device_dim));
    device_dim[strcspn(device_dim, "/")] = '\0';
    buffer_puts(out, ",");
    json_field(out, "devicedim", device_dim);

    buffer_puts(out, ",\"variants\":[");
    snprintf(path, sizeof(path), "%s/alternate", theme);
    DIR *dir = theme[0] ? opendir(path) : NULL;
    if (dir) {
        static char names[64][NAME_MAX + 1];
        int count = 0;
        const struct dirent *entry;
        while ((entry = readdir(dir)) != NULL && count < 64) {
            char name[NAME_MAX + 1];
            if (!studio_variant_name(entry->d_name, name, sizeof(name))) continue;
            int seen = 0;
            for (int i = 0; i < count; i++)
                seen |= strcmp(names[i], name) == 0;
            if (!seen) snprintf(names[count++], NAME_MAX + 1, "%s", name);
        }
        for (int i = 0; i < count; i++) {
            if (i) buffer_puts(out, ",");
            json_string(out, names[i]);
        }
        closedir(dir);
    }
    buffer_puts(out, "],");
    json_field(out, "variant", current);

    char folder[PATH_MAX / 2];
    if (current[0])
        snprintf(folder, sizeof(folder), "%s/alternate/rgb/%s", theme, current);
    else
        snprintf(folder, sizeof(folder), "%s/rgb", theme);

    char value[64];
    buffer_puts(out, ",\"lights\":{");
    snprintf(path, sizeof(path), "%s/colour_l", folder);
    studio_line(path, value, sizeof(value));
    json_field(out, "l", theme[0] ? value : "");
    buffer_puts(out, ",");
    snprintf(path, sizeof(path), "%s/colour_r", folder);
    studio_line(path, value, sizeof(value));
    json_field(out, "r", theme[0] ? value : "");

    if (current[0])
        snprintf(path, sizeof(path), "%s/alternate/%s_bootlogo.json", theme, current);
    else
        snprintf(path, sizeof(path), "%s/bootlogo.json", theme);
    static const char *const splash[][2] = {
        {"background", "background_colour"},
        {"gradient", "background_gradient_colour"},
        {"tint", "png_recolour"},
        {"tintalpha", "png_recolour_alpha"},
    };
    buffer_puts(out, "},\"splash\":{");
    for (size_t i = 0; i < sizeof(splash) / sizeof(splash[0]); i++) {
        studio_json_value(path, splash[i][1], value, sizeof(value));
        if (i) buffer_puts(out, ",");
        json_field(out, splash[i][0], theme[0] ? value : "");
    }
    buffer_puts(out, "}");
}

static void studio_overlays(struct buffer *out, const char *active) {
    static const char *const slots[] = {"screen", "game"};

    buffer_puts(out, ",\"overlayfiles\":[");
    DIR *dir = opendir(RUN_STORAGE_PATH "lab/overlay");
    if (dir) {
        int first = 1;
        const struct dirent *entry;
        while ((entry = readdir(dir)) != NULL) {
            if (entry->d_name[0] == '.') continue;

            char path[PATH_MAX];
            struct stat st;
            snprintf(path, sizeof(path), RUN_STORAGE_PATH "lab/overlay/%s", entry->d_name);
            if (stat(path, &st) != 0 || S_ISDIR(st.st_mode)) continue;

            if (studio_lab_file(entry->d_name) && strcasecmp(strrchr(entry->d_name, '.'), ".mp4") != 0) {
                if (!first) buffer_puts(out, ",");
                json_string(out, entry->d_name);
                first = 0;
            }
        }
        closedir(dir);
    }

    buffer_puts(out, "],\"overlays\":{");
    for (size_t i = 0; i < sizeof(slots) / sizeof(slots[0]); i++) {
        char path[PATH_MAX];
        char value[NAME_MAX + 2] = "";
        snprintf(path, sizeof(path), RUN_STORAGE_PATH "theme/%s/.lab/overlay/%s.txt", active, slots[i]);

        FILE *file = active[0] && !strchr(active, '/') ? fopen(path, "r") : NULL;
        if (file) {
            if (fgets(value, sizeof(value), file)) value[strcspn(value, "\r\n")] = '\0';
            fclose(file);
        }

        if (i) buffer_puts(out, ",");
        json_field(out, slots[i], value);
    }
    buffer_puts(out, "}");
}

static void studio_lab(struct buffer *out, const char *active) {
    mkdir(RUN_STORAGE_PATH "lab", 0755);
    mkdir(RUN_STORAGE_PATH "lab/glyph", 0755);
    mkdir(RUN_STORAGE_PATH "lab/art", 0755);
    mkdir(RUN_STORAGE_PATH "lab/font", 0755);
    mkdir(RUN_STORAGE_PATH "lab/share", 0755);
    mkdir(RUN_STORAGE_PATH "lab/media", 0755);
    mkdir(RUN_STORAGE_PATH "lab/overlay", 0755);

    const char *root_id;
    const char *relative;
    studio_root_of(RUN_STORAGE_PATH "lab", &root_id, &relative);

    buffer_puts(out, "{");
    json_field(out, "root", root_id);
    buffer_puts(out, ",");
    json_field(out, "path", relative);
    buffer_puts(out, ",\"files\":[");

    DIR *dir = opendir(RUN_STORAGE_PATH "lab");
    if (dir) {
        int first = 1;
        const struct dirent *entry;
        while ((entry = readdir(dir)) != NULL) {
            if (!studio_lab_file(entry->d_name)) continue;
            if (!first) buffer_puts(out, ",");
            json_string(out, entry->d_name);
            first = 0;
        }
        closedir(dir);
    }

    buffer_puts(out, "],\"fontfiles\":[");
    static char fonts[128][NAME_MAX + 1];
    int font_count = 0;
    DIR *font_dir = opendir(RUN_STORAGE_PATH "lab/font");
    if (font_dir) {
        static const char *const font_exts[] = {"ttf", "otf", "ttc", "pcf", "bdf"};
        const struct dirent *entry;
        while (font_count < 128 && (entry = readdir(font_dir)) != NULL) {
            const char *dot = strrchr(entry->d_name, '.');
            if (entry->d_name[0] == '.' || !dot) continue;
            for (size_t e = 0; e < sizeof(font_exts) / sizeof(font_exts[0]); e++) {
                if (strcasecmp(dot + 1, font_exts[e]) == 0) {
                    snprintf(fonts[font_count++], NAME_MAX + 1, "%s", entry->d_name);
                    break;
                }
            }
        }
        closedir(font_dir);
    }
    for (int i = 0; i < font_count; i++) {
        if (i) buffer_puts(out, ",");
        json_string(out, fonts[i]);
    }

    buffer_puts(out, "],\"mediafiles\":[");
    DIR *media_dir = opendir(RUN_STORAGE_PATH "lab/media");
    if (media_dir) {
        int first = 1;
        const struct dirent *entry;
        while ((entry = readdir(media_dir)) != NULL) {
            const char *dot = strrchr(entry->d_name, '.');
            static const char *const media_exts[] = {".wav", ".ogg", ".mp3", ".flac", ".opus"};
            int known = 0;
            for (size_t e = 0; dot && e < sizeof(media_exts) / sizeof(media_exts[0]); e++)
                known |= strcasecmp(dot, media_exts[e]) == 0;
            if (entry->d_name[0] == '.' || !known) continue;
            if (!first) buffer_puts(out, ",");
            json_string(out, entry->d_name);
            first = 0;
        }
        closedir(media_dir);
    }

    buffer_puts(out, "],\"music\":[");
    char music_path[PATH_MAX];
    snprintf(music_path, sizeof(music_path), RUN_STORAGE_PATH "theme/%s/.lab/media/music.txt", active);
    FILE *music_file = active[0] && !strchr(active, '/') ? fopen(music_path, "r") : NULL;
    if (music_file) {
        char track[NAME_MAX + 1];
        int first = 1;
        while (fgets(track, sizeof(track), music_file)) {
            track[strcspn(track, "\r\n")] = '\0';
            if (!track[0]) continue;
            if (!first) buffer_puts(out, ",");
            json_string(out, track);
            first = 0;
        }
        fclose(music_file);
    }

    static const char *const media_slots[] = {"confirm", "back",     "keypress", "navigate",  "error",      "muos",
                                              "reboot",  "shutdown", "startup",  "info_open", "info_close", "option"};
    buffer_puts(out, "],\"media\":{");
    for (size_t i = 0; i < sizeof(media_slots) / sizeof(media_slots[0]); i++) {
        char value[NAME_MAX + 1] = "";
        char path[PATH_MAX];
        snprintf(path, sizeof(path), RUN_STORAGE_PATH "theme/%s/.lab/media/%s.txt", active, media_slots[i]);
        FILE *file = active[0] && !strchr(active, '/') ? fopen(path, "r") : NULL;
        if (file) {
            if (fgets(value, sizeof(value), file)) value[strcspn(value, "\r\n")] = '\0';
            fclose(file);
        }

        const char *root_id = "";
        const char *relative = "";
        snprintf(path, sizeof(path), RUN_STORAGE_PATH "theme/%s/sound/%s.wav", active, media_slots[i]);
        if (active[0] && !strchr(active, '/') && access(path, F_OK) == 0) studio_root_of(path, &root_id, &relative);

        if (i) buffer_puts(out, ",");
        buffer_puts(out, "\"");
        buffer_puts(out, media_slots[i]);
        buffer_puts(out, "\":{");
        json_field(out, "set", value);
        buffer_puts(out, ",");
        json_field(out, "root", root_id);
        buffer_puts(out, ",");
        json_field(out, "path", relative);
        buffer_puts(out, "}");
    }

    buffer_puts(out, "},\"shots\":[");
    DIR *shot_dir = opendir(RUN_STORAGE_PATH "screenshot");
    if (shot_dir) {
        int first = 1;
        const struct dirent *entry;
        while ((entry = readdir(shot_dir)) != NULL) {
            const char *dot = strrchr(entry->d_name, '.');
            if (entry->d_name[0] == '.' || !dot || !is_image_ext(dot + 1)) continue;
            if (!first) buffer_puts(out, ",");
            json_string(out, entry->d_name);
            first = 0;
        }
        closedir(shot_dir);
    }

    char dim[MAX_BUFFER_SIZE];
    studio_dim(dim, sizeof(dim));
    static const char *const preview_names[] = {"preview", "preview.0", "preview.1"};
    buffer_puts(out, "],\"previews\":[");
    for (size_t i = 0; i < sizeof(preview_names) / sizeof(preview_names[0]); i++) {
        char value[NAME_MAX + 1] = "";
        char path[PATH_MAX];
        const int safe = active[0] && !strchr(active, '/');
        snprintf(path, sizeof(path), RUN_STORAGE_PATH "theme/%s/.lab/preview/%zu.txt", active, i);
        FILE *file = safe ? fopen(path, "r") : NULL;
        if (file) {
            if (fgets(value, sizeof(value), file)) value[strcspn(value, "\r\n")] = '\0';
            fclose(file);
        }

        const char *root_id = "";
        const char *relative = "";
        const char *places[] = {dim, "", "640x480/"};
        for (size_t p = 0; p < sizeof(places) / sizeof(places[0]) && safe && !root_id[0]; p++) {
            snprintf(path, sizeof(path), RUN_STORAGE_PATH "theme/%s/%s%s.png", active, places[p], preview_names[i]);
            if (access(path, F_OK) == 0) studio_root_of(path, &root_id, &relative);
        }

        if (i) buffer_puts(out, ",");
        buffer_puts(out, "{");
        json_field(out, "set", value);
        buffer_puts(out, ",");
        json_field(out, "root", root_id);
        buffer_puts(out, ",");
        json_field(out, "path", relative);
        buffer_puts(out, "}");
    }

    buffer_puts(out, "],\"packages\":[");
    DIR *share_dir = opendir(RUN_STORAGE_PATH "lab/share");
    if (share_dir) {
        int first = 1;
        const struct dirent *entry;
        while ((entry = readdir(share_dir)) != NULL) {
            const char *dot = strrchr(entry->d_name, '.');
            if (entry->d_name[0] == '.' || !dot || strcasecmp(dot, ".muxthm") != 0) continue;
            if (!first) buffer_puts(out, ",");
            json_string(out, entry->d_name);
            first = 0;
        }
        closedir(share_dir);
    }

    char credit[MAX_BUFFER_SIZE] = "";
    char credit_path[PATH_MAX];
    snprintf(credit_path, sizeof(credit_path), RUN_STORAGE_PATH "theme/%s/credits.txt", active);
    FILE *credit_file = active[0] && !strchr(active, '/') ? fopen(credit_path, "r") : NULL;
    if (credit_file) {
        if (fgets(credit, sizeof(credit), credit_file)) credit[strcspn(credit, "\r\n")] = '\0';
        fclose(credit_file);
    }

    buffer_puts(out, "],");
    json_field(out, "credit", credit);
    buffer_puts(out, ",\"fonts\":{");
    static const char *const font_slots[] = {"default", "header", "footer", "panel"};
    for (size_t i = 0; i < sizeof(font_slots) / sizeof(font_slots[0]); i++) {
        char path[PATH_MAX];
        char value[NAME_MAX + 1] = "";
        snprintf(path, sizeof(path), RUN_STORAGE_PATH "theme/%s/.lab/font/%s.txt", active, font_slots[i]);

        FILE *file = active[0] && !strchr(active, '/') ? fopen(path, "r") : NULL;
        if (file) {
            if (fgets(value, sizeof(value), file)) value[strcspn(value, "\r\n")] = '\0';
            fclose(file);
        }

        if (i) buffer_puts(out, ",");
        json_field(out, font_slots[i], value);
    }

    buffer_puts(out, "},\"walls\":{");
    for (size_t i = 0; i < sizeof(studio_wall_slots) / sizeof(studio_wall_slots[0]); i++) {
        char path[PATH_MAX];
        char value[NAME_MAX + 1] = "";
        snprintf(path, sizeof(path), RUN_STORAGE_PATH "theme/%s/.lab/wall/%s.txt", active, studio_wall_slots[i]);

        FILE *file = active[0] && !strchr(active, '/') ? fopen(path, "r") : NULL;
        if (file) {
            if (fgets(value, sizeof(value), file)) value[strcspn(value, "\r\n")] = '\0';
            fclose(file);
        }

        if (i) buffer_puts(out, ",");
        json_field(out, studio_wall_slots[i], value);
    }
    buffer_puts(out, "}");

    studio_overlays(out, active);
    studio_variants(out, active);

    int undo = 0;
    char undo_path[PATH_MAX];
    if (active[0] && !strchr(active, '/')) {
        do {
            snprintf(undo_path, sizeof(undo_path), RUN_STORAGE_PATH "theme/%s/.lab/undo/%d", active, ++undo);
        } while (access(undo_path, F_OK) == 0);
        undo--;
    }
    buffer_puts(out, ",");
    json_number(out, "undo", undo);
    buffer_puts(out, "}");
}

#define STUDIO_SCREENS    RUN_PATH "lab_screens"
#define STUDIO_GLYPHS_MAX 256

static int studio_safe_name(const char *name) {
    return name && *name && name[0] != '.' && !strchr(name, '/') && strlen(name) < NAME_MAX;
}

static void studio_send_screens(struct connection *connection) {
    struct buffer out = {0};
    buffer_puts(&out, "{\"screens\":[");

    FILE *file = fopen(STUDIO_SCREENS, "r");
    if (file) {
        char line[MAX_BUFFER_SIZE];
        int first = 1;
        while (fgets(line, sizeof(line), file)) {
            line[strcspn(line, "\r\n")] = '\0';
            char *bar = strchr(line, '|');
            if (!bar || strncmp(line, "dim|", 4) == 0) continue;
            *bar = '\0';

            if (!first) buffer_puts(&out, ",");
            buffer_puts(&out, "{");
            json_field(&out, "folder", line);
            buffer_puts(&out, ",");
            json_field(&out, "title", bar + 1);
            buffer_puts(&out, "}");
            first = 0;
        }
        fclose(file);
    }

    buffer_puts(&out, "]}");
    send_json(connection, &out);
    buffer_free(&out);
}

static void studio_dim(char *out, const size_t size) {
    out[0] = '\0';

    FILE *file = fopen(STUDIO_SCREENS, "r");
    if (!file) return;

    char line[MAX_BUFFER_SIZE];
    if (fgets(line, sizeof(line), file) && strncmp(line, "dim|", 4) == 0) {
        line[strcspn(line, "\r\n")] = '\0';
        snprintf(out, size, "%s", line + 4);
    }
    fclose(file);
}

static int studio_add_names(char (*names)[NAME_MAX + 1], int count, const char *folder, const int strip) {
    DIR *dir = opendir(folder);
    if (!dir) return count;

    const struct dirent *entry;
    while (count < STUDIO_GLYPHS_MAX && (entry = readdir(dir)) != NULL) {
        if (entry->d_name[0] == '.') continue;

        char name[NAME_MAX + 1];
        snprintf(name, sizeof(name), "%s", entry->d_name);
        if (strip) {
            char *dot = strrchr(name, '.');
            if (!dot || !is_image_ext(dot + 1)) continue;
            *dot = '\0';
        } else {
            const char *dot = strrchr(name, '.');
            if (!dot || !is_image_ext(dot + 1)) continue;
        }

        int seen = 0;
        for (int i = 0; i < count && !seen; i++)
            seen = strcmp(names[i], name) == 0;
        if (!seen) snprintf(names[count++], NAME_MAX + 1, "%s", name);
    }

    closedir(dir);
    return count;
}

static int studio_compare_names(const void *a, const void *b) {
    return strcasecmp((const char *) a, (const char *) b);
}

static int studio_glyph_file(
    const char *theme, const char *dim, const char *screen, const char *name, char *out, const size_t size
) {
    const char *bases[] = {theme, OPT_PATH "share/theme/MustardOS"};
    int ext_count;
    const char **exts = image_ext_list(&ext_count);

    for (size_t b = 0; b < sizeof(bases) / sizeof(bases[0]); b++) {
        if (!bases[b][0]) continue;

        for (int e = 0; e < ext_count; e++) {
            for (int with_dim = 1; with_dim >= 0; with_dim--) {
                const int written =
                    snprintf(out, size, "%s/%sglyph/%s/%s.%s", bases[b], with_dim ? dim : "", screen, name, exts[e]);
                if (written > 0 && (size_t) written < size && access(out, F_OK) == 0) return 1;
            }
        }
    }

    out[0] = '\0';
    return 0;
}

static void studio_send_glyphs(struct connection *connection, const char *screen) {
    if (!studio_safe_name(screen)) {
        send_error(connection, 400, "Choose a screen");
        return;
    }

    char active[MAX_BUFFER_SIZE];
    char dim[MAX_BUFFER_SIZE];
    studio_read("theme/active", active, sizeof(active));
    studio_dim(dim, sizeof(dim));

    char theme[PATH_MAX / 2] = "";
    if (studio_safe_name(active)) snprintf(theme, sizeof(theme), RUN_STORAGE_PATH "theme/%s", active);

    static char names[STUDIO_GLYPHS_MAX][NAME_MAX + 1];
    char folder[PATH_MAX];
    snprintf(folder, sizeof(folder), OPT_PATH "share/theme/MustardOS/glyph/%s", screen);
    int count = studio_add_names(names, 0, folder, 1);
    if (theme[0]) {
        snprintf(folder, sizeof(folder), "%s/glyph/%s", theme, screen);
        count = studio_add_names(names, count, folder, 1);
        snprintf(folder, sizeof(folder), "%s/%sglyph/%s", theme, dim, screen);
        count = studio_add_names(names, count, folder, 1);
    }
    qsort(names, (size_t) count, NAME_MAX + 1, studio_compare_names);

    struct buffer out = {0};
    buffer_puts(&out, "{\"glyphs\":[");
    for (int i = 0; i < count; i++) {
        char path[PATH_MAX];
        const char *root_id = "";
        const char *relative = "";
        if (studio_glyph_file(theme, dim, screen, names[i], path, sizeof(path))) {
            studio_root_of(path, &root_id, &relative);
        }

        char state[PATH_MAX];
        char set[NAME_MAX + 1] = "";
        const int written = snprintf(state, sizeof(state), "%s/.lab/glyph/%s/%s.txt", theme, screen, names[i]);
        FILE *file = theme[0] && written > 0 && (size_t) written < sizeof(state) ? fopen(state, "r") : NULL;
        if (file) {
            if (fgets(set, sizeof(set), file)) set[strcspn(set, "\r\n")] = '\0';
            fclose(file);
        }

        if (i) buffer_puts(&out, ",");
        buffer_puts(&out, "{");
        json_field(&out, "name", names[i]);
        buffer_puts(&out, ",");
        json_field(&out, "root", root_id);
        buffer_puts(&out, ",");
        json_field(&out, "path", relative);
        buffer_puts(&out, ",");
        json_field(&out, "set", set);
        buffer_puts(&out, "}");
    }

    static char files[STUDIO_GLYPHS_MAX][NAME_MAX + 1];
    const int file_count = studio_add_names(files, 0, RUN_STORAGE_PATH "lab/glyph", 0);
    qsort(files, (size_t) file_count, NAME_MAX + 1, studio_compare_names);

    buffer_puts(&out, "],\"files\":[");
    for (int i = 0; i < file_count; i++) {
        if (i) buffer_puts(&out, ",");
        json_string(&out, files[i]);
    }
    buffer_puts(&out, "]}");

    send_json(connection, &out);
    buffer_free(&out);
}

static int studio_add_name(char (*names)[NAME_MAX + 1], int count, const char *name) {
    if (!studio_safe_name(name) || count >= STUDIO_GLYPHS_MAX) return count;
    for (int i = 0; i < count; i++) {
        if (strcmp(names[i], name) == 0) return count;
    }
    snprintf(names[count], NAME_MAX + 1, "%s", name);
    return count + 1;
}

static int studio_add_folders(char (*names)[NAME_MAX + 1], int count, const char *folder) {
    DIR *dir = opendir(folder);
    if (!dir) return count;

    const struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        char path[PATH_MAX];
        snprintf(path, sizeof(path), "%s/%s", folder, entry->d_name);
        struct stat info;
        if (entry->d_name[0] != '.' && stat(path, &info) == 0 && S_ISDIR(info.st_mode)) {
            count = studio_add_name(names, count, entry->d_name);
        }
    }

    closedir(dir);
    return count;
}

static int studio_add_app_icons(char (*names)[NAME_MAX + 1], int count) {
    count = studio_add_names(names, count, OPT_PATH "share/theme/MustardOS/glyph/muxapp", 1);

    DIR *dir = opendir(RUN_STORAGE_PATH "application");
    if (!dir) return count;

    const struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (entry->d_name[0] == '.') continue;

        char path[PATH_MAX];
        snprintf(path, sizeof(path), RUN_STORAGE_PATH "application/%s/mux_launch.sh", entry->d_name);
        FILE *file = fopen(path, "r");
        if (!file) continue;

        char line[MAX_BUFFER_SIZE];
        while (fgets(line, sizeof(line), file)) {
            if (strncmp(line, "# ICON: ", 8) != 0) continue;
            line[strcspn(line, "\r\n")] = '\0';
            count = studio_add_name(names, count, line + 8);
            break;
        }
        fclose(file);
    }

    closedir(dir);
    return count;
}

static int studio_art_file(
    const char *theme, const char *dim, const char *kind, const char *type, const char *name, char *out,
    const size_t size
) {
    char dim_clean[MAX_BUFFER_SIZE];
    snprintf(dim_clean, sizeof(dim_clean), "%s", dim);
    const size_t length = strlen(dim_clean);
    if (length && dim_clean[length - 1] == '/') dim_clean[length - 1] = '\0';

    int ext_count;
    const char **exts = image_ext_list(&ext_count);
    for (int b = 0; b < 2; b++) {
        if (!b && !theme[0]) continue;

        char base[PATH_MAX / 2];
        if (b) {
            snprintf(base, sizeof(base), RUN_STORAGE_PATH "info/catalogue/%s/%s", kind, type);
        } else {
            snprintf(base, sizeof(base), "%s/catalogue/%s/%s", theme, kind, type);
        }

        for (int e = 0; e < ext_count; e++) {
            for (int with_dim = 1; with_dim >= 0; with_dim--) {
                if (with_dim && !dim_clean[0]) continue;
                const int written = with_dim ? snprintf(out, size, "%s/%s/%s.%s", base, dim_clean, name, exts[e])
                                             : snprintf(out, size, "%s/%s.%s", base, name, exts[e]);
                if (written > 0 && (size_t) written < size && access(out, F_OK) == 0) return 1;
            }
        }
    }

    out[0] = '\0';
    return 0;
}

static void studio_send_art(struct connection *connection, const char *request) {
    char route[MAX_BUFFER_SIZE];
    snprintf(route, sizeof(route), "%s", request);
    char *type = strchr(route, '/');
    if (type) *type++ = '\0';

    const char *kinds[] = {"Folder", "Application", "Collection"};
    int kind_ok = 0;
    for (size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++)
        kind_ok |= strcmp(route, kinds[i]) == 0;
    if (!kind_ok || !type || (strcmp(type, "grid") != 0 && strcmp(type, "box") != 0)) {
        send_error(connection, 400, "Choose what the art is for");
        return;
    }

    char active[MAX_BUFFER_SIZE];
    char dim[MAX_BUFFER_SIZE];
    studio_read("theme/active", active, sizeof(active));
    studio_dim(dim, sizeof(dim));

    char theme[PATH_MAX / 4] = "";
    if (studio_safe_name(active)) snprintf(theme, sizeof(theme), RUN_STORAGE_PATH "theme/%s", active);

    static char names[STUDIO_GLYPHS_MAX][NAME_MAX + 1];
    int count = 0;
    if (strcmp(route, "Folder") == 0) {
        for (size_t i = 0; i < file_root_count; i++) {
            char roms[PATH_MAX];
            snprintf(roms, sizeof(roms), "%s/ROMS", file_roots[i].path);
            count = studio_add_folders(names, count, roms);
        }
    } else if (strcmp(route, "Application") == 0) {
        count = studio_add_app_icons(names, count);
    } else {
        count = studio_add_folders(names, count, RUN_STORAGE_PATH "info/collection");
        count = studio_add_names(names, count, RUN_STORAGE_PATH "info/collection", 1);
    }

    if (theme[0]) {
        char folder[PATH_MAX];
        snprintf(folder, sizeof(folder), "%s/catalogue/%s/%s", theme, route, type);
        count = studio_add_names(names, count, folder, 1);
    }
    qsort(names, (size_t) count, NAME_MAX + 1, studio_compare_names);

    struct buffer out = {0};
    buffer_puts(&out, "{\"names\":[");
    int first = 1;
    for (int i = 0; i < count; i++) {
        const size_t length = strlen(names[i]);
        if (length > 8 && strcmp(names[i] + length - 8, "_focused") == 0) continue;

        char path[PATH_MAX];
        const char *root_id = "";
        const char *relative = "";
        if (studio_art_file(theme, dim, route, type, names[i], path, sizeof(path))) {
            studio_root_of(path, &root_id, &relative);
        }

        char state[PATH_MAX];
        char set[NAME_MAX + 1] = "";
        const int written = snprintf(state, sizeof(state), "%s/.lab/art/%s/%s/%s.txt", theme, route, type, names[i]);
        FILE *file = theme[0] && written > 0 && (size_t) written < sizeof(state) ? fopen(state, "r") : NULL;
        if (file) {
            if (fgets(set, sizeof(set), file)) set[strcspn(set, "\r\n")] = '\0';
            fclose(file);
        }

        if (!first) buffer_puts(&out, ",");
        buffer_puts(&out, "{");
        json_field(&out, "name", names[i]);
        buffer_puts(&out, ",");
        json_field(&out, "root", root_id);
        buffer_puts(&out, ",");
        json_field(&out, "path", relative);
        buffer_puts(&out, ",");
        json_field(&out, "set", set);
        buffer_puts(&out, "}");
        first = 0;
    }

    static char files[STUDIO_GLYPHS_MAX][NAME_MAX + 1];
    const int file_count = studio_add_names(files, 0, RUN_STORAGE_PATH "lab/art", 0);
    qsort(files, (size_t) file_count, NAME_MAX + 1, studio_compare_names);

    buffer_puts(&out, "],\"files\":[");
    for (int i = 0; i < file_count; i++) {
        if (i) buffer_puts(&out, ",");
        json_string(&out, files[i]);
    }
    buffer_puts(&out, "]}");

    send_json(connection, &out);
    buffer_free(&out);
}

static void studio_send_state(struct connection *connection) {
    struct buffer out = {0};
    int first = 1;

    buffer_puts(&out, "{\"values\":{");
    for (size_t i = 0; i < sizeof(studio_theme_keys) / sizeof(studio_theme_keys[0]); i++) {
        char key[128];
        snprintf(key, sizeof(key), "settings/theme/%s", studio_theme_keys[i]);
        studio_value(&out, key, &first);
    }
    for (size_t i = 0; i < sizeof(studio_font_keys) / sizeof(studio_font_keys[0]); i++) {
        char key[128];
        snprintf(key, sizeof(key), "settings/font/%s", studio_font_keys[i]);
        studio_value(&out, key, &first);
    }
    for (size_t i = 0; i < sizeof(studio_volume_keys) / sizeof(studio_volume_keys[0]); i++) {
        char key[128];
        snprintf(key, sizeof(key), "settings/general/%s", studio_volume_keys[i]);
        studio_value(&out, key, &first);
    }

    char active[MAX_BUFFER_SIZE];
    studio_read("theme/active", active, sizeof(active));
    buffer_puts(&out, "},");
    json_field(&out, "active", active);
    buffer_puts(&out, ",");
    json_number(&out, "creating", access(THEME_CREATE_REQ, F_OK) == 0);
    buffer_puts(&out, ",\"theme\":");
    studio_pairs(&out, THEME_COLOURS);
    buffer_puts(&out, ",\"themes\":");
    studio_themes(&out);
    buffer_puts(&out, ",\"lab\":");
    studio_lab(&out, active);
    buffer_puts(&out, "}");

    send_json(connection, &out);
    buffer_free(&out);
}

static void studio_send_result(struct connection *connection) {
    char result[MAX_BUFFER_SIZE] = "";
    FILE *file = fopen(THEME_CREATE_DONE, "r");
    if (file) {
        if (!fgets(result, sizeof(result), file)) result[0] = '\0';
        fclose(file);
    }
    result[strcspn(result, "\r\n")] = '\0';

    const char *space = strchr(result, ' ');
    char status[32];
    snprintf(status, sizeof(status), "%.*s", space ? (int) (space - result) : (int) strlen(result), result);

    struct buffer out = {0};
    buffer_puts(&out, "{");
    json_field(&out, "status", access(THEME_CREATE_REQ, F_OK) == 0 ? "working" : status[0] ? status : "none");
    buffer_puts(&out, ",");
    json_field(&out, "folder", space ? space + 1 : "");
    buffer_puts(&out, "}");
    send_json(connection, &out);
    buffer_free(&out);
}

static void studio_send_scheme(struct connection *connection) {
    FILE *file = fopen(RUN_PATH "lab_scheme.json", "r");
    if (!file) {
        send_error(connection, 404, "Read the settings first");
        return;
    }

    struct buffer out = {0};
    char chunk[4096];
    size_t got;
    while ((got = fread(chunk, 1, sizeof(chunk), file)) > 0)
        buffer_append(&out, chunk, got);
    fclose(file);

    send_json(connection, &out);
    buffer_free(&out);
}

static int studio_body(const char *body, const size_t length, char *out, const size_t size) {
    if (length >= size) return 0;

    for (size_t i = 0; i < length; ++i) {
        const unsigned char c = (unsigned char) body[i];
        if (c < 0x20 && c != '\n' && c != '\r') return 0;
    }

    memcpy(out, body, length);
    out[length] = '\0';
    return 1;
}

static void handle_studio_api(
    struct connection *connection, const char *method, const char *path, const char *body, const size_t body_length
) {
    if (strcmp(method, "GET") == 0) {
        if (!*path)
            studio_send_state(connection);
        else if (strcmp(path, "create") == 0)
            studio_send_result(connection);
        else if (strcmp(path, "scheme") == 0)
            studio_send_scheme(connection);
        else if (strcmp(path, "glyphs") == 0)
            studio_send_screens(connection);
        else if (strncmp(path, "glyphs/", 7) == 0)
            studio_send_glyphs(connection, path + 7);
        else if (strncmp(path, "art/", 4) == 0)
            studio_send_art(connection, path + 4);
        else
            send_error(connection, 404, "Not found");
        return;
    }

    if (strcmp(method, "POST") != 0) {
        send_error(connection, 405, "Method not allowed");
        return;
    }
    if (!write_allowed(connection)) return;

    char text[8192];
    if (!studio_body(body, body_length, text, sizeof(text))) {
        send_error(connection, 400, "The request could not be read");
        return;
    }

    if (strcmp(path, "set") == 0) {
        static const char *const screens[] = {"launcher", "explore", "collection", "history"};
        const char *show = "";
        int changed = 0;
        for (char *line = strtok(text, "\n"); line; line = strtok(NULL, "\n")) {
            line[strcspn(line, "\r")] = '\0';
            char *equals = strchr(line, '=');
            if (!equals) continue;
            *equals = '\0';

            if (strcmp(line, "show") == 0) {
                for (size_t i = 0; i < sizeof(screens) / sizeof(screens[0]); i++) {
                    if (strcmp(equals + 1, screens[i]) == 0) show = screens[i];
                }
                continue;
            }

            if (!studio_key_allowed(line) || !studio_value_valid(equals + 1)) {
                send_error(connection, 400, "That setting cannot be changed from the Theme Lab");
                return;
            }
            if (!studio_write(line, equals + 1)) {
                send_error(connection, 500, "Could not save the setting");
                return;
            }
            changed++;
        }

        if (changed || *show) {
            FILE *live = fopen(THEME_LIVE, "w");
            if (live) {
                fputs(show, live);
                fclose(live);
            }
        }

        send_text(connection, 200, "application/json", "{\"ok\":true}");
        return;
    }

    if (strcmp(path, "show") == 0) {
        static const char *const screens[] = {"launcher", "explore", "collection", "history"};
        text[strcspn(text, "\r\n")] = '\0';

        for (size_t i = 0; i < sizeof(screens) / sizeof(screens[0]); i++) {
            if (strcmp(text, screens[i]) != 0) continue;

            FILE *live = fopen(THEME_LIVE, "w");
            if (live) {
                fputs(text, live);
                fclose(live);
            }
            send_text(connection, 200, "application/json", "{\"ok\":true}");
            return;
        }

        send_error(connection, 400, "That screen cannot be shown from the Theme Lab");
        return;
    }

    if (strcmp(path, "create") == 0) {
        if (access(THEME_CREATE_REQ, F_OK) == 0) {
            send_error(connection, 409, "A theme is already being created");
            return;
        }

        unlink(THEME_CREATE_DONE);
        FILE *request = fopen(THEME_CREATE_REQ ".part", "w");
        if (!request) {
            send_error(connection, 500, "Could not start creating the theme");
            return;
        }
        fputs(text, request);
        fclose(request);
        file_rename(THEME_CREATE_REQ ".part", THEME_CREATE_REQ);

        send_text(connection, 202, "application/json", "{\"ok\":true}");
        return;
    }

    send_error(connection, 404, "Not found");
}

static void handle_tools_api(
    struct connection *connection, const char *method, char *path, const char *body, const size_t body_length
) {
    if (!*path) {
        if (strcmp(method, "GET") != 0) {
            send_error(connection, 405, "Method not allowed");
            return;
        }

        struct buffer out = {0};
        int ok = buffer_puts(&out, "{\"areas\":[");
        size_t listed = 0;
        for (size_t i = 0; ok && i < sizeof(tool_areas) / sizeof(tool_areas[0]); ++i) {
            char root[PATH_MAX];
            if (!tool_area_root(&tool_areas[i], root, sizeof(root))) continue;

            ok = (!listed || buffer_puts(&out, ",")) && buffer_puts(&out, "{")
                 && json_field(&out, "name", tool_areas[i].name) && buffer_puts(&out, ",")
                 && json_number(&out, "writable", tool_areas[i].writable && !read_only) && buffer_puts(&out, "}");
            listed++;
        }
        if (ok && buffer_puts(&out, "],") && json_number(&out, "core", storage_root[0] && share_root[0])
            && buffer_puts(&out, ",") && json_number(&out, "content", (long long) content_root_count)
            && buffer_puts(&out, ",") && json_number(&out, "readonly", read_only) && buffer_puts(&out, "}"))
            send_json(connection, &out);
        else
            send_error(connection, 500, "Could not list the tools");
        buffer_free(&out);
        return;
    }

    char *rest = strchr(path, '/');
    if (rest)
        *rest++ = '\0';
    else
        rest = path + strlen(path);

    if (strcmp(path, "core") == 0) {
        handle_core_tool(connection, method, rest, body, body_length);
        return;
    }
    if (strcmp(path, "content") == 0) {
        handle_content_tool(connection, method, rest, body, body_length);
        return;
    }

    const struct tool_area *area = NULL;
    for (size_t i = 0; i < sizeof(tool_areas) / sizeof(tool_areas[0]); ++i) {
        if (strcmp(tool_areas[i].name, path) == 0) area = &tool_areas[i];
    }

    char root[PATH_MAX];
    if (!area || !tool_area_root(area, root, sizeof(root))) {
        send_error(connection, 404, "No such tool area");
        return;
    }

    if (!*rest) {
        if (strcmp(method, "GET") != 0) {
            send_error(connection, 405, "Method not allowed");
            return;
        }
        tool_send_listing(connection, root, NULL, area->extensions, area->shallow);
        return;
    }

    const size_t rest_length = strlen(rest);
    if (rest[rest_length - 1] == '/') {
        rest[rest_length - 1] = '\0';

        char folder[PATH_MAX];
        if (strcmp(method, "GET") != 0) {
            send_error(connection, 405, "Method not allowed");
            return;
        }
        if (!safe_relative_path(rest) || !resolve_within(root, rest, folder, sizeof(folder))) {
            send_error(connection, 404, "No such folder");
            return;
        }
        tool_send_listing(connection, root, rest, area->extensions, 0);
        return;
    }

    if (!safe_relative_path(rest) || tool_hidden_name(rest) || !extension_listed(area->extensions, rest)) {
        send_error(connection, 400, "That file is not handled here");
        return;
    }

    if (strcmp(method, "GET") == 0) {
        char target[PATH_MAX];
        if (!resolve_within(root, rest, target, sizeof(target))) {
            send_error(connection, 404, "Not found");
            return;
        }
        send_file(connection, target, NULL);
        return;
    }

    if (strcmp(method, "POST") != 0 && strcmp(method, "PUT") != 0) {
        send_error(connection, 405, "Method not allowed");
        return;
    }
    if (!area->writable) {
        send_error(connection, 403, "These files cannot be changed from the dashboard");
        return;
    }
    if (!write_allowed(connection)) return;

    if (!make_directories(root)) {
        send_error(connection, 500, "Could not create the folder");
        return;
    }

    char target[PATH_MAX];
    if (!resolve_target(root, rest, 1, target, sizeof(target))) {
        send_error(connection, 400, "Invalid destination");
        return;
    }
    if (!tool_write(connection, target, body, body_length)) return;

    log_verbose("stored %s/%s (%zu bytes)", area->name, rest, body_length);
    send_text(connection, 200, "application/json", "{\"ok\":true}");
}

static int local_host(const char *headers) {
    char host[256];
    if (!headers || !header_value(headers, "Host", host, sizeof(host)) || host[0] == '[') return 1;

    char *port = strchr(host, ':');
    if (port) *port = '\0';
    if (!strchr(host, '.') || strspn(host, "0123456789.") == strlen(host)) return 1;

    static const char *const suffixes[] = {".local", ".lan", ".home", ".internal", ".home.arpa"};
    const size_t length = strlen(host);
    for (size_t i = 0; i < sizeof(suffixes) / sizeof(suffixes[0]); ++i) {
        const size_t suffix = strlen(suffixes[i]);
        if (length > suffix && strcasecmp(host + length - suffix, suffixes[i]) == 0) return 1;
    }
    return 0;
}

static int same_origin(const char *headers) {
    char origin[256];
    char host[256];
    if (!headers || !header_value(headers, "Origin", origin, sizeof(origin))) return 1;
    if (!header_value(headers, "Host", host, sizeof(host))) return 0;

    const char *authority = NULL;
    if (strncasecmp(origin, "http://", 7) == 0) authority = origin + 7;
    if (strncasecmp(origin, "https://", 8) == 0) authority = origin + 8;

    return authority && strcasecmp(authority, host) == 0;
}

static int file_upload_write(struct connection *connection, const char *data, size_t length) {
    if ((unsigned long long) length > connection->upload_remaining) return 0;
    size_t offset = 0;
    while (offset < length) {
        const ssize_t written = write(connection->upload_descriptor, data + offset, length - offset);
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) return 0;
        offset += (size_t) written;
    }
    connection->upload_remaining -= length;
    return 1;
}

static int file_upload_sync(const int descriptor) {
    int result;
    do {
        result = fsync(descriptor);
    } while (result < 0 && errno == EINTR);
    return result;
}

static int file_upload_rename(const char *source, const char *target) {
    int result;
    do {
        result = file_rename(source, target);
    } while (result < 0 && errno == EINTR);
    return result;
}

static int file_upload_finish(struct connection *connection) {
    if (connection->upload_remaining) return 1;

    const int descriptor = connection->upload_descriptor;
    connection->upload_descriptor = -1;
    if (connection->upload_active && file_upload_count) file_upload_count--;
    connection->upload_active = 0;
    const int synced = file_upload_sync(descriptor);
    const int sync_error = synced < 0 ? errno : 0;
    const int closed = close(descriptor);
    const int close_error = closed < 0 && errno != EINTR ? errno : 0;
    int renamed = -1;
    int rename_error = 0;
    if (!sync_error && !close_error) {
        renamed = file_upload_rename(connection->upload_temporary, connection->upload_target);
        if (renamed < 0) rename_error = errno;
    }
    if (sync_error || close_error || renamed < 0) {
        if (sync_error)
            log_verbose("upload fsync failed for %s: %s", connection->upload_target, strerror(sync_error));
        else if (close_error)
            log_verbose("upload close failed for %s: %s", connection->upload_target, strerror(close_error));
        else
            log_verbose("upload rename failed for %s: %s", connection->upload_target, strerror(rename_error));
        unlink(connection->upload_temporary);
        connection->upload_temporary[0] = '\0';
        connection->upload_target[0] = '\0';
        send_error(connection, 500, "Could not finish that upload");
        file_log_upload(connection);
        return 0;
    }

    connection->upload_temporary[0] = '\0';
    connection->upload_target[0] = '\0';
    cache_drop();
    send_text(connection, 200, "application/json", "{\"ok\":true}");
    file_log_upload(connection);
    return 1;
}

static int
connection_prepare_file_upload(struct connection *connection, const unsigned long long length, const char *headers) {
    char method[16];
    char raw_target[2048];
    if (sscanf(connection->request.data, "%15s %2047s", method, raw_target) != 2 || strcmp(method, "PUT") != 0)
        return -1;

    char *query = strchr(raw_target, '?');
    if (query) *query = '\0';
    char target[2048];
    if (!url_decode(raw_target, target, sizeof(target)) || strncmp(target, "/api/files/", 11) != 0) return -1;

    char route[2048];
    snprintf(route, sizeof(route), "%s", target + 11);
    struct file_root *root;
    char *action;
    char *relative;
    if (!file_route(route, &root, &action, &relative) || strcmp(action, "upload") != 0) return -1;
    snprintf(connection->upload_route, sizeof(connection->upload_route), "%s", target + 11);
    connection->upload_size = length;

    connection->auth_code[0] = '\0';
    connection->auth_session[0] = '\0';
    connection->system_write[0] = '\0';
    header_value(headers, "X-muOS-Code", connection->auth_code, sizeof(connection->auth_code));
    header_value(headers, "X-muOS-Session", connection->auth_session, sizeof(connection->auth_session));
    header_value(headers, "X-muOS-System-Write", connection->system_write, sizeof(connection->system_write));

    if (!local_host(headers) || !same_origin(headers)) {
        send_error(connection, 403, "Changes are only accepted from the dashboard itself");
        return 0;
    }
    if (!file_mutation_allowed(connection, root)) return 0;
    if (file_upload_count) {
        send_error(connection, 409, "Another upload is already in progress");
        return 0;
    }
    if (!file_resolve_target(root, relative, connection->upload_target, sizeof(connection->upload_target))) {
        send_error(connection, 400, "Invalid upload path");
        return 0;
    }

    struct stat existing;
    connection->upload_replace = lstat(connection->upload_target, &existing) == 0;
    if (connection->upload_replace && S_ISDIR(existing.st_mode)) {
        send_error(connection, 409, "A folder already uses that name");
        return 0;
    }

    char parent[PATH_MAX];
    snprintf(parent, sizeof(parent), "%s", connection->upload_target);
    char *leaf = strrchr(parent, '/');
    if (!leaf) {
        send_error(connection, 400, "Invalid upload path");
        return 0;
    }
    *leaf = '\0';
    struct statvfs space;
    if (statvfs(parent, &space) == 0) {
        const unsigned long long unit = space.f_frsize ? space.f_frsize : space.f_bsize;
        const unsigned long long available = (unsigned long long) space.f_bavail * unit;
        if (length > available) {
            send_error(connection, 507, "There is not enough free space for that upload");
            return 0;
        }
    }

    const int temporary_length =
        snprintf(connection->upload_temporary, sizeof(connection->upload_temporary), "%s/.muweb-upload-XXXXXX", parent);
    if (temporary_length < 1 || (size_t) temporary_length >= sizeof(connection->upload_temporary)) {
        send_error(connection, 400, "Upload path is too long");
        return 0;
    }

    connection->upload_descriptor = mkstemp(connection->upload_temporary);
    if (connection->upload_descriptor < 0) {
        connection->upload_temporary[0] = '\0';
        send_error(connection, 500, "Could not start that upload");
        return 0;
    }
    fcntl(connection->upload_descriptor, F_SETFD, FD_CLOEXEC);
    mode_t mode = 0644;
    if (connection->upload_replace && S_ISREG(existing.st_mode)) mode = existing.st_mode & 0777;
    if (fchmod(connection->upload_descriptor, mode) < 0) {
        close(connection->upload_descriptor);
        connection->upload_descriptor = -1;
        unlink(connection->upload_temporary);
        connection->upload_temporary[0] = '\0';
        send_error(connection, 500, "Could not preserve file permissions");
        return 0;
    }
    connection->upload_active = 1;
    file_upload_count++;
    connection->upload_remaining = length;

    const size_t present = connection->request.length - connection->header_length;
    if ((unsigned long long) present > length
        || !file_upload_write(connection, connection->request.data + connection->header_length, present)) {
        connection_reset_upload(connection);
        send_error(connection, 400, "Upload body is longer than declared");
        return 0;
    }

    buffer_free(&connection->request);
    connection->header_length = 1;
    connection->content_length = 0;
    if (!connection->upload_remaining) file_upload_finish(connection);
    return 1;
}

#define DASHBOARD_ACTIVE "/run/muos/landing/active"

static void mark_dashboard_active(void) {
    const int fd = open(DASHBOARD_ACTIVE, O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
    if (fd >= 0) close(fd);
}

static void handle_request(struct connection *connection) {
    const char *request = connection->request.data;
    const char *body = request + connection->header_length;
    const size_t body_length = connection->content_length;

    char method[16];
    char raw_target[2048];
    if (sscanf(request, "%15s %2047s", method, raw_target) != 2) {
        send_error(connection, 400, "Malformed request");
        return;
    }

    connection->head_only = strcmp(method, "HEAD") == 0;
    if (connection->head_only) snprintf(method, sizeof(method), "GET");

    char *query = strchr(raw_target, '?');
    if (query) *query = '\0';

    char target[2048];
    if (!url_decode(raw_target, target, sizeof(target)) || target[0] != '/') {
        send_error(connection, 400, "Malformed target");
        return;
    }

    char range_storage[128];
    const char *headers = strstr(request, "\r\n");
    const char *range_header =
        headers ? header_value(headers + 2, "Range", range_storage, sizeof(range_storage)) : NULL;

    connection->cache_header = "Cache-Control: no-store\r\n";
    connection->auth_code[0] = '\0';
    connection->auth_session[0] = '\0';
    connection->system_write[0] = '\0';
    connection->if_modified[0] = '\0';
    int accepts_gzip = 0;
    if (headers) {
        header_value(headers + 2, "X-muOS-Code", connection->auth_code, sizeof(connection->auth_code));
        header_value(headers + 2, "X-muOS-Session", connection->auth_session, sizeof(connection->auth_session));
        header_value(headers + 2, "X-muOS-System-Write", connection->system_write, sizeof(connection->system_write));
        header_value(
            headers + 2, "X-muOS-Archive-Format", connection->archive_format, sizeof(connection->archive_format)
        );
        header_value(headers + 2, "If-Modified-Since", connection->if_modified, sizeof(connection->if_modified));

        char accepted[256];
        accepts_gzip = header_value(headers + 2, "Accept-Encoding", accepted, sizeof(accepted)) != NULL
                       && strstr(accepted, "gzip") != NULL;
    }

    log_verbose("%s %s", method, target);

    if (!local_host(headers ? headers + 2 : NULL)) {
        send_error(connection, 403, "Open the dashboard by the device name or address");
        return;
    }

    if (strcmp(method, "GET") != 0 && !same_origin(headers ? headers + 2 : NULL)) {
        send_error(connection, 403, "Changes are only accepted from the dashboard itself");
        return;
    }

    if (strcmp(target, "/api/auth") == 0) {
        if (strcmp(method, "GET") != 0) {
            send_error(connection, 405, "Method not allowed");
            return;
        }

        struct buffer out = {0};
        buffer_puts(&out, "{");
        json_number(&out, "required", code_required);
        buffer_puts(&out, ",");
        json_number(&out, "readonly", read_only);
        buffer_puts(&out, ",");
        json_number(&out, "lists_open", lists_open());
        buffer_puts(&out, ",");
        json_number(&out, "player_open", lists_open());
        buffer_puts(&out, ",");
        json_number(&out, "unlocked", !code_required || session_valid(connection->auth_session));
        buffer_puts(&out, ",");
        json_number(&out, "step", TOTP_STEP);
        buffer_puts(&out, ",");
        json_number(&out, "digits", TOTP_DIGITS);
        buffer_puts(&out, ",");
        json_number(&out, "remaining", code_required ? totp_remaining(time(NULL)) : 0);
        buffer_puts(&out, "}");
        send_json(connection, &out);
        buffer_free(&out);
        return;
    }

    if (strcmp(target, "/api/session") == 0) {
        if (read_only) {
            send_error(connection, 403, "The dashboard is running read only");
            return;
        }

        if (strcmp(method, "DELETE") == 0) {
            session_close(connection->auth_session);
            send_text(connection, 200, "application/json", "{\"ok\":true}");
            return;
        }

        if (strcmp(method, "POST") != 0) {
            send_error(connection, 405, "Method not allowed");
            return;
        }

        if (!code_required) {
            send_error(connection, 400, "Authentication is turned off");
            return;
        }
        const int code = code_check(connection);
        if (code_refused(connection, code)) return;
        if (code == 0) {
            send_error(connection, 401, "That code is wrong or has expired");
            return;
        }

        char token[MUWEB_TOKEN_TEXT];
        if (!session_open(token, sizeof(token))) {
            send_error(connection, 500, "Could not start a session");
            return;
        }

        log_verbose("dashboard unlocked");

        struct buffer out = {0};
        buffer_puts(&out, "{");
        json_field(&out, "token", token);
        buffer_puts(&out, ",");
        json_number(&out, "idle", MUWEB_SESSION_IDLE);
        buffer_puts(&out, "}");
        send_json(connection, &out);
        buffer_free(&out);
        return;
    }

    if (strncmp(target, "/api/content", 12) == 0 && (target[12] == '\0' || target[12] == '/')) {
        handle_content_api(connection, method, target + (target[12] == '/' ? 13 : 12));
        return;
    }

    if (strncmp(target, "/api/files", 10) == 0 && (target[10] == '\0' || target[10] == '/')) {
        handle_files_api(connection, method, target + (target[10] == '/' ? 11 : 10), body, body_length, range_header);
        return;
    }

    if (strncmp(target, "/api/catalogue", 14) == 0 && (target[14] == '\0' || target[14] == '/')) {
        handle_catalogue_api(connection, method, target + (target[14] == '/' ? 15 : 14), body, body_length);
        return;
    }
    if (strncmp(target, "/api/pickles", 12) == 0 && (target[12] == '\0' || target[12] == '/')) {
        handle_pickles_api(connection, method, target + (target[12] == '/' ? 13 : 12), body, body_length);
        return;
    }
    if (strncmp(target, "/api/screen", 11) == 0 && (target[11] == '\0' || target[11] == '/')) {
        const int peek = query && strstr(query + 1, "peek=1") != NULL;
        const int raw = query && strstr(query + 1, "raw=1") != NULL;
        handle_screen_api(connection, method, target + (target[11] == '/' ? 12 : 11), peek, raw);
        return;
    }
    if (strncmp(target, "/api/player", 11) == 0 && (target[11] == '\0' || target[11] == '/')) {
        handle_player_api(connection, method, target + (target[11] == '/' ? 12 : 11), body, body_length);
        return;
    }
    if (strncmp(target, "/api/game", 9) == 0 && (target[9] == '\0' || target[9] == '/')) {
        handle_game_api(connection, method, target + (target[9] == '/' ? 10 : 9), body, body_length);
        return;
    }
    if (strncmp(target, "/api/input", 10) == 0 && (target[10] == '\0' || target[10] == '/')) {
        handle_input_api(connection, method, target + (target[10] == '/' ? 11 : 10), body, body_length);
        return;
    }
    if (strncmp(target, "/api/history", 12) == 0 && (target[12] == '\0' || target[12] == '/')) {
        handle_history_api(connection, method, target + (target[12] == '/' ? 13 : 12), body, body_length);
        return;
    }
    if (strncmp(target, "/api/collection", 15) == 0 && (target[15] == '\0' || target[15] == '/')) {
        handle_collection_api(connection, method, target + (target[15] == '/' ? 16 : 15), body, body_length);
        return;
    }
    if (strncmp(target, "/api/studio", 11) == 0 && (target[11] == '\0' || target[11] == '/')) {
        handle_studio_api(connection, method, target + (target[11] == '/' ? 12 : 11), body, body_length);
        return;
    }

    if (strncmp(target, "/api/device/", 12) == 0) {
        handle_device_api(connection, method, target + 12);
        return;
    }

    if (strncmp(target, "/api/tools", 10) == 0 && (target[10] == '\0' || target[10] == '/')) {
        handle_tools_api(connection, method, target + (target[10] == '/' ? 11 : 10), body, body_length);
        return;
    }
    if (strncmp(target, "/media/", 7) == 0) {
        if (strcmp(method, "GET") != 0) {
            send_error(connection, 405, "Method not allowed");
            return;
        }
        connection->revalidate = 1;
        handle_media(connection, target + 7, range_header);
        return;
    }

    if (strcmp(method, "GET") != 0) {
        send_error(connection, 405, "Method not allowed");
        return;
    }

    if (strncmp(target, "/state/", 7) != 0) {
        connection->revalidate = 1;
        connection->compress = accepts_gzip;
    } else {
        mark_dashboard_active();
    }

    handle_static(connection, target + 1, range_header);
}

static void connection_close(struct connection *connection) {
    if (connection->socket >= 0) close(connection->socket);
    connection_reset_body(connection);
    connection_reset_upload(connection);
    buffer_free(&connection->request);
    buffer_free(&connection->response);
    connection->socket = -1;
}

static int connection_ready_to_dispatch(struct connection *connection) {
    if (connection->upload_descriptor >= 0) return 0;
    if (!connection->header_length) {
        const char *request = connection->request.data;
        if (!request) return 0;

        const char *blank = strstr(request, "\r\n\r\n");
        if (!blank) return 0;

        connection->header_length = (size_t) (blank - request) + 4;

        char storage[64];
        const char *headers = strstr(request, "\r\n");
        const char *length = headers ? header_value(headers + 2, "Content-Length", storage, sizeof(storage)) : NULL;
        char encoding_storage[256];
        const char *encoding =
            headers ? header_value(headers + 2, "Transfer-Encoding", encoding_storage, sizeof(encoding_storage)) : NULL;

        char *end = NULL;
        errno = 0;
        const unsigned long long parsed = length ? strtoull(length, &end, 10) : 0;
        if (encoding || (length && (!isdigit((unsigned char) length[0]) || errno || !end || *end))) {
            send_error(connection, 400, "Malformed request length");
            connection->header_length = 0;
            connection->content_length = 0;
            return 1;
        }

        const int upload = connection_prepare_file_upload(connection, parsed, headers ? headers + 2 : "");
        if (upload == 0) file_log_upload(connection);
        if (upload >= 0) return connection->response.length > 0;

        connection->content_length = parsed > MUWEB_UPLOAD_LIMIT ? (size_t) MUWEB_UPLOAD_LIMIT + 1 : (size_t) parsed;

        if (connection->content_length > MUWEB_UPLOAD_LIMIT) {
            send_error(connection, 413, "That upload is too large");
            connection->header_length = 0;
            connection->content_length = 0;
            return 1;
        }
    }

    return connection->request.length >= connection->header_length + connection->content_length;
}

static int connection_receive(struct connection *connection) {
    char chunk[8192];
    const ssize_t received = recv(connection->socket, chunk, sizeof(chunk), 0);

    if (received < 0) return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR ? 1 : 0;
    if (received == 0) return 0;

    if (connection->upload_descriptor >= 0) {
        if (!file_upload_write(connection, chunk, (size_t) received)) {
            connection_reset_upload(connection);
            send_error(connection, 500, "Could not write that upload");
            return 1;
        }
        if (!connection->upload_remaining) file_upload_finish(connection);
        connection->deadline = time(NULL) + MUWEB_UPLOAD_IDLE_SECONDS;
        return 1;
    }

    if (!buffer_append(&connection->request, chunk, (size_t) received)) return 0;

    if (!connection->header_length && connection->request.length > MUWEB_HEADER_LIMIT) {
        send_error(connection, 413, "Request headers are too large");
        return 1;
    }
    if (connection->request.length > MUWEB_HEADER_LIMIT + MUWEB_UPLOAD_LIMIT) return 0;

    connection->deadline = time(NULL) + MUWEB_IDLE_SECONDS;
    return 1;
}

static int connection_send(struct connection *connection) {
    while (connection->sent < connection->response.length) {
        const ssize_t written = send(
            connection->socket, connection->response.data + connection->sent,
            connection->response.length - connection->sent, MSG_NOSIGNAL
        );

        if (written < 0) return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR ? 1 : 0;
        connection->sent += (size_t) written;
    }

    if (connection->body_descriptor < 0) return connection->body_remaining > 0 ? 0 : -1;

    char chunk[MUWEB_SEND_CHUNK];
    while (connection->body_remaining > 0) {
        const size_t wanted = connection->body_remaining < (long long) sizeof(chunk)
                                  ? (size_t) connection->body_remaining
                                  : sizeof(chunk);
        const ssize_t read_bytes = read(connection->body_descriptor, chunk, wanted);
        if (read_bytes <= 0) return read_bytes < 0 && errno == EINTR ? 1 : 0;

        ssize_t offset = 0;
        while (offset < read_bytes) {
            const ssize_t written =
                send(connection->socket, chunk + offset, (size_t) (read_bytes - offset), MSG_NOSIGNAL);

            if (written < 0) {
                if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
                    lseek(connection->body_descriptor, offset - read_bytes, SEEK_CUR);
                    return 1;
                }
                return 0;
            }
            offset += written;
        }
        connection->body_remaining -= read_bytes;
    }

    return -1;
}

static int listen_socket(const uint16_t port) {
    const int socket_descriptor = socket(AF_INET6, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (socket_descriptor < 0) return -1;

    const int enable = 1;
    const int disable = 0;
    setsockopt(socket_descriptor, SOL_SOCKET, SO_REUSEADDR, &enable, sizeof(enable));
    setsockopt(socket_descriptor, IPPROTO_IPV6, IPV6_V6ONLY, &disable, sizeof(disable));

    struct sockaddr_in6 address = {0};
    address.sin6_family = AF_INET6;
    address.sin6_addr = in6addr_any;
    address.sin6_port = htons(port);

    if (bind(socket_descriptor, (struct sockaddr *) &address, sizeof(address)) < 0
        || listen(socket_descriptor, 16) < 0) {
        close(socket_descriptor);
        return -1;
    }

    return socket_descriptor;
}

static void print_usage(FILE *stream) {
    fprintf(
        stream, "Usage: muweb [options]\n"
                "  -r, --root DIR         directory holding the Web Dashboard (required)\n"
                "  -p, --port PORT        port to listen on (default: 80)\n"
                "  -c, --catalogue DIR    catalogue root to browse and manage\n"
                "  -s, --pickles DIR      the Pickles save root to browse and manage\n"
                "  -i, --info DIR         the 'MUOS' info directory, for assign.json and skip.ini\n"
                "  -H, --history DIR      the History directory to browse and manage\n"
                "  -L, --collection DIR   the Collection directory to browse and manage\n"
                "  -S, --screen-script F  script that captures the screen for Remote View\n"
                "  -I, --screen-image F   image the screen script writes for Remote View\n"
                "  -T, --screen-interval N  seconds before Remote View captures again\n"
                "  -P, --screen-public    let anyone view Remote View and capture every screen\n"
                "  -Y, --screen-live F    program that streams the screen live for Remote View\n"
                "  -A, --screen-audio F   script that streams the device sound for Live Remote View\n"
                "  -Z, --audio-rate N     sample rate for Live Remote View sound (8000 to 48000)\n"
                "  -R, --remote-input     let unlocked visitors press buttons and change volume\n"
                "                         and brightness from Remote View\n"
                "  -U, --remote-public    let anyone use the Remote View controls without a code\n"
                "  -J, --remote-sticks    also offer the analogue sticks in the Remote View controls\n"
                "  -K, --local-priority   briefly pause Remote View controls after local input\n"
                "  -F, --live-fps N       frames a second for Live Remote View (1 to 60)\n"
                "  -Q, --live-quality N   JPEG quality for Live Remote View (20 to 100)\n"
                "  -M, --screen-manual    only capture the screen when a visitor asks for it\n"
                "  -O, --screen-rotate N  degrees the device screen is turned (0, 90, 180, 270)\n"
                "  -m, --content DIR      the ROMS directory to take the content roster from,\n"
                "                         repeat once per storage root (max 4)\n"
                "  -D, --storage DIR      the MustardOS storage directory, for the tools to\n"
                "                         open and save names, profiles, equaliser profiles,\n"
                "                         activity and core assignments\n"
                "  -E, --share DIR        the MustardOS share directory, for image core definitions\n"
                "                         assignments and built-in profiles\n"
                "      --file-root ID=DIR storage location for Dashboard file management,\n"
                "                         using boot, mmc, sdcard, usb or system (max 5)\n"
                "      --device-script F  script that restarts the device, shuts it down and\n"
                "                         saves a problem report\n"
                "  -k, --secret FILE      device secret for the rolling code, minted if absent\n"
                "  -o, --readonly         serve everything but refuse every change\n"
                "  -l, --public-lists     without a secret, still allow History, Collections\n"
                "                         and Now Playing changes from anyone on the network\n"
                "  -C, --show-code        print the code the device should display, then exit\n"
                "  -v, --verbose          log each request\n"
                "  -V, --version          print version\n"
                "  -h, --help             show this help\n"
    );
}

static int set_root(char *destination, const char *value, const char *label) {
    char resolved[PATH_MAX];
    if (!realpath(value, resolved)) {
        fprintf(stderr, "muweb: cannot resolve %s '%s': %s\n", label, value, strerror(errno));
        return 0;
    }

    struct stat info;
    if (stat(resolved, &info) < 0 || !S_ISDIR(info.st_mode)) {
        fprintf(stderr, "muweb: %s '%s' is not a directory\n", label, value);
        return 0;
    }

    snprintf(destination, PATH_MAX, "%s", resolved);
    return 1;
}

static int set_file_root(const char *value) {
    if (file_root_count >= MUWEB_FILE_ROOTS) {
        fprintf(stderr, "muweb: at most %d file roots\n", MUWEB_FILE_ROOTS);
        return 0;
    }

    const char *separator = strchr(value, '=');
    if (!separator || separator == value || separator[1] != '/') {
        fprintf(stderr, "muweb: invalid file root '%s'\n", value);
        return 0;
    }

    const size_t id_length = (size_t) (separator - value);
    if (id_length >= sizeof(file_roots[0].id)) return 0;

    char id[sizeof(file_roots[0].id)];
    memcpy(id, value, id_length);
    id[id_length] = '\0';
    if (file_root_find(id)) {
        fprintf(stderr, "muweb: duplicate file root '%s'\n", id);
        return 0;
    }

    const char *label;
    int removable = 0;
    int protected = 0;
    if (strcmp(id, "boot") == 0) {
        label = "Boot";
        protected = 1;
    } else if (strcmp(id, "mmc") == 0) {
        label = "Primary Storage";
    } else if (strcmp(id, "sdcard") == 0) {
        label = "Secondary Storage";
        removable = 1;
    } else if (strcmp(id, "usb") == 0) {
        label = "External Storage";
        removable = 1;
    } else if (strcmp(id, "system") == 0) {
        label = "Internal";
        protected = 1;
    } else {
        fprintf(stderr, "muweb: unsupported file root '%s'\n", id);
        return 0;
    }

    struct file_root *root = &file_roots[file_root_count];
    snprintf(root->id, sizeof(root->id), "%s", id);
    snprintf(root->label, sizeof(root->label), "%s", label);
    snprintf(root->path, sizeof(root->path), "%s", separator + 1);
    size_t path_length = strlen(root->path);
    while (path_length > 1 && root->path[path_length - 1] == '/')
        root->path[--path_length] = '\0';
    if (strstr(root->path, "/../") || strcmp(root->path + path_length - (path_length >= 3 ? 3 : 0), "/..") == 0) {
        fprintf(stderr, "muweb: invalid file root path '%s'\n", root->path);
        return 0;
    }
    root->removable = removable;
    root->protected = protected;
    file_root_count++;
    return 1;
}

int main(const int argc, char **argv) {
    const char *root_argument = NULL;
    const char *catalogue_argument = NULL;
    const char *pickles_argument = NULL;
    const char *info_argument = NULL;
    const char *history_argument = NULL;
    const char *collection_argument = NULL;
    const char *storage_argument = NULL;
    const char *share_argument = NULL;
    const char *secret_argument = NULL;
    int show_code = 0;
    long port = 80;

    const struct option options[] = {
        {"root", required_argument, NULL, 'r'},
        {"port", required_argument, NULL, 'p'},
        {"catalogue", required_argument, NULL, 'c'},
        {"pickles", required_argument, NULL, 's'},
        {"info", required_argument, NULL, 'i'},
        {"history", required_argument, NULL, 'H'},
        {"collection", required_argument, NULL, 'L'},
        {"screen-script", required_argument, NULL, 'S'},
        {"screen-image", required_argument, NULL, 'I'},
        {"screen-interval", required_argument, NULL, 'T'},
        {"screen-public", no_argument, NULL, 'P'},
        {"screen-live", required_argument, NULL, 'Y'},
        {"screen-audio", required_argument, NULL, 'A'},
        {"audio-rate", required_argument, NULL, 'Z'},
        {"remote-input", no_argument, NULL, 'R'},
        {"remote-public", no_argument, NULL, 'U'},
        {"remote-sticks", no_argument, NULL, 'J'},
        {"local-priority", no_argument, NULL, 'K'},
        {"live-fps", required_argument, NULL, 'F'},
        {"live-quality", required_argument, NULL, 'Q'},
        {"screen-manual", no_argument, NULL, 'M'},
        {"screen-rotate", required_argument, NULL, 'O'},
        {"content", required_argument, NULL, 'm'},
        {"storage", required_argument, NULL, 'D'},
        {"share", required_argument, NULL, 'E'},
        {"device-script", required_argument, NULL, 1001},
        {"file-root", required_argument, NULL, 1000},
        {"secret", required_argument, NULL, 'k'},
        {"readonly", no_argument, NULL, 'o'},
        {"public-lists", no_argument, NULL, 'l'},
        {"show-code", no_argument, NULL, 'C'},
        {"verbose", no_argument, NULL, 'v'},
        {"version", no_argument, NULL, 'V'},
        {"help", no_argument, NULL, 'h'},
        {NULL, 0, NULL, 0}
    };

    int option;
    while ((option = getopt_long(argc, argv, "r:p:c:s:i:H:L:S:I:T:PY:A:Z:RUJKMO:F:Q:m:D:E:k:olCvVh", options, NULL))
           != -1) {
        switch (option) {
            case 'r':
                root_argument = optarg;
                break;
            case 'c':
                catalogue_argument = optarg;
                break;
            case 's':
                pickles_argument = optarg;
                break;
            case 'i':
                info_argument = optarg;
                break;
            case 'H':
                history_argument = optarg;
                break;
            case 'L':
                collection_argument = optarg;
                break;
            case 'S':
                snprintf(screen_script, sizeof(screen_script), "%s", optarg);
                break;
            case 'I':
                snprintf(screen_image, sizeof(screen_image), "%s", optarg);
                break;
            case 'P':
                screen_public = 1;
                break;
            case 'R':
                remote_input = 1;
                break;
            case 'U':
                remote_input_public = 1;
                break;
            case 'J':
                remote_sticks = 1;
                break;
            case 'K':
                remote_local_priority = 1;
                break;
            case 'F':
                screen_live_fps = atoi(optarg);
                if (screen_live_fps < 1 || screen_live_fps > 60) screen_live_fps = 0;
                break;
            case 'Q':
                screen_live_quality = atoi(optarg);
                if (screen_live_quality < 20 || screen_live_quality > 100) screen_live_quality = 0;
                break;
            case 'M':
                screen_manual = 1;
                break;
            case 'O':
                screen_rotate = atoi(optarg);
                if (screen_rotate != 90 && screen_rotate != 180 && screen_rotate != 270) screen_rotate = 0;
                break;
            case 'Y':
                snprintf(screen_live, sizeof(screen_live), "%s", optarg);
                break;
            case 'A':
                snprintf(screen_audio, sizeof(screen_audio), "%s", optarg);
                break;
            case 'Z':
                screen_audio_rate = atoi(optarg);
                if (screen_audio_rate < 8000 || screen_audio_rate > 48000) screen_audio_rate = 24000;
                break;
            case 'T': {
                char *end = NULL;
                errno = 0;
                screen_interval = strtol(optarg, &end, 10);
                if (errno || !end || *end || screen_interval < 10 || screen_interval > 3600) {
                    fprintf(stderr, "muweb: invalid screen interval '%s'\n", optarg);
                    return 2;
                }
                break;
            }
            case 'm':
                if (content_root_count >= MUWEB_CONTENT_ROOTS) {
                    fprintf(stderr, "muweb: at most %d content roots\n", MUWEB_CONTENT_ROOTS);
                    return 2;
                }
                if (!set_root(content_roots[content_root_count], optarg, "content root")) return 2;
                content_root_count += 1;
                break;
            case 'D':
                storage_argument = optarg;
                break;
            case 'E':
                share_argument = optarg;
                break;
            case 1000:
                if (!set_file_root(optarg)) return 2;
                break;
            case 1001:
                snprintf(device_script, sizeof(device_script), "%s", optarg);
                break;
            case 'k':
                secret_argument = optarg;
                break;
            case 'o':
                read_only = 1;
                break;
            case 'l':
                public_lists = 1;
                break;
            case 'C':
                show_code = 1;
                break;
            case 'v':
                verbose = 1;
                break;
            case 'V':
                printf("muweb %s\n", MUWEB_VERSION);
                return 0;
            case 'h':
                print_usage(stdout);
                return 0;
            case 'p': {
                char *end = NULL;
                errno = 0;
                port = strtol(optarg, &end, 10);
                if (errno || !end || *end || port < 1 || port > 65535) {
                    fprintf(stderr, "muweb: invalid port '%s'\n", optarg);
                    return 2;
                }
                break;
            }
            default:
                print_usage(stderr);
                return 2;
        }
    }

    if (optind != argc || (!root_argument && !show_code)) {
        print_usage(stderr);
        return 2;
    }

    if (secret_argument) {
        if (!totp_secret_load(secret_argument, code_secret)) {
            fprintf(stderr, "muweb: cannot load or create the secret '%s': %s\n", secret_argument, strerror(errno));
            return 2;
        }
        code_required = 1;
    }

    if (show_code) {
        if (!code_required) {
            fprintf(stderr, "muweb: --show-code needs --secret\n");
            return 2;
        }

        char code[16];
        totp_code(code_secret, totp_window(time(NULL)), code, sizeof(code));
        printf("%s\n", code);
        return 0;
    }

    if (!set_root(web_root, root_argument, "web root")) return 2;
    if (catalogue_argument && !set_root(catalogue_root, catalogue_argument, "catalogue root")) return 2;
    if (pickles_argument && !set_root(pickles_root, pickles_argument, "pickles root")) return 2;

    if (info_argument && !set_root(info_root, info_argument, "info directory")) return 2;
    if (history_argument && !set_root(history_root, history_argument, "history directory")) return 2;
    if (collection_argument && !set_root(collection_root, collection_argument, "collection directory")) return 2;
    if (storage_argument && !set_root(storage_root, storage_argument, "storage directory")) return 2;
    if (share_argument && !set_root(share_root, share_argument, "share directory")) return 2;

    srand((unsigned) (time(NULL) ^ (unsigned) getpid()));

    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);
    signal(SIGPIPE, SIG_IGN);
    file_log_load();
    signal(SIGCHLD, SIG_IGN);

    const int listener = listen_socket((uint16_t) port);
    if (listener < 0) {
        fprintf(stderr, "muweb: cannot listen on port %ld: %s\n", port, strerror(errno));
        return 1;
    }

    struct connection connections[MUWEB_MAX_CONNECTIONS] = {0};
    for (size_t i = 0; i < MUWEB_MAX_CONNECTIONS; ++i) {
        connections[i].socket = -1;
        connections[i].body_descriptor = -1;
        connections[i].upload_descriptor = -1;
    }

    log_verbose(
        "muweb %s serving %s on port %ld%s%s", MUWEB_VERSION, web_root, port, read_only ? " (read only)" : "",
        code_required ? " (changes need the device code)" : ""
    );

    while (running) {
        struct pollfd descriptors[MUWEB_MAX_CONNECTIONS + 1];
        struct connection *slots[MUWEB_MAX_CONNECTIONS + 1];
        nfds_t count = 0;

        descriptors[count].fd = listener;
        descriptors[count].events = POLLIN;
        descriptors[count].revents = 0;
        slots[count] = NULL;
        count += 1;

        for (size_t i = 0; i < MUWEB_MAX_CONNECTIONS; ++i) {
            if (connections[i].socket < 0) continue;

            descriptors[count].fd = connections[i].socket;
            descriptors[count].events =
                connections[i].response.length || connections[i].body_remaining ? POLLOUT : POLLIN;
            descriptors[count].revents = 0;
            slots[count] = &connections[i];
            count += 1;
        }

        const int ready = poll(descriptors, count, 1000);
        if (ready < 0 && errno != EINTR) {
            fprintf(stderr, "muweb: poll failed: %s\n", strerror(errno));
            break;
        }

        const time_t now = time(NULL);

        if (ready > 0 && descriptors[0].revents & POLLIN) {
            struct sockaddr_in6 peer_address;
            socklen_t peer_length = sizeof(peer_address);
            memset(&peer_address, 0, sizeof(peer_address));
            const int accepted = accept(listener, (struct sockaddr *) &peer_address, &peer_length);
            if (accepted >= 0) {
                struct connection *slot = NULL;
                for (size_t i = 0; i < MUWEB_MAX_CONNECTIONS; ++i) {
                    if (connections[i].socket < 0) {
                        slot = &connections[i];
                        break;
                    }
                }

                if (!slot) {
                    close(accepted);
                } else {
                    memset(slot, 0, sizeof(*slot));
                    slot->socket = accepted;
                    slot->body_descriptor = -1;
                    slot->upload_descriptor = -1;
                    if (peer_address.sin6_family == AF_INET6)
                        memcpy(slot->peer, &peer_address.sin6_addr, sizeof(slot->peer));
                    slot->deadline = now + MUWEB_IDLE_SECONDS;
                    fcntl(accepted, F_SETFL, fcntl(accepted, F_GETFL, 0) | O_NONBLOCK);
                }
            }
        }

        for (nfds_t i = 1; i < count; ++i) {
            struct connection *connection = slots[i];
            if (!connection || connection->socket < 0) continue;

            if (descriptors[i].revents & (POLLERR | POLLNVAL)) {
                connection_close(connection);
                continue;
            }

            if (descriptors[i].revents & POLLIN) {
                if (!connection_receive(connection)) {
                    connection_close(connection);
                    continue;
                }
                if (!connection->response.length && connection_ready_to_dispatch(connection)) {
                    if (!connection->response.length) handle_request(connection);
                }

                if (connection->response.length || connection->body_remaining) {
                    const int state = connection_send(connection);
                    if (state <= 0) connection_close(connection);
                    continue;
                }
            }

            if (descriptors[i].revents & POLLOUT) {
                const int state = connection_send(connection);
                if (state <= 0) connection_close(connection);
                continue;
            }

            if (descriptors[i].revents & POLLHUP) {
                connection_close(connection);
                continue;
            }

            if (connection->socket >= 0 && now > connection->deadline) connection_close(connection);
        }
    }

    for (size_t i = 0; i < MUWEB_MAX_CONNECTIONS; ++i) {
        if (connections[i].socket >= 0) connection_close(&connections[i]);
    }

    buffer_free(&catalogue_cache.body);
    buffer_free(&pickles_cache.body);
    buffer_free(&content_cache.body);
    buffer_free(&folder_cache.body);

    content_free();
    assign_free();
    skip_free();
    names_free();

    close(listener);
    return 0;
}
