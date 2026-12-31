#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#define EP0172_MENU_IDLE_US 30000000u

typedef struct {
    uint32_t idle_since;
    bool armed, active, wait_release;
} ep0172_saver_t;

// Return true to consume the entire wake gesture, including a held
// direction or a two-button chord, until all controls return to neutral.
static inline bool ep0172_saver_update(ep0172_saver_t *s, bool menu, bool input, uint32_t now)
{
    if (!menu) {
        s->active = s->armed = false;
    } else if (input || !s->armed) {
        s->wait_release |= s->active && input;
        s->active = false;
        s->armed = true;
        s->idle_since = now;
    } else if (now - s->idle_since >= EP0172_MENU_IDLE_US) {
        s->active = true;
    }
    if (!input) s->wait_release = false;
    return s->wait_release;
}

// Three layers of drifting stars. The shared display snapshot is already
// free at this point. Avoid touching the game canvas or its palette.
static inline void ep0172_saver_draw(uint8_t *dst, unsigned width, unsigned height,
                                     uint32_t ms)
{
    memset(dst, 0, width * height);
    uint32_t seed = 0x7d1056bu;
    for (unsigned i = 0; i < 80; ++i) {
        seed = seed * 1664525u + 1013904223u;
        unsigned layer = 1 + i % 3;
        unsigned drift = (ms * (layer * layer + 1)) >> 8;
        unsigned x = ((seed >> 16) + drift) % width;
        unsigned y = ((seed & 65535u) + (drift >> 2)) % height;
        uint8_t *point = dst + y * width + x;
        *point = layer;
        if (layer == 3 && x) point[-1] = 1;
    }
}
