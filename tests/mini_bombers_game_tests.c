#include <assert.h>

#include "mini_bombers_game.h"

static uint32_t deterministic_random(void *context)
{
    uint32_t *value = context;
    *value = *value * 1664525u + 1013904223u;
    return *value;
}

static int check_routes(const MiniBombersGame *g)
{
    int falls = 0;
    bool seen[MINI_BOMBERS_ROWS][MINI_BOMBERS_COLUMNS] = {0};
    int queue[MINI_BOMBERS_ROWS * MINI_BOMBERS_COLUMNS];
    int count = 1;
    queue[0] = MINI_BOMBERS_COLUMNS + 1;
    seen[1][1] = true;
    for (int i = 0; i < count; i++)
    {
        const int steps[] = {-1, 1, -MINI_BOMBERS_COLUMNS, MINI_BOMBERS_COLUMNS};
        for (int j = 0; j < 4; j++)
        {
            const int next = queue[i] + steps[j];
            const int x = next % MINI_BOMBERS_COLUMNS, y = next / MINI_BOMBERS_COLUMNS;
            if (seen[y][x] || mini_bombers_blocks_miner(g->tiles[y][x])) continue;
            seen[y][x] = true;
            queue[count++] = next;
        }
    }
    assert(seen[g->exit_y][g->exit_x]);
    assert(g->tiles[2][3] == MINI_BOMBERS_CAMPFIRE);
    for (int i = 0; i < g->enemies_remaining; i++)
    {
        const MiniBombersEnemy *e = &g->enemies[i];
        const int dx = e->x-1, dy = e->y-1;
        assert(dx*dx+dy*dy >= 14*14);
        assert(seen[e->y][e->x]);
        assert(g->tiles[e->y][e->x] != MINI_BOMBERS_CAMPFIRE);
        for (int j = 0; j < i; j++)
        {
            const int a = e->x-g->enemies[j].x, b = e->y-g->enemies[j].y;
            assert(a*a+b*b >= 8*8);
        }
    }
    int bridges=0, roads=0, pools=0, marsh=0, fungi=0, rooms=0, previous=0;
    for (int y=1; y<MINI_BOMBERS_ROWS-1; y++)
    {
        int first=0, last=0;
        for (int x=1; x<MINI_BOMBERS_COLUMNS-1; x++)
        {
            const int tile=g->tiles[y][x];
            assert(seen[y][x] == !mini_bombers_blocks_miner(tile));
            if (tile == MINI_BOMBERS_LAKE) pools++;
            if (tile == MINI_BOMBERS_MARSH) marsh++;
            if (tile == MINI_BOMBERS_FUNGUS) fungi++;
            if (tile == MINI_BOMBERS_CRACK)
            {
                rooms++;
                assert(g->tiles[y+1][x+1]==MINI_BOMBERS_FALL_POOL);
                assert(seen[y][x-1]);
                for (int j=1; j<=3; j++)
                    for (int i=-1; i<=3; i++) assert(g->tiles[y-j][x+i]==MINI_BOMBERS_SEALED);
            }
            if (tile == MINI_BOMBERS_FALL_POOL)
            {
                falls++;
                assert(g->tiles[y-1][x]==MINI_BOMBERS_ROCK);
            }
            if (tile == MINI_BOMBERS_TARMAC || tile == MINI_BOMBERS_BRIDGE)
            {
                if (!first) first=x;
                else assert(x==last+1);
                last=x;
                roads++;
            }
            if (tile == MINI_BOMBERS_BRIDGE)
            {
                bridges++;
                assert(g->tiles[y-1][x]==MINI_BOMBERS_TARMAC);
                assert(g->tiles[y+1][x]==MINI_BOMBERS_TARMAC);
                assert(mini_bombers_deep_water(g->tiles[y][x-1]));
                assert(mini_bombers_deep_water(g->tiles[y][x+1]));
            }
        }
        assert(first && last-first<=2);
        if (previous) assert(previous==first || previous==last);
        previous = first==previous ? last : first;
    }
    for (int sector=0; sector<3; sector++)
    {
        int bends=0, decks=0;
        for (int x=1; x<MINI_BOMBERS_COLUMNS-1; x++)
        {
            const int y=mini_bombers_river_row(x,sector,g->level);
            const int tile=g->tiles[y][x];
            assert(mini_bombers_deep_water(tile) || tile==MINI_BOMBERS_BRIDGE);
            decks += tile==MINI_BOMBERS_BRIDGE;
            if (x==1 || x==MINI_BOMBERS_COLUMNS-2)
            {
                const int edge=x==1 ? 0 : MINI_BOMBERS_COLUMNS-1;
                assert(g->tiles[y][edge]==MINI_BOMBERS_ROCK);
                assert(mini_bombers_visible_tile(g,edge,y)==MINI_BOMBERS_STREAM);
            }
            if (x==1) continue;
            const int prev=mini_bombers_river_row(x-1,sector,g->level);
            if (prev==y) continue;
            bends++;
            assert(prev==y-1 || prev==y+1);
            assert(mini_bombers_deep_water(g->tiles[prev][x]) ||
                mini_bombers_deep_water(g->tiles[y][x-1]));
        }
        assert(bends>=10 && decks==1);
    }
    assert(bridges==3 && roads<160 && pools && marsh && fungi);
    assert(rooms==2 && falls==2);
    return falls;
}

