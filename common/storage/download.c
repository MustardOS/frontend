#include <errno.h>
#include <openssl/evp.h>
#include <common/content/manifest.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <unistd.h>
#include <common/runtime/init.h>
#include <common/display/language.h>
#include <common/storage/fileio.h>
#include <common/storage/health.h>
#include <common/base/util.h>
#include <common/ui/nav.h>
#include <common/storage/curl_api.h>
#include <common/storage/download.h>
#include <common/runtime/log.h>

#define MAX_DOWNLOAD_BYTES     ((curl_off_t) (512L * 1024L * 1024L))
#define TEMP_NAME_ATTEMPTS     64
#define DOWNLOAD_RESERVE_BYTES (4ULL * 1024ULL * 1024ULL)

_Atomic int cancel_download = 0;
_Atomic int download_in_progress = 0;

typedef enum { download_idle, download_running, download_completed } download_state;

typedef struct {
    pthread_mutex_t mutex;
    download_state state;
    int result;
    void (*configured_cb)(int);
    void (*completion_cb)(int);
} download_control;

typedef struct {
    char *url;
    char *save_path;
    char sha256[65];
    curl_off_t max_bytes;
} download_args_t;

typedef struct {
    FILE *stream;
    EVP_MD_CTX *digest;
    curl_off_t max_bytes;
    curl_off_t written;
    const char *output_path;
    int space_checked;
    int storage_result;
} download_sink;

typedef struct {
    int directory_fd;
    int file_fd;
    FILE *stream;
    char *directory;
    char *basename;
    char temporary_name[64];
} download_target;

static download_control control = {
    .mutex = PTHREAD_MUTEX_INITIALIZER,
    .state = download_idle,
};

static size_t write_data(const void *ptr, const size_t size, const size_t nmemb, void *userdata) {
    download_sink *sink = userdata;
    if (!sink || (size && nmemb > SIZE_MAX / size)) return 0;
    const size_t bytes = size * nmemb;
    if ((curl_off_t) bytes > sink->max_bytes - sink->written) return 0;

    const size_t written = fwrite(ptr, 1, bytes, sink->stream);
    if (sink->digest && EVP_DigestUpdate(sink->digest, ptr, written) != 1) return 0;
    sink->written += (curl_off_t) written;
    return written;
}

static int fill_random(void *buffer, const size_t size) {
    unsigned char *out = buffer;
    size_t offset = 0;
    int fd = -1;

    while (offset < size) {
        const ssize_t got = fd < 0 ? getrandom(out + offset, size - offset, 0) : read(fd, out + offset, size - offset);
        if (got > 0) {
            offset += (size_t) got;
            continue;
        }
        if (got < 0 && errno == EINTR) continue;
        if (fd >= 0 || errno != ENOSYS) break;

        fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
        if (fd < 0) break;
    }

    if (fd >= 0) close(fd);
    return offset == size ? 0 : -1;
}

static void close_target(download_target *target, const int remove_temporary) {
    if (!target) return;

    if (target->stream) {
        fclose(target->stream);
        target->stream = NULL;
        target->file_fd = -1;
    } else if (target->file_fd >= 0) {
        close(target->file_fd);
        target->file_fd = -1;
    }

    if (remove_temporary && target->directory_fd >= 0 && target->temporary_name[0])
        unlinkat(target->directory_fd, target->temporary_name, 0);

    if (target->directory_fd >= 0) close(target->directory_fd);
    free(target->directory);
    free(target->basename);

    target->directory_fd = -1;
    target->temporary_name[0] = '\0';
}

static int split_output_path(const char *path, char **directory, char **basename) {
    if (!path || !*path) return -1;

    const char *slash = strrchr(path, '/');
    if (!slash) {
        *directory = mux_strdup(".");
        *basename = mux_strdup(path);
    } else {
        const size_t directory_len = slash == path ? 1 : (size_t) (slash - path);
        *directory = mux_malloc(directory_len + 1);
        memcpy(*directory, path, directory_len);
        (*directory)[directory_len] = '\0';
        *basename = mux_strdup(slash + 1);
    }

    if (!**basename || strcmp(*basename, ".") == 0 || strcmp(*basename, "..") == 0 || strchr(*basename, '/')) {
        free(*directory);
        free(*basename);
        *directory = NULL;
        *basename = NULL;
        return -1;
    }

    return 0;
}

