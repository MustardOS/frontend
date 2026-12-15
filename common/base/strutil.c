#include <ctype.h>
#include <dirent.h>
#include <fnmatch.h>
#include <limits.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include "mojibake/mojibake.h"
#include <common/runtime/init.h>
#include <common/base/strutil.h>
#include <common/storage/fileio.h>
#include <common/platform/sysinfo.h>
#include <common/base/util.h>
#include <common/runtime/log.h>
#include <common/display/language.h>
#include <common/config/config.h>
#include <common/config/skip.h>

typedef enum { skip_glob, skip_exact, skip_prefix, skip_contains } skip_match;

typedef struct {
    char *text;
    size_t length;
    skip_match match;
    int dir_only;
} skip_pattern;

static skip_pattern *skip_patterns;
static size_t skip_pattern_count;
static int skip_patterns_loaded;

static skip_pattern prepare_skip_pattern(const char *line) {
    skip_pattern pattern = {.dir_only = line[0] == '/'};
    const char *text = line + pattern.dir_only;
    const size_t len = strlen(text);
    const int leading_star = text[0] == '*';
    const int trailing_star = len && text[len - 1] == '*';
    size_t start = 0;
    size_t length = len;
    if (!strpbrk(text, "?[\\")) {
        if (!strchr(text, '*')) {
            pattern.match = skip_exact;
        } else if (trailing_star && len > (size_t) leading_star
                   && strcspn(text + leading_star, "*") == len - leading_star - 1) {
            start = leading_star;
            length = len - start - 1;
            pattern.match = leading_star ? skip_contains : skip_prefix;
        }
    }
    pattern.text = strndup(text + start, length);
    if (pattern.text) {
        pattern.length = length;
        for (char *p = pattern.text; *p; p++)
            *p = (char) tolower((unsigned char) *p);
    }
    return pattern;
}

void load_skip_patterns(void) {
    if (skip_patterns_loaded) return;
    skip_patterns_loaded = 1;

    const char *skip_ini = resolve_info_path("skip.ini");
    if (!skip_ini) {
        LOG_ERROR(mux_module, "skip.ini not found");
        return;
    }

    FILE *file = fopen(skip_ini, "r");
    if (!file) {
        LOG_ERROR(mux_module, "%s: %s", lang.system.fail_file_open, skip_ini);
        return;
    }

    size_t capacity = 0;
    char line[MAX_BUFFER_SIZE];
    while (fgets(line, sizeof(line), file)) {
        size_t len = strlen(line);
        while (len && (line[len - 1] == '\n' || line[len - 1] == '\r'))
            line[--len] = '\0';
        if (len == 0 || line[0] == '#') continue;

        if (skip_pattern_count == capacity) {
            const size_t newcap = capacity ? capacity * 2 : 8;
            skip_pattern *grown = realloc(skip_patterns, newcap * sizeof(*grown));
            if (!grown) break;
            skip_patterns = grown;
            capacity = newcap;
        }
        skip_pattern pattern = prepare_skip_pattern(line);
        if (!pattern.text) break;
        skip_patterns[skip_pattern_count++] = pattern;
    }

    fclose(file);
    LOG_INFO(mux_module, "Loaded skip patterns: %zu", skip_pattern_count);
}

int should_skip(const char *name, const int is_dir) {
    if (!skip_pattern_count || !name || !*name) return 0;

    char folded[MAX_BUFFER_SIZE];
    size_t len = 0;
    while (len < sizeof(folded) - 1 && name[len]) {
        folded[len] = (char) tolower((unsigned char) name[len]);
        len++;
    }
    folded[len] = '\0';

    for (size_t i = 0; i < skip_pattern_count; i++) {
        const skip_pattern *p = &skip_patterns[i];
        if (p->dir_only && !is_dir) continue;
        switch (p->match) {
            case skip_exact:
                if (p->length == len && !memcmp(p->text, folded, len)) return 1;
                break;
            case skip_prefix:
                if (p->length <= len && !memcmp(p->text, folded, p->length)) return 1;
                break;
            case skip_contains:
                if (strstr(folded, p->text)) return 1;
                break;
            case skip_glob:
                if (fnmatch(p->text, folded, 0) == 0) return 1;
                break;
        }
    }
    return 0;
}