static void check_blasts(void)
{
    MiniBombersGame g;
    uint32_t seed = 10;
    mini_bombers_game_init(&g, deterministic_random, &seed);
    for (int y = 5; y <= 15; y++)
        for (int x = 5; x <= 55; x++)
            g.tiles[y][x] = MINI_BOMBERS_FLOOR;
    g.blast_radius = MINI_BOMBERS_MAX_RANGE;
    g.bomb_capacity = MINI_BOMBERS_MAX_CAPACITY;
    for (int i = 0; i < g.bomb_capacity; i++)
    {
        g.miner.player_x = 10 + 12*i;
        g.miner.player_y = 10;
        assert(mini_bombers_game_place_bomb(&g));
    }
    g.miner.player_x = g.miner.player_y = 1;
    mini_bombers_game_update(&g, g.bomb_fuse_ms);
    assert(g.flame_count == MINI_BOMBERS_MAX_FLAMES);
    for (int y = -5; y <= 5; y++)
        for (int x = -5; x <= 5; x++)
            assert(mini_bombers_game_has_flame(&g, 10+x, 10+y) == (x*x+y*y <= 25));
    assert(mini_bombers_game_has_flame(&g, 49, 14));
    mini_bombers_game_update(&g, 400);
    assert(g.flame_count == 0);

    g.tiles[10][9] = MINI_BOMBERS_ROCK;
    g.tiles[9][11] = MINI_BOMBERS_DIRT;
    g.miner.player_x = g.miner.player_y = 10;
    assert(mini_bombers_game_place_bomb(&g));
    g.bombs[0].fuse_ms = 1;
    g.miner.player_x = g.miner.player_y = 13;
    assert(mini_bombers_game_place_bomb(&g));
    g.miner.player_x = g.miner.player_y = 1;
    mini_bombers_game_update(&g, 1);
    assert(!g.bombs[1].active);
    assert(!mini_bombers_game_has_flame(&g, 9, 9));
    assert(mini_bombers_terrain(g.tiles[9][11]) == MINI_BOMBERS_BARE);
    assert(!mini_bombers_game_has_flame(&g, 12, 8));
}

