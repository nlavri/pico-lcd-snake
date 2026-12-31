#pragma once

// pd_column stores a 16.16 texture origin with its low seven bits removed.
#define EP0172_TEXTURE_SHIFT 7

// First screen row whose sampled texel reaches the given patch boundary.
// Both edges must use the same quantized origin and step as the decoder.
// A signed ceiling division also covers weapons extending above the center.
static inline int ep0172_weapon_edge(int texel, int origin, int step, int center)
{
    const int quantum = 1 << EP0172_TEXTURE_SHIFT;
    int delta = texel * 65536 - (origin & -quantum);
    return center + delta / step + (delta % step > 0);
}

// Weapon posts are clipped to their source bounds and packed into a
// 256-row column. The shotgun reload reaches past the wall wrap at 128.
static inline unsigned ep0172_patch_row_mask(int weapon)
{
    return weapon ? 255u : 127u;
}
