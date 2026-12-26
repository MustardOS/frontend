#pragma once

#include <stdbool.h>

static inline bool mu_sdl2_ok(const int status) {
    return status == 0;
}

static inline bool mu_sdl2_done(void) {
    return true;
}

static inline bool mu_sdl2_nonzero(const int value) {
    return value != 0;
}

static inline bool mu_sdl2_positive(const int value) {
    return value > 0;
}

#define SDL_AddAtomicInt                    SDL_AtomicAdd
#define SDL_AddGamepadMapping               SDL_GameControllerAddMapping
#define SDL_AtomicInt                       SDL_atomic_t
#define SDL_BroadcastCondition              SDL_CondBroadcast
#define SDL_ClearAudioStream                SDL_AudioStreamClear
#define SDL_CloseGamepad                    SDL_GameControllerClose
#define SDL_CloseIO(...)                    mu_sdl2_ok(SDL_RWclose(__VA_ARGS__))
#define SDL_CloseJoystick                   SDL_JoystickClose
#define SDL_Condition                       SDL_cond
#define SDL_CreateCondition                 SDL_CreateCond
#define SDL_CreatePalette                   SDL_AllocPalette
#define SDL_DestroyAudioStream              SDL_FreeAudioStream
#define SDL_DestroyCondition                SDL_DestroyCond
#define SDL_DestroyPalette                  SDL_FreePalette
#define SDL_DestroySurface                  SDL_FreeSurface
#define SDL_EVENT_FINGER_DOWN               SDL_FINGERDOWN
#define SDL_EVENT_FINGER_MOTION             SDL_FINGERMOTION
#define SDL_EVENT_FINGER_UP                 SDL_FINGERUP
#define SDL_EVENT_FIRST                     SDL_FIRSTEVENT
#define SDL_EVENT_GAMEPAD_ADDED             SDL_CONTROLLERDEVICEADDED
#define SDL_EVENT_GAMEPAD_AXIS_MOTION       SDL_CONTROLLERAXISMOTION
#define SDL_EVENT_GAMEPAD_BUTTON_DOWN       SDL_CONTROLLERBUTTONDOWN
#define SDL_EVENT_GAMEPAD_BUTTON_UP         SDL_CONTROLLERBUTTONUP
#define SDL_EVENT_GAMEPAD_REMAPPED          SDL_CONTROLLERDEVICEREMAPPED
#define SDL_EVENT_GAMEPAD_REMOVED           SDL_CONTROLLERDEVICEREMOVED
#define SDL_EVENT_JOYSTICK_ADDED            SDL_JOYDEVICEADDED
#define SDL_EVENT_JOYSTICK_AXIS_MOTION      SDL_JOYAXISMOTION
#define SDL_EVENT_JOYSTICK_BUTTON_DOWN      SDL_JOYBUTTONDOWN
#define SDL_EVENT_JOYSTICK_BUTTON_UP        SDL_JOYBUTTONUP
#define SDL_EVENT_JOYSTICK_HAT_MOTION       SDL_JOYHATMOTION
#define SDL_EVENT_JOYSTICK_REMOVED          SDL_JOYDEVICEREMOVED
#define SDL_EVENT_KEY_DOWN                  SDL_KEYDOWN
#define SDL_EVENT_KEY_UP                    SDL_KEYUP
#define SDL_EVENT_LAST                      SDL_LASTEVENT
#define SDL_EVENT_MOUSE_BUTTON_DOWN         SDL_MOUSEBUTTONDOWN
#define SDL_EVENT_MOUSE_BUTTON_UP           SDL_MOUSEBUTTONUP
#define SDL_EVENT_MOUSE_MOTION              SDL_MOUSEMOTION
#define SDL_EVENT_MOUSE_WHEEL               SDL_MOUSEWHEEL
#define SDL_EVENT_QUIT                      SDL_QUIT
#define SDL_EVENT_TEXT_INPUT                SDL_TEXTINPUT
#define SDL_EVENT_USER                      SDL_USEREVENT
#define SDL_FillSurfaceRect(...)            mu_sdl2_ok(SDL_FillRect(__VA_ARGS__))
#define SDL_FlipMode                        SDL_RendererFlip
#define SDL_FlushRenderer(...)              mu_sdl2_ok(SDL_RenderFlush(__VA_ARGS__))
#define SDL_GAMEPAD_AXIS_COUNT              SDL_CONTROLLER_AXIS_MAX
#define SDL_GAMEPAD_AXIS_LEFTX              SDL_CONTROLLER_AXIS_LEFTX
#define SDL_GAMEPAD_AXIS_LEFTY              SDL_CONTROLLER_AXIS_LEFTY
#define SDL_GAMEPAD_AXIS_LEFT_TRIGGER       SDL_CONTROLLER_AXIS_TRIGGERLEFT
#define SDL_GAMEPAD_AXIS_RIGHTX             SDL_CONTROLLER_AXIS_RIGHTX
#define SDL_GAMEPAD_AXIS_RIGHTY             SDL_CONTROLLER_AXIS_RIGHTY
#define SDL_GAMEPAD_AXIS_RIGHT_TRIGGER      SDL_CONTROLLER_AXIS_TRIGGERRIGHT
#define SDL_GAMEPAD_BINDTYPE_NONE           SDL_CONTROLLER_BINDTYPE_NONE
#define SDL_GAMEPAD_BUTTON_BACK             SDL_CONTROLLER_BUTTON_BACK
#define SDL_GAMEPAD_BUTTON_COUNT            SDL_CONTROLLER_BUTTON_MAX
#define SDL_GAMEPAD_BUTTON_DPAD_DOWN        SDL_CONTROLLER_BUTTON_DPAD_DOWN
#define SDL_GAMEPAD_BUTTON_DPAD_LEFT        SDL_CONTROLLER_BUTTON_DPAD_LEFT
#define SDL_GAMEPAD_BUTTON_DPAD_RIGHT       SDL_CONTROLLER_BUTTON_DPAD_RIGHT
#define SDL_GAMEPAD_BUTTON_DPAD_UP          SDL_CONTROLLER_BUTTON_DPAD_UP
#define SDL_GAMEPAD_BUTTON_EAST             SDL_CONTROLLER_BUTTON_B
#define SDL_GAMEPAD_BUTTON_GUIDE            SDL_CONTROLLER_BUTTON_GUIDE
#define SDL_GAMEPAD_BUTTON_LEFT_SHOULDER    SDL_CONTROLLER_BUTTON_LEFTSHOULDER
#define SDL_GAMEPAD_BUTTON_LEFT_STICK       SDL_CONTROLLER_BUTTON_LEFTSTICK
#define SDL_GAMEPAD_BUTTON_NORTH            SDL_CONTROLLER_BUTTON_Y
#define SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER   SDL_CONTROLLER_BUTTON_RIGHTSHOULDER
#define SDL_GAMEPAD_BUTTON_RIGHT_STICK      SDL_CONTROLLER_BUTTON_RIGHTSTICK
#define SDL_GAMEPAD_BUTTON_SOUTH            SDL_CONTROLLER_BUTTON_A
#define SDL_GAMEPAD_BUTTON_START            SDL_CONTROLLER_BUTTON_START
#define SDL_GAMEPAD_BUTTON_WEST             SDL_CONTROLLER_BUTTON_X
#define SDL_GL_DestroyContext               SDL_GL_DeleteContext
#define SDL_GL_GetAttribute(...)            mu_sdl2_ok(SDL_GL_GetAttribute(__VA_ARGS__))
#define SDL_GL_MakeCurrent(...)             mu_sdl2_ok(SDL_GL_MakeCurrent(__VA_ARGS__))
#define SDL_GL_SetAttribute(...)            mu_sdl2_ok(SDL_GL_SetAttribute(__VA_ARGS__))
#define SDL_GL_SetSwapInterval(...)         mu_sdl2_ok(SDL_GL_SetSwapInterval(__VA_ARGS__))
#define SDL_Gamepad                         SDL_GameController
#define SDL_GamepadAxis                     SDL_GameControllerAxis
#define SDL_GamepadButton                   SDL_GameControllerButton
#define SDL_GetAtomicInt                    SDL_AtomicGet
#define SDL_GetAudioStreamAvailable         SDL_AudioStreamAvailable
#define SDL_GetAudioStreamData              SDL_AudioStreamGet
#define SDL_GetCurrentRenderOutputSize(...) mu_sdl2_ok(SDL_GetRendererOutputSize(__VA_ARGS__))
#define SDL_GetGamepadJoystick              SDL_GameControllerGetJoystick
#define SDL_GetGamepadMapping               SDL_GameControllerMapping
#define SDL_GetGamepadMappingForGUID        SDL_GameControllerMappingForGUID
#define SDL_GetGamepadName                  SDL_GameControllerName
#define SDL_GetJoystickGUID                 SDL_JoystickGetGUID
#define SDL_GetJoystickID                   SDL_JoystickInstanceID
#define SDL_GetJoystickName                 SDL_JoystickName
#define SDL_GetJoystickPath                 SDL_JoystickPath
#define SDL_GetNumJoystickAxes              SDL_JoystickNumAxes
#define SDL_GetNumJoystickButtons           SDL_JoystickNumButtons
#define SDL_GetNumJoystickHats              SDL_JoystickNumHats
#define SDL_GetNumLogicalCPUCores           SDL_GetCPUCount
#define SDL_GetRectIntersection             SDL_IntersectRect
#define SDL_GetRenderClipRect               SDL_RenderGetClipRect
#define SDL_GetRenderDrawBlendMode(...)     mu_sdl2_ok(SDL_GetRenderDrawBlendMode(__VA_ARGS__))
#define SDL_GetRenderDrawColor(...)         mu_sdl2_ok(SDL_GetRenderDrawColor(__VA_ARGS__))
#define SDL_GetRenderViewport               SDL_RenderGetViewport
#define SDL_GetTextureAlphaMod(...)         mu_sdl2_ok(SDL_GetTextureAlphaMod(__VA_ARGS__))
#define SDL_GetTextureBlendMode(...)        mu_sdl2_ok(SDL_GetTextureBlendMode(__VA_ARGS__))
#define SDL_GetTextureColorMod(...)         mu_sdl2_ok(SDL_GetTextureColorMod(__VA_ARGS__))
#define SDL_GetTextureScaleMode(...)        mu_sdl2_ok(SDL_GetTextureScaleMode(__VA_ARGS__))
#define SDL_INIT_GAMEPAD                    SDL_INIT_GAMECONTROLLER
#define SDL_IOFromConstMem                  SDL_RWFromConstMem
#define SDL_IOFromFile                      SDL_RWFromFile
#define SDL_IOFromMem                       SDL_RWFromMem
#define SDL_IOStream                        SDL_RWops
#define SDL_Init(...)                       mu_sdl2_ok(SDL_Init(__VA_ARGS__))
#define SDL_InitSubSystem(...)              mu_sdl2_ok(SDL_InitSubSystem(__VA_ARGS__))
#define SDL_LockSpinlock                    SDL_AtomicLock
#define SDL_LockTexture(...)                mu_sdl2_ok(SDL_LockTexture(__VA_ARGS__))
#define SDL_Mutex                           SDL_mutex
#define SDL_PutAudioStreamData(...)         mu_sdl2_ok(SDL_AudioStreamPut(__VA_ARGS__))
#define SDL_RectsEqual                      SDL_RectEquals
#define SDL_RenderClear(...)                mu_sdl2_ok(SDL_RenderClear(__VA_ARGS__))
#define SDL_RenderClipEnabled               SDL_RenderIsClipEnabled
#define SDL_RumbleJoystick(...)             mu_sdl2_ok(SDL_JoystickRumble(__VA_ARGS__))
#define SDL_SCALEMODE_LINEAR                SDL_ScaleModeLinear
#define SDL_SCALEMODE_NEAREST               SDL_ScaleModeNearest
#define SDL_SCANCODE_COUNT                  SDL_NUM_SCANCODES
#define SDL_SeekIO                          SDL_RWseek
#define SDL_SetAtomicInt                    SDL_AtomicSet
#define SDL_SetCurrentThreadPriority(...)   mu_sdl2_ok(SDL_SetThreadPriority(__VA_ARGS__))
#define SDL_SetPaletteColors(...)           mu_sdl2_ok(SDL_SetPaletteColors(__VA_ARGS__))
#define SDL_SetRenderClipRect(...)          mu_sdl2_ok(SDL_RenderSetClipRect(__VA_ARGS__))
#define SDL_SetRenderDrawBlendMode(...)     mu_sdl2_ok(SDL_SetRenderDrawBlendMode(__VA_ARGS__))
#define SDL_SetRenderDrawColor(...)         mu_sdl2_ok(SDL_SetRenderDrawColor(__VA_ARGS__))
#define SDL_SetRenderTarget(...)            mu_sdl2_ok(SDL_SetRenderTarget(__VA_ARGS__))
#define SDL_SetRenderVSync(...)             mu_sdl2_ok(SDL_RenderSetVSync(__VA_ARGS__))
#define SDL_SetRenderViewport(...)          mu_sdl2_ok(SDL_RenderSetViewport(__VA_ARGS__))
#define SDL_SetSurfaceAlphaMod(...)         mu_sdl2_ok(SDL_SetSurfaceAlphaMod(__VA_ARGS__))
#define SDL_SetSurfaceBlendMode(...)        mu_sdl2_ok(SDL_SetSurfaceBlendMode(__VA_ARGS__))
#define SDL_SetSurfaceColorKey(...)         mu_sdl2_ok(SDL_SetColorKey(__VA_ARGS__))
#define SDL_SetSurfacePalette(...)          mu_sdl2_ok(SDL_SetSurfacePalette(__VA_ARGS__))
#define SDL_SetTextureAlphaMod(...)         mu_sdl2_ok(SDL_SetTextureAlphaMod(__VA_ARGS__))
#define SDL_SetTextureBlendMode(...)        mu_sdl2_ok(SDL_SetTextureBlendMode(__VA_ARGS__))
#define SDL_SetTextureColorMod(...)         mu_sdl2_ok(SDL_SetTextureColorMod(__VA_ARGS__))
#define SDL_SetTextureScaleMode(...)        mu_sdl2_ok(SDL_SetTextureScaleMode(__VA_ARGS__))
#define SDL_SignalCondition                 SDL_CondSignal
#define SDL_StringToGUID                    SDL_JoystickGetGUIDFromString
#define SDL_UnlockSpinlock                  SDL_AtomicUnlock
#define SDL_UpdateJoysticks                 SDL_JoystickUpdate
#define SDL_UpdateTexture(...)              mu_sdl2_ok(SDL_UpdateTexture(__VA_ARGS__))
#define SDL_UpdateYUVTexture(...)           mu_sdl2_ok(SDL_UpdateYUVTexture(__VA_ARGS__))
#define SDL_WINDOW_HIGH_PIXEL_DENSITY       SDL_WINDOW_ALLOW_HIGHDPI
#define SDL_WaitCondition                   SDL_CondWait