static void check_burned_ground(void)
{
    MiniBombersGame g = {.lives=3, .blast_radius=2, .enemy_step_ms=10000,
        .miner={.player_x=2,.player_y=2}};
    g.tiles[10][10] = g.tiles[10][8] = g.tiles[13][10] = MINI_BOMBERS_FUNGUS;
    g.tiles[10][9] = MINI_BOMBERS_ROCK;
    g.tiles[10][11] = MINI_BOMBERS_MARSH;
    g.tiles[10][12] = MINI_BOMBERS_CAMPFIRE;
    g.tiles[9][10] = MINI_BOMBERS_TARMAC;
    g.tiles[11][10] = MINI_BOMBERS_BRIDGE;
    g.tiles[12][10] = MINI_BOMBERS_LAKE;
    g.tiles[9][11] = MINI_BOMBERS_RELIC;
    g.tiles[10][14] = MINI_BOMBERS_FUNGUS;
    g.bombs[0] = (MiniBombersBomb){1,10,10,true,0};
    g.bombs[1] = (MiniBombersBomb){999,12,10,true,3};
    mini_bombers_game_update(&g,1);
    assert(!g.bombs[1].active && !g.cash && g.lives==3);
    assert(mini_bombers_visible_tile(&g,10,10)==MINI_BOMBERS_BARE);
    assert(mini_bombers_visible_tile(&g,14,10)==MINI_BOMBERS_BARE);
    assert(mini_bombers_visible_tile(&g,12,10)==MINI_BOMBERS_CHARRED_LOGS);
    assert(mini_bombers_visible_tile(&g,11,10)==MINI_BOMBERS_BURNT_MARSH);
    assert(mini_bombers_visible_tile(&g,10,9)==MINI_BOMBERS_TARMAC);
    assert(g.tiles[10][8]==MINI_BOMBERS_FUNGUS && g.tiles[13][10]==MINI_BOMBERS_FUNGUS);
    assert(g.tiles[11][10]==MINI_BOMBERS_BRIDGE && g.tiles[12][10]==MINI_BOMBERS_LAKE);
    assert(g.tiles[9][11]==MINI_BOMBERS_RELIC);
    assert(mini_bombers_scorch(g.tiles[10][10])==7);
    mini_bombers_game_update(&g,1800);
    assert(!g.flame_count && mini_bombers_scorch(g.tiles[10][10])==5);
    g.miner.player_x=11;
    g.miner.player_y=10;
    MiniBombersGame intact=g;
    intact.tiles[10][11]=MINI_BOMBERS_MARSH;
    mini_bombers_walk(&g,1800,0,false,50);
    mini_bombers_walk(&intact,1800,0,false,50);
    assert(g.miner.offset_x>0 && g.miner.offset_x==intact.miner.offset_x);
    g.miner.player_x=2;
    g.bombs[0]=(MiniBombersBomb){1,12,10,true,3};
    mini_bombers_game_update(&g,1);
    assert(mini_bombers_scorch(g.tiles[10][12])==7);
    mini_bombers_game_update(&g,4500);
    assert(g.tiles[10][10]==MINI_BOMBERS_BARE && g.tiles[10][11]==MINI_BOMBERS_BURNT_MARSH);
    assert(g.tiles[9][10]==MINI_BOMBERS_TARMAC && mini_bombers_scorch(g.tiles[10][12])==2);
    mini_bombers_game_update(&g,1800);
    assert(!g.scorch_steps && g.tiles[10][12]==MINI_BOMBERS_CHARRED_LOGS);
}

static void check_crossings(void)
{
    const MiniBombersTile water[] = {
        MINI_BOMBERS_STREAM, MINI_BOMBERS_LAKE, MINI_BOMBERS_FALL_POOL
    };
    for (int i=0; i<3; i++)
    {
        MiniBombersGame g = {.miner={.player_x=8,.player_y=8}};
        g.tiles[9][8] = water[i];
        assert(!mini_bombers_game_move(&g,MINI_BOMBERS_DIRECTION_DOWN));
        assert(g.miner.player_y==8 && g.tiles[9][8]==water[i] && !g.miner.dig_ms);
        g.tiles[9][8] = MINI_BOMBERS_PUDDLE;
        assert(mini_bombers_game_move(&g,MINI_BOMBERS_DIRECTION_DOWN));
        assert(g.tiles[9][8]==MINI_BOMBERS_PUDDLE);
    }

    for (int iso=0; iso<2; iso++)
    {
        MiniBombersGame g = {.miner={.player_x=8,.player_y=8}};
        for (int x=1; x<MINI_BOMBERS_COLUMNS-1; x++)
            g.tiles[9][x] = water[x%3];
        // The ISO stick (-2,+1) follows increasing world Y.
        const int sx = iso ? -1900 : 0, sy = iso ? 950 : 1900;
        for (int t=0; t<12; t++) mini_bombers_walk(&g,sx,sy,iso,50);
        assert(g.miner.player_y==8 && g.miner.offset_y>0 && g.miner.offset_y<88);
        // Pushing diagonally along a shoreline must slide without crossing.
        for (int t=0; t<12; t++) mini_bombers_walk(&g,iso ? 0 : 1500,1500,iso,50);
        assert(g.miner.player_x>8 && g.miner.player_y==8 && g.miner.offset_y<88);
        g.tiles[9][8] = MINI_BOMBERS_BRIDGE;
        g.miner = (MiniBombersMiner){.player_x=8,.player_y=8,.offset_x=100};
        for (int t=0; t<8; t++) mini_bombers_walk(&g,sx,sy,iso,50);
        assert(g.miner.player_y==8); // Footprint straddles the bridge and water.
        g.miner.offset_x = 0;
        for (int t=0; t<8; t++) mini_bombers_walk(&g,sx,sy,iso,50);
        assert(g.miner.player_y>9 && g.miner.player_x==8);
        for (int t=0; t<8; t++) mini_bombers_walk(&g,-sx,-sy,iso,50);
        assert(g.miner.player_y==8 && g.tiles[9][8]==MINI_BOMBERS_BRIDGE);
    }
}

