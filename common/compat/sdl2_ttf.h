#pragma once

#define TTF_Init()                        mu_sdl2_ok(TTF_Init())
#define TTF_SetFontOutline(font, outline) (TTF_SetFontOutline(font, outline), mu_sdl2_done())

#define TTF_RenderText_Blended(font, text, length, fg) ((void) (length), TTF_RenderUTF8_Blended(font, text, fg))
#define TTF_RenderText_Blended_Wrapped(font, text, length, fg, wrap)                                                   \
    ((void) (length), TTF_RenderUTF8_Blended_Wrapped(font, text, fg, wrap))
#define TTF_GetStringSize(font, text, length, w, h) ((void) (length), mu_sdl2_ok(TTF_SizeUTF8(font, text, w, h)))
#define TTF_GetFontLineSkip                         TTF_FontLineSkip
#define TTF_GetFontHeight                           TTF_FontHeight
#define TTF_SetFontWrapAlignment                    TTF_SetFontWrappedAlign
#define TTF_HORIZONTAL_ALIGN_LEFT                   TTF_WRAPPED_ALIGN_LEFT
#define TTF_HORIZONTAL_ALIGN_CENTER                 TTF_WRAPPED_ALIGN_CENTER
#define TTF_HORIZONTAL_ALIGN_RIGHT                  TTF_WRAPPED_ALIGN_RIGHT
#define mu_ttf_open_font_index(file, size, face)    TTF_OpenFontIndex(file, (int) (size), face)

static inline bool mu_sdl2_ttf_measure(TTF_Font *font, const char *text, int max_width, int *width, size_t *bytes) {
    int extent = 0;
    int count = 0;
    if (TTF_MeasureUTF8(font, text, max_width, &extent, &count) != 0) return false;
    const unsigned char *p = (const unsigned char *) text;
    size_t i = 0;
    while (p[i] && count > 0) {
        i++;
        while ((p[i] & 0xC0) == 0x80)
            i++;
        count--;
    }
    if (width) *width = extent;
    if (bytes) *bytes = i;
    return true;
}

#define TTF_MeasureString(font, text, length, max_width, width, bytes)                                                 \
    ((void) (length), mu_sdl2_ttf_measure(font, text, max_width, width, bytes))