#define SDL_PollEvent(event)                                    mu_sdl2_nonzero(SDL_PollEvent(event))
#define SDL_WaitEventTimeout(event, timeout)                    mu_sdl2_nonzero(SDL_WaitEventTimeout(event, timeout))
#define SDL_PushEvent(event)                                    mu_sdl2_positive(SDL_PushEvent(event))
#define SDL_HideCursor()                                        mu_sdl2_positive(SDL_ShowCursor(SDL_DISABLE) + 1)
#define SDL_AddGamepadMappingsFromFile(file)                    SDL_GameControllerAddMappingsFromFile(file)
#define SDL_BlitSurfaceScaled(src, srcrect, dst, dstrect, mode) mu_sdl2_ok(SDL_BlitScaled(src, srcrect, dst, dstrect))
#define SDL_ConvertSurface(surface, format)                     SDL_ConvertSurfaceFormat(surface, format, 0)

static inline bool mu_sdl2_frect_to_rect(const SDL_FRect *in, SDL_Rect *out) {
    if (!in) return false;
    out->x = (int) in->x;
    out->y = (int) in->y;
    out->w = (int) in->w;
    out->h = (int) in->h;
    return true;
}

static inline bool mu_sdl2_render_texture(
    SDL_Renderer *renderer, SDL_Texture *texture, const SDL_FRect *srcrect, const SDL_FRect *dstrect
) {
    SDL_Rect src;
    return SDL_RenderCopyF(renderer, texture, mu_sdl2_frect_to_rect(srcrect, &src) ? &src : NULL, dstrect) == 0;
}
#define SDL_RenderTexture mu_sdl2_render_texture

