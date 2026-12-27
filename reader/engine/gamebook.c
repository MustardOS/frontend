#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <common/base/options.h>
#include <common/runtime/init.h>
#include <common/runtime/log.h>
#include <json/json.h>
#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#include <miniz/miniz.h>
#include "artwork.h"
#include "gamebook.h"
#include "picture.h"

#define BOOK_VERSION     1
#define BOOK_MAX         (8u << 20)
#define PICTURE_MAX      (16u << 20)
#define ASSET_MAX        32
#define DECISION_POINTS  10
#define VICTORY_POINTS   100
#define PAGE_ART_WIDTH   272
#define PAGE_ART_HEIGHT  204
#define EVENT_ART_WIDTH  240
#define EVENT_ART_HEIGHT 160
#define EVENT_ART_SHARE  0.5
#define FLOW_ART_SHARE   0.5
#define CAPTION_LINES    1.8
#define HEADING_LINES    3.0

typedef struct {
    char *name;
    struct json body;
    int special;
    int event;
    int victory;
    int best;
    int reached;
} book_node;

typedef enum {
    screen_story,
    screen_special,
    screen_event,
} book_screen;

typedef enum {
    outcome_none,
    outcome_death,
    outcome_victory,
    outcome_gain,
    outcome_loss,
} book_outcome;

typedef enum {
    act_go,
    act_continue,
    act_leave,
    act_again,
    act_back,
} book_act;

typedef struct {
    book_act act;
    int target;
    int open;
} book_choice;

typedef struct {
    char *data;
    size_t used;
    size_t size;
    int failed;
} text_builder;

struct gamebook {
    char *source;
    char *folder;
    char *stem;
    char *save_path;
    char *title;
    char *author;
    mz_zip_archive zip;
    int packaged;
    gamebook_words words;

    book_node *nodes;
    int node_count;
    int first;
    int start;

    book_screen screen;
    book_screen under;
    int node;
    int special;
    int after;
    int event;
    int event_art;
    char *event_title;
    book_outcome outcome;
    gamebook_note notes[GAMEBOOK_NOTE_MAX];
    int note_count;

    char **items;
    int item_count;
    int decisions;
    int points;
    int best;
    int place;

    book_choice choices[GAMEBOOK_CHOICE_MAX];
    int choice_count;
    int choice_hidden;

    text_builder page;
    size_t page_top;
    int next_apart;
    gamebook_asset assets[ASSET_MAX];
    int asset_count;
};

static const char *known_features[] = {"special_pages", "events", "images", "vector_art", "plates", "items"};

static const char *death_art = "C3 E186,34,16,16 F186,34 C1 T1,3 P0,132,60,122,120,128,180,120,240,130,240,160,0,160 "
                               "T0 C1 P90,130,90,72,98,58,112,50,128,50,142,58,150,72,150,130 "
                               "C0 P117,68,123,68,123,82,137,82,137,88,123,88,123,112,117,112,117,88,103,88,103,82,"
                               "117,82 C1 M70,134 L66,122 M74,134 L76,120 M166,132 L170,118 M172,132 L180,122";
static const char *victory_art =
    "C1 P86,28,154,28,150,62,142,78,128,86,128,106,146,112,146,122,94,122,94,112,112,106,112,86,98,78,90,62 "
    "E80,48,14,16 E160,48,14,16 C2 P120,38,125,50,138,50,128,58,132,70,120,62,108,70,112,58,102,50,115,50 "
    "M120,18 L120,6 M88,20 L80,10 M152,20 L160,10 M58,34 L44,28 M182,34 L196,28 M54,62 L40,66 M186,62 L200,66";

static const char *item_art =
    "C3 P70,66,170,66,182,140,58,140 C1 E120,60,34,34 E120,60,29,29 C0 P84,64,156,64,156,96,84,96 "
    "C3 P70,66,170,66,175,97,65,97 C1 P62,62,178,62,172,100,136,108,104,108,68,100 "
    "C2 P112,98,128,98,128,118,112,118 C1 R112,98,16,20 M58,140 L182,140 M66,106 L58,140 "
    "M174,106 L182,140";

static const gamebook_note death_notes[] = {{392, 370, 260}, {311, 294, 260}, {262, 131, 900}};
static const gamebook_note victory_notes[] = {{523, 0, 110}, {659, 0, 110}, {784, 0, 110}, {1047, 0, 140},
                                              {0, 0, 40},    {784, 0, 110}, {1047, 0, 520}};
static const gamebook_note gain_notes[] = {{659, 0, 90}, {988, 0, 180}};
static const gamebook_note loss_notes[] = {{587, 0, 90}, {392, 0, 180}};

static void text_add_bytes(text_builder *text, const char *bytes, const size_t count) {
    if (text->failed) return;
    if (text->used + count + 1 > text->size) {
        size_t size = text->size ? text->size : 4096;
        while (size < text->used + count + 1)
            size *= 2;
        char *grown = realloc(text->data, size);
        if (!grown) {
            text->failed = 1;
            return;
        }
        text->data = grown;
        text->size = size;
    }
    memcpy(text->data + text->used, bytes, count);
    text->used += count;
    text->data[text->used] = '\0';
}

static void text_add(text_builder *text, const char *value) {
    text_add_bytes(text, value, strlen(value));
}

__attribute__((format(printf, 2, 3))) static void text_format(text_builder *text, const char *format, ...) {
    char line[512];
    va_list arguments;
    va_start(arguments, format);
    const int length = vsnprintf(line, sizeof(line), format, arguments);
    va_end(arguments);
    if (length > 0) text_add_bytes(text, line, (size_t) length < sizeof(line) ? (size_t) length : sizeof(line) - 1);
}

