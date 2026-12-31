#include "arena.h"
#include "../firmware/apps/system/services/peer_pacing.h"
#include <assert.h>
#include <string.h>

static PeerSnapshot wire[2];
static PeerSnapshot *queued;
static Arena a[2];
static MiniBombersGame g[2];
static int side, drop = -1;
static bool urgent[2];
static void exchange(const uint8_t *out, PeerSnapshot *in, bool expedite)
{
    if (out) urgent[side] |= expedite;
    else assert(!expedite);
    if (out && side != drop)
        memcpy((queued ? queued : wire)[1-side].bytes,out,PEER_BYTES);
    if (in) *in = wire[side];
}

static void advance(int x, unsigned elapsed)
{
    const NetworkServiceApi api = {.peer_exchange=exchange};
    for (side=0; side<2; side++)
        arena_update(&a[side],&g[side],&api,side==1,x,side ? x/2 : 0,elapsed);
}

static void step(int x) { advance(x,ARENA_TICK); }

// Publish the latest host turn without advancing the simulation.
static void compare(void)
{
    drop = -1;
    advance(0,0);
    assert(a[0].tick == a[1].tick && a[0].random == a[1].random);
    assert(g[0].miner.id == 0 && g[1].miner.id == 1);
    MiniBombersGame guest = g[1];
    mini_bombers_swap_miners(&guest);
    guest.random_context = g[0].random_context;
    assert(memcmp(&guest,&g[0],sizeof(guest)) == 0);
}

static void check_steering(void)
{
    assert(peer_send_interval_ms(0,false) == 30);
    assert(peer_send_interval_ms(99,true) == 15);
    assert(peer_send_interval_ms(100,true) == 30);
    assert(peer_send_interval_ms(150,true) == 60);
    assert(peer_send_interval_ms(500,true) == 125);
    assert(!urgent[0] && !urgent[1]);
    advance(160,0); // both sticks inside the dead zone
    assert(!urgent[0] && !urgent[1]);
    advance(1800,0);
    assert(!urgent[0] && urgent[1]);
    advance(1790,0); // newest sample replaces the payload, retaining priority
    assert(!urgent[0] && urgent[1]);
    urgent[1] = false;
    step(1800); // host sends early only after applying the new input
    assert(urgent[0] && !urgent[1]);
    urgent[0] = false;
    advance(-1800,0);
    assert(!urgent[0] && urgent[1]);
    urgent[1] = false;
    step(-1800);
    assert(urgent[0] && !urgent[1]);
    urgent[0] = false;
    advance(0,0);
    assert(!urgent[0] && urgent[1]);
    urgent[1] = false;
    step(0);
    assert(urgent[0] && !urgent[1]);
    urgent[0] = false;
    compare();
}

static void check_bridge_replay(void)
{
    // Both sticks steer south in world space, even though the guest uses
    // ISO. Send one miner over a deck and one into the river beside it.
    const NetworkServiceApi api = {.peer_exchange=exchange};
    for (int i=0; i<2; i++)
    {
        MiniBombersGame *game = &g[i];
        game->miner = (MiniBombersMiner){.id=i,.player_x=8+i,.player_y=9};
        game->partner = (MiniBombersMiner){.id=1-i,.player_x=9-i,.player_y=9};
        game->tiles[9][8] = game->tiles[11][8] = MINI_BOMBERS_TARMAC;
        game->tiles[10][8] = MINI_BOMBERS_BRIDGE;
        game->tiles[9][9] = MINI_BOMBERS_FLOOR;
        game->tiles[10][9] = MINI_BOMBERS_STREAM;
        game->enemy_elapsed_ms = 0;
        game->enemy_step_ms = 1000;
    }
    for (int t=0; t<11; t++)
    {
        drop = t==4 || t==5 ? 0 : -1;
        for (side=0; side<2; side++)
            arena_update(&a[side],&g[side],&api,side==1,
                side ? -1920 : 0,side ? 960 : 1920,ARENA_TICK);
    }
    compare();
    assert(g[0].miner.player_y==11 && g[1].miner.player_y==9);
    assert(g[1].miner.offset_y>0 && g[1].miner.offset_y<88);

    // Share cash while each board records only its own miner's finds.
    for (int i=0;i<2;i++)
    {
        g[i].tiles[12][8]=MINI_BOMBERS_TREASURE;
        g[i].tiles[10][9]=MINI_BOMBERS_RELIC;
        a[i].pickups=(MiniPickupLog){0};
    }
    const uint32_t cash=g[0].cash;
    for (int t=0;t<5;t++)
        for (side=0;side<2;side++)
            arena_update(&a[side],&g[side],&api,side==1,
                side ? -1920 : 0,side ? 960 : 1920,ARENA_TICK);
    compare();
    assert(g[0].cash==cash+400);
    assert(a[0].pickups.recent[0].tile==MINI_BOMBERS_TREASURE);
    assert(a[1].pickups.recent[0].tile==MINI_BOMBERS_RELIC);
    assert(!a[0].pickups.recent[1].tile && !a[1].pickups.recent[1].tile);
}