static inline bool mu_sdl2_render_texture_rotated(
    SDL_Renderer *renderer, SDL_Texture *texture, const SDL_FRect *srcrect, const SDL_FRect *dstrect, double angle,
    const SDL_FPoint *center, SDL_RendererFlip flip
) {
    SDL_Rect src;
    return SDL_RenderCopyExF(
               renderer, texture, mu_sdl2_frect_to_rect(srcrect, &src) ? &src : NULL, dstrect, angle, center, flip
           )
           == 0;
}
#define SDL_RenderTextureRotated mu_sdl2_render_texture_rotated

#define SDL_RenderLine(renderer, x1, y1, x2, y2)    mu_sdl2_ok(SDL_RenderDrawLineF(renderer, x1, y1, x2, y2))
#define SDL_RenderLines(renderer, points, count)    mu_sdl2_ok(SDL_RenderDrawLinesF(renderer, points, count))
#define SDL_RenderPoint(renderer, x, y)             mu_sdl2_ok(SDL_RenderDrawPointF(renderer, x, y))
#define SDL_RenderRect(renderer, rect)              mu_sdl2_ok(SDL_RenderDrawRectF(renderer, rect))
#define SDL_RenderFillRect(renderer, rect)          mu_sdl2_ok(SDL_RenderFillRectF(renderer, rect))
#define SDL_RenderFillRects(renderer, rects, count) mu_sdl2_ok(SDL_RenderFillRectsF(renderer, rects, count))
#define SDL_GetTicks                                SDL_GetTicks64

