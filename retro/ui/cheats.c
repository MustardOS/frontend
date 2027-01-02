#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <common/storage/fileio.h>
#include <common/config/ini.h>
#include <common/runtime/init.h>
#include <common/runtime/log.h>
#include <common/base/options.h>
#include <common/base/strutil.h>
#include "../core/core.h"
#include "../core/paths.h"
#include "../state/memory_cheats.h"
#include "cheatbook.h"
#include "cheats.h"

#define BOOK_SECTION "book"

static int cheats_suppressed;

struct cheat_entry cheats_list[CHEAT_MAX];
int cheats_count = 0;

static char cheats_path[MAX_BUFFER_SIZE] = "";

static int write_cheats(void);

static int cheat_index_from_group_id(const char *group_id) {
    int index = -1;
    if (sscanf(group_id, "cheat_%d", &index) != 1) return -1;
    return index;
}

static unsigned apply_code(const unsigned index, const char *code) {
    if (*code == MEMORY_CHEAT_MARK) {
        if (!memory_cheats_add(code)) LOG_WARN(mux_module, "This memory cheat cannot be used: %s", code);
        return 0;
    }

    current_core.retro_cheat_set(index, true, code);
    return 1;
}

static void apply_enabled_cheats(void) {
    memory_cheats_clear();
    if (current_core.retro_cheat_reset) current_core.retro_cheat_reset();
    if (!current_core.retro_cheat_set || cheats_suppressed) return;

    unsigned applied = 0;
    for (int i = 0; i < cheats_count; i++) {
        if (!cheats_list[i].enabled) continue;
        applied += apply_code(applied, cheats_list[i].code);
    }

    for (int i = 0; i < cheat_book_code_count(); i++)
        if (cheat_book_code_at(i)->enabled) applied += apply_code(applied, cheat_book_code_at(i)->text);
}

static int has_section(const mini_t *ini, const char *name) {
    for (const mini_group_t *group = ini->head; group; group = group->next)
        if (group->id && strcmp(group->id, name) == 0) return 1;
    return 0;
}

static void book_key(const int index, char key[16]) {
    snprintf(key, 16, "%08X", cheat_book_code_at(index)->id);
}

void cheats_set_suppressed(const int suppressed) {
    cheats_suppressed = suppressed != 0;
    apply_enabled_cheats();
}

static void trim_value(char *s) {
    char *start = s;
    while (*start == ' ' || *start == '\t')
        start++;

    size_t len = strlen(start);
    while (len > 0
           && (start[len - 1] == ' ' || start[len - 1] == '\t' || start[len - 1] == '\r' || start[len - 1] == '\n')) {
        start[--len] = '\0';
    }

    if (len >= 2 && start[0] == '"' && start[len - 1] == '"') {
        start[len - 1] = '\0';
        start++;
    }

    if (start != s) memmove(s, start, strlen(start) + 1);
}

static void html_unescape(char *s) {
    char *out = s;

    for (const char *p = s; *p;) {
        if (*p != '&') {
            *out++ = *p++;
            continue;
        }

        if (strncmp(p, "&quot;", 6) == 0) {
            *out++ = '"';
            p += 6;
        } else if (strncmp(p, "&apos;", 6) == 0) {
            *out++ = '\'';
            p += 6;
        } else if (strncmp(p, "&amp;", 5) == 0) {
            *out++ = '&';
            p += 5;
        } else if (strncmp(p, "&lt;", 4) == 0) {
            *out++ = '<';
            p += 4;
        } else if (strncmp(p, "&gt;", 4) == 0) {
            *out++ = '>';
            p += 4;
        } else if (p[1] == '#') {
            const char *num = p + 2;
            const int base = (*num == 'x' || *num == 'X') ? (num++, 16) : 10;

            char *end = NULL;
            const long code = strtol(num, &end, base);

            if (end && *end == ';' && code > 0 && code < 128) {
                *out++ = (char) code;
                p = end + 1;
            } else {
                *out++ = *p++;
            }
        } else {
            *out++ = *p++;
        }
    }

    *out = '\0';
}