static void text_escape(text_builder *text, const char *value, const size_t count) {
    for (size_t i = 0; i < count; i++) {
        const char c = value[i];
        if (c == '&')
            text_add(text, "&amp;");
        else if (c == '<')
            text_add(text, "&lt;");
        else if (c == '>')
            text_add(text, "&gt;");
        else if (c == '"')
            text_add(text, "&quot;");
        else if ((unsigned char) c >= 0x20 || c == '\t')
            text_add_bytes(text, &c, 1);
    }
}

static void text_quote(text_builder *text, const char *value) {
    const size_t length = json_escape(value, NULL, 0);
    char *escaped = malloc(length + 1);
    if (!escaped) {
        text->failed = 1;
        return;
    }
    json_escape(value, escaped, length + 1);
    text_add(text, escaped);
    free(escaped);
}

static char *json_text(const struct json value) {
    if (json_type(value) != JSON_STRING) return NULL;
    const size_t length = json_string_copy(value, NULL, 0);
    char *copy = malloc(length + 1);
    if (copy) json_string_copy(value, copy, length + 1);
    return copy;
}

static char *json_text_or_empty(const struct json value) {
    char *copy = json_text(value);
    return copy ? copy : strdup("");
}

static int json_number(const struct json value, const int low, const int high, const int fallback) {
    if (json_type(value) != JSON_NUMBER) return fallback;
    const double number = json_double(value);
    if (!isfinite(number)) return fallback;
    return number < low ? low : number > high ? high : (int) number;
}

static struct json list_entry(const struct json value, const int index) {
    if (json_type(value) == JSON_ARRAY) return json_array_get(value, (size_t) index);
    return index == 0 ? value : json_array_get(value, 0);
}

static int list_count(const struct json value) {
    if (json_type(value) == JSON_ARRAY) return (int) json_array_count(value);
    return json_type(value) == JSON_STRING ? 1 : 0;
}

static int list_has(const struct json value, const char *wanted) {
    const int count = list_count(value);
    for (int i = 0; i < count; i++) {
        const struct json entry = list_entry(value, i);
        if (json_type(entry) == JSON_STRING && json_string_compare(entry, wanted) == 0) return 1;
    }
    return 0;
}

static struct json field(const gamebook *book, const int node, const char *key) {
    return json_object_get(book->nodes[node].body, key);
}

static int field_is(const gamebook *book, const int node, const char *key, const char *wanted) {
    const struct json value = field(book, node, key);
    return json_type(value) == JSON_STRING && json_string_compare(value, wanted) == 0;
}

static int find_node(const gamebook *book, const struct json name) {
    if (json_type(name) != JSON_STRING) return -1;
    for (int i = 0; i < book->node_count; i++)
        if (json_string_compare(name, book->nodes[i].name) == 0) return i;
    return -1;
}

static int find_node_named(const gamebook *book, const char *name) {
    for (int i = 0; i < book->node_count; i++)
        if (strcmp(book->nodes[i].name, name) == 0) return i;
    return -1;
}

static int is_special(const gamebook *book, const int node) {
    return book->nodes[node].special;
}

static int is_event(const gamebook *book, const int node) {
    return book->nodes[node].event;
}

static int item_index(const gamebook *book, const char *item) {
    for (int i = 0; i < book->item_count; i++)
        if (strcmp(book->items[i], item) == 0) return i;
    return -1;
}

static int item_gain(gamebook *book, const char *item) {
    if (!item[0] || item_index(book, item) >= 0) return 0;
    char **grown = realloc(book->items, (size_t) (book->item_count + 1) * sizeof(*grown));
    if (!grown) return 0;
    book->items = grown;
    book->items[book->item_count] = strdup(item);
    if (!book->items[book->item_count]) return 0;
    book->item_count++;
    return 1;
}

static int item_lose(gamebook *book, const char *item) {
    const int index = item_index(book, item);
    if (index < 0) return 0;
    free(book->items[index]);
    book->item_count--;
    memmove(&book->items[index], &book->items[index + 1], (size_t) (book->item_count - index) * sizeof(*book->items));
    return 1;
}

static void items_clear(gamebook *book) {
    for (int i = 0; i < book->item_count; i++)
        free(book->items[i]);
    book->item_count = 0;
}

static int needs_met(const gamebook *book, const struct json needs) {
    const int count = list_count(needs);
    for (int i = 0; i < count; i++) {
        char *need = json_text(list_entry(needs, i));
        if (!need) continue;
        const int absent = need[0] == '!';
        const int held = item_index(book, need + absent) >= 0;
        free(need);
        if (held == absent) return 0;
    }
    return 1;
}

static int special_open(const gamebook *book, const int node) {
    if (!is_special(book, node)) return 0;
    const struct json keys = field(book, node, "unlocked_by");
    const int count = list_count(keys);
    if (count == 0) return 1;
    for (int i = 0; i < count; i++) {
        const int key = find_node(book, list_entry(keys, i));
        if (key >= 0 && book->nodes[key].reached) return 1;
    }
    return 0;
}

static int special_listed(const gamebook *book, const int node) {
    if (!special_open(book, node)) return 0;
    for (int i = 0; i < book->node_count; i++)
        if (i != node && special_open(book, i) && list_has(field(book, i, "replaces"), book->nodes[node].name))
            return 0;
    return 1;
}

static int special_at(const gamebook *book, const int index) {
    int seen = 0;
    for (int i = 0; i < book->node_count; i++)
        if (special_listed(book, i) && seen++ == index) return i;
    return -1;
}