static int ascii_run_compare(const char *a, const size_t a_len, const char *b, const size_t b_len) {
    const size_t min_len = a_len < b_len ? a_len : b_len;

    for (size_t i = 0; i < min_len; i++) {
        const unsigned char c1 = tolower((unsigned char) a[i]);
        const unsigned char c2 = tolower((unsigned char) b[i]);
        if (c1 != c2) return (c1 > c2) - (c1 < c2);
    }

    return (int) a_len - (int) b_len;
}

struct text_key {
    const char *text;
    size_t length;
    mjb_result key;
    struct text_key *next;
};

struct str_sort_cache {
    size_t count;
    struct text_key *buckets[];
};

struct str_sort_cache *str_sort_cache_create(const size_t count) {
    if (!count || count > (SIZE_MAX - sizeof(struct str_sort_cache)) / sizeof(struct text_key *)) return NULL;
    struct str_sort_cache *cache = calloc(1, sizeof(*cache) + count * sizeof(*cache->buckets));
    if (cache) cache->count = count;
    return cache;
}

void str_sort_cache_free(struct str_sort_cache *cache) {
    if (!cache) return;
    for (size_t i = 0; i < cache->count; i++) {
        struct text_key *entry = cache->buckets[i];
        while (entry) {
            struct text_key *next = entry->next;
            mjb_result_free(&entry->key);
            free(entry);
            entry = next;
        }
    }
    free(cache);
}

static int fold_text_run(const char *text, size_t length, char *storage, size_t capacity, mjb_text *folded) {
    const mjb_text input = mjb_text_utf8(text, length);
    mjb_buffer output = mjb_buffer_make(storage, capacity, MJB_ENC_UTF_8);
    if (mjb_map_case_into(&input, MJB_MALFORMED_STOP, MJB_CASE_CASEFOLD, MJB_LOCALE_NOT_SET, &output, NULL)
        != MJB_STATUS_OK)
        return 0;
    *folded = mjb_text_utf8(storage, output.size);
    return 1;
}

static const mjb_result *cached_text_key(struct str_sort_cache *cache, const char *text, const size_t length) {
    const size_t bucket = (((uintptr_t) text >> 3) ^ length) % cache->count;
    for (struct text_key *entry = cache->buckets[bucket]; entry; entry = entry->next)
        if (entry->text == text && entry->length == length) return &entry->key;

    char storage[MAX_BUFFER_SIZE];
    mjb_text folded;
    if (!fold_text_run(text, length, storage, sizeof(storage), &folded)) return NULL;

    struct text_key *entry = calloc(1, sizeof(*entry));
    if (!entry) return NULL;
    if (mjb_collation_key(&folded, MJB_MALFORMED_STOP, MJB_COLLATION_SHIFTED, MJB_COLLATION_TERTIARY, &entry->key, NULL)
        != MJB_STATUS_OK) {
        free(entry);
        return NULL;
    }

    entry->text = text;
    entry->length = length;
    entry->next = cache->buckets[bucket];
    cache->buckets[bucket] = entry;
    return &entry->key;
}

static int simple_collation_run(const char *text, size_t length) {
    if (length >= MAX_BUFFER_SIZE) return 0;
    for (size_t i = 0; i < length; i++) {
        const unsigned char c = text[i];
        if (c < ' ' || c > '~' || c == '$') return 0;
    }
    return 1;
}

static int next_ascii_weight(const char **text, const char *end) {
    while (*text < end) {
        const char c = *(*text)++;
        if (c >= 'A' && c <= 'Z') return c + ('a' - 'A');
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) return c;
    }
    return 0;
}

