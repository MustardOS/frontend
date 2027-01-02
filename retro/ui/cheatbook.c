#include <ctype.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <common/base/options.h>
#include <common/base/strutil.h>
#include <common/runtime/init.h>
#include <common/runtime/log.h>
#include <miniz/miniz.h>
#include "../core/paths.h"
#include "cheatbook.h"

#define BOOK_MAGIC       "MUXCHEAT"
#define BOOK_VERSION     1U
#define BOOK_ENTRY_LIMIT (64U * 1024U * 1024U)
#define BOOK_LIST_MARK   0x1F

#define CARD_HEADER_SIZE   512
#define CARD_LOGO_CHECKSUM 0x15C

#define TAG_MAX  32
#define TAG_SIZE 96

enum { region_other = 0, region_world, region_same };

struct book_file {
    const char *label;
    const char *records;
    const char *end;
    int region;
    int unmatched;
    int matched;
};

static char book_rom[PATH_MAX];
static char book_stem[MAX_BUFFER_SIZE];
static char book_name[MAX_BUFFER_SIZE];
static char book_system[MAX_BUFFER_SIZE];
static int book_ready;

static char *entry_text;
static size_t entry_size;
static struct cheat_book_group *groups;
static struct cheat_book_code *codes;
static int group_count;
static int code_count;

static char rom_tags[TAG_MAX][TAG_SIZE];
static int rom_tag_count;

static uint32_t word_at(const uint8_t *data) {
    return (uint32_t) data[0] | (uint32_t) data[1] << 8 | (uint32_t) data[2] << 16 | (uint32_t) data[3] << 24;
}

static void book_free(void) {
    free(entry_text);
    free(groups);
    free(codes);
    entry_text = NULL;
    groups = NULL;
    codes = NULL;
    entry_size = 0;
    group_count = 0;
    code_count = 0;
}

static char plain_letter(const unsigned char lead, const unsigned char next) {
    static const char letters[] = "aaaaaa*ceeeeiiii*nooooo*ouuuuy**aaaaaa*ceeeeiiii*nooooo*ouuuuy*y";
    const char letter = lead == 0xC3 && next >= 0x80 && next <= 0xBF ? letters[next - 0x80] : '*';
    return letter == '*' ? '\0' : letter;
}

static void close_word(char *key, const size_t word, size_t *length) {
    key[*length] = '\0';
    const char *text = key + word;
    if (strcmp(text, "a") == 0 || strcmp(text, "an") == 0 || strcmp(text, "the") == 0) *length = word;
}

static void title_key(const char *name, char *key, const size_t key_size) {
    size_t title = strcspn(name, "([");
    if (strspn(name, " ") >= title) title = strlen(name);

    size_t length = 0;
    size_t word = 0;
    for (size_t at = 0; at < title && length + 4 < key_size; at++) {
        const unsigned char letter = (unsigned char) name[at];
        if (letter < 0x80 && isalnum(letter)) {
            key[length++] = (char) tolower(letter);
        } else if (letter >= 0x80) {
            const char plain = plain_letter(letter, (unsigned char) name[at + 1]);
            if (plain) key[length++] = plain;
        } else {
            close_word(key, word, &length);
            word = length;
            if (letter == '&') {
                memcpy(key + length, "and", 3);
                length += 3;
                word = length;
            }
        }
    }
    close_word(key, word, &length);
    key[length] = '\0';
}

static void add_rom_tag(const char *start, size_t length) {
    while (length > 0 && *start == ' ') {
        start++;
        length--;
    }
    while (length > 0 && start[length - 1] == ' ')
        length--;
    if (length == 0 || length >= TAG_SIZE || rom_tag_count >= TAG_MAX) return;

    if (length <= 3 && strspn(start, "UEJW") >= length) {
        for (size_t at = 0; at < length && rom_tag_count < TAG_MAX; at++)
            snprintf(
                rom_tags[rom_tag_count++], TAG_SIZE, "%s",
                start[at] == 'U'   ? "USA"
                : start[at] == 'E' ? "Europe"
                : start[at] == 'J' ? "Japan"
                                   : "World"
            );
        return;
    }

    snprintf(rom_tags[rom_tag_count++], TAG_SIZE, "%.*s", (int) length, start);
}