static int cheat_code_exists(const char *code) {
    for (int i = 0; i < cheats_count; i++) {
        if (strcmp(cheats_list[i].code, code) == 0) return 1;
    }

    return 0;
}

static int cheat_code_exists_elsewhere(const char *code, const int excluded_index) {
    for (int i = 0; i < cheats_count; i++) {
        if (i != excluded_index && strcmp(cheats_list[i].code, code) == 0) return 1;
    }

    return 0;
}

static const struct {
    const char *name;
    unsigned fallback;
} memory_fields[] = {
    {"handler", 0},
    {"cheat_type", 0},
    {"memory_search_size", 3},
    {"big_endian", 0},
    {"address_bit_position", 255},
    {"address", 0},
    {"value", 0},
    {"repeat_count", 1},
    {"repeat_add_to_address", 0},
    {"repeat_add_to_value", 0},
};

static int write_memory_code(char *code, const size_t code_size, const unsigned values[A_SIZE(memory_fields)]) {
    if (values[1] == 0) return 0;

    return str_format_checked(
        code, code_size, "%c%u,%u,%u,%u,%u,%u,%u,%u,%u", MEMORY_CHEAT_MARK, values[1], values[2], values[3], values[4],
        values[5], values[6], values[7], values[8], values[9]
    );
}

static int load_ra_cht(const char *save_prefix, const char *content_stem) {
    char cht_path[MAX_BUFFER_SIZE];
    char directory[MAX_BUFFER_SIZE];
    const char *parts[] = {RETRO_CHT_PATH, save_prefix};
    if (!path_join_checked(directory, sizeof(directory), parts, A_SIZE(parts))
        || !str_format_checked(cht_path, sizeof(cht_path), "%s/%s.cht", directory, content_stem))
        return 0;

    FILE *f = fopen(cht_path, "r");
    if (!f) return 0;

    static char cht_desc[CHEAT_MAX][CHEAT_DESC_MAX];
    static char cht_code[CHEAT_MAX][CHEAT_CODE_MAX];
    static int cht_enable[CHEAT_MAX];
    static int cht_have[CHEAT_MAX] = {0};
    static unsigned cht_memory[CHEAT_MAX][A_SIZE(memory_fields)];

    memset(cht_enable, 0, sizeof(cht_enable));
    memset(cht_have, 0, sizeof(cht_have));
    for (int i = 0; i < CHEAT_MAX; i++) {
        cht_desc[i][0] = '\0';
        cht_code[i][0] = '\0';
        for (size_t f = 0; f < A_SIZE(memory_fields); f++)
            cht_memory[i][f] = memory_fields[f].fallback;
    }

    char line[CHEAT_CODE_MAX + 128];
    while (fgets(line, sizeof(line), f)) {
        char *eq = strchr(line, '=');
        if (!eq) continue;

        *eq = '\0';
        char *key = line;
        char *value = eq + 1;

        trim_value(key);
        trim_value(value);
        html_unescape(value);

        int index = -1;
        char field[32];
        if (sscanf(key, "cheat%d_%31s", &index, field) != 2) continue;
        if (index < 0 || index >= CHEAT_MAX) continue;

        if (strcmp(field, "desc") == 0) {
            str_copy_checked(cht_desc[index], sizeof(cht_desc[index]), value);
        } else if (strcmp(field, "code") == 0) {
            cht_have[index] = str_copy_checked(cht_code[index], sizeof(cht_code[index]), value);
        } else if (strcmp(field, "enable") == 0) {
            cht_enable[index] = strcasecmp(value, "true") == 0 || strcmp(value, "1") == 0;
        } else {
            for (size_t f = 0; f < A_SIZE(memory_fields); f++)
                if (strcmp(field, memory_fields[f].name) == 0)
                    cht_memory[index][f] = strcasecmp(value, "true") == 0 ? 1 : (unsigned) strtoul(value, NULL, 0);
        }
    }

    fclose(f);

    int parsed = 0;
    for (int i = 0; i < CHEAT_MAX; i++) {
        if (cht_memory[i][0] == 1) cht_have[i] = write_memory_code(cht_code[i], sizeof(cht_code[i]), cht_memory[i]);
        if (!cht_have[i] || !cht_code[i][0]) continue;
        parsed++;

        if (cheats_count >= CHEAT_MAX || cheat_code_exists(cht_code[i])) continue;

        struct cheat_entry *entry = &cheats_list[cheats_count];
        if (!str_copy_checked(entry->desc, sizeof(entry->desc), cht_desc[i][0] ? cht_desc[i] : cht_code[i])
            || !str_copy_checked(entry->code, sizeof(entry->code), cht_code[i]))
            continue;
        entry->enabled = cht_enable[i];

        cheats_count++;
    }

    if (parsed > 0) LOG_INFO(mux_module, "Merged %d cheat(s) from '%s'", parsed, cht_path);
    return parsed;
}

