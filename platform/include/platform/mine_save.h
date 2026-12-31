#pragma once

#include <stdbool.h>
#include <stdint.h>

// State at the next shop, before purchases. Level zero marks a finished run.
// Both projections share the same two profiles.
typedef struct {
    uint32_t cash;
    uint16_t fuse_ms;
    uint8_t level, lives, radius, capacity, region, reserved;
    uint8_t kits[2][8]; // Local miner first so changing hosts preserves ownership.
} MineSave;

bool platform_mine_load(bool coop, MineSave *out);
bool platform_mine_save(bool coop, const MineSave *save);
