#pragma once

#include "engine/gamebook.h"

void chime_play(const gamebook_note *notes, int count);

void chime_tick(void);

void chime_stop(void);
