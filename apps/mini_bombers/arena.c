#include "arena.h"
#include <string.h>
#if APP_COOP_SELFTEST
#include <stddef.h>
#include <stdio.h>

// Compare the same completed turn even when the boards report asynchronously.
// Both boards run the same binary. Exclude the two process-local pointers.
static struct { uint32_t tick, sum; } checkpoints[4];
static unsigned test_bombs, test_flames, test_lives, test_cash;
static unsigned moved_turns[2];
static uint32_t fold(uint32_t sum, const void *data, size_t size)
{
    const uint8_t *p = data;
    while (size--) sum = (sum ^ *p++) * 16777619u;
    return sum;
}

static void checkpoint(const Arena *a, const MiniBombersGame *g)
{
    unsigned bombs = 0;
    for (unsigned i=0; i<MINI_BOMBERS_MAX_BOMBS; i++) bombs += g->bombs[i].active;
    if (bombs > test_bombs) test_bombs = bombs;
    if (g->flame_count > test_flames) test_flames = g->flame_count;
    test_lives = g->lives;
    test_cash = g->cash;
    const uint32_t tick = a->tick+1;
    if (tick % 10) return;
    unsigned slot = tick/10 % 4;
    uint32_t sum = fold(a->random,g,offsetof(MiniBombersGame,random_source));
    checkpoints[slot].sum = fold(sum,&g->cash,sizeof(*g)-offsetof(MiniBombersGame,cash));
    checkpoints[slot].tick = tick;
}

void arena_test_report(void)
{
    printf("CHECK bombs=%u flames=%u lives=%u cash=%u red=%u blue=%u",
        test_bombs,test_flames,test_lives,test_cash,moved_turns[0],moved_turns[1]);
    for (unsigned i=0;i<4;i++) printf(" %u=%08x",(unsigned)checkpoints[i].tick,(unsigned)checkpoints[i].sum);
    puts("");
}
#endif

enum { BOMB = 1, ISO = 2, AIM_SHIFT = 2, HEADER = 16 };
_Static_assert(HEADER + sizeof(((Arena *)0)->history) == PEER_BYTES, "wire format");

void arena_init(Arena *a, bool host)
{
    *a = (Arena){.host=host,.start_level=1};
}

static uint32_t random_value(void *context)
{
    Arena *a = context;
    a->random = a->random*1664525u + 1013904223u;
    return a->random;
}

static void begin_round(Arena *a, MiniBombersGame *g, uint16_t round, uint8_t level)
{
    a->shopping = true;
    a->done = a->other_done = a->launching = false;
    a->purchase = a->receipt = 0;
    a->round = round;
    a->tick = a->bomb = a->consumed = a->remote_bomb = 0;
    a->applied_seq = 0;
    a->tnt_aim = a->tnt_seq = a->remote_tnt = 0;
#if APP_COOP_SELFTEST
    memset(checkpoints,0,sizeof(checkpoints));
    test_bombs = test_flames = test_lives = test_cash = 0;
    moved_turns[0] = moved_turns[1] = 0;
#endif
    if (a->host) memset(a->history,0,sizeof(a->history));
    else a->preview = (ArenaPreview){0};
    a->last_steer = (ArenaInput){0};
    a->random = ((uint32_t)a->link.room << 16) | round;
    if (round==1 || level==1 || g->status==MINI_BOMBERS_LOST)
        mini_begin(g,random_value,a,true,level);
    else mini_bombers_game_start_level(g,level);
    if (a->host && a->resume.level)
    {
        mini_restore_shop(g,&a->resume);
        a->resume=(MineSave){0};
    }
    if (!a->host) mini_bombers_swap_miners(g);
}

void arena_buy(Arena *a, MiniBombersGame *g, uint8_t item)
{
    if (!a->shopping || a->done || item >= MINI_BOMBERS_EQUIPMENT_COUNT) return;
    if (a->host) mini_bombers_game_buy_upgrade(g,(MiniBombersEquipment)item);
    else if (a->purchase == a->receipt)
    {
        a->item = item;
        a->purchase++;
    }
}

