#pragma once

#include "engine/document.h"
#include "engine/gamebook.h"
#include "settings.h"

gamebook_status story_open(const char *path);

void story_close(void);

int story_active(void);

const char *story_title(void);

int story_layout(doc_engine *doc, int width, int height, const reader_settings *settings);

void story_show_screen(doc_engine *doc, int page, int from_end);

const doc_link *story_choice(void);

int story_move(int delta);

int story_take(int last_page);

int story_passes(void);

int story_back(void);

void story_restart(void);

int story_place(void);

void story_save(int place);

int story_has_specials(void);

int story_toc(doc_toc_entry **entries);

void story_open_special(int index);

void story_progress(gamebook_progress *progress);

int story_items(void);

const char *story_item(int index);

void story_sound(void);
