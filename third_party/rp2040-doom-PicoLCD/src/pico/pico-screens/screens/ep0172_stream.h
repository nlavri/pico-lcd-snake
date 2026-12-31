#pragma once
#include "ep0172_scan.h"

// SPI reads complete landscape columns in native panel order. All samples
// for a frame come from a single immutable indexed image and palette.
enum { EP_STRIP_COLS = 12, EP_STRIP_COUNT = PANEL_COLUMNS / EP_STRIP_COLS };
typedef struct {
    uint16_t hud_x[PANEL_COLUMNS];
#if !DOOM_EP0172_NATIVE
    uint16_t x[PANEL_COLUMNS];
    uint32_t row[PANEL_ROWS], smooth_row[PANEL_ROWS];
#endif
} ep_stream_map_t;

static inline void ep_stream_init(ep_stream_map_t *map)
{
    for (unsigned x = 0; x < PANEL_COLUMNS; ++x) {
#if !DOOM_EP0172_NATIVE
        map->x[x] = (2 * x + 1) * SOURCE_WIDTH / (2 * PANEL_COLUMNS);
#endif
        map->hud_x[x] = (SOURCE_WIDTH - 320) / 2 + (2 * x + 1) * 320 / (2 * PANEL_COLUMNS);
    }
#if !DOOM_EP0172_NATIVE
    for (unsigned y = 0; y < PANEL_ROWS; ++y) {
        unsigned pos = (2 * y + 1) * SOURCE_HEIGHT;
        unsigned row = pos / (2 * PANEL_ROWS);
        unsigned phase = pos % (2 * PANEL_ROWS);
        unsigned other = row;
        if (row < SOURCE_HEIGHT - 32) {
            if (phase < PANEL_ROWS / 2 && row) other--;
            if (phase > 3 * PANEL_ROWS / 2 && row + 1 < SOURCE_HEIGHT - 32) other++;
        }
        map->row[y] = row * SOURCE_WIDTH;
        map->smooth_row[y] = other * SOURCE_WIDTH;
    }
#endif
}

#if DOOM_EP0172_NATIVE
// Enlarge the outgoing or incoming HUD once before a melt, when the
// transition moves entire columns. Reading top to bottom is safe since
// every source row lies at or below its destination. Copy before widening.
static inline void ep_stream_expand_hud(uint8_t *image, const ep_stream_map_t *map)
{
    uint8_t line[320];
    for (unsigned y = 0; y < 48; ++y) {
        unsigned row = SOURCE_HEIGHT - 32 + (y * 2 + 1) / 3;
        memcpy(line, image + row * SOURCE_WIDTH + (SOURCE_WIDTH - 320) / 2, sizeof(line));
        uint8_t *out = image + (SOURCE_HEIGHT - 48 + y) * SOURCE_WIDTH;
        for (unsigned x = 0; x < PANEL_COLUMNS; ++x)
            out[x] = line[map->hud_x[x] - (SOURCE_WIDTH - 320) / 2];
    }
}
#endif

static inline void ep_stream_strip(uint16_t *out, const ep_stream_map_t *map,
                                    const uint8_t *src, const uint16_t *palette,
                                    unsigned strip, bool gameplay, bool smooth)
{
    for (unsigned i = 0; i < EP_STRIP_COLS; ++i) {
        unsigned x = strip * EP_STRIP_COLS + i;
        unsigned y = 0;
#if DOOM_EP0172_NATIVE
        (void)smooth;
        const uint8_t *col = src + x;
        unsigned scene_end = gameplay ? PANEL_ROWS - 48 : PANEL_ROWS;
        for (; y < scene_end; ++y)
            *out++ = __builtin_bswap16(palette[col[y * SOURCE_WIDTH]]);
        // The unscaled status bar lives in the last 32 canvas rows.
        for (; y < PANEL_ROWS; ++y) {
            unsigned row = SOURCE_HEIGHT - 32 + ((y - scene_end) * 2 + 1) / 3;
            *out++ = __builtin_bswap16(palette[src[row * SOURCE_WIDTH + map->hud_x[x]]]);
        }
#else
        const uint8_t *col = src + map->x[x];
        const uint8_t *hud = gameplay ? src + map->hud_x[x] : col;
        if (gameplay && smooth) {
            for (; y < panel_row(SOURCE_HEIGHT - 32); ++y) {
                unsigned row = map->row[y], other = map->smooth_row[y];
                uint16_t pixel = palette[col[row]];
                if (row != other) pixel = panel_half(pixel, palette[col[other]]);
                *out++ = __builtin_bswap16(pixel);
            }
        } else {
            for (; y < panel_row(SOURCE_HEIGHT - 32); ++y)
                *out++ = __builtin_bswap16(palette[col[map->row[y]]]);
        }
        for (; y < PANEL_ROWS; ++y)
            *out++ = __builtin_bswap16(palette[hud[map->row[y]]]);
#endif
    }
}