static book_outcome outcome_of(const gamebook *book, const int event, const char *name) {
    if (event >= 0) {
        if (field_is(book, event, "outcome", "death")) return outcome_death;
        if (field_is(book, event, "outcome", "victory")) return outcome_victory;
    }
    if (strcmp(name, "death") == 0) return outcome_death;
    if (strcmp(name, "victory") == 0) return outcome_victory;
    return outcome_none;
}

static int event_node(const gamebook *book, const char *name) {
    const int node = find_node_named(book, name);
    return node >= 0 && is_event(book, node) ? node : -1;
}

static int leads_to_victory(const gamebook *book, const int node) {
    char *name = json_text(field(book, node, "event"));
    if (!name) return 0;
    const int victory = outcome_of(book, event_node(book, name), name) == outcome_victory;
    free(name);
    return victory;
}

static int score(const gamebook *book) {
    return book->decisions * DECISION_POINTS + book->points;
}

static void add_choice(gamebook *book, const book_act act, const int target, const int open) {
    if (book->choice_count >= GAMEBOOK_CHOICE_MAX) return;
    book->choices[book->choice_count++] = (book_choice) {act, target, open};
}

static struct json choice_at(const gamebook *book, const int node, const int wanted, int *target) {
    const struct json list = field(book, node, "choices");
    int seen = 0;
    if (json_type(list) == JSON_ARRAY) {
        for (struct json entry = json_first(list); json_exists(entry); entry = json_next(entry)) {
            *target = find_node(book, json_object_get(entry, "target"));
            if (*target >= 0 && seen++ == wanted) return entry;
        }
    }
    *target = -1;
    return (struct json) {0};
}

static int has_text(const gamebook *book, const int node) {
    return json_string_length(field(book, node, "text")) > 0;
}

static int has_picture(const gamebook *book, const int node) {
    const enum json_type art = json_type(field(book, node, "art"));
    return art == JSON_OBJECT || art == JSON_ARRAY || json_string_length(field(book, node, "image")) > 0;
}

static void collect_choices(gamebook *book) {
    book->choice_count = 0;
    book->choice_hidden = 0;

    if (book->screen == screen_event) {
        add_choice(book, book->after >= 0 ? act_continue : act_again, book->after, 1);
        return;
    }
    if (book->screen == screen_special) {
        add_choice(book, act_back, -1, 1);
        return;
    }

    for (int i = 0; i < GAMEBOOK_CHOICE_MAX; i++) {
        int target = -1;
        const struct json entry = choice_at(book, book->node, i, &target);
        if (target < 0) break;
        add_choice(book, act_go, target, needs_met(book, json_object_get(entry, "needs")));
    }

    if (book->choice_count == 0) {
        const int event = json_string_length(field(book, book->node, "event")) > 0;
        add_choice(book, event ? act_leave : act_again, -1, 1);
        return;
    }

    book->choice_hidden = book->choice_count == 1 && book->choices[0].open && book->node != book->start
                          && !is_special(book, book->node) && !has_text(book, book->node)
                          && has_picture(book, book->node);
}

static void show_story(gamebook *book, const int node) {
    book->screen = screen_story;
    book->node = node;
    book->nodes[node].reached = 1;
    book->note_count = 0;
    book->place = 0;
    collect_choices(book);
}

static void begin_run(gamebook *book, const int node) {
    items_clear(book);
    book->decisions = 0;
    book->points = 0;
    for (int i = 0; i < book->node_count; i++)
        book->nodes[i].reached = 0;
    show_story(book, node);
}

static void set_notes(gamebook *book, const gamebook_note *notes, const int count) {
    memcpy(book->notes, notes, (size_t) count * sizeof(*notes));
    book->note_count = count;
}

static void collect_notes(gamebook *book) {
    book->note_count = 0;

    const struct json sound = book->event >= 0 ? field(book, book->event, "sound") : (struct json) {0};
    if (json_type(sound) == JSON_ARRAY) {
        for (struct json entry = json_first(sound); json_exists(entry) && book->note_count < GAMEBOOK_NOTE_MAX;
             entry = json_next(entry)) {
            const gamebook_note note = {
                json_number(json_array_get(entry, 0), 0, 20000, 0), json_number(json_array_get(entry, 1), 0, 20000, 0),
                json_number(json_array_get(entry, 2), 0, 10000, 0)
            };
            if (note.from > 0 && note.length > 0) book->notes[book->note_count++] = note;
        }
        if (book->note_count > 0) return;
    }

    if (book->outcome == outcome_death) set_notes(book, death_notes, A_SIZE(death_notes));
    if (book->outcome == outcome_victory) set_notes(book, victory_notes, A_SIZE(victory_notes));
    if (book->outcome == outcome_gain) set_notes(book, gain_notes, A_SIZE(gain_notes));
    if (book->outcome == outcome_loss) set_notes(book, loss_notes, A_SIZE(loss_notes));
}

static void show_event(gamebook *book, const int event, const book_outcome outcome, char *title, const int after) {
    free(book->event_title);
    book->event_title = title;
    book->screen = screen_event;
    book->event = event;
    book->outcome = outcome;
    book->after = after;
    book->event_art = rand();
    book->place = 0;
    collect_notes(book);
    collect_choices(book);
}

static int own_item_screen(const gamebook *book, const char *kind, const char *item) {
    for (int i = 0; i < book->node_count; i++)
        if (is_event(book, i) && field_is(book, i, "for", kind) && list_has(field(book, i, "item"), item)) return i;
    return -1;
}