void cheats_init(const char *core_path_arg, const char *content_path, const char *rom_path) {
    cheats_path[0] = '\0';
    cheats_count = 0;

    const char *content_base = strrchr(content_path, '/');
    content_base = content_base ? content_base + 1 : content_path;

    char content_stem[MAX_BUFFER_SIZE];
    if (!str_copy_checked(content_stem, sizeof(content_stem), content_base)) return;
    char *dot = strrchr(content_stem, '.');
    if (dot) *dot = '\0';

    char save_prefix[MAX_BUFFER_SIZE];
    if (!core_content_save_prefix(core_path_arg, content_path, save_prefix, sizeof(save_prefix))) return;

    char directory[MAX_BUFFER_SIZE];
    const char *parts[] = {RETRO_CHT_PATH, save_prefix};
    if (!path_join_checked(directory, sizeof(directory), parts, A_SIZE(parts))
        || !str_format_checked(cheats_path, sizeof(cheats_path), "%s/%s.ini", directory, content_stem)) {
        LOG_ERROR(mux_module, "Cheat path is too long");
        return;
    }

    cheat_book_init(rom_path, content_stem);

    mini_t *ini = mini_try_load(cheats_path);
    if (ini) {
        char key[16];
        if (has_section(ini, BOOK_SECTION)) cheat_book_load();
        for (int i = 0; i < cheat_book_code_count(); i++) {
            book_key(i, key);
            if (mini_get_bool(ini, BOOK_SECTION, key, 0)) cheat_book_set(i, 1);
        }

        const int managed = (int) mini_get_bool(ini, "meta", "managed", 0);

        for (const mini_group_t *group = ini->head; group && cheats_count < CHEAT_MAX; group = group->next) {
            if (!group->id) continue;

            const int index = cheat_index_from_group_id(group->id);
            if (index < 0) continue;

            struct cheat_entry *entry = &cheats_list[cheats_count];
            if (!str_copy_checked(entry->desc, sizeof(entry->desc), get_ini_string(ini, group->id, "desc", ""))
                || !str_copy_checked(entry->code, sizeof(entry->code), get_ini_string(ini, group->id, "code", "")))
                continue;
            entry->enabled = managed ? (int) mini_get_bool(ini, group->id, "enabled", 0) : 0;

            cheats_count++;
        }

        mini_free(ini);
    }

    const int converted = load_ra_cht(save_prefix, content_stem);

    if (converted > 0 && write_cheats()) {
        char cht_path[MAX_BUFFER_SIZE];
        if (str_format_checked(cht_path, sizeof(cht_path), "%s/%s.cht", directory, content_stem)
            && remove(cht_path) == 0)
            LOG_INFO(mux_module, "Converted and removed '%s'", cht_path);
    }

    if (cheats_count == 0 && cheat_book_code_count() == 0) return;

    LOG_INFO(mux_module, "Loaded %d cheat(s) from '%s'", cheats_count, cheats_path);
    apply_enabled_cheats();
}