static void read_rom_tags(const char *name) {
    rom_tag_count = 0;

    int depth = 0;
    const char *tag = name;
    const char *part = name;
    for (const char *at = name; *at; at++) {
        if (*at == '(' || *at == '[') {
            if (depth++ == 0) tag = part = at + 1;
        } else if (depth == 1 && *at == ',') {
            add_rom_tag(part, (size_t) (at - part));
            part = at + 1;
        } else if (depth > 0 && (*at == ')' || *at == ']') && --depth == 0) {
            add_rom_tag(part, (size_t) (at - part));
            if (part != tag) add_rom_tag(tag, (size_t) (at - tag));
        }
    }
}

static int rom_has_tag(const char *tag, const size_t length) {
    for (int index = 0; index < rom_tag_count; index++)
        if (strlen(rom_tags[index]) == length && strncasecmp(rom_tags[index], tag, length) == 0) return 1;
    return 0;
}

static int count_tags(const char *list, int *missing) {
    int found = 0;
    while (*list) {
        const size_t length = strcspn(list, "\x1f");
        if (rom_has_tag(list, length))
            found++;
        else if (missing)
            (*missing)++;
        list += length;
        if (*list == BOOK_LIST_MARK) list++;
    }
    return found;
}

static int read_entry(FILE *file, const char *title) {
    uint8_t head[16];
    if (fseek(file, 0, SEEK_SET) != 0 || fread(head, 1, sizeof(head), file) != sizeof(head)
        || memcmp(head, BOOK_MAGIC, sizeof(BOOK_MAGIC) - 1) != 0 || word_at(head + 8) != BOOK_VERSION) {
        LOG_WARN(mux_module, "The cheat book for %s cannot be read", book_system);
        return 0;
    }

    const uint32_t wanted = (uint32_t) mz_crc32(MZ_CRC32_INIT, (const unsigned char *) title, strlen(title));
    uint32_t low = 0;
    uint32_t high = word_at(head + 12);
    while (low < high) {
        const uint32_t middle = low + (high - low) / 2;
        if (fseek(file, 16L + 16L * (long) middle, SEEK_SET) != 0 || fread(head, 1, sizeof(head), file) != sizeof(head))
            return 0;

        const uint32_t key = word_at(head);
        if (key < wanted) {
            low = middle + 1;
            continue;
        }
        if (key > wanted) {
            high = middle;
            continue;
        }

        const uint32_t packed = word_at(head + 8);
        mz_ulong size = word_at(head + 12);
        if (packed == 0 || size == 0 || packed > BOOK_ENTRY_LIMIT || size > BOOK_ENTRY_LIMIT
            || fseek(file, (long) word_at(head + 4), SEEK_SET) != 0)
            return 0;

        uint8_t *body = malloc(packed);
        entry_text = malloc(size);
        const int complete = body && entry_text && fread(body, 1, packed, file) == packed
                             && mz_uncompress((unsigned char *) entry_text, &size, body, packed) == MZ_OK && size > 0
                             && entry_text[size - 1] == '\0' && entry_text[0] == 't'
                             && strcmp(entry_text + 1, title) == 0;
        free(body);
        entry_size = size;
        if (!complete) book_free();
        return complete;
    }

    return 0;
}

static const char *next_record(const char *record) {
    return record + strlen(record) + 1;
}

static struct book_file *list_files(int *file_count) {
    const char *end = entry_text + entry_size;
    int count = 0;
    for (const char *record = entry_text; record < end; record = next_record(record))
        count += *record == 'f';

