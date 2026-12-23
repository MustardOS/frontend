#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include <dirent.h>
#include <libarchive/archive.h>
#include <libarchive/archive_entry.h>
#include <common/storage/fileio.h>

static const char *const archive_exts[] = {".zip", ".7z"};

static int has_archive_ext(const char *name) {
    const char *dot = strrchr(name, '.');
    if (!dot) return 0;

    for (size_t i = 0; i < sizeof(archive_exts) / sizeof(archive_exts[0]); i++) {
        if (strcasecmp(dot, archive_exts[i]) == 0) return 1;
    }

    return 0;
}

static int safe_entry(const char *name) {
    if (!name || !*name || name[0] == '/') return 0;
    if (strncmp(name, "__MACOSX/", 9) == 0) return 0;

    const char *p = name;
    while (*p) {
        const char *slash = strchr(p, '/');
        const size_t len = slash ? (size_t) (slash - p) : strlen(p);

        if (len == 2 && p[0] == '.' && p[1] == '.') return 0;
        if (!slash) break;

        p = slash + 1;
    }

    return 1;
}

static int next_entry(struct archive *a, struct archive_entry **entry) {
    const int status = archive_read_next_header(a, entry);
    return status == ARCHIVE_OK || status == ARCHIVE_WARN;
}

static struct archive *open_archive(const char *path) {
    struct archive *a = archive_read_new();
    if (!a) return NULL;

    archive_read_support_format_zip_seekable(a);
    archive_read_support_format_7zip(a);

    if (archive_read_open_filename(a, path, 65536) != ARCHIVE_OK) {
        fprintf(stderr, "muarchive: %s: %s\n", path, archive_error_string(a));
        archive_read_free(a);
        return NULL;
    }

    return a;
}

static int write_stamp(FILE *fp, const char *archive_path) {
    struct stat st;
    if (stat(archive_path, &st) != 0) return 0;

    fprintf(fp, "#%lld %lld\n", (long long) st.st_size, (long long) st.st_mtime);
    return 1;
}

static int cmd_list(const char *archive_path, const char *out_path) {
    char tmp[PATH_MAX];
    if (snprintf(tmp, sizeof(tmp), "%s.tmp", out_path) >= (int) sizeof(tmp)) return 1;

    struct archive *a = open_archive(archive_path);
    if (!a) return 1;

    FILE *fp = fopen(tmp, "w");
    if (!fp || !write_stamp(fp, archive_path)) {
        if (fp) fclose(fp);
        archive_read_free(a);
        return 1;
    }

    struct archive_entry *entry;
    int rc = 0;

    while (next_entry(a, &entry)) {
        if (archive_entry_filetype(entry) != AE_IFREG) continue;

        const char *name = archive_entry_pathname(entry);
        if (!safe_entry(name) || strchr(name, '\n')) continue;

        fprintf(fp, "%s\n", name);
    }

    if (fclose(fp) != 0) rc = 1;
    archive_read_free(a);

    if (rc == 0 && file_rename(tmp, out_path) != 0) rc = 1;
    if (rc != 0) unlink(tmp);

    return rc;
}

static void clear_dir(const char *dir) {
    DIR *d = opendir(dir);
    if (!d) return;

    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;

        char path[PATH_MAX];
        snprintf(path, sizeof(path), "%s/%s", dir, de->d_name);
        unlink(path);
    }

    closedir(d);
}

static int mkdir_parents(const char *dir) {
    char path[PATH_MAX];
    snprintf(path, sizeof(path), "%s", dir);

    for (char *p = path + 1; *p; p++) {
        if (*p != '/') continue;
        *p = '\0';
        if (mkdir(path, 0755) != 0 && errno != EEXIST) return 0;
        *p = '/';
    }

    return mkdir(path, 0755) == 0 || errno == EEXIST;
}

static int read_stamp(const char *dest, char *buf, const size_t size) {
    char path[PATH_MAX];
    snprintf(path, sizeof(path), "%s/.source", dest);

    FILE *fp = fopen(path, "r");
    if (!fp) return 0;

    const size_t got = fread(buf, 1, size - 1, fp);
    buf[got] = '\0';
    fclose(fp);

    return 1;
}

static int write_entry(struct archive *a, const char *path) {
    const int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return 0;

    char buf[65536];
    la_ssize_t got;
    int ok = 1;

    while ((got = archive_read_data(a, buf, sizeof(buf))) > 0) {
        const char *p = buf;
        while (got > 0) {
            const ssize_t put = write(fd, p, (size_t) got);
            if (put <= 0) {
                ok = 0;
                break;
            }
            p += put;
            got -= put;
        }
        if (!ok) break;
    }

    if (got < 0) ok = 0;
    if (close(fd) != 0) ok = 0;
    if (!ok) unlink(path);

    return ok;
}

