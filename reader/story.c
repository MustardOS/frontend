#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <common/base/options.h>
#include <common/config/config.h>
#include <common/display/language.h>
#include "chime.h"
#include "story.h"
#include "view.h"

#define PART_MAX 32

static gamebook *book = NULL;
static doc_link choices[GAMEBOOK_CHOICE_MAX];
static int choice_count = 0;
static int selected = -1;
static int sound_waiting = 0;

gamebook_status story_open(const char *path) {
    const gamebook_words words = {
        .next = lang.muxreader.story_continue,
        .again = lang.muxreader.story_again,
        .back = lang.muxreader.story_back,
        .death = lang.muxreader.story_death,
        .victory = lang.muxreader.story_victory,
        .gained = lang.muxreader.story_gained,
        .lost = lang.muxreader.story_lost,
        .decisions = lang.muxreader.story_decisions,
        .score = lang.muxreader.story_score,
        .endings = lang.muxreader.story_endings,
    };

    char save[PATH_MAX];
    reader_story_path(path, save, sizeof(save));
    gamebook_status status = gamebook_unreadable;
    book = gamebook_open(path, save, &words, &status);
    return status;
}

void story_close(void) {
    chime_stop();
    gamebook_close(book);
    book = NULL;
    choice_count = 0;
    selected = -1;
}

int story_active(void) {
    return book != NULL;
}

const char *story_title(void) {
    return gamebook_title(book);
}

static int
lay_out(doc_engine *doc, const int width, const int height, const reader_settings *settings, const int choices_apart) {
    const gamebook_look look = {
        .width = width - settings->margin * 2,
        .height = height - settings->margin * 2,
        .text_size = settings->text_size,
        .dark = view_theme_dark(settings->theme),
        .choices_apart = choices_apart,
    };
    size_t size = 0;
    const char *html = gamebook_page(book, &look, &size);

    const gamebook_asset *assets = NULL;
    const int asset_count = gamebook_assets(book, &assets);
    doc_part parts[PART_MAX];
    int part_count = 0;
    while (part_count < asset_count && part_count < PART_MAX) {
        parts[part_count] = (doc_part) {assets[part_count].name, assets[part_count].data, assets[part_count].size};
        part_count++;
    }
    if (!doc_load_page(doc, html, size, parts, part_count)) return 0;

    const doc_reflow reflow = {settings->text_size, settings->margin, reader_spacing_steps[settings->line_spacing]};
    return doc_layout(doc, width, height, &reflow);
}

int story_layout(doc_engine *doc, const int width, const int height, const reader_settings *settings) {
    const int count = lay_out(doc, width, height, settings, 0);
    if (count < 2 || gamebook_choice_hidden(book)) return count;

    doc_link found[GAMEBOOK_CHOICE_MAX];
    const int last = doc_links(doc, count - 1, GAMEBOOK_LINK, found, GAMEBOOK_CHOICE_MAX);
    return last < gamebook_choices(book) ? lay_out(doc, width, height, settings, 1) : count;
}

void story_show_screen(doc_engine *doc, const int page, const int from_end) {
    doc_link found[GAMEBOOK_CHOICE_MAX];
    const int count = doc_links(doc, page, GAMEBOOK_LINK, found, GAMEBOOK_CHOICE_MAX);
    choice_count = 0;
    for (int i = 0; i < count; i++)
        if (gamebook_choice_open(book, found[i].id)) choices[choice_count++] = found[i];
    selected = choice_count <= 0 ? -1 : from_end ? choice_count - 1 : 0;
}

const doc_link *story_choice(void) {
    return book && selected >= 0 ? &choices[selected] : NULL;
}

int story_move(const int delta) {
    const int next = selected + delta;
    if (selected < 0 || next < 0 || next >= choice_count) return 0;
    selected = next;
    return 1;
}

static int moved(const int changed) {
    if (changed) {
        const gamebook_note *notes = NULL;
        chime_stop();
        sound_waiting = gamebook_sound(book, &notes) > 0;
    }
    return changed;
}

int story_passes(void) {
    return book && gamebook_choice_hidden(book);
}

int story_take(const int last_page) {
    if (selected >= 0) return moved(gamebook_choose(book, choices[selected].id));
    return last_page && story_passes() && moved(gamebook_choose(book, 0));
}

int story_back(void) {
    return moved(gamebook_back(book));
}

void story_restart(void) {
    gamebook_restart(book);
    moved(1);
}

int story_place(void) {
    return gamebook_place(book);
}

void story_save(const int place) {
    gamebook_set_place(book, place);
    gamebook_save(book);
}

int story_has_specials(void) {
    return gamebook_specials(book) > 0;
}

int story_toc(doc_toc_entry **entries) {
    const int count = gamebook_specials(book);
    *entries = count > 0 ? calloc((size_t) count, sizeof(**entries)) : NULL;
    if (!*entries) return 0;

    for (int i = 0; i < count; i++) {
        (*entries)[i].title = strdup(gamebook_special_title(book, i));
        if ((*entries)[i].title) continue;
        doc_toc_free(*entries, i);
        *entries = NULL;
        return 0;
    }
    return count;
}

void story_open_special(const int index) {
    gamebook_open_special(book, index);
    moved(1);
}

void story_progress(gamebook_progress *progress) {
    gamebook_get_progress(book, progress);
}

int story_items(void) {
    return gamebook_items(book);
}

const char *story_item(const int index) {
    return gamebook_item(book, index);
}

void story_sound(void) {
    chime_tick();
    if (!sound_waiting) return;
    sound_waiting = 0;

    const gamebook_note *notes = NULL;
    const int count = gamebook_sound(book, &notes);
    if (config.settings.general.sound) chime_play(notes, count);
}