#define MU_JOYSTICK_NONE (-1)

#define gaxis   caxis
#define gbutton cbutton
#define gdevice cdevice

#define MU_KEY_SCANCODE(event) ((event)->keysym.scancode)
#define MU_KEY_SYM(event)      ((event)->keysym.sym)
#define MU_KEY_MOD(event)      ((event)->keysym.mod)

#define SDL_KMOD_NONE   KMOD_NONE
#define SDL_KMOD_LSHIFT KMOD_LSHIFT
#define SDL_KMOD_RSHIFT KMOD_RSHIFT
#define SDL_KMOD_LCTRL  KMOD_LCTRL
#define SDL_KMOD_RCTRL  KMOD_RCTRL
#define SDL_KMOD_LALT   KMOD_LALT
#define SDL_KMOD_RALT   KMOD_RALT
#define SDL_KMOD_SHIFT  KMOD_SHIFT
#define SDL_KMOD_CAPS   KMOD_CAPS
#define SDL_KMOD_CTRL   KMOD_CTRL
#define SDL_KMOD_ALT    KMOD_ALT
#define SDL_KMOD_GUI    KMOD_GUI
#define SDL_KMOD_NUM    KMOD_NUM
#define SDLK_A          SDLK_a
#define SDLK_Z          SDLK_z