static void check_caverns(void)
{
    MiniBombersGame g;
    uint32_t seed = 43;
    mini_bombers_game_init(&g,deterministic_random,&seed);
    for (int i=0; i<MINI_BOMBERS_MAX_ENEMIES; i++) g.enemies[i].alive=false;
    assert(g.miner.tnt==2);
    int rooms=0;
    for (int y=1; y<MINI_BOMBERS_ROWS-1; y++)
        for (int x=1; x<MINI_BOMBERS_COLUMNS-1; x++)
        {
            if (g.tiles[y][x]!=MINI_BOMBERS_CRACK) continue;
            assert(g.tiles[y-1][x]==MINI_BOMBERS_SEALED);
            assert(g.tiles[y+1][x+1]==MINI_BOMBERS_FALL_POOL);
            g.miner.player_x=x-1;
            g.miner.player_y=y;
            if (rooms++ == 0)
            {
                assert(mini_bombers_game_move(&g,MINI_BOMBERS_DIRECTION_RIGHT));
                assert(g.miner.dig_ms && g.tiles[y][x]==MINI_BOMBERS_FLOOR);
                assert(mini_bombers_game_move(&g,MINI_BOMBERS_DIRECTION_UP));
                assert(mini_bombers_game_move(&g,MINI_BOMBERS_DIRECTION_UP));
                const uint32_t cash=g.cash;
                assert(g.tiles[y-2][x+1]==MINI_BOMBERS_RELIC);
                assert(mini_bombers_game_move(&g,MINI_BOMBERS_DIRECTION_RIGHT));
                assert(mini_bombers_game_move(&g,MINI_BOMBERS_DIRECTION_LEFT));
                assert(mini_bombers_game_move(&g,MINI_BOMBERS_DIRECTION_RIGHT));
                assert(g.cash==cash+300 && g.tiles[y-2][x+1]==MINI_BOMBERS_FLOOR);
                assert(g.miner.tnt==3);
            }
            else
            {
                assert(mini_bombers_game_place_bomb(&g));
                g.miner.player_x=g.miner.player_y=1;
                mini_bombers_game_update(&g,g.bomb_fuse_ms);
                assert(g.tiles[y][x]==MINI_BOMBERS_FLOOR);
                assert(g.tiles[y-2][x+1]==MINI_BOMBERS_RELIC);
            }
            assert(g.tiles[y+1][x+1]==MINI_BOMBERS_FALL_POOL);
            int colony=0;
            for (int j=1; j<=3; j++)
                for (int i=-1; i<=3; i++)
                {
                    assert(mini_bombers_game_is_revealed(&g,x+i,y-j));
                    const int t=g.tiles[y-j][x+i];
                    assert(t==MINI_BOMBERS_FLOOR || t==MINI_BOMBERS_FUNGUS || t==MINI_BOMBERS_RELIC);
                    colony+=t==MINI_BOMBERS_FUNGUS;
                }
            assert(colony==5);
            assert(mini_bombers_game_is_revealed(&g,x+4,y-4));
            assert(g.tiles[y-4][x+4]==MINI_BOMBERS_ROCK);
        }
    assert(rooms==2);
    for (int iso=0; iso<2; iso++)
    {
        MiniBombersGame dry={.miner={.player_x=8,.player_y=8}}, mud=dry;
        mud.tiles[8][8]=MINI_BOMBERS_MARSH;
        MiniBombersGame preview=mud;
        const int sy=iso ? 950 : 0;
        mini_bombers_walk(&dry,1900,sy,iso,50);
        mini_bombers_walk(&mud,1900,sy,iso,50);
        mini_bombers_preview_walk(&preview,1900,sy,iso,50);
        const int dx=mud.miner.offset_x;
        assert(dx>0 && dx==preview.miner.offset_x);
        assert(dx*5>=dry.miner.offset_x*3-5 && dx*5<=dry.miner.offset_x*3+5);
    }
}