    struct book_file *files = calloc((size_t) count + 1, sizeof(*files));
    if (!files) return NULL;

    struct book_file *file = NULL;
    for (const char *record = entry_text; record < end; record = next_record(record)) {
        if (*record == 'f') {
            if (file) file->end = record;
            file = file ? file + 1 : files;
            file->label = record + 1;
            file->records = record;
            file->end = end;
        } else if (file && *record == 'r') {
            file->region = count_tags(record + 1, NULL) > 0 ? region_same : strcmp(record + 1, "World") == 0;
        } else if (file && *record == 'x') {
            file->matched = count_tags(record + 1, &file->unmatched);
        }
    }

    *file_count = count;
    return files;
}

static int choose_files(struct book_file *files, const int count) {
    int region = 0;
    for (int index = 0; index < count; index++)
        region |= files[index].region == region_same;

    int unmatched = INT_MAX;
    int matched = 0;
    for (int index = 0; index < count; index++) {
        const struct book_file *file = &files[index];
        if (region && !file->region) continue;
        if (file->unmatched < unmatched || (file->unmatched == unmatched && file->matched > matched)) {
            unmatched = file->unmatched;
            matched = file->matched;
        }
    }

    int chosen = 0;
    for (int index = 0; index < count; index++) {
        const struct book_file file = files[index];
        if (region && !file.region) continue;
        if (file.unmatched == unmatched && file.matched == matched) files[chosen++] = file;
    }
    return chosen;
}

static int open_group(const char *label, const char *heading, const int exclusive) {
    struct cheat_book_group *group = &groups[group_count];
    snprintf(group->name, sizeof(group->name), "%s%s%s", label, *label && *heading ? " - " : "", heading);
    if (group_count > 0 && !exclusive && !group[-1].exclusive && strcmp(group[-1].name, group->name) == 0)
        return group_count - 1;

    group->exclusive = exclusive;
    group->first = code_count;
    return group_count++;
}

static unsigned code_id(const int group, const char *name, const char *text) {
    const char *parts[] = {group >= 0 ? groups[group].name : "", name, text};
    mz_ulong id = MZ_CRC32_INIT;
    for (size_t index = 0; index < A_SIZE(parts); index++)
        id = mz_crc32(id, (const unsigned char *) parts[index], strlen(parts[index]) + 1);
    return (unsigned) id;
}

static int list_codes(const struct book_file *files, const int file_count) {
    size_t group_total = (size_t) file_count;
    size_t code_total = 0;
    for (int index = 0; index < file_count; index++)
        for (const char *record = files[index].records; record < files[index].end; record = next_record(record)) {
            group_total += *record == 'h' || *record == 'e';
            code_total += *record == 'c';
        }
    if (code_total == 0) return 0;

    groups = calloc(group_total, sizeof(*groups));
    codes = calloc(code_total, sizeof(*codes));
    if (!groups || !codes) return 0;

    for (int index = 0; index < file_count; index++) {
        const char *label = file_count > 1 ? files[index].label : "";
        const char *name = "";
        int group = *label ? open_group(label, "", 0) : -1;

        for (const char *record = files[index].records; record < files[index].end; record = next_record(record)) {
            if (*record == 'h' || *record == 'e') {
                group = *label || record[1] ? open_group(label, record + 1, *record == 'e') : -1;
            } else if (*record == 'n') {
                name = record + 1;
            } else if (*record == 'c') {
                codes[code_count++] = (struct cheat_book_code) {
                    .name = name, .text = record + 1, .id = code_id(group, name, record + 1), .group = group
                };
                if (group >= 0) groups[group].count++;
            }
        }
    }

    return code_count;
}

static int load_title(FILE *file, const char *title, const char *name) {
    book_free();
    if (!*title || !read_entry(file, title)) return 0;

    read_rom_tags(name);
    int file_count = 0;
    struct book_file *files = list_files(&file_count);
    const int found = files && list_codes(files, choose_files(files, file_count)) > 0;
    free(files);
    if (!found) book_free();
    return found;
}

