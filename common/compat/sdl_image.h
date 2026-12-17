#pragma once

#include "sdl.h"

#if MU_SDL_MAJOR == 3
#include <SDL3_image/SDL_image.h>
#else
#include <SDL2/SDL_image.h>
#include "sdl2_image.h"
#endif