static int move_items(gamebook *book, const int gaining, const int after) {
    const char *kind = gaining ? "give" : "take";
    const struct json items = field(book, book->node, "item");
    const int count = list_count(items);
    text_builder names = {0};
    int screen = -1;
    int moved = 0;

    for (int i = 0; i < count; i++) {
        char *item = json_text(list_entry(items, i));
        if (!item) continue;
        if (gaining ? item_gain(book, item) : item_lose(book, item)) {
            if (moved++) text_add(&names, ", ");
            text_add(&names, item);
        }
        if (screen < 0) screen = own_item_screen(book, kind, item);
        free(item);
    }

    if (!moved || names.failed || !names.data) {
        free(names.data);
        return 0;
    }

    const int own = screen >= 0;
    if (!own) screen = event_node(book, kind);

    char *title = screen >= 0 ? json_text(field(book, screen, "title")) : NULL;
    if (!title || !own) {
        text_builder line = {0};
        if (title) {
            text_add(&line, title);
            text_add(&line, ": ");
            text_add(&line, names.data);
        } else {
            char heading[512];
            snprintf(heading, sizeof(heading), gaining ? book->words.gained : book->words.lost, names.data);
            text_add(&line, heading);
        }
        free(title);
        title = line.data;
    }
    free(names.data);

    show_event(book, screen, gaining ? outcome_gain : outcome_loss, title, after);
    return 1;
}

static int leave_page(gamebook *book, const int after) {
    char *name = json_text(field(book, book->node, "event"));
    if (!name || !name[0]) {
        free(name);
        return 0;
    }

    const int gaining = strcmp(name, "give") == 0;
    if (gaining || strcmp(name, "take") == 0) {
        free(name);
        return move_items(book, gaining, after);
    }

    const int event = event_node(book, name);
    const book_outcome outcome = outcome_of(book, event, name);
    if (event < 0 && outcome == outcome_none) {
        free(name);
        return 0;
    }

    char *title = event >= 0 ? json_text(field(book, event, "title")) : NULL;
    if (!title) {
        title = strdup(
            outcome == outcome_death     ? book->words.death
            : outcome == outcome_victory ? book->words.victory
                                         : name
        );
    }
    free(name);

    const int usual = outcome == outcome_victory ? VICTORY_POINTS : 0;
    book->points += event >= 0 ? json_number(field(book, event, "points"), -100000, 100000, usual) : usual;

    if (outcome == outcome_victory && score(book) > book->nodes[book->node].best)
        book->nodes[book->node].best = score(book) > 0 ? score(book) : 1;
    if (outcome != outcome_none && score(book) > book->best) book->best = score(book);

    show_event(book, event, outcome, title, after);
    return 1;
}

int gamebook_choose(gamebook *book, const int choice) {
    if (choice < 0 || choice >= book->choice_count || !book->choices[choice].open) return 0;
    const book_choice taken = book->choices[choice];

    switch (taken.act) {
        case act_go:
            if (book->choice_count > 1) book->decisions++;
            if (!leave_page(book, taken.target)) show_story(book, taken.target);
            break;
        case act_leave:
            if (!leave_page(book, -1)) begin_run(book, book->first);
            break;
        case act_continue:
            show_story(book, taken.target);
            break;
        case act_again:
            begin_run(book, book->first);
            break;
        case act_back:
            return gamebook_back(book);
    }
    return 1;
}

int gamebook_back(gamebook *book) {
    if (book->screen != screen_special) return 0;
    book->screen = book->under;
    book->note_count = 0;
    collect_choices(book);
    return 1;
}

void gamebook_restart(gamebook *book) {
    begin_run(book, book->first);
}

int gamebook_specials(const gamebook *book) {
    int count = 0;
    for (int i = 0; i < book->node_count; i++)
        count += special_listed(book, i);
    return count;
}

const char *gamebook_special_title(const gamebook *book, const int index) {
    static char title[MAX_BUFFER_SIZE];
    const int node = special_at(book, index);
    if (node < 0) return "";
    if (json_string_copy(field(book, node, "title"), title, sizeof(title)) == 0)
        snprintf(title, sizeof(title), "%s", book->nodes[node].name);
    return title;
}

void gamebook_open_special(gamebook *book, const int index) {
    const int node = special_at(book, index);
    if (node < 0) return;
    if (book->screen != screen_special) book->under = book->screen;
    book->screen = screen_special;
    book->special = node;
    book->note_count = 0;
    collect_choices(book);
}

int gamebook_items(const gamebook *book) {
    return book->item_count;
}

const char *gamebook_item(const gamebook *book, const int index) {
    return index >= 0 && index < book->item_count ? book->items[index] : "";
}

void gamebook_get_progress(const gamebook *book, gamebook_progress *progress) {
    *progress = (gamebook_progress) {book->decisions, score(book), book->best, 0, 0};
    for (int i = 0; i < book->node_count; i++) {
        if (!book->nodes[i].victory) continue;
        progress->endings++;
        if (book->nodes[i].best > 0) progress->found++;
    }
}

int gamebook_sound(const gamebook *book, const gamebook_note **notes) {
    *notes = book->notes;
    return book->note_count;
}

int gamebook_choices(const gamebook *book) {
    return book->choice_count;
}

int gamebook_choice_open(const gamebook *book, const int choice) {
    return choice >= 0 && choice < book->choice_count && book->choices[choice].open;
}

int gamebook_choice_hidden(const gamebook *book) {
    return book->choice_hidden;
}

const char *gamebook_title(const gamebook *book) {
    return book->title;
}

int gamebook_place(const gamebook *book) {
    return book->place;
}

static void assets_clear(gamebook *book) {
    for (int i = 0; i < book->asset_count; i++)
        free(book->assets[i].data);
    book->asset_count = 0;
}

