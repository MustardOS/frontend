#include <errno.h>
#include <limits.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define MAX_PATHS      16
#define MISSING_DIR_MS 50
#define WATCH_EVENTS   (IN_CREATE | IN_MOVED_TO | IN_CLOSE_WRITE | IN_MODIFY | IN_ATTRIB)

static int need_content;
static const char *expect_text;
static int path_count;
static const char *paths[MAX_PATHS];
static int watches[MAX_PATHS];

static long long now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long) ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int path_ready(const char *path) {
    struct stat st;
    if (stat(path, &st) != 0) return 0;
    if (need_content && st.st_size <= 0) return 0;
    if (!expect_text) return 1;

    FILE *file = fopen(path, "r");
    if (!file) return 0;

    char line[256];
    const int got = fgets(line, sizeof(line), file) != NULL;
    fclose(file);
    if (!got) return 0;

    line[strcspn(line, "\r\n")] = '\0';
    return strcmp(line, expect_text) == 0;
}

static int any_ready(void) {
    for (int i = 0; i < path_count; i++)
        if (path_ready(paths[i])) return 1;
    return 0;
}

static int add_watches(const int fd) {
    int missing = 0;

    for (int i = 0; i < path_count; i++) {
        if (watches[i] >= 0) continue;

        char dir[PATH_MAX];
        const int length = snprintf(dir, sizeof(dir), "%s", paths[i]);
        if (length <= 0 || (size_t) length >= sizeof(dir)) continue;

        char *slash = strrchr(dir, '/');
        if (!slash) {
            snprintf(dir, sizeof(dir), ".");
        } else if (slash == dir) {
            dir[1] = '\0';
        } else {
            *slash = '\0';
        }

        watches[i] = inotify_add_watch(fd, dir, WATCH_EVENTS);
        if (watches[i] < 0) missing = 1;
    }

    return missing;
}

static void usage(void) {
    fprintf(
        stderr, "Usage: muwait [-s] [-e TEXT] TIMEOUT_MS PATH...\n"
                "Waits until any PATH exists, with -s until it is not empty,\n"
                "and with -e until its first line is TEXT.\n"
                "Exits 0 when one does, 1 on timeout.\n"
    );
}

int main(int argc, char **argv) {
    int arg = 1;
    for (; arg < argc; arg++) {
        if (strcmp(argv[arg], "-s") == 0) {
            need_content = 1;
        } else if (strcmp(argv[arg], "-e") == 0 && arg + 1 < argc) {
            expect_text = argv[++arg];
        } else {
            break;
        }
    }

    if (argc - arg < 2) {
        usage();
        return 2;
    }

    char *end = NULL;
    const long timeout = strtol(argv[arg++], &end, 10);
    if (!end || *end || timeout < 0) {
        usage();
        return 2;
    }

    for (; arg < argc && path_count < MAX_PATHS; arg++) {
        watches[path_count] = -1;
        paths[path_count++] = argv[arg];
    }

    if (any_ready()) return 0;

    const int fd = inotify_init1(IN_CLOEXEC | IN_NONBLOCK);
    const long long deadline = now_ms() + timeout;

    for (;;) {
        const int missing = fd < 0 || add_watches(fd);
        if (any_ready()) return 0;

        const long long left = deadline - now_ms();
        if (left <= 0) return 1;

        const int wait = missing && left > MISSING_DIR_MS ? MISSING_DIR_MS : (int) left;
        if (fd < 0) {
            struct timespec pause = {wait / 1000, (wait % 1000) * 1000000L};
            nanosleep(&pause, NULL);
            continue;
        }

        struct pollfd pfd = {fd, POLLIN, 0};
        if (poll(&pfd, 1, wait) < 0 && errno != EINTR) return 1;

        char buffer[4096];
        while (read(fd, buffer, sizeof(buffer)) > 0) {
        }
    }
}
