#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <common/runtime/init.h>
#include <common/runtime/log.h>
#include "../cheevo/cheevo.h"
#include "../core/core.h"
#include "memory_cheats.h"

enum memory_cheat_type {
    memory_cheat_set = 1,
    memory_cheat_increase,
    memory_cheat_decrease,
    memory_cheat_if_equal,
    memory_cheat_if_different,
    memory_cheat_if_above,
    memory_cheat_if_below
};

struct memory_cheat {
    unsigned type;
    unsigned size;
    unsigned big_endian;
    unsigned mask;
    unsigned address;
    unsigned value;
    unsigned repeat;
    unsigned repeat_address;
    unsigned repeat_value;
};

static struct memory_cheat *cheats;
static size_t cheat_count;
static size_t cheat_capacity;

void memory_cheats_clear(void) {
    free(cheats);
    cheats = NULL;
    cheat_count = 0;
    cheat_capacity = 0;
}

int memory_cheats_add(const char *text) {
    struct memory_cheat cheat;
    if (sscanf(
            text, "@%u,%u,%u,%u,%u,%u,%u,%u,%u", &cheat.type, &cheat.size, &cheat.big_endian, &cheat.mask,
            &cheat.address, &cheat.value, &cheat.repeat, &cheat.repeat_address, &cheat.repeat_value
        ) != 9
        || cheat.type < memory_cheat_set || cheat.type > memory_cheat_if_below || cheat.size > 5)
        return 0;

    if (cheat_count == cheat_capacity) {
        const size_t capacity = cheat_capacity ? cheat_capacity * 2 : 16;
        struct memory_cheat *resized = realloc(cheats, capacity * sizeof(*resized));
        if (!resized) return 0;
        cheats = resized;
        cheat_capacity = capacity;
    }

    cheats[cheat_count++] = cheat;
    return 1;
}

static size_t memory_size(void) {
    unsigned count = 0;
    const struct retro_memory_descriptor *map = cheevo_memory_map(&count);
    size_t size = 0;
    for (unsigned index = 0; index < count; index++)
        if (map[index].flags & RETRO_MEMDESC_SYSTEM_RAM && map[index].ptr) size += map[index].len;
    return size > 0 ? size : current_core.retro_get_memory_size(RETRO_MEMORY_SYSTEM_RAM);
}

static uint8_t *memory_at(size_t address, const size_t length) {
    unsigned count = 0;
    const struct retro_memory_descriptor *map = cheevo_memory_map(&count);
    int mapped = 0;

    for (unsigned index = 0; index < count; index++) {
        if (!(map[index].flags & RETRO_MEMDESC_SYSTEM_RAM) || !map[index].ptr || map[index].len == 0) continue;
        mapped = 1;
        if (address < map[index].len)
            return length <= map[index].len - address ? (uint8_t *) map[index].ptr + map[index].offset + address : NULL;
        address -= map[index].len;
    }
    if (mapped) return NULL;

    uint8_t *data = current_core.retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
    const size_t size = current_core.retro_get_memory_size(RETRO_MEMORY_SYSTEM_RAM);
    return data && address < size && length <= size - address ? data + address : NULL;
}

static unsigned read_value(const uint8_t *data, const unsigned length, const unsigned big_endian) {
    unsigned value = 0;
    for (unsigned index = 0; index < length; index++)
        value |= (unsigned) data[index] << 8 * (big_endian ? length - 1 - index : index);
    return value;
}

static void write_value(
    uint8_t *data, const unsigned length, const unsigned big_endian, const unsigned mask, const unsigned value
) {
    if (length == 1) {
        *data = (uint8_t) ((*data & ~mask) | (value & mask));
        return;
    }
    for (unsigned index = 0; index < length; index++)
        data[index] = (uint8_t) (value >> 8 * (big_endian ? length - 1 - index : index));
}

static void write_cheat(const struct memory_cheat *cheat, unsigned value, const size_t total) {
    static const unsigned limits[] = {0x01, 0x03, 0x0F, 0xFF, 0xFFFF, 0xFFFFFFFF};
    const unsigned length = cheat->size == 5 ? 4 : cheat->size == 4 ? 2 : 1;
    const unsigned limit = limits[cheat->size];
    unsigned mask = cheat->size < 3 ? cheat->mask & 0xFF : 0xFF;
    size_t address = cheat->address;

    for (unsigned repeat = 0; repeat < cheat->repeat; repeat++) {
        uint8_t *data = memory_at(address, length);
        if (!data) return;
        write_value(data, length, cheat->big_endian, mask, value);

        value = (value + cheat->repeat_value) % limit;
        if (cheat->size < 3) {
            for (unsigned step = 0; step < cheat->repeat_address; step++) {
                mask = mask << limit & 0xFF;
                if (mask == 0) {
                    mask = limit;
                    address++;
                }
            }
        } else {
            address += (size_t) cheat->repeat_address * length;
        }
        address %= total;
    }
}

void memory_cheats_apply(void) {
    if (cheat_count == 0) return;

    const size_t total = memory_size();
    if (total == 0) return;

    int run = 1;
    for (size_t index = 0; index < cheat_count; index++) {
        const struct memory_cheat *cheat = &cheats[index];
        if (!run) {
            run = 1;
            continue;
        }

        const unsigned length = cheat->size == 5 ? 4 : cheat->size == 4 ? 2 : 1;
        const uint8_t *data = memory_at(cheat->address, length);
        if (!data) {
            run = cheat->type < memory_cheat_if_equal;
            continue;
        }

        const unsigned current = read_value(data, length, cheat->big_endian);
        switch (cheat->type) {
            case memory_cheat_set:
                write_cheat(cheat, cheat->value, total);
                break;
            case memory_cheat_increase:
                write_cheat(cheat, current + cheat->value, total);
                break;
            case memory_cheat_decrease:
                write_cheat(cheat, current - cheat->value, total);
                break;
            case memory_cheat_if_equal:
                run = current == cheat->value;
                break;
            case memory_cheat_if_different:
                run = current != cheat->value;
                break;
            case memory_cheat_if_above:
                run = current > cheat->value;
                break;
            case memory_cheat_if_below:
                run = current < cheat->value;
                break;
            default:
                break;
        }
    }
}