static const char *add_asset(gamebook *book, unsigned char *data, const size_t size) {
    if (!data || book->asset_count >= ASSET_MAX) {
        free(data);
        return NULL;
    }
    gamebook_asset *asset = &book->assets[book->asset_count];
    snprintf(asset->name, sizeof(asset->name), "picture%d", book->asset_count++);
    asset->data = data;
    asset->size = size;
    return asset->name;
}

static unsigned char *read_file(const char *path, const size_t limit, size_t *size) {
    *size = 0;
    FILE *file = fopen(path, "rb");
    if (!file) return NULL;

    unsigned char *data = NULL;
    if (fseek(file, 0, SEEK_END) == 0) {
        const long length = ftell(file);
        if (length > 0 && (size_t) length <= limit && fseek(file, 0, SEEK_SET) == 0) {
            data = malloc((size_t) length + 1);
            if (data && fread(data, 1, (size_t) length, file) == (size_t) length) {
                data[length] = '\0';
                *size = (size_t) length;
            } else {
                free(data);
                data = NULL;
            }
        }
    }

    fclose(file);
    return data;
}

static unsigned char *read_packed(gamebook *book, const char *name, const size_t limit, size_t *size) {
    *size = 0;
    const int index = mz_zip_reader_locate_file(&book->zip, name, NULL, 0);
    mz_zip_archive_file_stat stat;
    if (index < 0 || !mz_zip_reader_file_stat(&book->zip, (mz_uint) index, &stat)) return NULL;
    if (stat.m_uncomp_size == 0 || stat.m_uncomp_size > limit) return NULL;

    const size_t length = (size_t) stat.m_uncomp_size;
    unsigned char *data = malloc(length + 1);
    if (!data) return NULL;
    if (!mz_zip_reader_extract_to_mem(&book->zip, (mz_uint) index, data, length, 0)) {
        free(data);
        return NULL;
    }
    data[length] = '\0';
    *size = length;
    return data;
}

static int safe_name(const char *name) {
    return name[0] && name[0] != '/' && !strchr(name, '\\') && !strstr(name, "..");
}

static unsigned char *read_picture(gamebook *book, const char *name, size_t *size) {
    *size = 0;
    if (!safe_name(name)) return NULL;
    if (book->packaged) return read_packed(book, name, PICTURE_MAX, size);

    char path[PATH_MAX];
    if (snprintf(path, sizeof(path), "%s/%s", book->folder, name) < (int) sizeof(path)) {
        unsigned char *data = read_file(path, PICTURE_MAX, size);
        if (data) return data;
    }

    const char *base = strrchr(name, '/');
    base = base ? base + 1 : name;
    if (snprintf(path, sizeof(path), "%s/%s_img/%s", book->folder, book->stem, base) >= (int) sizeof(path)) return NULL;
    return read_file(path, PICTURE_MAX, size);
}

static void start_block(gamebook *book, const int apart) {
    if (book->page.used > book->page_top && (apart || book->next_apart))
        text_add(&book->page, "<div class=\"cut\"></div>");
    book->next_apart = 0;
}

static void add_drawing(
    gamebook *book, const char *commands, const int width, const int height, const int tonal, const double room_w,
    const double room_h, const gamebook_look *look
) {
    double shown = room_w / width;
    if (room_h / height < shown) shown = room_h / height;
    const double whole = floor(shown);
    if (whole >= 1 && shown - whole < 0.34) shown = whole;

    size_t size = 0;
    unsigned char *image = artwork_render(width, height, commands, (int) ceil(shown), look->dark && !tonal, &size);
    const char *name = add_asset(book, image, size);
    if (!name) return;

    text_format(
        &book->page, "<p class=\"pic\"><img src=\"%s\" style=\"width:%dpx;height:%dpx\"/></p>", name,
        (int) (width * shown), (int) (height * shown)
    );
}

static void add_art(
    gamebook *book, const struct json art, const int event, const double room_w, const double room_h,
    const gamebook_look *look
) {
    struct json chosen = art;
    if (json_type(art) == JSON_ARRAY) {
        const int count = (int) json_array_count(art);
        if (count <= 0) return;
        chosen = json_array_get(art, (size_t) (event ? book->event_art % count : 0));
    }
    if (json_type(chosen) != JSON_OBJECT) return;

    const int width =
        json_number(json_object_get(chosen, "w"), 1, ARTWORK_MAX_SIDE, event ? EVENT_ART_WIDTH : PAGE_ART_WIDTH);
    const int height =
        json_number(json_object_get(chosen, "h"), 1, ARTWORK_MAX_SIDE, event ? EVENT_ART_HEIGHT : PAGE_ART_HEIGHT);
    char *commands = json_text(json_object_get(chosen, "cmd"));
    if (commands)
        add_drawing(book, commands, width, height, json_bool(json_object_get(chosen, "invert")), room_w, room_h, look);
    free(commands);
}

static void
add_picture(gamebook *book, const int node, const int flowing, const double taken, const gamebook_look *look) {
    char *caption = json_text(field(book, node, "caption"));
    const double caption_room = caption && caption[0] ? look->text_size * CAPTION_LINES : 0;
    const double room = (look->height - caption_room - taken) * (flowing ? FLOW_ART_SHARE : 1);

    const struct json art = field(book, node, "art");
    const int before = book->asset_count;
    if (json_type(art) == JSON_OBJECT || json_type(art) == JSON_ARRAY) {
        add_art(book, art, 0, look->width, room, look);
    } else {
        char *name = json_text(field(book, node, "image"));
        size_t size = 0;
        unsigned char *data = name ? read_picture(book, name, &size) : NULL;
        if (data && picture_is_webp(data, size)) {
            unsigned char *converted = picture_from_webp(data, size, &size);
            free(data);
            data = converted;
        }
        const char *asset = data ? add_asset(book, data, size) : NULL;
        if (asset)
            text_format(
                &book->page, "<p class=\"pic\"><img src=\"%s\" style=\"height:%d%%\"/></p>", asset,
                (int) (room * 100 / look->height)
            );
        free(name);
    }

    if (book->asset_count > before && caption && caption[0]) {
        text_add(&book->page, "<p class=\"cap\">");
        text_escape(&book->page, caption, strlen(caption));
        text_add(&book->page, "</p>");
    }
    free(caption);
}