static inline int mu_sdl2_joystick_index(SDL_JoystickID id) {
    const int count = SDL_NumJoysticks();
    for (int i = 0; i < count; i++) {
        if (SDL_JoystickGetDeviceInstanceID(i) == id) return i;
    }
    return -1;
}

static inline SDL_JoystickID *mu_sdl2_get_joysticks(int *count) {
    const int total = SDL_NumJoysticks();
    SDL_JoystickID *ids = (SDL_JoystickID *) SDL_malloc(sizeof(*ids) * (size_t) (total > 0 ? total + 1 : 1));
    int found = 0;
    if (ids) {
        for (int i = 0; i < total; i++) {
            const SDL_JoystickID id = SDL_JoystickGetDeviceInstanceID(i);
            if (id >= 0) ids[found++] = id;
        }
        ids[found] = 0;
    }
    if (count) *count = found;
    return ids;
}

#define SDL_GetJoysticks(count)               mu_sdl2_get_joysticks(count)
#define SDL_IsGamepad(id)                     (SDL_IsGameController(mu_sdl2_joystick_index(id)) == SDL_TRUE)
#define SDL_OpenGamepad(id)                   SDL_GameControllerOpen(mu_sdl2_joystick_index(id))
#define SDL_OpenJoystick(id)                  SDL_JoystickOpen(mu_sdl2_joystick_index(id))
#define SDL_GetJoystickNameForID(id)          SDL_JoystickNameForIndex(mu_sdl2_joystick_index(id))
#define SDL_GetJoystickGUIDForID(id)          SDL_JoystickGetDeviceGUID(mu_sdl2_joystick_index(id))
#define SDL_SetGamepadEventsEnabled(enabled)  ((void) SDL_GameControllerEventState((enabled) ? SDL_ENABLE : SDL_IGNORE))
#define SDL_SetJoystickEventsEnabled(enabled) ((void) SDL_JoystickEventState((enabled) ? SDL_ENABLE : SDL_IGNORE))
#define SDL_GamepadHasAxis(gamepad, axis)     (SDL_GameControllerHasAxis(gamepad, axis) == SDL_TRUE)

