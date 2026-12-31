#pragma once
#include "platform/network.h"
#include "platform/mine_save.h"
#include "mini_bombers_game.h"

enum { ARENA_HISTORY = 16, ARENA_TICK = 33 };
typedef struct {
    int8_t x, y;
    uint8_t actions;
} ArenaInput;

// Guest replays authoritative turns straight from the receive mailbox, so
// its pending steering samples can use the host's history allocation.
enum { ARENA_SAMPLES = 16, ARENA_PREVIEW_MS = 2*ARENA_TICK };
typedef struct {
    ArenaInput input;
    uint8_t ms;
} ArenaSample;
typedef struct {
    ArenaSample samples[ARENA_SAMPLES];
    uint8_t count, since_turn;
} ArenaPreview;

typedef struct {
    PeerSnapshot link;
    MineSave resume;
    union {
        ArenaInput history[ARENA_HISTORY][2];
        ArenaPreview preview;
    };
    uint32_t applied_seq;
    ArenaInput last_steer;
    uint32_t seq, last_seq, elapsed, stale, tick, random;
    uint16_t round;
    uint8_t bomb, consumed, remote_bomb;
    uint8_t purchase, receipt, item, start_level;
    uint8_t tnt_aim, tnt_seq, remote_tnt;
    bool stalled, shopping, done, other_done, launching;
    bool host, playing, busy, advance_requested;
} Arena;

static inline void mini_restore_shop(MiniBombersGame *g, const MineSave *save)
{
    g->cash=save->cash;
    g->lives=save->lives;
    g->blast_radius=save->radius;
    g->bomb_capacity=save->capacity;
    g->bomb_fuse_ms=save->fuse_ms;
}

uint32_t arena_pending(const Arena *a);
void arena_preview(const Arena *a, MiniBombersGame *snapshot);
#if APP_COOP_SELFTEST
void arena_test_report(void);
#endif
void arena_init(Arena *a, bool host);
void arena_buy(Arena *a, MiniBombersGame *game, uint8_t item);
void arena_action(Arena *a, MiniBombersGame *game);
bool arena_tnt(Arena *a, unsigned aim);
void arena_update(Arena *a, MiniBombersGame *game, const NetworkServiceApi *net,
    bool iso, int sx, int sy, uint32_t elapsed);