// Unicode-aware, case-insensitive comparison of a run of non-digit text, so accented Latin,
// Cyrillic, CJK, etc. sort in proper collation order rather than raw byte order.
static int
text_run_compare(const char *a, const size_t a_len, const char *b, const size_t b_len, struct str_sort_cache *cache) {
    if (a_len == b_len && memcmp(a, b, a_len) == 0) return 0;
    if (simple_collation_run(a, a_len) && simple_collation_run(b, b_len)) {
        const char *left = a, *right = b;
        int x, y;
        do {
            x = next_ascii_weight(&left, a + a_len);
            y = next_ascii_weight(&right, b + b_len);
        } while (x && x == y);
        return (x > y) - (x < y);
    }
    if (cache) {
        const mjb_result *left = cached_text_key(cache, a, a_len);
        const mjb_result *right = cached_text_key(cache, b, b_len);
        if (left && right) {
            const size_t common = left->output_size < right->output_size ? left->output_size : right->output_size;
            const int cmp = common ? memcmp(left->output, right->output, common) : 0;
            if (cmp) return cmp < 0 ? -1 : 1;
            return (left->output_size > right->output_size) - (left->output_size < right->output_size);
        }
    }

    char storage_a[MAX_BUFFER_SIZE], storage_b[MAX_BUFFER_SIZE];
    mjb_text folded_a, folded_b;
    if (!fold_text_run(a, a_len, storage_a, sizeof(storage_a), &folded_a)
        || !fold_text_run(b, b_len, storage_b, sizeof(storage_b), &folded_b)) {
        return ascii_run_compare(a, a_len, b, b_len);
    }

    int order = 0;
    if (mjb_collation_compare(
            &folded_a, &folded_b, MJB_MALFORMED_STOP, MJB_COLLATION_SHIFTED, MJB_COLLATION_TERTIARY, &order, NULL, NULL
        )
        != MJB_STATUS_OK) {
        return ascii_run_compare(a, a_len, b, b_len);
    }

    return order;
}

static int roman_token(const char *text, size_t *length, unsigned long long *value) {
    static const struct {
        unsigned int value;
        const char *digits;
    } parts[] = {{1000, "M"}, {900, "CM"}, {500, "D"}, {400, "CD"}, {100, "C"}, {90, "XC"}, {50, "L"},
                 {40, "XL"},  {10, "X"},   {9, "IX"},  {5, "V"},    {4, "IV"},  {1, "I"}};

    size_t used = 0;
    while (text[used] && strchr("IVXLCDM", text[used]))
        used += 1;
    if (!used || isalnum((unsigned char) text[used])) return 0;

    long long number = 0;
    for (size_t i = 0; i < used; ++i) {
        const char *digit = strchr("IVXLCDM", text[i]);
        const unsigned int values[] = {1, 5, 10, 50, 100, 500, 1000};
        const unsigned int current = values[digit - "IVXLCDM"];
        unsigned int next = 0;
        if (i + 1 < used) {
            digit = strchr("IVXLCDM", text[i + 1]);
            next = values[digit - "IVXLCDM"];
        }
        number += current < next ? -(long long) current : current;
    }
    if (!number || number > 3999) return 0;

    char canonical[16] = "";
    size_t written = 0;
    unsigned long long remaining = number;
    for (size_t i = 0; i < sizeof(parts) / sizeof(parts[0]); ++i) {
        while (remaining >= parts[i].value) {
            const size_t part_length = strlen(parts[i].digits);
            if (written + part_length >= sizeof(canonical)) return 0;
            memcpy(canonical + written, parts[i].digits, part_length);
            written += part_length;
            remaining -= parts[i].value;
        }
    }
    canonical[written] = '\0';
    if (written != used || memcmp(canonical, text, used) != 0) return 0;

    *length = used;
    *value = number;
    return 1;
}