void arena_action(Arena *a, MiniBombersGame *g)
{
    if (!a->playing) return;
    if (a->shopping) a->done = true;
    else if (g->status == MINI_BOMBERS_PLAYING) a->bomb++;
    else if (a->host)
    {
        // Keep sending the winning turn until the guest can checkpoint too.
        a->advance_requested=arena_pending(a)!=0;
        if (a->advance_requested) return;
        const uint8_t level=mini_next_level(g);
        begin_round(a,g,a->round == UINT16_MAX ? 1 : a->round+1,level);
    }
}

// One outstanding plant per miner. Repeat the guest request until its
// authoritative turn is replayed, even if the miner has since turned away.
bool arena_tnt(Arena *a, unsigned aim)
{
    if (!aim || aim>8 || !a->playing || a->shopping || a->stalled || a->tnt_aim) return false;
    a->tnt_aim=aim;
    a->tnt_seq++;
    return true;
}

static void put32(uint8_t *p, uint32_t n)
{
    for (int i=0; i<4; i++) p[i] = n >> (24-8*i);
}

static uint32_t get32(const uint8_t *p)
{
    return ((uint32_t)p[0]<<24) | ((uint32_t)p[1]<<16) | ((uint32_t)p[2]<<8) | p[3];
}

uint32_t arena_pending(const Arena *a)
{
    if (!a->playing || a->shopping) return 0;
    uint32_t remote = get32(a->link.bytes+4);
    return a->tick > remote ? a->tick-remote : remote-a->tick;
}

// Always simulate host first. Outside the tick the local miner owns the camera.
static void simulate(Arena *a, MiniBombersGame *g, const ArenaInput pair[2])
{
    if (!a->host) mini_bombers_swap_miners(g);
    mini_bombers_game_update(g,ARENA_TICK);
    for (int i=0; i<2; i++)
    {
        const ArenaInput input = pair[i];
        const unsigned aim=input.actions>>AIM_SHIFT;
        if (aim)
        {
            mini_bombers_place_tnt(g,aim);
            if (i==(a->host ? 0 : 1)) a->tnt_aim=0;
        }
        else if (input.actions & BOMB) mini_bombers_game_place_bomb(g);
#if APP_COOP_SELFTEST
        const uint16_t stride = g->miner.stride;
#endif
        mini_bombers_walk(g,input.x*16,input.y*16,input.actions & ISO,ARENA_TICK);
#if APP_COOP_SELFTEST
        // Count actual travel, excluding direction changes and blocked inputs.
        if (g->miner.stride != stride) moved_turns[i]++;
#endif
        mini_bombers_swap_miners(g);
    }
#if APP_COOP_SELFTEST
    checkpoint(a,g);
#endif
    if (!a->host) mini_bombers_swap_miners(g);
    a->tick++;
}

static int8_t axis(int v)
{
    return v > 2032 ? 127 : v < -2032 ? -127 : v/16;
}

