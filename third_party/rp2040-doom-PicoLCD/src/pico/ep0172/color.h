#pragma once

#include <stdint.h>

// Native RGB565. The panel staging pass handles wire byte order.
static inline uint16_t ep0172_rgb565(uint8_t r, uint8_t g, uint8_t b,
                                     const uint8_t *curve)
{
    if (curve) {
        if (r) r = curve[r];
        if (g) g = curve[g];
        if (b) b = curve[b];
    }
    return ((r & 0xf8u) << 8) | ((g & 0xfcu) << 3) | (b >> 3);
}
