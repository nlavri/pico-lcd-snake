#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#if DOOM_EP0172_NATIVE
enum { SOURCE_WIDTH = 480, SOURCE_HEIGHT = 320 };
#elif DOOM_EP0172_STREAM
enum { SOURCE_WIDTH = EP_RENDER_WIDTH, SOURCE_HEIGHT = EP_RENDER_WIDTH * 5 / 8 };
#elif DOOM_EP0172_384
enum { SOURCE_WIDTH = 384, SOURCE_HEIGHT = 240 };
#elif DOOM_EP0172_HIRES
enum { SOURCE_WIDTH = 352, SOURCE_HEIGHT = 220 };
#else
enum { SOURCE_WIDTH = 320, SOURCE_HEIGHT = 200 };
#endif

// In native panel order a contiguous run of pixels is a landscape column.
#if DOOM_EP0172_FULLSCREEN
enum { PANEL_COLUMNS = 480, PANEL_ROWS = 320, STORED_COLUMNS = SOURCE_WIDTH };
#else
enum { PANEL_COLUMNS = 400, PANEL_ROWS = 250 };
enum { STORED_COLUMNS = PANEL_COLUMNS };
#endif
typedef uint16_t panel_image_t[STORED_COLUMNS][PANEL_ROWS];

#if DOOM_EP0172_FULLSCREEN
static inline void panel_column_list(const uint16_t **addresses, panel_image_t image)
{
    for (unsigned x = 0; x < PANEL_COLUMNS; ++x) {
#if DOOM_EP0172_HIRES
        addresses[x] = image[(2 * x + 1) * SOURCE_WIDTH / (2 * PANEL_COLUMNS)];
#else
        addresses[x] = image[x * SOURCE_WIDTH / PANEL_COLUMNS];
#endif
    }
    addresses[PANEL_COLUMNS] = 0;
}
#endif

static inline unsigned panel_row(unsigned y)
{
#if DOOM_EP0172_HIRES
    // Put the nearest sample at each output pixel centre.
    return (y * PANEL_ROWS + SOURCE_HEIGHT / 2) / SOURCE_HEIGHT;
#else
    return y * PANEL_ROWS / SOURCE_HEIGHT;
#endif
}

static inline void panel_stage_line(panel_image_t image, const uint16_t *line,
                                    unsigned y)
{
#if DOOM_EP0172_FULLSCREEN
    // Scale only vertically here. The DMA list repeats columns.
    unsigned row = panel_row(y);
    bool twice = panel_row(y + 1) == row + 2;
    for (unsigned x = 0; x < STORED_COLUMNS; ++x) {
        uint16_t pixel = __builtin_bswap16(line[x]);
        image[x][row] = pixel;
        if (twice) image[x][row + 1] = pixel;
    }
#else
    unsigned row = y * 5 / 4;
    for (unsigned x = 0; x < PANEL_COLUMNS; ++x) {
        uint16_t pixel = __builtin_bswap16(line[x * 4 / 5]);
        image[x][row] = pixel;
        if ((y & 3u) == 3u) image[x][row + 1] = pixel;
    }
#endif
}

#if DOOM_EP0172_HIRES
// Average channels separately, masking their low bits before shifting.
static inline uint16_t panel_half(uint16_t a, uint16_t b)
{
    return (a & b) + (((a ^ b) & 0xf7deu) >> 1);
}