#undef SDL_BlitSurface
#define SDL_BlitSurface(...)              mu_sdl2_ok(SDL_UpperBlit(__VA_ARGS__))
#define SDL_RenderGeometry(...)           mu_sdl2_ok(SDL_RenderGeometry(__VA_ARGS__))
#define SDL_RenderPresent(renderer)       (SDL_RenderPresent(renderer), mu_sdl2_done())
#define SDL_GL_SwapWindow(window)         (SDL_GL_SwapWindow(window), mu_sdl2_done())
#define SDL_GetWindowSize(window, w, h)   (SDL_GetWindowSize(window, w, h), mu_sdl2_done())
#define SDL_SetWindowTitle(window, title) (SDL_SetWindowTitle(window, title), mu_sdl2_done())
#define SDL_StartTextInput(window)        ((void) (window), SDL_StartTextInput(), mu_sdl2_done())
#define SDL_StopTextInput(window)         ((void) (window), SDL_StopTextInput(), mu_sdl2_done())
#define SDL_GL_GetSwapInterval(interval)  (*(interval) = SDL_GL_GetSwapInterval(), mu_sdl2_done())

#define SDL_DisplayID           int
#define SDL_GetPrimaryDisplay() 0
#define SDL_GetDisplayForWindow SDL_GetWindowDisplayIndex

static inline const SDL_DisplayMode *mu_sdl2_display_mode(int display, int desktop) {
    static SDL_DisplayMode mode;
    const int status = desktop ? SDL_GetDesktopDisplayMode(display, &mode) : SDL_GetCurrentDisplayMode(display, &mode);
    return status == 0 ? &mode : NULL;
}

#define SDL_GetCurrentDisplayMode(display) mu_sdl2_display_mode(display, 0)
#define SDL_GetDesktopDisplayMode(display) mu_sdl2_display_mode(display, 1)

#define SDL_IO_SEEK_SET                 RW_SEEK_SET
#define SDL_IO_SEEK_CUR                 RW_SEEK_CUR
#define SDL_IO_SEEK_END                 RW_SEEK_END
#define SDL_ReadIO(context, ptr, size)  SDL_RWread(context, ptr, 1, size)
#define SDL_WriteIO(context, ptr, size) SDL_RWwrite(context, ptr, 1, size)
#define SDL_ReadU32LE(context, value)   (*(value) = SDL_ReadLE32(context), mu_sdl2_done())

#define SDL_StretchSurface(src, srcrect, dst, dstrect, mode)                                                           \
    mu_sdl2_ok(                                                                                                        \
        (mode) == SDL_SCALEMODE_LINEAR ? SDL_SoftStretchLinear(src, srcrect, dst, dstrect)                             \
                                       : SDL_SoftStretch(src, srcrect, dst, dstrect)                                   \
    )

#define MU_WINDOW_FULLSCREEN_DESKTOP         SDL_WINDOW_FULLSCREEN_DESKTOP
#define MU_RENDER_TARGET_SUPPORTED(renderer) (SDL_RenderTargetSupported(renderer) == SDL_TRUE)

#define SDL_SOFTWARE_RENDERER "software"

static inline SDL_Renderer *mu_sdl2_create_renderer(SDL_Window *window, const char *name) {
    SDL_SetHint(SDL_HINT_RENDER_BATCHING, "1");
    if (name && SDL_strcmp(name, SDL_SOFTWARE_RENDERER) == 0)
        return SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
    return SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED);
}

static inline const char *mu_sdl2_renderer_name(SDL_Renderer *renderer) {
    SDL_RendererInfo info;
    return renderer && SDL_GetRendererInfo(renderer, &info) == 0 ? info.name : NULL;
}

static inline int mu_renderer_max_texture_size(SDL_Renderer *renderer) {
    SDL_RendererInfo info;
    return renderer && SDL_GetRendererInfo(renderer, &info) == 0 ? info.max_texture_width : 0;
}

static inline int mu_sdl2_set_default_scale_mode(SDL_Renderer *renderer, SDL_ScaleMode mode) {
    (void) renderer;
    return SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, mode == SDL_ScaleModeNearest ? "0" : "1") == SDL_TRUE;
}

