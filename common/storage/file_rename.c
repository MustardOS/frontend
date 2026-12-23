#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/vfs.h>
#include <common/storage/fileio.h>

#define EXFAT_MAGIC 0x2011BAB0

int file_rename_at(const int directory, const char *source, const char *target) {
    struct stat info;
    struct statfs volume;
    char aside[PATH_MAX];

    if (fstatat(directory, target, &info, AT_SYMLINK_NOFOLLOW) != 0 || !S_ISREG(info.st_mode)
        || (directory == AT_FDCWD ? statfs(target, &volume) : fstatfs(directory, &volume)) != 0
        || (unsigned long) volume.f_type != EXFAT_MAGIC
        || snprintf(aside, sizeof(aside), "%s.replace-%ld", target, (long) getpid()) >= (int) sizeof(aside)) {
        return renameat(directory, source, directory, target);
    }

    if (renameat(directory, target, directory, aside) != 0) return renameat(directory, source, directory, target);

    if (renameat(directory, source, directory, target) != 0) {
        const int error = errno;
        renameat(directory, aside, directory, target);
        errno = error;
        return -1;
    }

    unlinkat(directory, aside, 0);
    return 0;
}

int file_rename(const char *source, const char *target) {
    return file_rename_at(AT_FDCWD, source, target);
}