static int
number_token(const char *text, const char *start, const char *end, size_t *length, unsigned long long *value) {
    *length = 0;
    *value = 0;
    if (isdigit((unsigned char) *text)) {
        while (isdigit((unsigned char) text[*length])) {
            const unsigned int digit = (unsigned int) (text[*length] - '0');
            *value = *value > (ULLONG_MAX - digit) / 10 ? ULLONG_MAX : *value * 10 + digit;
            *length += 1;
        }
        return 1;
    }
    if (text == start || !isspace((unsigned char) text[-1])) return 0;
    if (!roman_token(text, length, value)) return 0;

    const char *after = text + *length;
    while (after < end && isspace((unsigned char) *after))
        after++;
    if (after != end) {
        *length = 0;
        *value = 0;
        return 0;
    }
    return 1;
}

static const char *natural_name_end(const char *text) {
    const char *end = text + strlen(text);
    for (const char *candidate = text; candidate[0] && candidate[1]; ++candidate) {
        if (candidate[0] != ' ' || (candidate[1] != '(' && candidate[1] != '[')) continue;

        const char *position = candidate + 1;
        int valid = 1;
        while (*position) {
            while (*position == ' ')
                position++;
            const char open = *position;
            const char close = open == '(' ? ')' : open == '[' ? ']' : '\0';
            if (!close) {
                valid = 0;
                break;
            }
            const char *closed = strchr(position + 1, close);
            if (!closed) {
                valid = 0;
                break;
            }
            position = closed + 1;
        }
        if (valid) return candidate;
    }
    return end;
}

int str_compare_cached(const char *str1, const char *str2, struct str_sort_cache *cache) {
    const char *start1 = str1;
    const char *start2 = str2;
    const char *end1 = natural_name_end(str1);
    const char *end2 = natural_name_end(str2);

    while (str1 < end1 && str2 < end2) {
        size_t length1 = 0, length2 = 0;
        unsigned long long n1 = 0, n2 = 0;
        const int number1 = number_token(str1, start1, end1, &length1, &n1);
        const int number2 = number_token(str2, start2, end2, &length2, &n2);
        if (number1 && number2) {
            if (n1 != n2) return (n1 > n2) - (n1 < n2);
            str1 += length1;
            str2 += length2;
            continue;
        }
        if (number1 != number2) return number1 ? -1 : 1;

        const char *run1 = str1;
        const char *run2 = str2;

        while (str1 < end1) {
            size_t length = 0;
            unsigned long long value = 0;
            if (number_token(str1, start1, end1, &length, &value)) break;
            str1++;
        }
        while (str2 < end2) {
            size_t length = 0;
            unsigned long long value = 0;
            if (number_token(str2, start2, end2, &length, &value)) break;
            str2++;
        }

        const int order = text_run_compare(run1, (size_t) (str1 - run1), run2, (size_t) (str2 - run2), cache);
        if (order != 0) return order;
    }

    if (str1 < end1) return 1;
    if (str2 < end2) return -1;
    return text_run_compare(start1, strlen(start1), start2, strlen(start2), cache);
}

int str_compare(const void *a, const void *b) {
    return str_compare_cached(*(const char *const *) a, *(const char *const *) b, NULL);
}

char *str_nonew(char *text) {
    char *newline_pos = strchr(text, '\n');

    if (newline_pos != NULL) *newline_pos = '\0';

    return text;
}

char *str_tolower(const char *text) {
    char *result = mux_strdup(text);
    char *ptr = result;

    while (*ptr) {
        *ptr = tolower((unsigned char) *ptr);
        ptr++;
    }

    return result;
}

char *str_toupper(const char *text) {
    char *result = mux_strdup(text);
    char *ptr = result;

    while (*ptr) {
        *ptr = toupper((unsigned char) *ptr);
        ptr++;
    }

    return result;
}

char *str_remchar(char *text, const char c) {
    const char *r_ptr = text;
    char *w_ptr = text;

    while (*r_ptr != '\0') {
        if (*r_ptr == c) {
            r_ptr++;
            continue;
        }

        *w_ptr = *r_ptr;
        w_ptr++;
        r_ptr++;
    }

    *w_ptr = '\0';
    return text;
}