static int open_download_target(const char *output_path, download_target *target) {
    memset(target, 0, sizeof(*target));
    target->directory_fd = -1;
    target->file_fd = -1;

    create_directories(output_path, 1);
    if (split_output_path(output_path, &target->directory, &target->basename) != 0) return -1;

    target->directory_fd = open(target->directory, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (target->directory_fd < 0) {
        close_target(target, 0);
        return -1;
    }

    for (int attempt = 0; attempt < TEMP_NAME_ATTEMPTS; attempt++) {
        uint64_t random_value[2];
        if (fill_random(random_value, sizeof(random_value)) != 0) {
            close_target(target, 0);
            return -1;
        }

        snprintf(
            target->temporary_name, sizeof(target->temporary_name), ".muos-download-%016llx%016llx.part",
            (unsigned long long) random_value[0], (unsigned long long) random_value[1]
        );

        target->file_fd = openat(
            target->directory_fd, target->temporary_name, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600
        );
        if (target->file_fd >= 0) break;
        if (errno != EEXIST) {
            close_target(target, 0);
            return -1;
        }
    }

    if (target->file_fd < 0) {
        close_target(target, 0);
        return -1;
    }

    target->stream = fdopen(target->file_fd, "wb");
    if (!target->stream) {
        close_target(target, 1);
        return -1;
    }

    return 0;
}

static int publish_download(download_target *target) {
    if (fflush(target->stream) != 0 || fsync(target->file_fd) != 0) return -1;
    if (fclose(target->stream) != 0) {
        target->stream = NULL;
        target->file_fd = -1;
        return -1;
    }

    target->stream = NULL;
    target->file_fd = -1;

    if (file_rename_at(target->directory_fd, target->temporary_name, target->basename) != 0) return -1;

    target->temporary_name[0] = '\0';
    if (fsync(target->directory_fd) == 0) return 0;

    if (errno == EINVAL || errno == EROFS || errno == EOPNOTSUPP) {
        LOG_WARN(mux_module, "Directory durability is not supported for downloaded file: %s", target->directory);
        return 0;
    }

    return -1;
}

static int progress_shown;
static int progress_bounce;
static int progress_span_index;
static int progress_span_total = 1;

void set_download_progress_bounce(void) {
    progress_bounce = 1;
}

void set_download_progress_span(const int index, const int total) {
    progress_span_total = total > 0 ? total : 1;
    progress_span_index = index > 0 ? (index < progress_span_total ? index : progress_span_total - 1) : 0;
}

void set_download_callbacks(void (*callback)(int)) {
    pthread_mutex_lock(&control.mutex);
    if (control.state == download_idle) control.configured_cb = callback;
    pthread_mutex_unlock(&control.mutex);
}

void download_poll(void) {
    pthread_mutex_lock(&control.mutex);
    if (control.state != download_completed) {
        pthread_mutex_unlock(&control.mutex);
        return;
    }

    const int result = control.result;
    void (*cb)(int) = control.completion_cb;
    control.result = 0;
    control.completion_cb = NULL;
    control.state = download_idle;
    atomic_store_explicit(&download_in_progress, 0, memory_order_release);
    atomic_store_explicit(&cancel_download, 0, memory_order_release);
    pthread_mutex_unlock(&control.mutex);

    if (result == 0 && !progress_bounce && progress_span_index + 1 >= progress_span_total)
        atomic_store_explicit(&progress_bar_value, 100, memory_order_relaxed);

    if (progress_shown && !progress_bounce) {
        progress_shown = 0;
        hide_progress_bar();
    }

    if (cb) cb(result);

    pthread_mutex_lock(&control.mutex);
    const int chained = control.state != download_idle;
    pthread_mutex_unlock(&control.mutex);

    if (progress_bounce && !chained) {
        progress_bounce = 0;
        if (progress_shown) {
            progress_shown = 0;
            hide_progress_bar();
        }
    }
}

static int progress_callback(
    void *clientp, const curl_off_t dltotal, const curl_off_t dlnow, const curl_off_t ultotal, const curl_off_t ulnow
) {
    download_sink *sink = clientp;
    if (!sink) return 1;
    const curl_off_t max_bytes = sink->max_bytes;
    (void) ultotal;
    (void) ulnow;

    if (atomic_load_explicit(&cancel_download, memory_order_acquire)) {
        LOG_INFO(mux_module, "Cancelling download");
        return 1;
    }

    if (dlnow > max_bytes || dltotal > max_bytes) return 1;

    if (!sink->space_checked && dltotal > 0) {
        sink->space_checked = 1;
        const storage_health_status health =
            storage_preflight_write(sink->output_path, (uint64_t) dltotal, DOWNLOAD_RESERVE_BYTES, NULL);
        if (health != storage_health_ok) {
            sink->storage_result = health == storage_health_missing     ? download_result_storage_missing
                                   : health == storage_health_read_only ? download_result_storage_read_only
                                   : health == storage_health_full      ? download_result_storage_full
                                                                        : download_result_storage_error;
            return 1;
        }
    }

    if (progress_bounce) return 0;

    if (dltotal > 0) {
        const int percent = (int) ((dlnow * 100) / dltotal);
        const int overall = (progress_span_index * 100 + percent) / progress_span_total;
        atomic_store_explicit(&progress_bar_value, overall, memory_order_relaxed);
    } else if (dlnow > 0) {
        atomic_store_explicit(&progress_bar_value, PROGRESS_INDETERMINATE, memory_order_relaxed);
    }

    return 0;
}

static int
perform_download(const char *url, const char *output_path, const curl_off_t max_bytes, const char *expected) {
    const curl_api *api = curl_api_get();
    if (!api) return -1;

    CURL *curl = api->easy_init();
    if (!curl) return -1;

    download_target target;
    if (open_download_target(output_path, &target) != 0) {
        api->easy_cleanup(curl);
        return -2;
    }

    download_sink sink = {.stream = target.stream, .max_bytes = max_bytes, .output_path = output_path};

    if (*expected) {
        sink.digest = EVP_MD_CTX_new();
        if (!sink.digest || EVP_DigestInit_ex(sink.digest, EVP_sha256(), NULL) != 1) {
            EVP_MD_CTX_free(sink.digest);
            close_target(&target, 1);
            api->easy_cleanup(curl);
            return download_result_checksum;
        }
    }

    api->easy_setopt(curl, CURLOPT_URL, url);
    api->easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_data);
    api->easy_setopt(curl, CURLOPT_WRITEDATA, &sink);
    api->easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
    api->easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    api->easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    api->easy_setopt(curl, CURLOPT_CAINFO, "/etc/ssl/certs/ca-certificates.crt");

#if LIBCURL_VERSION_NUM >= 0x075500
    api->easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "https");
    api->easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https");
