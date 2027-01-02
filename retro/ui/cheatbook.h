#pragma once

struct cheat_book_group {
    char name[192];
    int exclusive;
    int first;
    int count;
};

struct cheat_book_code {
    const char *name;
    const char *text;
    unsigned id;
    int group;
    int enabled;
};

void cheat_book_init(const char *rom_path, const char *content_stem);

int cheat_book_load(void);

int cheat_book_loaded(void);

int cheat_book_group_count(void);

const struct cheat_book_group *cheat_book_group_at(int index);

int cheat_book_code_count(void);

const struct cheat_book_code *cheat_book_code_at(int index);

void cheat_book_set(int index, int enabled);

int cheat_book_enabled_count(int group);