char *str_remchars(char *text, const char *c) {
    const char *r_ptr = text;
    char *w_ptr = text;

    while (*r_ptr != '\0') {
        const char *d_ptr = c;
        int remove = 0;

        while (*d_ptr != '\0') {
            if (*r_ptr == *d_ptr) {
                remove = 1;
                break;
            }
            d_ptr++;
        }

        if (!remove) {
            *w_ptr = *r_ptr;
            w_ptr++;
        }

        r_ptr++;
    }

    *w_ptr = '\0';
    return text;
}

char *str_trim(char *text) {
    if (!text || !*text) return text;

    while (isspace((unsigned char) (*text)))
        text++;

    if (*text == '\0') return text;

    char *end = text + strlen(text) - 1;
    while (end > text && isspace((unsigned char) (*end)))
        end--;

    *(end + 1) = '\0';
    return text;
}

char *str_replace(const char *orig, const char *rep, const char *with) {
    if (!orig || !rep) return NULL;

    const size_t len_rep = strlen(rep);
    if (len_rep == 0) return NULL;

    if (!with) with = "";

    const size_t len_with = strlen(with);

    int count = 0;
    const char *ins = orig;
    const char *tmp;
    while ((tmp = strstr(ins, rep))) {
        count++;
        ins = tmp + len_rep;
    }

    if (count == 0) return strdup(orig);

    char *result = malloc(strlen(orig) + (len_with - len_rep) * count + 1);
    if (!result) return NULL;

    char *out = result;
    ins = orig;

    while (count--) {
        tmp = strstr(ins, rep);
        const size_t len_front = tmp - ins;

        memcpy(out, ins, len_front);
        out += len_front;

        memcpy(out, with, len_with);
        out += len_with;

        ins = tmp + len_rep;
    }

    const size_t tail = strlen(ins);
    memcpy(out, ins, tail + 1);
    return result;
}

int str_replace_segment(
    const char *orig, const char *prefix, const char *suffix, const char *with, char **replacement
) {
    if (!orig || !prefix || !suffix || !replacement) return 0;

    const char *start = strstr(orig, prefix);
    if (!start) return 0;

    start += strlen(prefix);
    const char *end = strstr(start, suffix);
    if (!end) return 0;

    const size_t len_front = start - orig;
    const size_t len_suffix = strlen(end);
    const size_t len_with = strlen(with);
    const size_t total_len = len_front + len_with + len_suffix + 1;

    *replacement = malloc(total_len);
    if (!*replacement) return 0;

    memcpy(*replacement, orig, len_front);
    memcpy(*replacement + len_front, with, len_with);
    memcpy(*replacement + len_front + len_with, end, len_suffix + 1);

    return 1;
}

int str_extract(const char *orig, const char *prefix, const char *suffix, char **extraction) {
    if (!orig || !prefix || !suffix) return 0;

    const char *start = strstr(orig, prefix);
    if (!start) return 0;

    start += strlen(prefix);
    const char *end = strstr(start, suffix);
    if (!end) return 0;

    const size_t len_dynamic = end - start;

    *extraction = malloc(len_dynamic + 1);
    if (!*extraction) return 0;

    memcpy(*extraction, start, len_dynamic);
    (*extraction)[len_dynamic] = '\0';

    return 1;
}

char *str_capital(char *text) {
    if (text && text[0] != '\0') text[0] = toupper((unsigned char) text[0]);
    return text;
}

char *str_capital_all(char *text) {
    int new_word = 1;

    for (char *p = text; p && *p != '\0'; ++p) {
        if (isspace((unsigned char) *p)) {
            new_word = 1;
        } else if (new_word) {
            *p = toupper((unsigned char) *p);
            new_word = 0;
        }
    }

    return text;
}