static void check_preview(void)
{
    const NetworkServiceApi api = {.peer_exchange=exchange};
    step(0);
    // Sample the guest before another turn. Position changes only on a copy.
    side = 1;
    const MiniBombersGame base = g[1];
    arena_update(&a[1],&g[1],&api,false,1950,0,20);
    const uint32_t seq = a[1].seq;
    MiniBombersGame image = g[1];
    arena_preview(&a[1],&image);
    assert(image.miner.offset_x > base.miner.offset_x && !memcmp(&base,&g[1],sizeof(base)));
    image.miner = base.miner;
    assert(!memcmp(&image,&base,sizeof(image)));
    image = g[0];
    arena_preview(&a[0],&image);
    assert(!memcmp(&image,&g[0],sizeof(image)));

    // Once the host consumes the steering, a release must not replay it.
    side = 0;
    arena_update(&a[0],&g[0],&api,false,0,0,ARENA_TICK);
    side = 1;
    arena_update(&a[1],&g[1],&api,false,0,0,5);
    assert(a[1].applied_seq == seq && a[1].preview.count == 1);
    image = g[1];
    arena_preview(&a[1],&image);
    assert(image.miner.offset_x == g[1].miner.offset_x);
    compare();

    const MiniBombersTile obstacles[] = {MINI_BOMBERS_ROCK,MINI_BOMBERS_DIRT,
        MINI_BOMBERS_HIDDEN_EXIT,MINI_BOMBERS_OPEN_EXIT,MINI_BOMBERS_TREASURE,
        MINI_BOMBERS_FLOOR,MINI_BOMBERS_FLOOR,
        MINI_BOMBERS_STREAM,MINI_BOMBERS_LAKE,MINI_BOMBERS_FALL_POOL,
        MINI_BOMBERS_CRACK,MINI_BOMBERS_SEALED,MINI_BOMBERS_RELIC};
    for (unsigned i=0; i<sizeof(obstacles)/sizeof(obstacles[0]); i++)
    {
        image = base;
        image.miner.offset_x = 110;
        const int x = image.miner.player_x+1, y = image.miner.player_y;
        image.tiles[y][x] = obstacles[i];
        if (i==5) image.enemies[0] = (MiniBombersEnemy){.x=x,.y=y,.alive=true};
        if (i==6) image.flames[image.flame_count++] =
            (MiniBombersFlame){.cell=y*MINI_BOMBERS_COLUMNS+x,.ticks=1};
        const MiniBombersGame original = image;
        mini_bombers_preview_walk(&image,1950,0,false,66);
        assert(image.miner.player_x == original.miner.player_x);
        image.miner = original.miner;
        assert(!memcmp(&image,&original,sizeof(image)));
    }
    image = base;
    image.miner.offset_x = 110;
    image.tiles[image.miner.player_y][image.miner.player_x+1] = MINI_BOMBERS_FLOOR;
    mini_bombers_preview_walk(&image,1950,0,false,66);
    assert(image.miner.player_x == base.miner.player_x+1);

    // Even fresh retransmissions of a frozen turn cannot keep prediction alive.
    for (int i=0;i<20;i++) advance(1950,0);
    for (int i=0;i<21;i++)
    {
        side=0;
        arena_update(&a[0],&g[0],&api,false,0,0,0);
        side=1;
        arena_update(&a[1],&g[1],&api,false,1950,0,5);
        image = g[1];
        arena_preview(&a[1],&image);
        assert(image.miner.offset_x-g[1].miner.offset_x <= 102);
    }
    assert(!a[1].stale && !a[1].preview.count && !memcmp(&image,&g[1],sizeof(image)));
    compare();
}