static int add_plate(gamebook *book, const char *tag, const size_t length, const gamebook_look *look) {
    char name[128];
    if (length == 0 || length >= sizeof(name)) return 0;
    memcpy(name, tag, length);
    name[length] = '\0';

    char *flow = strchr(name, ' ');
    const int flowing = flow && strcmp(flow + 1, "flow") == 0;
    if (flow) *flow = '\0';

    const int node = find_node_named(book, name);
    if (node < 0) return 0;
    start_block(book, !flowing);
    add_picture(book, node, flowing, 0, look);
    book->next_apart = !flowing;
    return 1;
}

static void add_line(gamebook *book, const char *line, size_t length, const gamebook_look *look) {
    int open = 0;
    while (length > 0) {
        size_t before = 0;
        size_t tag = 0;
        while (before < length) {
            if (length - before > 5 && memcmp(line + before, "<img:", 5) == 0) {
                const char *end = memchr(line + before, '>', length - before);
                if (end) {
                    tag = (size_t) (end - line) + 1 - before;
                    break;
                }
            }
            before++;
        }

        if (before > 0) {
            if (!open) {
                start_block(book, 0);
                text_add(&book->page, "<p>");
            }
            open = 1;
            text_escape(&book->page, line, before);
        }
        if (tag > 0) {
            if (open) text_add(&book->page, "</p>");
            open = 0;
            add_plate(book, line + before + 5, tag - 6, look);
        }
        line += before + tag;
        length -= before + tag;
    }
    if (open) text_add(&book->page, "</p>");
}

static void add_text(gamebook *book, const int node, const gamebook_look *look) {
    char *text = json_text(field(book, node, "text"));
    if (!text) return;

    for (const char *line = text; *line;) {
        const size_t length = strcspn(line, "\n");
        if (length > 0) add_line(book, line, length, look);
        line += length;
        if (*line) line++;
    }
    free(text);
}

static void add_heading(gamebook *book, const char *heading) {
    text_add(&book->page, "<h1>");
    text_escape(&book->page, heading, strlen(heading));
    text_add(&book->page, "</h1>");
}

static void add_choice_row(gamebook *book, const int index, const char *label) {
    text_format(&book->page, "<p class=\"%s%s\">", book->choices[index].open ? "go" : "no", index ? "" : " top");
    text_format(&book->page, "<a href=\"" GAMEBOOK_LINK "%d\">", index);
    text_escape(&book->page, label, strlen(label));
    text_add(&book->page, "</a></p>");
}

static void add_choices(gamebook *book) {
    if (book->choice_hidden) return;
    for (int i = 0; i < book->choice_count; i++) {
        if (book->choices[i].act == act_go) {
            int target = -1;
            char *label = json_text_or_empty(json_object_get(choice_at(book, book->node, i, &target), "label"));
            if (label) add_choice_row(book, i, label[0] ? label : book->words.next);
            free(label);
        } else {
            add_choice_row(
                book, i,
                book->choices[i].act == act_again  ? book->words.again
                : book->choices[i].act == act_back ? book->words.back
                                                   : book->words.next
            );
        }
    }
}

static void add_event(gamebook *book, const gamebook_look *look) {
    text_add(&book->page, "<div class=\"event\">");
    if (book->event_title) add_heading(book, book->event_title);

    const double room = look->height * EVENT_ART_SHARE;
    const struct json art = book->event >= 0 ? field(book, book->event, "art") : (struct json) {0};
    if (json_type(art) == JSON_OBJECT || json_type(art) == JSON_ARRAY)
        add_art(book, art, 1, look->width, room, look);
    else if (book->outcome != outcome_none)
        add_drawing(
            book,
            book->outcome == outcome_death     ? death_art
            : book->outcome == outcome_victory ? victory_art
                                               : item_art,
            EVENT_ART_WIDTH, EVENT_ART_HEIGHT, 0, look->width, room, look
        );

    if (book->event >= 0) add_text(book, book->event, look);

    if (book->outcome == outcome_death || book->outcome == outcome_victory) {
        gamebook_progress progress;
        gamebook_get_progress(book, &progress);
        text_format(
            &book->page, "<p class=\"sum\">%s: %d &#160; %s: %d", book->words.decisions, progress.decisions,
            book->words.score, progress.score
        );
        if (progress.endings > 0)
            text_format(&book->page, " &#160; %s: %d / %d", book->words.endings, progress.found, progress.endings);
        text_add(&book->page, "</p>");
    }
    text_add(&book->page, "</div>");
}

