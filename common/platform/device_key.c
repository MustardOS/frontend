#include <stdio.h>
#include <string.h>
#include <common/base/options.h>
#include "device_key.h"

int read_device_key(const char *key, char *out, const size_t size) {
    if (!size) return 0;
    out[0] = '\0';

    char path[256];
    snprintf(path, sizeof path, CONF_DEVICE_PATH "%s", key);

    FILE *file = fopen(path, "r");
    if (!file) return 0;

    const int got = fgets(out, (int) size, file) != NULL;
    fclose(file);
    if (!got) return 0;

    out[strcspn(out, "\r\n")] = '\0';
    return out[0] != '\0';
}