char *str_rem_first_char(char *text, const int count) {
    static char buffer[PATH_MAX];
    const size_t len = strlen(text);

    if (count <= 0) return text;
    if (count >= (int) len) return "";

    snprintf(buffer, sizeof(buffer), "%s", text + count);

    return buffer;
}

char *get_last_subdir(char *text, const char separator, const int n) {
    char *ptr = text;
    int count = 0;

    while (*ptr && count < n) {
        if (*ptr == separator) count++;
        ptr++;
    }

    if (count < n) {
        return "";
    }

    return ptr;
}

void remove_double_slashes(char *str) {
    const char *src = str;
    char *dst = str;

    while (*src) {
        *dst = *src;

        if (*src == '/' && *(src + 1) == '/') {
            while (*(src + 1) == '/') {
                src++;
            }
        }

        src++;
        dst++;
    }

    *dst = '\0';
}

char *get_last_dir(const char *text) {
    const char *last_slash = strrchr(text, '/');

    if (last_slash != NULL) return (char *) last_slash + 1;

    return "";
}

char *get_file_name(const char *text) {
    const char *last_slash = strrchr(text, '/');

    if (last_slash != NULL) return (char *) last_slash + 1;

    return (char *) text;
}

char *get_content_path(const char *path) {
    char *directory_path = strip_dir(path);
    if (dir_exist(path)) return directory_path;

    const char *directory_name = get_last_dir(directory_path);

    if (strchr(directory_name, '.') != NULL && strcasecmp(directory_name, get_file_name(path)) == 0) {
        char *result = strip_dir(directory_path);
        free(directory_path);
        return result;
    }
    if (!ends_with(path, ".scummvm") && !ends_with(path, ".m3u") && !ends_with(path, ".cue")
        && !ends_with(path, ".gdi"))
        return directory_path;

    char *path_no_ext = strip_ext(get_file_name(path));
    const int matches = strcasecmp(directory_name, path_no_ext) == 0;
    free(path_no_ext);

    if (matches) {
        char *result = strip_dir(directory_path);
        free(directory_path);
        return result;
    }

    return directory_path;
}

char *strip_dir(const char *text) {
    char *result = mux_strdup(text);
    char *last_slash = strrchr(result, '/');

    if (last_slash != NULL) *last_slash = '\0';

    return result;
}

char *strip_ext(const char *text) {
    char *result = mux_strdup(text);
    char *ext = strrchr(result, '.');

    if (ext != NULL) *ext = '\0';

    return result;
}

char *grab_ext(const char *text) {
    const char *ext = strrchr(text, '.');

    if (ext != NULL && *(ext + 1) != '\0') return mux_strdup(ext + 1);

    return mux_strdup("");
}

void adjust_visual_label(char *text, const int method, const int rep_dash) {
    size_t len = strlen(text);
    size_t text_index = 0;

    int with_bracket = 0;

    char b_open_1 = 0, b_open_2 = 0, b_close_1 = 0, b_close_2 = 0;

    switch (method) {
        case 1:
            b_open_1 = '[';
            b_close_1 = ']';
            break;
        case 2:
            b_open_1 = '(';
            b_close_1 = ')';
            break;
        case 3:
            b_open_1 = '(';
            b_open_2 = '[';
            b_close_1 = ')';
            b_close_2 = ']';
            break;
        default:
            break;
    }

    for (size_t i = 0; i < len; i++) {
        if (text[i] == b_open_1 || (method == 3 && text[i] == b_open_2)) {
            with_bracket = 1;
        } else if (text[i] == b_close_1 || (method == 3 && text[i] == b_close_2)) {
            with_bracket = 0;
        } else if (!with_bracket) {
            text[text_index++] = text[i];
        }
    }

    text[text_index] = '\0';

    size_t start = 0;
    while (isspace((unsigned char) text[start]))
        start++;

    len = strlen(text);
    size_t end = len ? len - 1 : 0;
    while (end < len && isspace((unsigned char) text[end])) {
        if (end == 0) break;
        end--;
    }

    if (start > 0 || end < len - 1) {
        const size_t new_len = end - start + 1;
        memmove(text, text + start, new_len);
        text[new_len] = '\0';
    }

    if (rep_dash) {
        char *found = strstr(text, " - ");
        if (found) {
            found[0] = ':';
            memmove(found + 2, found + 3, strlen(found + 3) + 1);
            found[1] = ' ';
        }
    }
}

