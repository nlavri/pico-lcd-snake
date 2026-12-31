#include <assert.h>
#include <stdint.h>
#include <stddef.h>

#include "../third_party/rp2040-doom-PicoLCD/src/pico/ep0172/buttons.h"
#include "../third_party/rp2040-doom-PicoLCD/src/pico/ep0172/weapon_scale.h"
#include "../third_party/rp2040-doom-PicoLCD/src/pico/ep0172/display_settings.h"

#include "../third_party/rp2040-doom-PicoLCD/src/pico/ep0172/color.h"

#include "../third_party/rp2040-doom-PicoLCD/src/pico/pico-screens/screens/ep0172_scan.h"

static panel_image_t image;

static void test_buttons(void)
{
    ep0172_button_t b = {0};
    assert(ep0172_button_update(&b, true, false, 1) == EP_IDLE);
    assert(ep0172_button_update(&b, false, false, 400000) == EP_WEAPON);
    assert(ep0172_button_update(&b, false, false, 400001) == EP_IDLE);
    assert(ep0172_button_update(&b, true, false, 500000) == EP_IDLE);
    assert(ep0172_button_update(&b, true, false, 900000) == EP_USE);
    assert(ep0172_button_update(&b, true, false, 1900000) == EP_IDLE);
    assert(ep0172_button_update(&b, false, false, 2000000) == EP_IDLE);
    assert(ep0172_button_update(&b, true, false, 2100000) == EP_IDLE);
    assert(ep0172_button_update(&b, true, true, 2200000) == EP_IDLE);
    assert(ep0172_button_update(&b, true, false, 2700000) == EP_IDLE);
    assert(ep0172_button_update(&b, false, false, 2800000) == EP_IDLE);
    assert(ep0172_button_update(&b, true, false, UINT32_MAX - 100000) == EP_IDLE);
    assert(ep0172_button_update(&b, false, false, 300000) == EP_USE);
}

static void test_weapon_edges(void)
{
    // Sweep fractional bobbing and raised/lowered positions. The decoder
    // must reach this texel on the first covered row and never before it.
    const int widths[] = {352, 384, 416, 480, 480};
    for (unsigned i = 0; i < sizeof(widths)/sizeof(widths[0]); ++i) {
        int width = widths[i];
        int step = 65536 * 320 / width;
        int center = i == 4 ? 136 : (width * 5 / 8 - 32) / 2;
        for (int origin = -120 * 65536; origin <= 100 * 65536; origin += 7919) {
            int packed = (origin >> 7) * 128;
            for (int texel = 0; texel <= 255; ++texel) {
                int row = ep0172_weapon_edge(texel, origin, step, center);
                int sample = packed + (row - center) * step;
                assert(sample >= texel * 65536);
                assert(sample - step < texel * 65536);
                unsigned src = (unsigned)sample >> 16;
                assert((src & ep0172_patch_row_mask(1)) == (unsigned)texel);
                assert((src & ep0172_patch_row_mask(0)) == (unsigned)texel % 128);
            }
        }
    }
}

static void test_settings(void)
{
    ep0172_settings_t old = ep0172_settings_make(UINT32_MAX, 0, false, false);
    ep0172_settings_t next = ep0172_settings_make(0, 4, true, true);
    assert(ep0172_settings_newer(&old, NULL));
    assert(ep0172_settings_newer(&next, &old));
    assert(!ep0172_settings_newer(&old, &next));
    for (unsigned i = 0; i <= offsetof(ep0172_settings_t, inverted_filter); ++i) {
        ep0172_settings_t corrupt = next;
        ((uint8_t *)&corrupt)[i] ^= 1;
        assert(!ep0172_settings_newer(&corrupt, &old));
    }
    old.filter = old.inverted_filter = 255;
    assert(ep0172_settings_valid(&old) && old.filter);
    next = ep0172_settings_make(1, 5, false, false);
    assert(!ep0172_settings_valid(&next));
}

static void test_palette(void)
{
    uint8_t curve[256];
    for (unsigned i = 0; i < 256; ++i) {
        curve[i] = i / 2 + 128;
        assert(ep0172_rgb565(i, 0, 0, NULL) == (i / 8) * 2048);
        assert(ep0172_rgb565(0, i, 0, NULL) == (i / 4) * 32);
        assert(ep0172_rgb565(0, 0, i, NULL) == i / 8);
    }
    assert(ep0172_rgb565(0, 0, 0, curve) == 0);
    assert(ep0172_rgb565(255, 255, 255, curve) == 0xffff);
    assert(ep0172_rgb565(64, 32, 0, curve) == ep0172_rgb565(160, 144, 0, NULL));
}

#if DOOM_EP0172_HIRES
static uint16_t pattern(unsigned x, unsigned y)
{
    return (x * 2971u) ^ (y * 39461u);
}

