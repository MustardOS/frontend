#pragma once

#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static inline int fbdev_needs_copy(const char *path, const char *id) {
    if (strncmp(id, "rockchip", 8) == 0) return 1;

    const char *name = strrchr(path, '/');
    char link[PATH_MAX];
    char target[PATH_MAX];

    snprintf(link, sizeof(link), "/sys/class/graphics/%s/device/driver", name ? name + 1 : path);
    const ssize_t len = readlink(link, target, sizeof(target) - 1);
    if (len <= 0) return 0;
    target[len] = '\0';

    const char *driver = strrchr(target, '/');
    return strncmp(driver ? driver + 1 : target, "rockchip", 8) == 0;
}