// Only the modules that list game names get the name bracket setting!
int content_label_module(void) {
    static const char *allowed[] = {"muxplore",    "muxcollect",   "muxhistory",  "muxsearch",
                                    "muxactivity", "muxactdetail", "muxactglobal"};

    for (size_t i = 0; i < sizeof(allowed) / sizeof(allowed[0]); i++) {
        if (strcasecmp(mux_module, allowed[i]) == 0) return 1;
    }

    return 0;
}

void adjust_content_label(char *text) {
    if (!content_label_module()) return;

    adjust_visual_label(text, config.visual.name, config.visual.dash);
}

char *generate_number_string(
    const int min, const int max, const int increment, const char *prefix, const char *infix, const char *suffix,
    const int infix_position
) {
    size_t buffer_size = 0;

    const size_t prefix_len = prefix ? strlen(prefix) : 0;
    const size_t infix_len = infix ? strlen(infix) : 0;
    const size_t suffix_len = suffix ? strlen(suffix) : 0;

    if (prefix) buffer_size += prefix_len + 1;

    for (int i = min; increment > 0 ? i <= max : i >= max; i += increment) {
        buffer_size += (size_t) snprintf(NULL, 0, "%d", i);
        if (infix) buffer_size += infix_len;
        if (increment > 0 ? i + increment <= max : i + increment >= max) buffer_size += 1;
    }

    if (suffix) buffer_size += suffix_len;

    char *number_string = malloc(buffer_size + 1);
    if (!number_string) return NULL;

    char *ptr = number_string;
    const char *end = number_string + buffer_size + 1;

    if (prefix) ptr += snprintf(ptr, (size_t) (end - ptr), "%s\n", prefix);

    for (int i = min; increment > 0 ? i <= max : i >= max; i += increment) {
        if (infix && infix_position == 0) ptr += snprintf(ptr, (size_t) (end - ptr), "%s", infix);

        ptr += snprintf(ptr, (size_t) (end - ptr), "%d", i);

        if (infix && infix_position == 1) ptr += snprintf(ptr, (size_t) (end - ptr), "%s", infix);
        if ((increment > 0 ? i + increment <= max : i + increment >= max) && ptr < end - 1) *ptr++ = '\n';
    }

    if (suffix) ptr += snprintf(ptr, (size_t) (end - ptr), "%s", suffix);

    *ptr = '\0';

    return number_string;
}

char *generate_time_string(int minute_offset) {
    if (minute_offset <= 0) minute_offset = 15;

    const int slots = 1440 / minute_offset;
    char *buf = malloc((size_t) slots * 6 + 1);
    if (!buf) return NULL;

    char *ptr = buf;
    for (int i = 0; i < slots; i++) {
        const int total = i * minute_offset;
        ptr += snprintf(ptr, 6, "%02d:%02d", total / 60, total % 60);
        if (i < slots - 1) *ptr++ = '\n';
    }

    *ptr = '\0';
    return buf;
}