static void test_smooth(void)
{
    uint16_t source[SOURCE_WIDTH];
    for (unsigned y = 0; y < SOURCE_HEIGHT; ++y) {
        for (unsigned x = 0; x < SOURCE_WIDTH; ++x) source[x] = pattern(x, y);
        if (y < SOURCE_HEIGHT - 32) panel_stage_smooth_line(image, source, y);
        else panel_stage_line(image, source, y);
    }
    // Reference position in quarter source rows, before RGB quantisation.
#if DOOM_EP0172_384
    static const unsigned position[] = {0,2,6,8};
#else
    static const unsigned position[] = {0,2,4,8,10,12,16,19,21,24,28,30,32,36,38,40};
#endif
    for (unsigned row = 0; row < PANEL_ROWS; ++row) {
#if DOOM_EP0172_384
        unsigned q = row / 4 * 12 + position[row % 4];
#else
        unsigned q = row / 16 * 44 + position[row % 16];
#endif
        unsigned nearest = (2 * row + 1) * SOURCE_HEIGHT / (2 * PANEL_ROWS);
        if (nearest >= SOURCE_HEIGHT - 32) q = nearest * 4;
        for (unsigned x = 0; x < SOURCE_WIDTH; ++x) {
            unsigned a = pattern(x, q / 4), b = pattern(x, (q + 3) / 4);
            unsigned w = q % 4;
            unsigned pixel = __builtin_bswap16(image[x][row]);
            for (unsigned shift = 0; shift < 16; shift += shift == 0 ? 5 : 6) {
                unsigned mask = shift == 5 ? 63 : 31;
                unsigned value = ((a >> shift) & mask) * (4 - w) + ((b >> shift) & mask) * w;
                assert(((pixel >> shift) & mask) == (value + (w & 1)) / 4);
            }
        }
    }
}
#endif

#if DOOM_EP0172_384
static void test_indexed(void)
{
    uint16_t palette[256], line[SOURCE_WIDTH];
    uint8_t indices[3 * SOURCE_WIDTH];
    static panel_image_t reference;
    for (unsigned i = 0; i < 256; ++i) palette[i] = pattern(i, 7);
    for (unsigned smooth = 0; smooth <= 1; ++smooth) {
        for (unsigned y = 0; y < SOURCE_HEIGHT; y += 3) {
            for (unsigned i = 0; i < 3; ++i) {
                for (unsigned x = 0; x < SOURCE_WIDTH; ++x) {
                    uint8_t index = pattern(x, y+i);
                    indices[i*SOURCE_WIDTH + x] = index;
                    line[x] = palette[index];
                }
                if (smooth) panel_stage_smooth_line(reference, line, y+i);
                else panel_stage_line(reference, line, y+i);
            }
            panel_stage_indexed(image, indices, palette, y, smooth);
        }
        assert(!memcmp(reference, image, sizeof(image)));
    }
}
#endif

int main(void)
{
    test_buttons();
    test_weapon_edges();
    test_settings();
    test_palette();
#if DOOM_EP0172_384
    test_indexed();
#endif
    uint16_t source[SOURCE_WIDTH];
    for (unsigned y = 0; y < SOURCE_HEIGHT; ++y) {
        for (unsigned x = 0; x < SOURCE_WIDTH; ++x) source[x] = y * SOURCE_WIDTH + x;
        panel_stage_line(image, source, y);
    }

    const uint16_t *columns[PANEL_COLUMNS + 1];
#if DOOM_EP0172_FULLSCREEN
    panel_column_list(columns, image);
    assert(!columns[PANEL_COLUMNS] && sizeof(image) == SOURCE_WIDTH * 320 * 2);
    assert(PANEL_COLUMNS == 480 && PANEL_ROWS == 320);
    assert(panel_safe_start(80, 81) && !panel_safe_start(260, 261));
#else
    for (unsigned x = 0; x < PANEL_COLUMNS; ++x) columns[x] = image[x];
    assert(PANEL_COLUMNS == 400 && PANEL_ROWS == 250 && sizeof(image) == 200000);
    assert(!panel_safe_start(50, 52));
    assert(panel_safe_start(180, 182));
    assert(panel_safe_start(250, 251));
#endif
#if DOOM_EP0172_HIRES
    for (unsigned row = 0; row < PANEL_ROWS; ++row) {
        unsigned y = (2 * row + 1) * SOURCE_HEIGHT / (2 * PANEL_ROWS);
        for (unsigned x = 0; x < PANEL_COLUMNS; ++x) {
            unsigned col = (2 * x + 1) * SOURCE_WIDTH / (2 * PANEL_COLUMNS);
            uint16_t pixel = y * SOURCE_WIDTH + col;
            assert(__builtin_bswap16(columns[x][row]) == pixel);
        }
    }
    test_smooth();
#else
    // Independent reference for the landscape scaler's two loops.
    unsigned row = 0;
    for (unsigned y = 0; y < SOURCE_HEIGHT; ++y) {
        while (row < (y + 1) * PANEL_ROWS / SOURCE_HEIGHT) {
            for (unsigned x = 0; x < PANEL_COLUMNS; ++x) {
                uint16_t pixel = y * SOURCE_WIDTH + x * SOURCE_WIDTH / PANEL_COLUMNS;
                const uint8_t *wire = (const uint8_t *)columns[x] + row * 2;
                assert(wire[0] == pixel >> 8 && wire[1] == (pixel & 255));
            }
            ++row;
        }
    }
    assert(row == PANEL_ROWS);
#endif
    assert(!panel_safe_start(0xffff, 185));
    assert(!panel_safe_start(195, 195));
    assert(!panel_safe_start(210, 180));
    assert(!panel_safe_start(483, 0));
    assert(!panel_safe_start(0, 256));
    assert(!panel_safe_start(430, 431));
    assert(!panel_safe_start(0, 100));
}
