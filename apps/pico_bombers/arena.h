#pragma once
#include <string.h>
#include "platform/network.h"
#include "platform/mine_save.h"
#include "pico_bombers_game.h"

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
    // A guest consumes the host history immediately. Only the host needs
    // to retain the small steering command between packet arrivals.
    struct {
        uint32_t received, tick;
        uint16_t room;
        uint8_t status, command[26];
    } link;
    MineSave resume;
    PicoBombersPickupLog pickups; // Only the local miner, outside the shared game.
    union {
        ArenaInput history[ARENA_HISTORY][2];
        ArenaPreview preview;
    };
    struct { uint32_t tick, hash; } checks[2];
    uint32_t snapshot_hash;
    uint16_t transfer;
    uint8_t chunk;
    bool syncing, request_sync;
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

static inline void pb_restore_shop(PicoBombersGame *g, const MineSave *save)
{
    _Static_assert(sizeof(PicoBombersKit)==sizeof(save->kits[0]),"checkpoint inventory size");
    memcpy(&g->miner.kit,save->kits[0],sizeof(PicoBombersKit));
    memcpy(&g->partner.kit,save->kits[1],sizeof(PicoBombersKit));
    pb_refill(&g->miner);
    if (g->coop) pb_refill(&g->partner);
    g->cash=save->cash;
    g->lives=save->lives;
    g->blast_radius=save->radius;
    g->bomb_capacity=save->capacity;
    g->bomb_fuse_ms=save->fuse_ms;
}

unsigned arena_progress(const Arena *a);
uint32_t arena_pending(const Arena *a);
void arena_preview(const Arena *a, PicoBombersGame *snapshot);
#if APP_COOP_SELFTEST
void arena_test_report(void);
#endif
void arena_init(Arena *a, bool host);
void arena_buy(Arena *a, PicoBombersGame *game, uint8_t item);
void arena_action(Arena *a, PicoBombersGame *game);
bool arena_tnt(Arena *a, unsigned aim);
void arena_update(Arena *a, PicoBombersGame *game, const NetworkServiceApi *net,
    bool iso, int sx, int sy, uint32_t elapsed);