#define SDL_CreateRenderer(window, name)               mu_sdl2_create_renderer(window, name)
#define SDL_GetRendererName(renderer)                  mu_sdl2_renderer_name(renderer)
#define SDL_SetDefaultTextureScaleMode(renderer, mode) mu_sdl2_set_default_scale_mode(renderer, mode)
#define SDL_CreateWindow(title, w, h, flags)                                                                           \
    SDL_CreateWindow(title, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, w, h, flags)

#define mu_texture_query(texture, format, access, w, h) mu_sdl2_ok(SDL_QueryTexture(texture, format, access, w, h))

static inline bool mu_renderer_has_format(SDL_Renderer *renderer, const Uint32 format) {
    SDL_RendererInfo info;
    if (SDL_GetRendererInfo(renderer, &info) != 0) return false;
    for (Uint32 i = 0; i < info.num_texture_formats; i++)
        if (info.texture_formats[i] == format) return true;
    return false;
}

static inline bool mu_gl_bind_texture(SDL_Texture *texture, mu_gl_bind_fn bind, float *texw, float *texh) {
    (void) bind;
    return SDL_GL_BindTexture(texture, texw, texh) == 0;
}

static inline void mu_gl_unbind_texture(SDL_Texture *texture, mu_gl_bind_fn bind) {
    (void) bind;
    SDL_GL_UnbindTexture(texture);
}

#define SDL_CreateSurface(w, h, format) SDL_CreateRGBSurfaceWithFormat(0, w, h, SDL_BITSPERPIXEL(format), format)
#define SDL_CreateSurfaceFrom(w, h, format, pixels, pitch)                                                             \
    SDL_CreateRGBSurfaceWithFormatFrom(pixels, w, h, SDL_BITSPERPIXEL(format), pitch, format)
#define SDL_GetPixelFormatForMasks SDL_MasksToPixelFormatEnum

#define mu_joystick_count() SDL_NumJoysticks()

#define SDL_AUDIO_F32LE AUDIO_F32LSB
#define SDL_AUDIO_S16   AUDIO_S16SYS

#define SDL_CreateAudioStream(src, dst)                                                                                \
    SDL_NewAudioStream((src)->format, (src)->channels, (src)->freq, (dst)->format, (dst)->channels, (dst)->freq)

static inline bool mu_sdl2_convert_audio_samples(
    const SDL_AudioSpec *src, const Uint8 *data, int len, const SDL_AudioSpec *dst, Uint8 **out, int *out_len
) {
    SDL_AudioCVT cvt;
    const int build =
        SDL_BuildAudioCVT(&cvt, src->format, src->channels, src->freq, dst->format, dst->channels, dst->freq);
    if (build < 0) return false;
    cvt.len = len;
    cvt.buf = (Uint8 *) SDL_malloc((size_t) len * (size_t) cvt.len_mult);
    if (!cvt.buf) return false;
    SDL_memcpy(cvt.buf, data, (size_t) len);
    if (build == 0) {
        cvt.len_cvt = len;
    } else if (SDL_ConvertAudio(&cvt) != 0) {
        SDL_free(cvt.buf);
        return false;
    }
    *out = cvt.buf;
    *out_len = cvt.len_cvt;
    return true;
}

#define SDL_ConvertAudioSamples mu_sdl2_convert_audio_samples

#define mu_vertex_colour(...) (__VA_ARGS__)
#define mu_draw_colour(renderer, colour)                                                                               \
    SDL_SetRenderDrawColor(renderer, (colour).r, (colour).g, (colour).b, (colour).a)
#define mu_render_read_pixels(renderer, rect, format, pixels, pitch)                                                   \
    mu_sdl2_ok(SDL_RenderReadPixels(renderer, rect, format, pixels, pitch))
#define SDL_MapSurfaceRGBA(surface, r, g, b, a) SDL_MapRGBA((surface)->format, r, g, b, a)

static inline SDL_BlendMode mu_premultiplied_blend(void) {
    return SDL_ComposeCustomBlendMode(
        SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD, SDL_BLENDFACTOR_ONE,
        SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD
    );
}

#include <SDL2/SDL_syswm.h>

static inline int mu_window_drm_fd(SDL_Window *window) {
#if defined(SDL_VIDEO_DRIVER_KMSDRM)
    SDL_SysWMinfo info;
    SDL_VERSION(&info.version);
    if (!SDL_GetWindowWMInfo(window, &info) || info.subsystem != SDL_SYSWM_KMSDRM) return -1;
    return info.info.kmsdrm.drm_fd;
#else
    (void) window;
    return -1;
#endif
}
