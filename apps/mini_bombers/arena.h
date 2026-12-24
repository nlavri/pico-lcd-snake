#pragma once
#include "platform/network.h"

typedef struct {
    int16_t x, y;
    int8_t dx, dy;
    uint8_t step;
} ArenaMiner;

typedef struct {
    ArenaMiner players[2];
    PeerSnapshot link;
    uint32_t seq, last_seq, elapsed, stale;
    int8_t remote_dx, remote_dy;
    uint16_t pin;
    uint8_t digit;
    bool host, editing, ready, playing, busy;
} Arena;

void arena_init(Arena *a, bool host, uint16_t pin);
void arena_update(Arena *a, const NetworkServiceApi *net, bool iso,
    int sx, int sy, uint32_t elapsed);
