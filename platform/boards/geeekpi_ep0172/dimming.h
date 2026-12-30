#pragma once

#include <stdint.h>

// Approximate a square-root transfer curve so mid-range settings don't
// crush shadows. Gain is in units of 1/32, with 32 preserving every bit.
static inline unsigned ep0172_gain(unsigned percent)
{
    static const uint8_t gains[] = {0, 10, 14, 18, 20, 23, 25, 27, 29, 30, 32};
    return percent >= 100 ? 32 : gains[(percent + 5) / 10];
}

// Framebuffer and scanline are both in LCD byte order on the little-endian
// Pico. Space out R, G and B for one multiply with independent rounding.
static inline __attribute__((always_inline)) uint16_t ep0172_dim_pixel(uint16_t wire, unsigned gain)
{
    const uint32_t rgb = __builtin_bswap16(wire);
    const uint32_t mask = 0x07e0f81fu;
    const uint32_t packed = ((rgb << 16) | rgb) & mask;
    const uint32_t scaled = ((packed * gain + 0x02008010u) >> 5) & mask;
    return __builtin_bswap16((uint16_t)(scaled | (scaled >> 16)));
}