static int cmd_extract(const char *archive_path, const char *entry_name, const char *dest) {
    if (!safe_entry(entry_name)) return 1;

    const char *base = strrchr(entry_name, '/');
    const size_t dir_len = base ? (size_t) (base - entry_name) : 0;
    base = base ? base + 1 : entry_name;

    char stem[NAME_MAX + 1];
    snprintf(stem, sizeof(stem), "%s", base);
    char *dot = strrchr(stem, '.');
    if (dot && dot != stem) *dot = '\0';
    const size_t stem_len = strlen(stem);

    struct stat st;
    if (stat(archive_path, &st) != 0) return 1;

    char stamp[PATH_MAX * 2 + 64];
    snprintf(
        stamp, sizeof(stamp), "%s\n%s\n%lld %lld\n", archive_path, entry_name, (long long) st.st_size,
        (long long) st.st_mtime
    );

    char target[PATH_MAX];
    if (snprintf(target, sizeof(target), "%s/%s", dest, base) >= (int) sizeof(target)) return 1;

    char current[sizeof(stamp)];
    if (read_stamp(dest, current, sizeof(current)) && strcmp(current, stamp) == 0 && access(target, R_OK) == 0) {
        printf("%s\n", target);
        return 0;
    }

    if (!mkdir_parents(dest)) return 1;
    clear_dir(dest);

    struct archive *a = open_archive(archive_path);
    if (!a) return 1;

    struct archive_entry *entry;
    int found = 0;
    int failed = 0;

    while (!failed && next_entry(a, &entry)) {
        if (archive_entry_filetype(entry) != AE_IFREG) continue;

        const char *name = archive_entry_pathname(entry);
        if (!safe_entry(name)) continue;

        const char *name_base = strrchr(name, '/');
        const size_t name_dir_len = name_base ? (size_t) (name_base - name) : 0;
        name_base = name_base ? name_base + 1 : name;

        if (name_dir_len != dir_len || strncmp(name, entry_name, dir_len) != 0) continue;
        if (strncasecmp(name_base, stem, stem_len) != 0 || !strchr(". ([_-", name_base[stem_len])) continue;

        char out[PATH_MAX];
        if (snprintf(out, sizeof(out), "%s/%s", dest, name_base) >= (int) sizeof(out)) continue;

        if (!write_entry(a, out)) {
            fprintf(stderr, "muarchive: failed extracting %s\n", name);
            failed = 1;
            break;
        }

        if (strcmp(name, entry_name) == 0) found = 1;
    }

    archive_read_free(a);

    if (failed || !found) {
        if (!found && !failed) fprintf(stderr, "muarchive: %s is not in %s\n", entry_name, archive_path);
        clear_dir(dest);
        return 1;
    }

    char stamp_path[PATH_MAX];
    snprintf(stamp_path, sizeof(stamp_path), "%s/.source", dest);
    FILE *fp = fopen(stamp_path, "w");
    if (fp) {
        fputs(stamp, fp);
        fclose(fp);
    }

    printf("%s\n", target);
    return 0;
}

static int split_path(const char *path, char *archive_path, char *entry_name) {
    char work[PATH_MAX];
    if (snprintf(work, sizeof(work), "%s", path) >= (int) sizeof(work)) return 0;

    for (char *p = work + 1; *p; p++) {
        if (*p != '/') continue;

        *p = '\0';
        struct stat st;
        const int is_archive = has_archive_ext(work) && stat(work, &st) == 0 && S_ISREG(st.st_mode);
        *p = '/';

        if (is_archive) {
            *p = '\0';
            snprintf(archive_path, PATH_MAX, "%s", work);
            snprintf(entry_name, PATH_MAX, "%s", p + 1);
            return entry_name[0] != '\0';
        }
    }

    return 0;
}

static int cmd_resolve(const char *path, const char *dest) {
    char archive_path[PATH_MAX];
    char entry_name[PATH_MAX];

    if (!split_path(path, archive_path, entry_name)) return 2;

    return cmd_extract(archive_path, entry_name, dest);
}

static void usage(void) {
    fprintf(
        stderr, "Usage: muarchive list ARCHIVE OUT\n"
                "       muarchive extract ARCHIVE ENTRY DEST\n"
                "       muarchive resolve PATH DEST\n"
    );
}

int main(const int argc, char *argv[]) {
    if (argc == 4 && strcmp(argv[1], "list") == 0) return cmd_list(argv[2], argv[3]);
    if (argc == 5 && strcmp(argv[1], "extract") == 0) return cmd_extract(argv[2], argv[3], argv[4]);
    if (argc == 4 && strcmp(argv[1], "resolve") == 0) return cmd_resolve(argv[2], argv[3]);

    usage();
    return 1;
}