static int card_title(char *title, const size_t title_size) {
    FILE *file = fopen(book_rom, "rb");
    if (!file) return 0;

    uint8_t header[CARD_HEADER_SIZE];
    const int complete = fread(header, 1, sizeof(header), file) == sizeof(header);
    fclose(file);
    if (!complete || header[CARD_LOGO_CHECKSUM] != 0x56 || header[CARD_LOGO_CHECKSUM + 1] != 0xCF) return 0;

    const uint32_t checksum = ~(uint32_t) mz_crc32(MZ_CRC32_INIT, header, sizeof(header));
    return str_format_checked(title, title_size, "#%08X%08X", word_at(header + 12), checksum);
}

void cheat_book_init(const char *rom_path, const char *content_stem) {
    book_free();
    book_ready = 0;
    book_name[0] = '\0';
    book_system[0] = '\0';
    snprintf(book_rom, sizeof(book_rom), "%s", rom_path ? rom_path : "");
    snprintf(book_stem, sizeof(book_stem), "%s", content_stem ? content_stem : "");

    FILE *file = fopen(CONTENT_DETAIL, "r");
    if (!file) return;
    if (fgets(book_name, sizeof(book_name), file) && fgets(book_system, sizeof(book_system), file)) {
        book_name[strcspn(book_name, "\r\n")] = '\0';
        book_system[strcspn(book_system, "\r\n")] = '\0';
    }
    fclose(file);
}

int cheat_book_load(void) {
    if (book_ready) return code_count;
    book_ready = 1;
    if (!book_system[0] || strchr(book_system, '/')) return 0;

    const char *folders[] = {RETRO_CHT_PATH, STORAGE_CHEAT};
    for (size_t index = 0; index < A_SIZE(folders) && code_count == 0; index++) {
        char path[PATH_MAX];
        if (!str_format_checked(path, sizeof(path), "%s/%s.book", folders[index], book_system)) continue;
        FILE *file = fopen(path, "rb");
        if (!file) continue;

        char title[MAX_BUFFER_SIZE];
        title_key(book_stem, title, sizeof(title));
        int found = load_title(file, title, book_stem);

        char card[32];
        if (card_title(card, sizeof(card))) {
            const int by_title = code_count;
            if (load_title(file, card, book_stem) && code_count >= by_title) {
                found = 1;
                snprintf(title, sizeof(title), "%s", card);
            } else {
                found = load_title(file, title, book_stem);
            }
        }

        if (!found) {
            title_key(book_name, title, sizeof(title));
            found = load_title(file, title, book_stem);
        }
        fclose(file);
        if (found) LOG_INFO(mux_module, "Found %d cheat(s) for '%s' in '%s'", code_count, title, path);
    }

    return code_count;
}

int cheat_book_loaded(void) {
    return book_ready;
}

int cheat_book_group_count(void) {
    return group_count;
}

const struct cheat_book_group *cheat_book_group_at(const int index) {
    return index >= 0 && index < group_count ? &groups[index] : NULL;
}

int cheat_book_code_count(void) {
    return code_count;
}

const struct cheat_book_code *cheat_book_code_at(const int index) {
    return index >= 0 && index < code_count ? &codes[index] : NULL;
}

void cheat_book_set(const int index, const int enabled) {
    if (index < 0 || index >= code_count) return;

    const int group = codes[index].group;
    if (enabled && group >= 0 && groups[group].exclusive)
        for (int other = groups[group].first; other < groups[group].first + groups[group].count; other++)
            codes[other].enabled = 0;

    codes[index].enabled = enabled != 0;
}

int cheat_book_enabled_count(const int group) {
    int enabled = 0;
    for (int index = 0; index < code_count; index++)
        if (codes[index].enabled && codes[index].group == group) enabled++;
    return enabled;
}