#else
    api->easy_setopt(curl, CURLOPT_PROTOCOLS, CURLPROTO_HTTPS);
    api->easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, CURLPROTO_HTTPS);
#endif

    api->easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, 10000L);
    api->easy_setopt(curl, CURLOPT_TIMEOUT_MS, 300000L);
    api->easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 100L);
    api->easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 15L);
    api->easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    api->easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
    api->easy_setopt(curl, CURLOPT_MAXFILESIZE_LARGE, max_bytes);
    api->easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    api->easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, progress_callback);
    api->easy_setopt(curl, CURLOPT_XFERINFODATA, &sink);

    const CURLcode result = api->easy_perform(curl);
    long response_code = 0;
    curl_off_t downloaded = 0;
    api->easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &response_code);
    const CURLcode size_result = api->easy_getinfo(curl, CURLINFO_SIZE_DOWNLOAD_T, &downloaded);
    api->easy_cleanup(curl);

    int digest_matches = 1;
    if (sink.digest) {
        unsigned char digest[EVP_MAX_MD_SIZE];
        unsigned int length = 0;
        digest_matches = EVP_DigestFinal_ex(sink.digest, digest, &length) == 1 && length == 32;
        EVP_MD_CTX_free(sink.digest);
        for (unsigned int i = 0; digest_matches && i < length; i++) {
            char byte[3];
            snprintf(byte, sizeof(byte), "%02x", digest[i]);
            digest_matches = strncasecmp(byte, expected + 2 * i, 2) == 0;
        }
    }

    if (result != CURLE_OK) {
        LOG_ERROR(mux_module, "cURL failure: %s", api->easy_strerror(result));
        close_target(&target, 1);
        return sink.storage_result ? sink.storage_result : download_result_transport;
    }
    if (response_code < 200 || response_code >= 300) {
        LOG_ERROR(mux_module, "Unexpected HTTP status: %ld", response_code);
        close_target(&target, 1);
        return -4;
    }
    if (size_result != CURLE_OK || downloaded <= 0 || downloaded > max_bytes || sink.written != downloaded) {
        LOG_ERROR(mux_module, "Downloaded file has an invalid size");
        close_target(&target, 1);
        return -5;
    }
    if (!digest_matches) {
        close_target(&target, 1);
        return download_result_checksum;
    }
    if (publish_download(&target) != 0) {
        LOG_ERROR(mux_module, "Failed to publish completed download: %s", strerror(errno));
        close_target(&target, 1);
        return -6;
    }

    close_target(&target, 0);
    LOG_SUCCESS(mux_module, "Download finished (%lld bytes)", (long long) downloaded);
    return 0;
}

static void complete_download(const int result) {
    pthread_mutex_lock(&control.mutex);
    control.result = result;
    control.state = download_completed;
    pthread_mutex_unlock(&control.mutex);
}

