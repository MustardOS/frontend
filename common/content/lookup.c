#include <stdint.h>
#include <string.h>
#include <common/content/lookup.h>
#include <common/generated/lookup_data.h>

_Static_assert(sizeof(lookup_ranges) / sizeof(lookup_ranges[0]) == LOOKUP_TABLE_COUNT, "lookup table count");

static const char *entry_name(const size_t entry) {
    return lookup_strings + lookup_entries[entry][0];
}

static const char *entry_value(const size_t entry) {
    return lookup_strings + lookup_entries[entry][1];
}

static int letter_index(const unsigned char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'z') {
        return 10 + (c - 'a');
    }
    return -1;
}

const char *lookup(const char *name) {
    if (!name || !name[0]) {
        return NULL;
    }

    const int idx = letter_index((unsigned char) name[0]);
    if (idx < 0) {
        return NULL;
    }

    const size_t first = lookup_ranges[idx][0];
    size_t lo = 0, hi = lookup_ranges[idx][1];
    while (lo < hi) {
        const size_t mid = lo + (hi - lo) / 2;
        const size_t entry = first + lookup_sorted[first + mid];
        const int cmp = strcmp(entry_name(entry), name);

        if (cmp == 0) {
            return entry_value(entry);
        }

        if (cmp < 0) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }

    return NULL;
}

void lookup_multi_at(
    const size_t index, const char *term, void (*emit)(const char *name, const char *value, void *udata), void *udata
) {
    if (index >= LOOKUP_TABLE_COUNT || !term) {
        return;
    }

    const size_t first = lookup_ranges[index][0];
    const size_t end = first + lookup_ranges[index][1];
    for (size_t entry = first; entry < end; entry++) {
        if (strcasestr(entry_name(entry), term)) {
            emit(entry_name(entry), entry_value(entry), udata);
        }
    }
}

void r_lookup_multi_at(
    const size_t index, const char *term, void (*emit)(const char *name, const char *value, void *udata), void *udata
) {
    if (index >= LOOKUP_TABLE_COUNT || !term) {
        return;
    }

    const size_t first = lookup_ranges[index][0];
    const size_t end = first + lookup_ranges[index][1];
    for (size_t entry = first; entry < end; entry++) {
        if (strcasestr(entry_value(entry), term)) {
            emit(entry_name(entry), entry_value(entry), udata);
        }
    }
}

void lookup_dump_at(const size_t index, void (*emit)(const char *name, const char *value, void *udata), void *udata) {
    if (index >= LOOKUP_TABLE_COUNT) {
        return;
    }

    const size_t first = lookup_ranges[index][0];
    const size_t end = first + lookup_ranges[index][1];
    for (size_t entry = first; entry < end; entry++) {
        emit(entry_name(entry), entry_value(entry), udata);
    }
}