char **split_command(const char *cmd, size_t *argc_out) {
#define FREE_ARGV                                                                                                      \
    do {                                                                                                               \
        for (size_t i = 0; i < argc; i++)                                                                              \
            free(argv[i]);                                                                                             \
        free(argv);                                                                                                    \
        return NULL;                                                                                                   \
    } while (0)

    if (!cmd || !*cmd) return NULL;

    size_t argc = 0;
    size_t cap = 8;

    char **argv = malloc(cap * sizeof(char *));
    if (!argv) return NULL;

    const char *p = cmd;

    while (*p) {
        while (*p == ' ' || *p == '\t')
            p++;
        if (!*p) break;

        char buf[MAX_BUFFER_SIZE];
        size_t len = 0;
        int in_quote = 0;
        char quote_char = 0;

        while (*p && (in_quote || (*p != ' ' && *p != '\t'))) {
            if (*p == '\\') {
                p++;
                if (*p) buf[len++] = *p++;
            } else if (!in_quote && (*p == '\'' || *p == '"')) {
                in_quote = 1;
                quote_char = *p++;
            } else if (in_quote && *p == quote_char) {
                in_quote = 0;
                p++;
            } else {
                buf[len++] = *p++;
            }
        }

        buf[len] = '\0';
        char *arg = malloc(len + 1);

        if (!arg) FREE_ARGV;
        memcpy(arg, buf, len + 1);

        if (argc + 1 >= cap) {
            const size_t new_cap = cap * 2;

            char **tmp = realloc(argv, new_cap * sizeof(char *));
            if (!tmp) {
                free(arg);
                FREE_ARGV;
            }

            argv = tmp;
            cap = new_cap;
        }

        argv[argc++] = arg;
    }

    argv[argc] = NULL;
    if (argc_out) *argc_out = argc;

    return argv;
}

void free_array(char **array, const size_t count) {
    if (!array) return;
    for (size_t i = 0; i < count; ++i)
        free(array[i]);
    free(array);
}

static int reserved_device_name(const char *name) {
    static const char *const devices[] = {"CON", "PRN", "AUX", "NUL"};

    size_t stem = 0;
    while (name[stem] && name[stem] != '.')
        stem++;

    for (size_t i = 0; i < sizeof(devices) / sizeof(devices[0]); i++) {
        if (stem == strlen(devices[i]) && strncasecmp(name, devices[i], stem) == 0) return 1;
    }

    if (stem == 4 && (strncasecmp(name, "COM", 3) == 0 || strncasecmp(name, "LPT", 3) == 0) && name[3] >= '0'
        && name[3] <= '9') {
        return 1;
    }

    return 0;
}

int str_safe_filename(const char *name, char *out, const size_t out_size, const char *fallback) {
    if (!out || out_size == 0) return 0;

    const char *source = name ? name : "";
    size_t written = 0;

    for (size_t i = 0; source[i] && written + 1 < out_size; i++) {
        const unsigned char letter = (unsigned char) source[i];
        const int forbidden = letter < 0x20 || letter == 0x7F || letter == '"' || letter == '*' || letter == '/'
                              || letter == ':' || letter == '<' || letter == '>' || letter == '?' || letter == '\\'
                              || letter == '|';
        out[written++] = forbidden ? '_' : (char) letter;
    }
    out[written] = '\0';

    size_t tail = written;
    while (tail > 0 && ((unsigned char) out[tail - 1] & 0xC0) == 0x80)
        tail--;
    if (tail > 0) {
        const unsigned char lead = (unsigned char) out[tail - 1];
        size_t needed = 0;
        if ((lead & 0xE0) == 0xC0)
            needed = 2;
        else if ((lead & 0xF0) == 0xE0)
            needed = 3;
        else if ((lead & 0xF8) == 0xF0)
            needed = 4;

        if (needed > 0 && written - (tail - 1) < needed) {
            written = tail - 1;
            out[written] = '\0';
        }
    }

    while (written > 0 && (out[written - 1] == ' ' || out[written - 1] == '.'))
        out[--written] = '\0';

    size_t start = 0;
    while (out[start] == ' ' || out[start] == '.')
        start++;
    if (start > 0) {
        memmove(out, out + start, written - start + 1);
        written -= start;
    }

    if (written == 0) return str_copy_checked(out, out_size, fallback && *fallback ? fallback : "untitled");

    if (reserved_device_name(out)) {
        if (written + 2 > out_size) out[--written] = '\0';
        memmove(out + 1, out, written + 1);
        out[0] = '_';
    }

    return 1;
}
