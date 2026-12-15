#include <stdio.h>
#include <string.h>
#include "device_key.h"
#include "thermal.h"

static int read_millicelsius(const char *path, long long *value) {
    FILE *file = fopen(path, "r");
    if (!file) return 0;

    const int ok = fscanf(file, "%lld", value) == 1;
    fclose(file);

    return ok && *value > 0;
}

int read_device_temperature(long long *millicelsius) {
    char paths[512];
    if (!read_device_key("cpu/path_thermal", paths, sizeof paths)) return 0;

    char *save = NULL;
    for (char *path = strtok_r(paths, " ", &save); path; path = strtok_r(NULL, " ", &save))
        if (read_millicelsius(path, millicelsius)) return 1;

    return 0;
}
