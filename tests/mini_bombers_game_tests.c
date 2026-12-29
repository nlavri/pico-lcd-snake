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
            if (seen[y][x] || g->tiles[y][x] == MINI_BOMBERS_ROCK) continue;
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
        assert(g->tiles[e->y][e->x] != MINI_BOMBERS_CAMPFIRE);
        for (int j = 0; j < i; j++)
        {
            const int a = e->x-g->enemies[j].x, b = e->y-g->enemies[j].y;
            assert(a*a+b*b >= 8*8);
        }
    }
    int streams = 0, bridges = 0, roads = 0, bends = 0;
    int pools = 0, puddles = 0;
    int previous = 0;
    for (int y = 1; y < MINI_BOMBERS_ROWS-1; y++)
    {
        int bank = mini_bombers_bank_distance(y,g->level);
        if (bank == 0) streams++;
        int first = 0, last = 0;
        for (int x = 1; x < MINI_BOMBERS_COLUMNS-1; x++)
        {
            const int tile = g->tiles[y][x];
            if (tile == MINI_BOMBERS_PUDDLE) { assert(bank > 1); puddles++; }
            if (tile == MINI_BOMBERS_LAKE || tile == MINI_BOMBERS_FALL_POOL)
            {
                assert(bank <= 1 && seen[y][x]);
                pools++;
                if (tile == MINI_BOMBERS_FALL_POOL)
                {
                    falls++;
                    assert(g->tiles[y-1][x] == MINI_BOMBERS_ROCK);
                }
            }
            if (tile == MINI_BOMBERS_CAMPFIRE) assert(bank > 1);
            if (tile == MINI_BOMBERS_TARMAC || tile == MINI_BOMBERS_BRIDGE)
            {
                if (!first) first = x;
                else assert(x == last+1);
                last = x;
                roads++;
            }
            if (bank == 0)
            {
                assert(tile == MINI_BOMBERS_BRIDGE || tile == MINI_BOMBERS_STREAM ||
                    tile == MINI_BOMBERS_LAKE);
                if (tile == MINI_BOMBERS_BRIDGE)
                {
                    assert(g->tiles[y-1][x] == MINI_BOMBERS_TARMAC);
                    assert(g->tiles[y+1][x] == MINI_BOMBERS_TARMAC);
                }
                assert(seen[y][x]);
                bridges += tile == MINI_BOMBERS_BRIDGE;
            }
            else if (bank == 1)
                assert(tile == MINI_BOMBERS_FLOOR || tile == MINI_BOMBERS_TARMAC ||
                    tile == MINI_BOMBERS_LAKE || tile == MINI_BOMBERS_FALL_POOL);
            else assert(tile != MINI_BOMBERS_STREAM && tile != MINI_BOMBERS_BRIDGE);
        }
        assert(first && last-first <= 2);
        if (previous) assert(previous == first || previous == last);
        if (first != last) bends++;
        previous = first == previous ? last : first;
    }
    assert(streams == 3 && bridges == 3);
    assert(pools && puddles);
    assert(roads < 160 && bends >= 5);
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
    assert(g.tiles[9][11] == MINI_BOMBERS_FLOOR);
    assert(!mini_bombers_game_has_flame(&g, 12, 8));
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
    mini_bombers_game_update(&g,g.enemy_step_ms);
    assert(g.enemies[0].x == 9);
    assert(g.enemies[1].x == 16 && g.tiles[10][16] == MINI_BOMBERS_DIRT);
    assert(g.enemies[2].x == 21);
    mini_bombers_game_update(&g,g.enemy_step_ms);
    assert(g.lives == 2 && g.enemies[2].x == 21);
}

int main(void)
{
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
        assert(!miner.miner.dig_ms && miner.tiles[1][4] == MINI_BOMBERS_FLOOR);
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
