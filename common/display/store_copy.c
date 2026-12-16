#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "store_copy.h"

#if defined(__mips__)
#include <dirent.h>

static size_t line_size;
static int line_size_read;

static int read_cache_value(const char *dir, const char *name, char *out, const size_t size) {
    char path[320];
    snprintf(path, sizeof(path), "/sys/devices/system/cpu/cpu0/cache/%s/%s", dir, name);

    FILE *file = fopen(path, "r");
    if (!file) return 0;

    const int ok = fgets(out, (int) size, file) != NULL;
    fclose(file);
    return ok;
}

static size_t data_line_size(void) {
    if (line_size_read) return line_size;
    line_size_read = 1;

    DIR *dir = opendir("/sys/devices/system/cpu/cpu0/cache");
    if (!dir) return 0;

    const struct dirent *entry;
    while ((entry = readdir(dir))) {
        if (strncmp(entry->d_name, "index", 5) != 0) continue;

        char level[16], type[32], size[16];
        if (!read_cache_value(entry->d_name, "level", level, sizeof(level))) continue;
        if (!read_cache_value(entry->d_name, "type", type, sizeof(type))) continue;
        if (!read_cache_value(entry->d_name, "coherency_line_size", size, sizeof(size))) continue;
        if (level[0] != '1' || strncmp(type, "Data", 4) != 0) continue;

        const long value = strtol(size, NULL, 10);
        if (value >= 32 && value <= 128 && !(value & (value - 1))) line_size = (size_t) value;
        break;
    }

    closedir(dir);
    return line_size;
}

static void copy_lines(uint32_t *dst, const uint32_t *src, const size_t lines, const size_t words) {
    for (size_t i = 0; i < lines; i++) {
        __asm__ volatile("pref 30, 0(%0)" : : "r"(dst) : "memory");
        for (size_t w = 0; w < words; w += 8) {
            const uint32_t a = src[w + 0], b = src[w + 1], c = src[w + 2], d = src[w + 3];
            const uint32_t e = src[w + 4], f = src[w + 5], g = src[w + 6], h = src[w + 7];
            dst[w + 0] = a;
            dst[w + 1] = b;
            dst[w + 2] = c;
            dst[w + 3] = d;
            dst[w + 4] = e;
            dst[w + 5] = f;
            dst[w + 6] = g;
            dst[w + 7] = h;
        }
        dst += words;
        src += words;
    }
}
#endif

void store_copy(void *dst, const void *src, const size_t size) {
#if defined(__mips__)
    const size_t line = data_line_size();
    if (line && !(((uintptr_t) dst ^ (uintptr_t) src) & 3)) {
        uint8_t *out = dst;
        const uint8_t *in = src;
        const size_t head = (line - ((uintptr_t) out & (line - 1))) & (line - 1);

        if (size >= head + line) {
            memcpy(out, in, head);
            out += head;
            in += head;

            const size_t lines = (size - head) / line;
            copy_lines((uint32_t *) out, (const uint32_t *) in, lines, line / 4);

            const size_t done = lines * line;
            memcpy(out + done, in + done, size - head - done);
            return;
        }
    }
#endif
    memcpy(dst, src, size);
}