// Simulate the network task sampling the mailbox every 5 ms, including
// a bidirectional blackout longer than the 16-turn replay window.
static void check_radio_recovery(void)
{
    uint32_t sent[2] = {0}, heard[2] = {0};
    unsigned attempts[2] = {0};
    PeerSnapshot mailbox[2] = {wire[0],wire[1]};
    queued = mailbox;
    const uint32_t start = a[0].tick;
    for (uint32_t ms=5; ms<=5800; ms+=5)
    {
        advance(0,5);
        for (int i=0;i<2;i++)
        {
            if (ms-heard[i] > 1500) wire[i].status = PEER_WAITING;
        }
        for (int i=0;i<2;i++)
        {
            if (ms-sent[i] < peer_send_interval_ms(ms-heard[i],urgent[i])) continue;
            urgent[i] = false;
            sent[i] = ms;
            if (ms<=5300) { attempts[i]++; continue; }
            wire[1-i] = mailbox[1-i];
            wire[1-i].status = PEER_LINKED;
            heard[1-i] = ms;
        }
        if (ms==5300)
        {
            assert(a[0].stalled && a[1].stalled);
            assert(a[0].tick-start == ARENA_HISTORY && a[1].tick == start);
            for (int i=0;i<2;i++) assert(attempts[i] >= 40 && attempts[i] < 55);
        }
    }
    for (int i=0;i<2;i++)
    {
        assert(!a[i].stalled && a[i].tick > start+ARENA_HISTORY);
        assert(5800-heard[i] <= 30);
    }
    queued = NULL;
    compare();
}