static void advance_match(Arena *a, MiniBombersGame *g, const NetworkServiceApi *net,
    ArenaInput local, uint32_t elapsed)
{
    if (a->busy) return;
    a->elapsed += elapsed;
    a->stale += elapsed;
    // Poll the mailbox independently of simulation time. A slow render can
    // span several ticks, but a long outage must not cause a burst of play.
    unsigned due = a->elapsed / ARENA_TICK;
    if (due > 4) due = 4;
    a->elapsed %= ARENA_TICK;
    PeerSnapshot latest;
    net->peer_exchange(NULL,&latest,false);
    const uint32_t seq = get32(latest.bytes);
    const bool fresh = seq && (int32_t)(seq-a->last_seq) > 0;
    if (latest.status != PEER_LINKED || fresh) a->link = latest;
    if (a->link.status != PEER_LINKED)
    {
        // Keep the mine and last accepted sequence during radio recovery.
        if (a->playing && a->link.status == PEER_WAITING)
        {
            a->stalled = true;
            return;
        }
        a->playing = false;
        a->last_seq = 0;
        return;
    }
    const uint8_t *in = a->link.bytes;
    if (fresh)
    {
        a->last_seq = seq;
        a->stale = 0;
    }
    else if (!a->host || !a->playing)
    {
        if (a->playing && a->stale >= 550) a->stalled = true;
        return;
    }
    a->stalled = a->stale >= 550;
    const uint32_t tick = get32(in+4);
    const uint16_t round = (in[8]<<8) | in[9];
    a->playing = (in[10]&1) && (a->host || round);
    if (!a->playing) return;
    if (a->host)
    {
        if (!a->round) begin_round(a,g,1,a->start_level);
        // Never overwrite an unacknowledged turn, even during a radio outage.
        if (round != a->round || tick > a->tick) return;
        if (a->shopping)
        {
            if (in[10]&2)
            {
                if (!a->launching && in[16] == (uint8_t)(a->receipt+1))
                {
                    if (in[17] < MINI_BOMBERS_EQUIPMENT_COUNT)
                        mini_bombers_game_buy_upgrade(g,(MiniBombersEquipment)in[17]);
                    a->receipt = in[16];
                }
                a->other_done = (in[10]&4) != 0;
                if (a->done && a->other_done && in[16] == a->receipt) a->launching = true;
                return;
            }
            if (!a->launching) return;
            a->shopping = false;
            return;
        }
        if (a->tick-tick >= ARENA_HISTORY) a->stalled = true;
        while (due-- && a->tick-tick < ARENA_HISTORY && g->status == MINI_BOMBERS_PLAYING)
        {
            ArenaInput *pair = a->history[a->tick % ARENA_HISTORY];
            pair[0] = local;
            pair[1] = a->stale >= 100 ? (ArenaInput){0} :
                (ArenaInput){(int8_t)in[12],(int8_t)in[13],in[14]&ISO};
            if (a->stale < 100) a->applied_seq = a->last_seq;
            if (a->tnt_aim) pair[0].actions |= a->tnt_aim<<AIM_SHIFT;
            else if (a->bomb != a->consumed) { pair[0].actions |= BOMB; a->consumed++; }
            if (!(in[10]&2) && in[16]!=a->remote_tnt && in[17]>0 && in[17]<=8)
            {
                pair[1].actions |= in[17]<<AIM_SHIFT;
                a->remote_tnt=in[16];
            }
            else if (in[15] != a->remote_bomb) { pair[1].actions |= BOMB; a->remote_bomb++; }
            simulate(a,g,pair);
        }
    }
    else
    {
        if (!in[11] || in[11]>MINI_MINES) return;
        if (round != a->round) begin_round(a,g,round,in[11]);
        if (in[10]&2)
        {
            if (!a->shopping) return;
            if (in[22]<2 || in[22]>MINI_BOMBERS_MAX_RANGE ||
                in[23]<2 || in[23]>MINI_BOMBERS_MAX_CAPACITY ||
                in[24]<3 || in[24]>6 || !in[25] || in[25]>6) return;
            a->receipt = in[16];
            a->other_done = (in[10]&4) != 0;
            g->cash = get32(in+18);
            g->blast_radius = in[22];
            g->bomb_capacity = in[23];
            g->bomb_fuse_ms = in[24]*250;
            g->lives = in[25];
            if (in[10]&8) a->shopping = false;
            return;
        }
        if (a->shopping) return;
        if (tick < a->tick || tick-a->tick > ARENA_HISTORY) return;
        while (a->tick < tick)
        {
            ArenaInput pair[2];
            memcpy(pair,in+HEADER+(a->tick % ARENA_HISTORY)*sizeof(pair),sizeof(pair));
            simulate(a,g,pair);
        }
        a->applied_seq = get32(in+12);
    }
}

// Prioritize the guest's start, stop and sharp turns on both legs of the
// round trip. Ignore ADC noise and keep sending full analog precision.
static bool steer_changed(Arena *a, ArenaInput input)
{
    const ArenaInput old = a->last_steer;
    const int dx = input.x-old.x, dy = input.y-old.y;
    const int dead = 400/16;
    const bool moving = input.x*input.x + input.y*input.y > dead*dead;
    const bool was_moving = old.x*old.x + old.y*old.y > dead*dead;
    if (moving == was_moving && (!moving || dx*dx + dy*dy < 64*64)) return false;
    a->last_steer = input;
    return true;
}