static void check_river_mouths(void)
{
    for (int side=0; side<2; side++)
    {
        const int edge=side ? MINI_BOMBERS_COLUMNS-1 : 0;
        const int step=side ? -1 : 1;
        const int bank=edge+step;
        const MiniBombersDirection outward=side ? MINI_BOMBERS_DIRECTION_RIGHT :
            MINI_BOMBERS_DIRECTION_LEFT;
        uint32_t seed=1;
        MiniBombersGame g={.lives=3,.enemy_step_ms=400,.enemies_remaining=1,
            .random_source=deterministic_random,.random_context=&seed};
        g.tiles[8][edge]=MINI_BOMBERS_ROCK;
        g.tiles[8][bank]=MINI_BOMBERS_STREAM;
        g.miner.player_x=bank+step;
        g.miner.player_y=8;
        assert(!mini_bombers_game_move(&g,outward));
        assert(mini_bombers_visible_tile(&g,edge,8)==MINI_BOMBERS_STREAM);
        assert(mini_bombers_blocks_miner(g.tiles[8][edge]));
        g.miner.player_x=8;
        g.miner.player_y=12;
        g.tiles[7][bank]=g.tiles[9][bank]=g.tiles[8][bank+step]=MINI_BOMBERS_ROCK;
        for (int kind=0; kind<MINI_ENEMY_KINDS; kind++)
        {
            seed=1; // First movement roll is above the idle threshold.
            g.enemies[0]=(MiniBombersEnemy){.alive=true,.kind=kind,.x=bank,.y=8};
            for (int turn=0; turn<6; turn++)
            {
                mini_bombers_game_update(&g,400);
                assert(g.enemies[0].x==bank && g.enemies[0].y==8);
            }
        }
    }
}

static void check_water_enemies(void)
{
    for (int kind=0; kind<MINI_ENEMY_KINDS; kind++)
    {
        uint32_t seed = 1;
        MiniBombersGame g = {.random_source=deterministic_random,.random_context=&seed,
            .enemy_step_ms=400,.enemies_remaining=1,.lives=3};
        g.enemies[0] = (MiniBombersEnemy){.alive=true,.kind=kind,.x=8,.y=8};
        g.tiles[8][7] = g.tiles[7][8] = g.tiles[9][8] = MINI_BOMBERS_ROCK;
        g.tiles[8][9] = MINI_BOMBERS_LAKE;
        mini_bombers_game_update(&g,400);
        const bool ground = kind==MINI_SPIDER || kind==MINI_BEETLE;
        assert(g.enemies[0].x==(ground ? 8 : 9));
        if (ground)
        {
            g.tiles[8][9] = MINI_BOMBERS_BRIDGE;
            mini_bombers_game_update(&g,400);
            assert(g.enemies[0].x==9);
        }
    }
}

static void check_enemy_blasts(void)
{
    // Direct hit, trailing edge, completely clear, and rock cover.
    const int dx[] = {1,-1,0,0}, dy[] = {0,0,1,-1};
    for (int kind=0;kind<MINI_ENEMY_KINDS;kind++)
    for (int dir=0;dir<4;dir++)
    for (int pose=0;pose<4;pose++)
    {
        MiniBombersGame g = { .lives=3, .blast_radius=2, .enemy_step_ms=400,
            .enemies_remaining=1, .enemy_elapsed_ms=pose==2 ? 300 : 80 };
        const int distance = pose==0 ? 2 : 3;
        g.enemies[0] = (MiniBombersEnemy){.alive=true,.kind=kind,
            .x=10+distance*dx[dir],.y=10+distance*dy[dir],.dx=dx[dir],.dy=dy[dir]};
        g.bombs[0] = (MiniBombersBomb){.active=true,.x=10,.y=10,.fuse_ms=1};
        if (pose==3) g.tiles[10+dy[dir]][10+dx[dir]] = MINI_BOMBERS_ROCK;
        mini_bombers_game_update(&g,1);
        assert(g.enemies[0].alive == (pose>=2));
        assert(g.cash == (pose>=2 ? 0 : 250));
    }
}