const char *gamebook_page(gamebook *book, const gamebook_look *look, size_t *size) {
    assets_clear(book);
    book->page.used = 0;
    book->page.failed = 0;

    text_add(
        &book->page, "<html><head><style>"
                     "p{margin:0 0 0.6em 0}h1{text-align:center;font-size:1.5em;margin:0 0 0.5em 0}"
                     ".by{text-align:center;color:#707070}.pic{text-align:center;margin:0 0 0.3em 0}"
                     ".cap{text-align:center;font-style:italic;font-size:0.85em}"
                     ".cut{page-break-after:always}"
                     ".event p,.event h1,.end p{text-align:center}.sum{color:#707070;font-size:0.85em}"
                     ".go,.no{margin:0;padding:0.25em 0.6em}.top{border-top:1px solid #a0a0a0}"
                     ".go a,.no a{color:#000000;text-decoration:none}.no a{color:#a0a0a0}"
                     "</style></head><body>"
    );
    book->page_top = book->page.used;
    book->next_apart = 0;

    if (book->screen == screen_event) {
        add_event(book, look);
    } else {
        const int node = book->screen == screen_special ? book->special : book->node;
        double heading = 0;
        if (book->screen == screen_story && node == book->start) {
            heading = look->text_size * HEADING_LINES * (book->author[0] ? 2 : 1);
            add_heading(book, book->title);
            if (book->author[0]) {
                text_add(&book->page, "<p class=\"by\">");
                text_escape(&book->page, book->author, strlen(book->author));
                text_add(&book->page, "</p>");
            }
        } else if (is_special(book, node)) {
            char *title = json_text(field(book, node, "title"));
            if (title) {
                heading = look->text_size * HEADING_LINES;
                add_heading(book, title);
            }
            free(title);
        }
        if (has_picture(book, node)) add_picture(book, node, 0, heading, look);
        add_text(book, node, look);
    }

    if (!book->choice_hidden) start_block(book, look->choices_apart);
    text_format(&book->page, "<div class=\"%s\">", book->screen == screen_event ? "end" : "turn");
    add_choices(book);
    text_add(&book->page, "</div></body></html>");

    *size = book->page.failed ? 0 : book->page.used;
    return book->page.failed ? NULL : book->page.data;
}

int gamebook_assets(const gamebook *book, const gamebook_asset **assets) {
    *assets = book->assets;
    return book->asset_count;
}

int gamebook_supported(const char *path) {
    const char *dot = path ? strrchr(path, '.') : NULL;
    return dot && strcasecmp(dot, ".cyoa") == 0;
}

static int features_known(const struct json book) {
    const struct json list = json_object_get(book, "requires");
    if (json_type(list) != JSON_ARRAY) return 1;
    for (struct json entry = json_first(list); json_exists(entry); entry = json_next(entry)) {
        int known = 0;
        for (size_t i = 0; i < A_SIZE(known_features); i++)
            if (json_string_compare(entry, known_features[i]) == 0) known = 1;
        if (!known) {
            char *name = json_text(entry);
            LOG_ERROR(mux_module, "Gamebook: needs '%s', which is not supported", name ? name : "?");
            free(name);
            return 0;
        }
    }
    return 1;
}

static int load_nodes(gamebook *book, const struct json root) {
    const struct json nodes = json_object_get(root, "nodes");
    if (json_type(nodes) != JSON_OBJECT) return 0;

    int count = 0;
    for (struct json key = json_first(nodes); json_exists(key); key = json_next(json_next(key)))
        count++;
    if (count <= 0) return 0;

    book->nodes = calloc((size_t) count, sizeof(*book->nodes));
    if (!book->nodes) return 0;

    for (struct json key = json_first(nodes); json_exists(key) && book->node_count < count;) {
        const struct json body = json_next(key);
        if (json_type(body) == JSON_OBJECT) {
            char *name = json_text(key);
            if (!name) return 0;
            book->nodes[book->node_count].name = name;
            book->nodes[book->node_count++].body = body;
        }
        key = json_next(body);
    }

    for (int i = 0; i < book->node_count; i++) {
        book->nodes[i].special = field_is(book, i, "type", "special");
        book->nodes[i].event = field_is(book, i, "type", "event");
    }
    for (int i = 0; i < book->node_count; i++)
        book->nodes[i].victory = !book->nodes[i].event && leads_to_victory(book, i);
    return book->node_count > 0;
}

static void load_save(gamebook *book) {
    size_t size = 0;
    char *source = (char *) read_file(book->save_path, BOOK_MAX, &size);
    if (!source) return;
    if (!json_valid(source)) {
        LOG_WARN(mux_module, "Gamebook: ignoring damaged save '%s'", book->save_path);
        free(source);
        return;
    }

    const struct json save = json_parse(source);
    const int node = find_node(book, json_object_get(save, "node"));

    const struct json reached = json_object_get(save, "reached");
    const int reached_count = list_count(reached);
    for (int i = 0; i < reached_count; i++) {
        const int at = find_node(book, list_entry(reached, i));
        if (at >= 0) book->nodes[at].reached = 1;
    }

    const struct json items = json_object_get(save, "items");
    const int item_count = list_count(items);
    for (int i = 0; i < item_count; i++) {
        char *item = json_text(list_entry(items, i));
        if (item) item_gain(book, item);
        free(item);
    }

    const struct json victories = json_object_get(save, "victories");
    if (json_type(victories) == JSON_OBJECT) {
        for (struct json key = json_first(victories); json_exists(key);) {
            const struct json value = json_next(key);
            const int at = find_node(book, key);
            if (at >= 0) book->nodes[at].best = json_number(value, 0, INT_MAX, 0);
            key = json_next(value);
        }
    }

    book->decisions = json_number(json_object_get(save, "decisions"), 0, INT_MAX / 100, 0);
    book->points = json_number(json_object_get(save, "points"), -INT_MAX / 4, INT_MAX / 4, 0);
    book->best = json_number(json_object_get(save, "best"), 0, INT_MAX, 0);

    if (node >= 0) {
        show_story(book, node);
        book->place = json_number(json_object_get(save, "place"), 0, 1000, 0);
    }
    free(source);
}

