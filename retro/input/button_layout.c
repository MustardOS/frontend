#include <ctype.h>
#include <string.h>
#include <common/platform/input.h>
#include "../settings/settings.h"
#include "button_layout.h"
#include "core_input_meta.h"

enum { slot_a, slot_b, slot_c, slot_x, slot_y, slot_z, slot_l, slot_r, slot_count };

static const char slot_letter[] = "ABCXYZLR";

static const mux_input_type slot_type[slot_count] = {
    mux_input_a, mux_input_b, mux_input_c, mux_input_x, mux_input_y, mux_input_z, mux_input_l1, mux_input_r1,
};

static const struct {
    const char *word;
    int strength;
} fight_words[] = {
    {"weak", 0},   {"light", 0},   {"jab", 0},   {"short", 0},  {"medium", 1},
    {"middle", 1}, {"forward", 1}, {"heavy", 2}, {"fierce", 2}, {"roundhouse", 2},
};

static const char *target_name(const int target) {
    return core_input_meta_label(0, RETRO_DEVICE_JOYPAD, 0, (unsigned) target);
}

static int letter_slot(const char *name) {
    if (toupper((unsigned char) name[0]) == 'P' && isdigit((unsigned char) name[1]) && name[2] == ' ') name += 3;
    if (strncasecmp(name, "button ", 7) == 0) name += 7;
    if (!name[0] || (name[1] && strcasecmp(name + 1, " button") != 0)) return -1;

    const char *letter = strchr(slot_letter, toupper((unsigned char) name[0]));
    return letter ? (int) (letter - slot_letter) : -1;
}

static int fight_slot(const char *name, const int has_fierce) {
    const int punch = strcasestr(name, "punch") != NULL;
    const int kick = strcasestr(name, "kick") != NULL;
    if (punch == kick) return -1;

    const int row = punch ? slot_x : slot_a;
    for (size_t i = 0; i < sizeof(fight_words) / sizeof(fight_words[0]); i++)
        if (strcasestr(name, fight_words[i].word)) return row + fight_words[i].strength;

    if (strcasestr(name, "strong")) return row + (has_fierce ? 1 : 2);
    return -1;
}

static int find_fight_targets(int *target) {
    int has_fierce = 0;
    for (int i = 0; i < PORT_DIGITAL_COUNT; i++) {
        const char *name = target_name(i);
        if (name && strcasestr(name, "fierce")) has_fierce = 1;
    }

    for (int i = 0; i < PORT_DIGITAL_COUNT; i++) {
        const char *name = target_name(i);
        const int slot = name ? fight_slot(name, has_fierce) : -1;
        if (slot >= 0 && target[slot] < 0) target[slot] = i;
    }

    for (int slot = slot_a; slot <= slot_z; slot++)
        if (target[slot] < 0) return 0;

    return 1;
}

static int find_letter_targets(int *target) {
    for (int i = 0; i < PORT_DIGITAL_COUNT; i++) {
        const char *name = target_name(i);
        const int slot = name ? letter_slot(name) : -1;
        if (slot >= 0 && target[slot] < 0) target[slot] = i;
    }

    return target[slot_a] >= 0 && target[slot_b] >= 0 && target[slot_c] >= 0;
}

static int slot_source(const int slot) {
    for (int source = 0; source < PORT_DIGITAL_COUNT; source++)
        if (mux_input_board_type((mux_input_type) session_settings_source_types[source]) == slot_type[slot])
            return source;

    return -1;
}

static int target_reached(const int *map, const int target) {
    for (int source = 0; source < PORT_SOURCE_COUNT; source++)
        if (map[source] == target) return 1;

    return 0;
}

static int spare_target(const int *map) {
    for (int i = 0; i < PORT_DIGITAL_COUNT; i++) {
        const char *name = target_name(i);
        if (!name || strcasestr(name, "service") || strcasestr(name, "test")) continue;
        if (!target_reached(map, i)) return i;
    }

    return -1;
}

int button_layout_build(const int *usual, int *out) {
    if (!mux_input_board_has(mux_input_c) || !mux_input_board_has(mux_input_z)) return 0;

    int target[slot_count];
    memset(target, -1, sizeof(target));

    if (!find_fight_targets(target)) {
        memset(target, -1, sizeof(target));
        if (!find_letter_targets(target)) return 0;
    }

    int placed[PORT_SOURCE_COUNT] = {0};
    memcpy(out, usual, sizeof(*out) * PORT_SOURCE_COUNT);

    for (int slot = 0; slot < slot_count; slot++) {
        const int source = target[slot] >= 0 ? slot_source(slot) : -1;
        if (source < 0) continue;

        out[source] = target[slot];
        placed[source] = 1;
    }

    for (int source = 0; source < PORT_DIGITAL_COUNT; source++) {
        if (placed[source]) continue;

        int doubled = 0;
        for (int other = 0; other < PORT_DIGITAL_COUNT && !doubled; other++)
            doubled = placed[other] && out[other] == out[source];
        if (!doubled) continue;

        const int spare = spare_target(out);
        if (spare >= 0) out[source] = spare;
    }

    return 1;
}