static void check_monsters(void)
{
    MiniBombersGame g;
    uint32_t seed = 12;
    mini_bombers_game_init(&g, deterministic_random, &seed);
    for (int i = 0; i < MINI_BOMBERS_MAX_ENEMIES; i++)
        g.enemies[i].alive = false;
    for (int y = 8; y <= 12; y++)
        for (int x = 8; x <= 22; x++)
            g.tiles[y][x] = MINI_BOMBERS_ROCK;
    g.miner.player_x = 8;
    g.miner.player_y = 10;
    g.enemies[0] = (MiniBombersEnemy){.alive=true,.kind=MINI_SPIDER,.x=10,.y=10};
    g.enemies[1] = (MiniBombersEnemy){.alive=true,.kind=MINI_BAT,.x=15,.y=10};
    g.enemies[2] = (MiniBombersEnemy){.alive=true,.kind=MINI_SLIME,.x=20,.y=10};
    for (int x = 8; x <= 11; x++) g.tiles[10][x] = MINI_BOMBERS_FLOOR;
    g.tiles[10][15] = g.tiles[10][19] = g.tiles[10][20] = MINI_BOMBERS_FLOOR;
    g.tiles[10][16] = MINI_BOMBERS_DIRT;
    g.tiles[10][21] = MINI_BOMBERS_STREAM;
    // Isolate enemy decisions from how many RNG calls map generation uses.
    seed = 1;
    mini_bombers_game_update(&g,g.enemy_step_ms);
    assert(g.enemies[0].x == 9);
    assert(g.enemies[1].x == 16 && g.tiles[10][16] == MINI_BOMBERS_DIRT);
    assert(g.enemies[2].x == 21);
    mini_bombers_game_update(&g,g.enemy_step_ms);
    assert(g.lives == 2 && g.enemies[2].x == 21);
}

static void check_tnt(void)
{
    BlastCell path[MINI_BOMBERS_TNT_CELLS];
    for (int dir=1; dir<=8; dir++)
    {
        MiniBombersGame g={.lives=3,.enemy_step_ms=5000,.bomb_capacity=2,.bomb_fuse_ms=750,
            .miner={.player_x=10,.player_y=10,.tnt=2}};
        for (int y=5; y<=15; y++)
            for (int x=5; x<=15; x++) g.tiles[y][x]=MINI_BOMBERS_ROCK;
        g.tiles[10][10]=MINI_BOMBERS_FLOOR;
        const unsigned n=mini_bombers_tnt_path(&g,10,10,dir,path);
        assert(n==(dir%2 ? 4u : 6u));
        assert(mini_bombers_place_tnt(&g,dir));
        assert(g.bombs[0].aim==dir && g.bombs[0].fuse_ms==1500);
        assert(!mini_bombers_place_tnt(&g,dir) && g.miner.tnt==1);
        g.miner.player_x=2;
        mini_bombers_game_update(&g,1499);
        assert(!g.flame_count);
        mini_bombers_game_update(&g,1);
        assert(g.flame_count==n+1 && g.lives==3);
        int x=10,y=10;
        for (unsigned i=0; i<n; i++)
        {
            const int dx=path[i].x-x, dy=path[i].y-y;
            assert(dx*dx+dy*dy==1);
            x=path[i].x; y=path[i].y;
            assert(mini_bombers_terrain(g.tiles[y][x])==MINI_BOMBERS_BARE && mini_bombers_game_has_flame(&g,x,y));
        }
    }
    MiniBombersGame g={.lives=3,.enemy_step_ms=5000,.bomb_capacity=2,.bomb_fuse_ms=750,
        .blast_radius=2,.miner={.player_x=1,.player_y=1,.tnt=1}};
    assert(!mini_bombers_place_tnt(&g,0) && !mini_bombers_place_tnt(&g,9));
    assert(!mini_bombers_place_tnt(&g,1) && !mini_bombers_place_tnt(&g,7));
    assert(!mini_bombers_tnt_path(&g,94,62,3,path) && !mini_bombers_tnt_path(&g,94,62,5,path));
    const int blocks[]={MINI_BOMBERS_STREAM,MINI_BOMBERS_LAKE,MINI_BOMBERS_FALL_POOL,MINI_BOMBERS_SEALED};
    for (unsigned i=0; i<sizeof(blocks)/sizeof(blocks[0]); i++)
    {
        g.tiles[1][2]=blocks[i];
        assert(!mini_bombers_place_tnt(&g,3));
    }
    g.tiles[1][2]=MINI_BOMBERS_ROCK;
    g.tiles[2][2]=MINI_BOMBERS_FALL_POOL;
    assert(!mini_bombers_place_tnt(&g,3) && g.miner.tnt==1);
    g.tiles[2][2]=MINI_BOMBERS_FLOOR;
    g.tiles[1][3]=MINI_BOMBERS_BRIDGE;
    g.tiles[1][4]=MINI_BOMBERS_LAKE;
    assert(mini_bombers_place_tnt(&g,3));
    g.miner.player_x=3;
    assert(!mini_bombers_place_tnt(&g,3) && !g.miner.tnt);
    assert(mini_bombers_game_place_bomb(&g));
    g.bombs[1].fuse_ms=2000;
    mini_bombers_game_update(&g,1500);
    assert(mini_bombers_terrain(g.tiles[1][2])==MINI_BOMBERS_BARE && g.tiles[1][3]==MINI_BOMBERS_BRIDGE);
    assert(g.tiles[1][4]==MINI_BOMBERS_LAKE && !g.bombs[1].active && g.lives==2);
}

