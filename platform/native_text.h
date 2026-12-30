#pragma once

#include <string.h>
#include "platform/display.h"
#include "GUI_Paint.h"

// Called only for a native, unrotated RGB565 framebuffer. Validate the
// complete line before writing so the vendor fallback can start at x.
static inline bool draw_native_text(DisplaySurface *target, uint16_t x, uint16_t y,
    const char *text, const sFONT *face, DisplayColor foreground, DisplayColor background)
{
    if (background == FONT_BACKGROUND || y+face->Height > target->height ||
        x >= target->width || strlen(text) > (target->width-x)/face->Width)
        return false;
    for (const char *p=text; *p; p++)
        if (*p<' ' || *p>'~') return false;

    const uint16_t fg = __builtin_bswap16(foreground);
    const uint16_t bg = __builtin_bswap16(background);
    const int stride = (face->Width+7)/8;
    for (const char *p=text; *p; p++, x+=face->Width)
    {
        const uint8_t *bits = face->table + (*p-' ')*face->Height*stride;
        for (int j=0; j<face->Height; j++, bits+=stride)
        {
            uint16_t *dst = target->pixels+(y+j)*target->width+x;
            for (int i=0; i<face->Width; i++)
                dst[i] = (bits[i/8] & (0x80u >> (i%8))) ? fg : bg;
        }
    }
    return true;
}
