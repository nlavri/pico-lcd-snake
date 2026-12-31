#pragma once

#include <stdint.h>

// Flats are stored column-first. Keep mipmaps indexed so the original
// colormaps, palette flashes and display gamma still apply at draw time.
typedef struct {
    uint8_t half[32 * 32];
    uint8_t quarter[16 * 16];
} ep0172_flat_mips_t;

static inline unsigned ep0172_flat_level(uint32_t distance, unsigned focal)
{
    // One screen pixel covers distance / focal world units along a span.
    // Switching per row keeps the choice stable as the camera turns.
    return (distance >= focal * 98304u) + (distance >= focal * 196608u);
}

// Only blend within a local shade ramp. Palette indices are not RGB,
// so reject the midpoint if it is far from the true channel average.
static inline uint8_t ep0172_wall_pair(const uint8_t *palette, uint8_t a, uint8_t b)
{
    if (a == b) return a;
    unsigned mid = (a + b + 1u) >> 1;
    const uint8_t *p = palette + a * 3, *q = palette + b * 3, *m = palette + mid * 3;
    for (unsigned i = 0; i < 3; ++i) {
        int error = p[i] + q[i] - 2 * m[i];
        if (error < -12 || error > 12) return a;
    }
    return mid;
}

static inline unsigned ep0172_color_error(const uint8_t *rgb, int r, int g, int b)
{
    r -= rgb[0];
    g -= rgb[1];
    b -= rgb[2];
    return r * r + g * g + b * b;
}

static inline uint8_t ep0172_box_color(const uint8_t *src, const uint8_t *palette,
                                       unsigned size)
{
    int r = 0, g = 0, b = 0;
    for (unsigned x = 0; x < size; ++x) {
        for (unsigned y = 0; y < size; ++y) {
            const uint8_t *rgb = palette + 3 * src[x * 64 + y];
            r += rgb[0];
            g += rgb[1];
            b += rgb[2];
        }
    }
    int n = size * size;
    r = (r + n / 2) / n;
    g = (g + n / 2) / n;
    b = (b + n / 2) / n;

    // Find the closest source color, then search its local shade ramp.
    // Comparing RGB avoids averaging unrelated palette indices.
    unsigned best = UINT32_MAX;
    int index = 0;
    for (unsigned x = 0; x < size; ++x) {
        for (unsigned y = 0; y < size; ++y) {
            int k = src[x * 64 + y];
            unsigned error = ep0172_color_error(palette + 3 * k, r, g, b);
            if (error < best) {
                best = error;
                index = k;
            }
        }
    }
    if (!best) return index;
    int center = index;
    for (int k = center - 4; k <= center + 4; ++k) {
        if ((unsigned)k >= 256) continue;
        unsigned error = ep0172_color_error(palette + 3 * k, r, g, b);
        if (error < best) {
            best = error;
            index = k;
        }
    }
    return index;
}

static inline void ep0172_filter_flat(ep0172_flat_mips_t *out, const uint8_t *src,
                                      const uint8_t *palette)
{
    for (unsigned x = 0; x < 64; x += 2)
        for (unsigned y = 0; y < 64; y += 2)
            out->half[(x >> 1) * 32 + (y >> 1)] =
                ep0172_box_color(src + x * 64 + y, palette, 2);
    for (unsigned x = 0; x < 64; x += 4)
        for (unsigned y = 0; y < 64; y += 4)
            out->quarter[(x >> 2) * 16 + (y >> 2)] =
                ep0172_box_color(src + x * 64 + y, palette, 4);
}
