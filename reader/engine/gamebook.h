#pragma once

#include <stddef.h>

#define GAMEBOOK_CHOICE_MAX 8
#define GAMEBOOK_NOTE_MAX   16
#define GAMEBOOK_LINK       "choice:"

typedef struct gamebook gamebook;

typedef enum {
    gamebook_opened,
    gamebook_unreadable,
    gamebook_too_new,
} gamebook_status;

typedef struct {
    const char *next;
    const char *again;
    const char *back;
    const char *death;
    const char *victory;
    const char *gained;
    const char *lost;
    const char *decisions;
    const char *score;
    const char *endings;
} gamebook_words;

typedef struct {
    int width;
    int height;
    int text_size;
    int dark;
    int choices_apart;
} gamebook_look;

typedef struct {
    char name[24];
    unsigned char *data;
    size_t size;
} gamebook_asset;

typedef struct {
    int from;
    int to;
    int length;
} gamebook_note;

typedef struct {
    int decisions;
    int score;
    int best;
    int found;
    int endings;
} gamebook_progress;

int gamebook_supported(const char *path);

gamebook *gamebook_open(const char *path, const char *save_path, const gamebook_words *words, gamebook_status *status);

void gamebook_close(gamebook *book);

const char *gamebook_title(const gamebook *book);

const char *gamebook_page(gamebook *book, const gamebook_look *look, size_t *size);

int gamebook_assets(const gamebook *book, const gamebook_asset **assets);

int gamebook_choices(const gamebook *book);

int gamebook_choice_open(const gamebook *book, int choice);

int gamebook_choice_hidden(const gamebook *book);

int gamebook_choose(gamebook *book, int choice);

int gamebook_sound(const gamebook *book, const gamebook_note **notes);

int gamebook_back(gamebook *book);

void gamebook_restart(gamebook *book);

int gamebook_specials(const gamebook *book);

const char *gamebook_special_title(const gamebook *book, int index);

void gamebook_open_special(gamebook *book, int index);

int gamebook_items(const gamebook *book);

const char *gamebook_item(const gamebook *book, int index);

void gamebook_get_progress(const gamebook *book, gamebook_progress *progress);

int gamebook_place(const gamebook *book);

void gamebook_set_place(gamebook *book, int place);

int gamebook_save(gamebook *book);
