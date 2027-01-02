#pragma once

#define MEMORY_CHEAT_MARK '@'

void memory_cheats_clear(void);

int memory_cheats_add(const char *text);

void memory_cheats_apply(void);
