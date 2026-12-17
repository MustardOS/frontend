#pragma once

#include "sdl.h"

#if MU_SDL_MAJOR == 3
#include <SDL3_mixer/SDL_mixer.h>
#else
#include <SDL2/SDL_mixer.h>
#include "sdl2_mixer.h"
#endif