static void record_steering(Arena *a, const MiniBombersGame *g, ArenaInput input,
    uint32_t elapsed, bool advanced, bool respawned)
{
    ArenaPreview *p = &a->preview;
    if (advanced) p->since_turn = 0;
    else if (elapsed >= 100u-p->since_turn) p->since_turn = 100;
    else p->since_turn += elapsed;
    if (!a->playing || a->shopping || a->stalled || !a->tick || !a->applied_seq ||
        p->since_turn >= 100 || a->stale >= 100 || respawned ||
        g->status != MINI_BOMBERS_PLAYING || elapsed > ARENA_PREVIEW_MS)
    {
        p->count = 0;
        return;
    }
    // One sample per published sequence. The host applies the latest stick
    // at a tick boundary, superseding all samples through its acknowledgement.
    p->samples[a->seq % ARENA_SAMPLES] = (ArenaSample){input,(uint8_t)elapsed};
    if (p->count < ARENA_SAMPLES) p->count++;
    const uint32_t pending = a->seq-a->applied_seq;
    if (pending < p->count) p->count = pending;
}

void arena_preview(const Arena *a, MiniBombersGame *snapshot)
{
    if (a->host || !a->playing || a->shopping || a->stalled || !snapshot->coop ||
        a->stale >= 100 || a->preview.since_turn >= 100) return;
    const ArenaPreview *p = &a->preview;
    unsigned duration = 0, count = 0;
    while (count < p->count)
    {
        const unsigned ms = p->samples[(a->seq-count) % ARENA_SAMPLES].ms;
        if (duration+ms > ARENA_PREVIEW_MS) break;
        duration += ms;
        count++;
    }
    while (count > 0)
    {
        count--;
        const ArenaSample *s = &p->samples[(a->seq-count) % ARENA_SAMPLES];
        mini_bombers_preview_walk(snapshot,s->input.x*16,s->input.y*16,s->input.actions&ISO,s->ms);
    }
}

void arena_update(Arena *a, MiniBombersGame *g, const NetworkServiceApi *net,
    bool iso, int sx, int sy, uint32_t elapsed)
{
    if (a->busy) return;
    const ArenaInput local = {axis(sx),axis(sy),iso ? ISO : 0};
    const uint32_t previous_tick = a->tick;
    const uint16_t invulnerable = g->miner.invulnerable_ms;
    // Publish the applied tick before rendering, so neither end waits an
    // extra frame for the other board's acknowledgement.
    advance_match(a,g,net,local,elapsed);
    if (a->playing && a->advance_requested && !arena_pending(a)) arena_action(a,g);
    // Header: sequence, applied tick, round, flags, level, guest input and
    // cumulative bomb press counter. The host repeats its last sixteen turns.
    uint8_t out[PEER_BYTES] = {0};
    put32(out,++a->seq);
    put32(out+4,a->tick);
    out[8] = a->round >> 8;
    out[9] = a->round;
    // Pairing implies lobby readiness. Shop confirmation uses a separate bit.
    out[10] = 1;
    out[11] = g->level;
    memcpy(out+12,&local,sizeof(local));
    out[15] = a->bomb;
    // No turns run in the shop. Reuse the history space for the team
    // balance and upgrades, including the final snapshot before launch.
    if (a->shopping)
    {
        out[10] |= 2 | (a->done ? 4 : 0) | (a->launching ? 8 : 0);
        out[16] = a->host ? a->receipt : a->purchase;
        out[17] = a->item;
        put32(out+18,g->cash);
        out[22] = g->blast_radius;
        out[23] = g->bomb_capacity;
        out[24] = g->bomb_fuse_ms/250;
        out[25] = g->lives;
    }
    else if (a->host)
    {
        // Host stick and bombs are already in the turn history.
        put32(out+12,a->applied_seq);
        memcpy(out+HEADER,a->history,sizeof(a->history));
    }
    else
    {
        // Only the host needs the turn history payload.
        out[16]=a->tnt_seq;
        out[17]=a->tnt_aim;
    }
    if (!a->host) record_steering(a,g,local,elapsed,a->tick != previous_tick,
        g->miner.invulnerable_ms > invulnerable);
    bool urgent = false;
    if (a->playing && !a->shopping && !a->stalled && g->status == MINI_BOMBERS_PLAYING)
    {
        if (!a->host) urgent = steer_changed(a,local);
        else if (a->tick != previous_tick)
            urgent = steer_changed(a,a->history[(a->tick-1) % ARENA_HISTORY][1]);
    }
    net->peer_exchange(out,NULL,urgent);
}