int main(void)
{
    check_tnt();
    check_burned_ground();
    check_crossings();
    check_river_mouths();
    check_caverns();
    check_water_enemies();
    check_monsters();
    {
        MiniBombersGame miner;
        uint32_t rng = 11;
        mini_bombers_game_init(&miner, deterministic_random, &rng);
        assert(mini_bombers_game_move(&miner, MINI_BOMBERS_DIRECTION_RIGHT));
        assert(!miner.miner.dig_ms);
        miner.tiles[1][3] = MINI_BOMBERS_DIRT;
        assert(mini_bombers_game_move(&miner, MINI_BOMBERS_DIRECTION_RIGHT));
        assert(miner.miner.dig_ms && miner.tiles[1][3] == MINI_BOMBERS_FLOOR);
        assert(mini_bombers_game_update(&miner, 90));
        assert(miner.miner.dig_ms);
        assert(mini_bombers_game_move(&miner, MINI_BOMBERS_DIRECTION_LEFT));
        assert(!miner.miner.dig_ms);
        miner.tiles[1][3] = MINI_BOMBERS_DIRT;
        assert(mini_bombers_game_move(&miner, MINI_BOMBERS_DIRECTION_RIGHT));
        assert(mini_bombers_game_update(&miner, 170));
        assert(!miner.miner.dig_ms);
        assert(mini_bombers_game_place_bomb(&miner));
        miner.tiles[1][4] = MINI_BOMBERS_DIRT;
        miner.miner.player_x = 8;
        mini_bombers_game_update(&miner, miner.bomb_fuse_ms);
        assert(!miner.miner.dig_ms && mini_bombers_terrain(miner.tiles[1][4]) == MINI_BOMBERS_BARE);
    }
    check_blasts();
    check_enemy_blasts();
    MiniBombersGame game;
    uint32_t seed = 1;
    mini_bombers_game_init(&game, deterministic_random, &seed);

    assert(game.lives == 3);
    assert(!mini_bombers_walk(&game, 200, -100, false, 50));
    assert(mini_bombers_walk(&game, 900, 0, false, 50));
    const int slow = game.miner.offset_x;
    assert(slow > 0 && !mini_bombers_walk(&game, 0, 0, false, 50));
    assert(game.miner.offset_x == slow);
    assert(mini_bombers_walk(&game, 2000, 0, false, 50));
    assert(game.miner.offset_x > slow * 2);
    mini_bombers_game_init(&game, deterministic_random, &seed);
    for (int i = 0; i < 6; i++)
        mini_bombers_walk(&game, -1500, 1500, false, 50);
    assert(game.miner.player_x == 1 && game.miner.offset_x > -88 && game.miner.player_y > 1);
    mini_bombers_game_init(&game, deterministic_random, &seed);
    game.tiles[2][2] = MINI_BOMBERS_ROCK;
    for (int i = 0; i < 3; i++)
    {
        mini_bombers_walk(&game, 1500, 1500, false, 50);
        assert(game.miner.player_x != 2 || game.miner.player_y != 2);
    }
    mini_bombers_game_init(&game, deterministic_random, &seed);
    assert(game.cash == 500);
    assert(game.blast_radius == 2);
    assert(game.bomb_capacity == 1);
    assert(game.bomb_fuse_ms == 1500);
    assert(game.level == 1);
    assert(game.enemy_step_ms == 400);
    assert(game.treasures_remaining == 32);
    assert(game.enemies_remaining == 6);
    assert(game.tiles[game.exit_y][game.exit_x] ==
        MINI_BOMBERS_HIDDEN_EXIT);
    assert(mini_bombers_game_is_revealed(&game, 1, 1));
    assert(!mini_bombers_game_is_revealed(
        &game, MINI_BOMBERS_COLUMNS - 2, MINI_BOMBERS_ROWS - 2));
    for (int x = 0; x < MINI_BOMBERS_COLUMNS; x++)
    {
        assert(game.tiles[0][x] == MINI_BOMBERS_ROCK);
        assert(game.tiles[MINI_BOMBERS_ROWS - 1][x] == MINI_BOMBERS_ROCK);
    }

    assert(!mini_bombers_game_move(
        &game, MINI_BOMBERS_DIRECTION_LEFT));
    assert(mini_bombers_game_move(
        &game, MINI_BOMBERS_DIRECTION_RIGHT));
    game.tiles[1][3] = MINI_BOMBERS_TREASURE;
    game.treasures_remaining++;
    assert(mini_bombers_game_move(
        &game, MINI_BOMBERS_DIRECTION_RIGHT));
    assert(game.miner.player_x == 3);
    assert(game.treasures_remaining == 32);
    assert(game.cash >= 100);

    mini_bombers_game_init(&game, deterministic_random, &seed);
    assert(mini_bombers_game_place_bomb(&game));
    assert(!mini_bombers_game_place_bomb(&game));
    game.miner.player_x = 5;
    game.miner.player_y = 1;
    assert(mini_bombers_game_update(&game, 1500));
    assert(!game.bombs[0].active);
    assert(mini_bombers_game_has_flame(&game, 1, 1));
    assert(mini_bombers_game_has_flame(&game, 2, 1));

    const int exit_x = game.exit_x;
    const int exit_y = game.exit_y;
    game.miner.player_x = (int8_t)(exit_x - 1);
    game.miner.player_y = (int8_t)exit_y;
    game.tiles[exit_y][exit_x - 1] = MINI_BOMBERS_FLOOR;
    assert(mini_bombers_game_move(
        &game, MINI_BOMBERS_DIRECTION_RIGHT));
    assert(game.tiles[exit_y][exit_x] == MINI_BOMBERS_OPEN_EXIT);
    assert(game.status == MINI_BOMBERS_PLAYING);
    assert(mini_bombers_game_move(
        &game, MINI_BOMBERS_DIRECTION_RIGHT));
    assert(game.status == MINI_BOMBERS_WON);

    game.cash = 1000;
    assert(mini_bombers_game_buy_upgrade(
        &game, MINI_BOMBERS_EQUIPMENT_BLAST));
    assert(game.blast_radius == 3);
    assert(mini_bombers_game_buy_upgrade(
        &game, MINI_BOMBERS_EQUIPMENT_FUSE));
    assert(game.bomb_fuse_ms == 1250);
    assert(mini_bombers_game_buy_upgrade(
        &game, MINI_BOMBERS_EQUIPMENT_CAPACITY));
    assert(game.bomb_capacity == 2);

    const uint32_t retained_cash = game.cash;
    mini_bombers_game_start_level(&game, 4);
    assert(game.level == 4);
    assert(game.cash == retained_cash);
    assert(game.blast_radius == 3);
    assert(game.bomb_fuse_ms == 1250);
    assert(game.bomb_capacity == 2);
    assert(game.enemies_remaining == MINI_BOMBERS_MAX_ENEMIES);
    assert(game.enemy_step_ms == 346);
    assert(game.treasures_remaining == 44);
    assert(game.status == MINI_BOMBERS_PLAYING);
    int falls = 0;
    for (unsigned level = 1; level <= UINT8_MAX; level++)
    {
        mini_bombers_game_start_level(&game, (uint8_t)level);
        falls += check_routes(&game);
        assert(game.enemies_remaining >= 6);
    }

    assert(falls > 0);
    return 0;
}