int main(void)
{
    for (int i=0; i<2; i++)
    {
        arena_init(&a[i],!i);
        wire[i].status = PEER_LINKED;
        wire[i].room = 4381;
    }
    // Without a guest packet the host must wait, even with a linked radio.
    drop = 1;
    for (int i=0;i<5;i++) step(0);
    assert(!a[0].playing && !a[1].playing);
    drop = -1;
    for (int i=0;i<10;i++) step(0);
    assert(a[0].playing && a[1].playing && g[0].lives==6);
    compare();

    assert(a[0].shopping && a[1].shopping && !a[0].tick && !a[1].tick);
    assert(!a[0].done && !a[1].done && g[0].cash==500);
    drop = 1;
    arena_buy(&a[1],&g[1],MINI_BOMBERS_EQUIPMENT_FUSE);
    for (int i=0;i<5;i++) step(0);
    assert(g[0].cash==500);
    drop = 0;
    for (int i=0;i<5;i++) step(0);
    assert(g[0].cash==350 && g[0].bomb_fuse_ms==1250);
    arena_buy(&a[0],&g[0],MINI_BOMBERS_EQUIPMENT_BLAST);
    drop = -1;
    step(0);
    assert(g[1].cash==150 && g[1].blast_radius==3);
    arena_buy(&a[1],&g[1],MINI_BOMBERS_EQUIPMENT_CAPACITY);
    arena_action(&a[1],&g[1]);
    for (int i=0;i<5;i++) step(0);
    assert(!a[0].tick && g[0].cash==150 && g[0].bomb_capacity==2);
    arena_action(&a[0],&g[0]);
    for (int i=0;i<6;i++) step(0);
    assert(!a[0].shopping && !a[1].shopping);
    compare();
    check_steering();
    check_preview();
    check_radio_recovery();

    // A long rendering pass on both boards must not add another frame
    // of latency to the host snapshot or to the guest acknowledgement.
    for (int i=0;i<30;i++)
    {
        advance(0,132);
        assert(a[0].tick == a[1].tick && !a[0].stalled);
    }
    compare();
    // 3.3 seconds of uneven frames, missing every other guest input.
    uint32_t start = a[0].tick;
    for (int i=0;i<50;i++)
    {
        drop = 1;
        advance(0,43);
        drop = -1;
        advance(0,23);
    }
    compare();
    assert(a[0].tick-start == 100);
    start = a[0].tick;
    for (int i=0;i<25;i++) advance(0,66);
    compare();
    assert(a[0].tick-start == 50);

    arena_action(&a[0],&g[0]);
    for (int i=0;i<10;i++) step(0);
    drop = 1;
    arena_action(&a[1],&g[1]);
    for (int i=0;i<12;i++) step(0);
    assert(a[0].stale >= 150);
    drop = -1;
    for (int i=0;i<5;i++) step(0);
    assert(g[0].bombs[0].active && g[0].bombs[1].active);
    drop = 0;
    for (int i=0;i<20;i++) step(0);
    assert(a[0].tick-a[1].tick == ARENA_HISTORY);
    compare();
    for (int i=0;i<60 && !g[0].flame_count;i++) step(0);
    assert(g[0].flame_count && !g[0].bombs[1].active && g[0].lives==4);
    compare();
    assert(g[1].miner.invulnerable_ms && g[1].partner.invulnerable_ms);
    for (int i=0;i<30;i++) step(0);
    for (int i=0;i<2;i++) g[i].tiles[g[i].spawn_y][g[i].spawn_x+3] = MINI_BOMBERS_DIRT;
    for (int i=0;i<20;i++) step(1900);
    compare();
    assert(g[0].tiles[g[0].spawn_y][g[0].spawn_x+3]==MINI_BOMBERS_FLOOR && g[0].cash>150);
    wire[0].status = wire[1].status = PEER_WAITING;
    step(0);
    assert(a[0].playing && a[1].playing && a[0].stalled && a[1].stalled);
    wire[0].status = wire[1].status = PEER_LINKED;
    for (int i=0;i<400;i++) { drop = i%7==0 ? 0 : i%5==0 ? 1 : -1; step(0); }
    compare();
    assert(a[0].playing && a[1].playing && !a[0].stalled && !a[1].stalled);
    check_bridge_replay();
    // Different views, simultaneous charges, lost requests and lost replies.
    for (int i=0; i<2; i++)
    {
        MiniBombersGame *m=&g[i];
        m->miner=(MiniBombersMiner){.id=i,.player_x=10+i*10,.player_y=10,.tnt=2};
        m->partner=(MiniBombersMiner){.id=1-i,.player_x=20-i*10,.player_y=10,.tnt=2};
        m->tiles[10][11]=m->tiles[11][20]=MINI_BOMBERS_ROCK;
        m->tiles[10][10]=MINI_BOMBERS_CAMPFIRE;
        m->tiles[10][12]=MINI_BOMBERS_FUNGUS;
        m->tiles[12][20]=MINI_BOMBERS_MARSH;
        memset(m->enemies,0,sizeof(m->enemies));
    }
    assert(arena_tnt(&a[0],3) && arena_tnt(&a[1],5));
    assert(!arena_tnt(&a[1],7));
    drop=1;
    for (int i=0; i<4; i++) step(0);
    drop=0;
    for (int i=0; i<8; i++) step(0);
    compare();
    assert(!a[0].tnt_aim && !a[1].tnt_aim);
    assert(g[0].bombs[0].aim==3 && g[0].bombs[1].aim==5);
    assert(g[0].miner.tnt==1 && g[0].partner.tnt==1);
    for (int i=0; i<55; i++) step(0);
    compare();
    assert(mini_bombers_visible_tile(&g[0],11,10)==MINI_BOMBERS_BARE);
    assert(mini_bombers_visible_tile(&g[1],20,11)==MINI_BOMBERS_BARE);
    assert(mini_bombers_visible_tile(&g[1],10,10)==MINI_BOMBERS_CHARRED_LOGS);
    assert(mini_bombers_visible_tile(&g[0],12,10)==MINI_BOMBERS_BARE);
    assert(mini_bombers_visible_tile(&g[1],20,12)==MINI_BOMBERS_BURNT_MARSH);
    assert(g[0].scorch_steps && g[1].scorch_steps);
    for (int i=0;i<200;i++) step(0);
    compare();
    assert(!g[0].scorch_steps && g[1].tiles[10][10]==MINI_BOMBERS_CHARRED_LOGS);
    for (int i=0;i<2;i++) g[i].status = MINI_BOMBERS_WON;
    uint32_t balance = g[0].cash;
    arena_action(&a[0],&g[0]);
    for (int i=0;i<8;i++) step(0);
    compare();
    assert(a[1].shopping && g[1].cash==balance && g[1].blast_radius==3);
    assert(g[1].level==2 && a[1].round==2);
    // Simulate each shop transition and a guest-confirmed departure.
    for (int level=2;level<=MINI_MINES;level++)
    {
        for (int i=0;i<2;i++) arena_action(&a[i],&g[i]);
        for (int i=0;i<12;i++) step(0);
        compare();
        assert(!a[0].shopping && g[0].level==level);
        for (int i=0;i<2;i++)
        {
            MiniBombersGame *m=&g[i];
            m->gems=m->kills=m->relics=30;
            m->boss_hp=0;
            m->tiles[m->exit_y][m->exit_x]=MINI_BOMBERS_OPEN_EXIT;
            MiniBombersMiner *guest=i ? &m->miner : &m->partner;
            guest->player_x=m->exit_x;
            guest->player_y=m->exit_y;
            guest->invulnerable_ms=1000;
        }
        arena_action(&a[1],&g[1]);
        for (int i=0;i<4;i++) step(0);
        compare();
        assert(g[0].status==MINI_BOMBERS_WON);
        arena_action(&a[0],&g[0]);
        for (int i=0;i<8;i++) step(0);
        compare();
    }
    assert(g[1].level==1 && g[1].lives==6 && g[1].cash==500);
    memset(a,0,sizeof(a));
    memset(wire,0,sizeof(wire));
    for (int i=0;i<2;i++)
    {
        arena_init(&a[i],!i);
        wire[i].status=PEER_LINKED;
        wire[i].room=9903;
    }
    a[0].start_level=10;
    for (int i=0;i<10;i++) step(0);
    compare();
    assert(g[1].level==10 && g[1].coop && g[1].cash==1250);
    arena_buy(&a[0],&g[0],MINI_LANTERN);
    arena_buy(&a[1],&g[1],MINI_REMOTE);
    for (int i=0;i<5;i++) step(0);
    compare();
    assert(g[0].miner.kit.lantern && !g[0].miner.kit.remote);
    assert(g[1].miner.kit.remote && !g[1].miner.kit.lantern);
    for (int i=0;i<50;i++) step(0);
    arena_init(&a[1],false);
    memset(&g[1],0,sizeof(g[1]));
    for (int i=0;i<25;i++) step(0);
    compare();
    arena_buy(&a[1],&g[1],MINI_ARMOR);
    for (int i=0;i<5;i++) step(0);
    compare();
    assert(g[1].miner.kit.armor==1 && g[1].miner.kit.remote==1);
    for (int i=0;i<2;i++) arena_action(&a[i],&g[i]);
    for (int i=0;i<10;i++) step(0);
    assert(arena_tnt(&a[1],TOOL_REMOTE));
    for (int i=0;i<15;i++) step(0);
    compare();
    assert(mini_has_remote(&g[1]) && !mini_has_remote(&g[0]));
    // Diverge, drop both data and ACKs, and corrupt one chunk. The guest
    // must discard the partial state and retry without advancing the host.
    g[1].cash++;
    for (int i=0;i<20 && !a[0].syncing;i++) step(0);
    assert(a[0].syncing && a[1].syncing);
    const uint32_t frozen=a[0].tick;
    bool corrupted=false, retried=false;
    for (int i=0;i<400 && a[0].syncing;i++)
    {
        assert(a[0].tick==frozen);
        drop=i%7==3 ? 0 : i%5==1 ? 1 : -1;
        if (a[1].chunk==8 && !corrupted)
        {
            g[1].tiles[1][1]^=1;
            corrupted=true;
        }
        step(0);
        if (corrupted && !a[1].chunk) retried=true;
    }
    drop=-1;
    step(0); // Last host confirmation may itself have been dropped.
    assert(corrupted && retried && !a[0].syncing && !a[1].syncing);
    compare();
    for (int i=0;i<40;i++) step(0);
    // Cold guest reconnect, with a lower packet sequence and no game data.
    arena_init(&a[1],false);
    memset(&g[1],0,sizeof(g[1]));
    for (int i=0;i<40 && !a[0].syncing;i++) step(0);
    assert(a[0].syncing);
    // Lose the guest again while the host is halfway through a transfer.
    for (int i=0;i<40;i++) step(0);
    assert(a[0].chunk>20);
    arena_init(&a[1],false);
    memset(&g[1],0,sizeof(g[1]));
    for (int i=0;i<150 && a[0].syncing;i++) step(0);
    assert(!a[0].syncing && !a[1].syncing && mini_has_remote(&g[1]));
    compare();
    assert(arena_tnt(&a[1],TOOL_TRIGGER));
    for (int i=0;i<4;i++) step(0);
    compare();
    assert(!mini_has_remote(&g[1]));
}