gamebook *gamebook_open(const char *path, const char *save_path, const gamebook_words *words, gamebook_status *status) {
    *status = gamebook_unreadable;
    gamebook *book = calloc(1, sizeof(*book));
    if (!book) return NULL;
    book->words = *words;
    book->event = -1;
    book->after = -1;

    const char *slash = strrchr(path, '/');
    book->folder = slash ? strndup(path, (size_t) (slash - path)) : strdup(".");
    book->stem = strdup(slash ? slash + 1 : path);
    book->save_path = strdup(save_path);
    if (!book->folder || !book->stem || !book->save_path) {
        gamebook_close(book);
        return NULL;
    }
    char *dot = strrchr(book->stem, '.');
    if (dot) *dot = '\0';

    size_t size = 0;
    if (mz_zip_reader_init_file(&book->zip, path, 0)) {
        book->packaged = 1;
        book->source = (char *) read_packed(book, "book.json", BOOK_MAX, &size);
    } else {
        book->source = (char *) read_file(path, BOOK_MAX, &size);
    }

    const size_t mark = size >= 3 && memcmp(book->source, "\xEF\xBB\xBF", 3) == 0 ? 3 : 0;
    if (!book->source || strlen(book->source) != size || !json_valid(book->source + mark)) {
        LOG_ERROR(mux_module, "Gamebook: '%s' is not a valid book", path);
        gamebook_close(book);
        return NULL;
    }

    const struct json root = json_parse(book->source + mark);
    if (json_number(json_object_get(root, "format_version"), 0, INT_MAX, BOOK_VERSION) > BOOK_VERSION
        || !features_known(root)) {
        *status = gamebook_too_new;
        gamebook_close(book);
        return NULL;
    }

    book->title = json_text(json_object_get(root, "title"));
    if (!book->title || !book->title[0]) {
        free(book->title);
        book->title = strdup(book->stem);
    }
    book->author = json_text_or_empty(json_object_get(root, "author"));

    if (!book->title || !book->author || !load_nodes(book, root)) {
        LOG_ERROR(mux_module, "Gamebook: '%s' has no pages", path);
        gamebook_close(book);
        return NULL;
    }

    const int start = find_node(book, json_object_get(root, "start_node"));
    book->start = start >= 0 ? start : 0;
    book->first = book->start;
    if (is_special(book, book->start)) {
        int target = -1;
        choice_at(book, book->start, 0, &target);
        if (target >= 0) book->first = target;
    }

    begin_run(book, book->start);
    load_save(book);
    *status = gamebook_opened;
    LOG_INFO(mux_module, "Gamebook: opened '%s' with %d pages", path, book->node_count);
    return book;
}

void gamebook_close(gamebook *book) {
    if (!book) return;
    assets_clear(book);
    items_clear(book);
    free(book->items);
    for (int i = 0; i < book->node_count; i++)
        free(book->nodes[i].name);
    free(book->nodes);
    if (book->packaged) mz_zip_reader_end(&book->zip);
    free(book->page.data);
    free(book->event_title);
    free(book->source);
    free(book->folder);
    free(book->stem);
    free(book->save_path);
    free(book->title);
    free(book->author);
    free(book);
}

void gamebook_set_place(gamebook *book, const int place) {
    if (book->screen != screen_special) book->place = place < 0 ? 0 : place > 1000 ? 1000 : place;
}

int gamebook_save(gamebook *book) {
    const int at_event = (book->screen == screen_special ? book->under : book->screen) == screen_event;
    const int ended = at_event && book->after < 0;
    const int node = ended ? book->first : at_event ? book->after : book->node;

    text_builder save = {0};
    text_add(&save, "{\"node\":");
    text_quote(&save, book->nodes[node].name);
    text_format(
        &save, ",\"place\":%d,\"decisions\":%d,\"points\":%d,\"best\":%d,\"items\":[", at_event ? 0 : book->place,
        ended ? 0 : book->decisions, ended ? 0 : book->points, book->best
    );
    for (int i = 0; i < book->item_count && !ended; i++) {
        if (i) text_add(&save, ",");
        text_quote(&save, book->items[i]);
    }

    text_add(&save, "],\"reached\":[");
    int written = 0;
    for (int i = 0; i < book->node_count && !ended; i++) {
        if (!book->nodes[i].reached) continue;
        if (written++) text_add(&save, ",");
        text_quote(&save, book->nodes[i].name);
    }

    text_add(&save, "],\"victories\":{");
    written = 0;
    for (int i = 0; i < book->node_count; i++) {
        if (book->nodes[i].best <= 0) continue;
        if (written++) text_add(&save, ",");
        text_quote(&save, book->nodes[i].name);
        text_format(&save, ":%d", book->nodes[i].best);
    }
    text_add(&save, "}}\n");

    int saved = 0;
    char temporary[PATH_MAX];
    if (!save.failed && snprintf(temporary, sizeof(temporary), "%s.tmp", book->save_path) < (int) sizeof(temporary)) {
        FILE *file = fopen(temporary, "wb");
        if (file) {
            saved = fwrite(save.data, 1, save.used, file) == save.used;
            saved = fflush(file) == 0 && fsync(fileno(file)) == 0 && saved;
            saved = fclose(file) == 0 && saved;
            saved = saved && rename(temporary, book->save_path) == 0;
            if (!saved) remove(temporary);
        }
    }
    if (!saved) LOG_ERROR(mux_module, "Gamebook: could not save '%s'", book->save_path);
    free(save.data);
    return saved;
}