static void *download_thread(void *arg) {
    download_args_t *args = arg;
    const int result = perform_download(args->url, args->save_path, args->max_bytes, args->sha256);

    free(args->url);
    free(args->save_path);
    free(args);

    complete_download(result);
    return NULL;
}

static int schedule_start_failure_locked(const int result) {
    if (control.state == download_idle) {
        control.completion_cb = control.configured_cb;
        control.configured_cb = NULL;
    }
    control.result = result;
    control.state = download_completed;
    atomic_store_explicit(&download_in_progress, 0, memory_order_release);
    return 0;
}

static int start_download(
    const char *url, const char *output_path, const size_t max_bytes, const int show_progress, char *message,
    const char *sha256
) {
    pthread_mutex_lock(&control.mutex);
    if (control.state != download_idle) {
        pthread_mutex_unlock(&control.mutex);
        return -1;
    }

    if (!url || !*url || !output_path || !*output_path || max_bytes == 0 || max_bytes > (size_t) MAX_DOWNLOAD_BYTES) {
        const int result = schedule_start_failure_locked(-1);
        pthread_mutex_unlock(&control.mutex);
        return result;
    }

    const storage_health_status health = storage_preflight_write(output_path, 1, DOWNLOAD_RESERVE_BYTES, NULL);
    if (health != storage_health_ok) {
        const int failure = health == storage_health_missing     ? download_result_storage_missing
                            : health == storage_health_read_only ? download_result_storage_read_only
                            : health == storage_health_full      ? download_result_storage_full
                                                                 : download_result_storage_error;
        const int result = schedule_start_failure_locked(failure);
        pthread_mutex_unlock(&control.mutex);
        return result;
    }

    download_args_t *args = calloc(1, sizeof(*args));
    if (!args) {
        const int result = schedule_start_failure_locked(-2);
        pthread_mutex_unlock(&control.mutex);
        return result;
    }

    if (sha256) snprintf(args->sha256, sizeof(args->sha256), "%s", sha256);
    args->url = strdup(url);
    args->save_path = strdup(output_path);
    args->max_bytes = (curl_off_t) max_bytes;
    if (!args->url || !args->save_path) {
        free(args->url);
        free(args->save_path);
        free(args);
        const int result = schedule_start_failure_locked(-2);
        pthread_mutex_unlock(&control.mutex);
        return result;
    }

    control.completion_cb = control.configured_cb;
    control.configured_cb = NULL;
    control.result = 0;
    control.state = download_running;
    atomic_store_explicit(&cancel_download, 0, memory_order_release);
    atomic_store_explicit(&download_in_progress, 1, memory_order_release);
    if (show_progress) {
        progress_span_index = 0;
        progress_span_total = 1;
    }
    atomic_store_explicit(&progress_bar_value, (progress_span_index * 100) / progress_span_total, memory_order_relaxed);

    pthread_t thread;
    const int thread_result = pthread_create(&thread, NULL, download_thread, args);
    if (thread_result != 0) {
        free(args->url);
        free(args->save_path);
        free(args);
        schedule_start_failure_locked(-7);
        pthread_mutex_unlock(&control.mutex);
        return 0;
    }

    pthread_detach(thread);
    pthread_mutex_unlock(&control.mutex);

    if (show_progress && !progress_shown) {
        progress_shown = 1;
        show_progress_bar(message);
    }
    if (progress_bounce) atomic_store_explicit(&progress_bar_value, PROGRESS_INDETERMINATE, memory_order_relaxed);
    return 0;
}

int initiate_download_verified(const char *url, const char *output_path, const char *sha256, char *message) {
    if (!manifest_sha256_valid(sha256)) return -1;
    return start_download(url, output_path, (size_t) MAX_DOWNLOAD_BYTES, 1, message, sha256);
}

int initiate_download_limited(
    const char *url, const char *output_path, const size_t max_bytes, const int show_progress, char *message
) {
    return start_download(url, output_path, max_bytes, show_progress, message, NULL);
}

int initiate_download(const char *url, const char *output_path, const int show_progress, char *message) {
    return initiate_download_limited(url, output_path, (size_t) MAX_DOWNLOAD_BYTES, show_progress, message);
}

const char *download_result_message(const int result) {
    switch (result) {
        case download_result_storage_missing:
            return lang.generic.storage_missing;
        case download_result_storage_read_only:
            return lang.generic.storage_read_only;
        case download_result_storage_full:
            return lang.generic.storage_full;
        case download_result_storage_error:
            return lang.generic.storage_error;
        default:
            return lang.generic.failed;
    }
}

const char *download_storage_message(const int result) {
    switch (result) {
        case download_result_storage_missing:
        case download_result_storage_read_only:
        case download_result_storage_full:
        case download_result_storage_error:
            return download_result_message(result);
        default:
            return NULL;
    }
}