#if DOOM_EP0172_384
// The scene usually has no overlays above the status bar. Expand three
// palette indices straight to four pixels in each aligned DMA column,
// avoiding the intermediate RGB line and all reads of panel memory.
static inline void panel_stage_indexed(panel_image_t image, const uint8_t *src,
                                       const uint16_t *palette, unsigned y, bool smooth)
{
    unsigned row = y / 3 * 4;
    for (unsigned x = 0; x < SOURCE_WIDTH; ++x) {
        uint16_t a = palette[src[x]];
        uint16_t b = palette[src[SOURCE_WIDTH + x]];
        uint16_t c = palette[src[2 * SOURCE_WIDTH + x]];
        uint16_t ab = smooth ? panel_half(a, b) : b;
        uint16_t bc = smooth ? panel_half(b, c) : b;
        uint16_t pixels[4] = {__builtin_bswap16(a), __builtin_bswap16(ab),
                              __builtin_bswap16(bc), __builtin_bswap16(c)};
        memcpy(&image[x][row], pixels, sizeof(pixels));
    }
}

// Three source rows A,B,C become A, (A+B)/2, (B+C)/2, C. Keep B
// exact until C arrives, then replace the temporary sample in place.
static inline void panel_stage_smooth_line(panel_image_t image, const uint16_t *line,
                                           unsigned y)
{
    unsigned row = y / 3 * 4;
    switch (y % 3) {
    case 0:
        for (unsigned x = 0; x < STORED_COLUMNS; ++x)
            image[x][row] = __builtin_bswap16(line[x]);
        break;
    case 1:
        for (unsigned x = 0; x < STORED_COLUMNS; ++x) {
            uint16_t a = __builtin_bswap16(image[x][row]);
            image[x][row + 1] = __builtin_bswap16(panel_half(a, line[x]));
            image[x][row + 2] = __builtin_bswap16(line[x]);
        }
        break;
    case 2:
        for (unsigned x = 0; x < STORED_COLUMNS; ++x) {
            uint16_t b = __builtin_bswap16(image[x][row + 2]);
            image[x][row + 2] = __builtin_bswap16(panel_half(b, line[x]));
            image[x][row + 3] = __builtin_bswap16(line[x]);
        }
        break;
    }
}
#else
static inline uint16_t panel_quarter(uint16_t a, uint16_t b)
{
    // Round the inner average up to reduce bias toward black.
    return panel_half(a, (a | b) - (((a ^ b) & 0xf7deu) >> 1));
}

// Every 11 source rows become 16. Blend the six nearest boundary rows,
// keeping the centre source row dominant on both sides. The previous
// exact sample is already in panel memory, so no extra scanline is needed.
static inline void panel_stage_smooth_line(panel_image_t image, const uint16_t *line,
                                           unsigned y)
{
    unsigned phase = y % 11;
    unsigned row = panel_row(y);
    switch (phase) {
    case 1: case 3: case 5:
        for (unsigned x = 0; x < STORED_COLUMNS; ++x) {
            uint16_t prev = __builtin_bswap16(image[x][row - 1]);
            uint16_t pixel = line[x];
            uint16_t mix = phase == 5 ? panel_quarter(pixel, prev) : panel_half(pixel, prev);
            image[x][row] = __builtin_bswap16(mix);
            image[x][row + 1] = __builtin_bswap16(pixel);
        }
        break;
    case 6: case 8: case 10:
        for (unsigned x = 0; x < STORED_COLUMNS; ++x) {
            uint16_t prev = __builtin_bswap16(image[x][row - 1]);
            uint16_t pixel = line[x];
            uint16_t mix = phase == 6 ? panel_quarter(prev, pixel) : panel_half(prev, pixel);
            image[x][row - 1] = __builtin_bswap16(mix);
            image[x][row] = __builtin_bswap16(pixel);
        }
        break;
    default:
        panel_stage_line(image, line, y);
    }
}
#endif
#endif

// Leave space between the beam and writer at both ends of a transfer.
static inline bool panel_safe_start(unsigned previous, unsigned line)
{
    if (line <= previous || line - previous > 6) return false;
#if DOOM_EP0172_FULLSCREEN
    // The full transfer spans more than one refresh. Start early so the
    // next scan cannot catch up before DMA finishes the last column.
    return line >= 52 && line <= 94;
#else
    return line >= 160 && line <= 320;
#endif
}