static int write_cheats(void) {
    if (!cheats_path[0]) return 0;

    // Rebuild the managed file so deleting an entry cannot leave stale groups behind.
    mini_t *ini = mini_create(cheats_path);
    if (!ini) return 0;

    mini_set_bool(ini, "meta", "managed", 1);

    for (int i = 0; i < cheats_count; i++) {
        char group_id[32];
        snprintf(group_id, sizeof(group_id), "cheat_%d", i);

        mini_set_string(ini, group_id, "desc", cheats_list[i].desc);
        mini_set_string(ini, group_id, "code", cheats_list[i].code);
        mini_set_bool(ini, group_id, "enabled", cheats_list[i].enabled);
    }

    char key[16];
    for (int i = 0; i < cheat_book_code_count(); i++) {
        if (!cheat_book_code_at(i)->enabled) continue;
        book_key(i, key);
        mini_set_bool(ini, BOOK_SECTION, key, 1);
    }

    create_directories(cheats_path, 1);
    const int ok = mini_save(ini, 0) == MINI_OK;
    mini_free(ini);

    return ok;
}

int cheats_supported(void) {
    return current_core.retro_cheat_set != NULL;
}

void cheats_open_book(void) {
    if (cheats_supported()) cheat_book_load();
}

int cheats_toggle(const int index) {
    if (index < 0 || index >= cheats_count) return 0;

    cheats_list[index].enabled = !cheats_list[index].enabled;

    if (!write_cheats()) {
        cheats_list[index].enabled = !cheats_list[index].enabled;
        LOG_ERROR(mux_module, "Failed to save cheat toggle to '%s'", cheats_path);
        return 0;
    }

    apply_enabled_cheats();
    return 1;
}

int cheats_book_toggle(const int index) {
    const struct cheat_book_code *code = cheat_book_code_at(index);
    if (!code) return 0;

    const int enabled = code->enabled;
    cheat_book_set(index, !enabled);

    if (!write_cheats()) {
        cheat_book_set(index, enabled);
        LOG_ERROR(mux_module, "Failed to save cheat toggle to '%s'", cheats_path);
        return 0;
    }

    apply_enabled_cheats();
    return 1;
}

int cheats_create(const char *description, const char *code) {
    if (!description || !description[0] || !code || !code[0] || cheats_count >= CHEAT_MAX || cheat_code_exists(code))
        return 0;

    struct cheat_entry *entry = &cheats_list[cheats_count];
    if (!str_copy_checked(entry->desc, sizeof(entry->desc), description)
        || !str_copy_checked(entry->code, sizeof(entry->code), code))
        return 0;
    entry->enabled = 0;
    cheats_count++;

    if (!write_cheats()) {
        cheats_count--;
        memset(entry, 0, sizeof(*entry));
        LOG_ERROR(mux_module, "Failed to create cheat in '%s'", cheats_path);
        return 0;
    }

    return 1;
}

int cheats_update(const int index, const char *description, const char *code) {
    if (index < 0 || index >= cheats_count || !description || !description[0] || !code || !code[0]
        || cheat_code_exists_elsewhere(code, index))
        return 0;

    const struct cheat_entry previous = cheats_list[index];
    if (!str_copy_checked(cheats_list[index].desc, sizeof(cheats_list[index].desc), description)
        || !str_copy_checked(cheats_list[index].code, sizeof(cheats_list[index].code), code)) {
        cheats_list[index] = previous;
        return 0;
    }

    if (!write_cheats()) {
        cheats_list[index] = previous;
        LOG_ERROR(mux_module, "Failed to update cheat in '%s'", cheats_path);
        return 0;
    }

    apply_enabled_cheats();
    return 1;
}

int cheats_delete(const int index) {
    if (index < 0 || index >= cheats_count) return 0;

    const struct cheat_entry removed = cheats_list[index];
    if (index + 1 < cheats_count) {
        memmove(
            &cheats_list[index], &cheats_list[index + 1], (size_t) (cheats_count - index - 1) * sizeof(cheats_list[0])
        );
    }
    cheats_count--;
    memset(&cheats_list[cheats_count], 0, sizeof(cheats_list[0]));

    if (!write_cheats()) {
        if (index < cheats_count) {
            memmove(
                &cheats_list[index + 1], &cheats_list[index], (size_t) (cheats_count - index) * sizeof(cheats_list[0])
            );
        }
        cheats_list[index] = removed;
        cheats_count++;
        LOG_ERROR(mux_module, "Failed to delete cheat from '%s'", cheats_path);
        return 0;
    }

    apply_enabled_cheats();
    return 1;
}
