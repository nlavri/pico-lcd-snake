#include "mini_bombers_game.h"

#include <stddef.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

enum
{
    DEFAULT_BOMB_FUSE_MS = 1500,
    MINIMUM_BOMB_FUSE_MS = 750,
    FLAME_TICK_MS = 90,
    SCORCH_STEP_MS = 900,
    PLAYER_INVULNERABLE_MS = 900,
    INITIAL_ENEMY_STEP_MS = 400,
    MINIMUM_ENEMY_STEP_MS = 250,
    DEFAULT_BLAST_RADIUS = 2,
    MAXIMUM_BLAST_RADIUS = MINI_BOMBERS_MAX_RANGE,
    DEFAULT_BOMB_CAPACITY = 1,
    MAXIMUM_BOMB_CAPACITY = MINI_BOMBERS_MAX_CAPACITY,
    REVEAL_RADIUS = 4,
};

static uint32_t random_value(MiniBombersGame *game)
{
    return game->random_source == NULL
        ? 0 : game->random_source(game->random_context);
}

static bool inside_map(int x, int y)
{
    return x >= 0 && x < MINI_BOMBERS_COLUMNS &&
        y >= 0 && y < MINI_BOMBERS_ROWS;
}

static bool spawn_clearance(int x, int y)
{
    return x + y <= 5;
}

static void set_revealed(MiniBombersGame *game, int x, int y)
{
    if (!inside_map(x, y)) return;
    const unsigned index = (unsigned)(y * MINI_BOMBERS_COLUMNS + x);
    game->revealed[index / 8u] |= (uint8_t)(1u << (index % 8u));
}

bool mini_bombers_game_is_revealed(
    const MiniBombersGame *game, int x, int y)
{
    if (!inside_map(x, y)) return false;
    const unsigned index = (unsigned)(y * MINI_BOMBERS_COLUMNS + x);
    return (game->revealed[index / 8u] &
        (uint8_t)(1u << (index % 8u))) != 0;
}

static void reveal_around(MiniBombersGame *game, int center_x, int center_y)
{
    for (int dy = -REVEAL_RADIUS; dy <= REVEAL_RADIUS; dy++)
    {
        for (int dx = -REVEAL_RADIUS; dx <= REVEAL_RADIUS; dx++)
        {
            if (dx * dx + dy * dy <= REVEAL_RADIUS * REVEAL_RADIUS + 2)
                set_revealed(game, center_x + dx, center_y + dy);
        }
    }
}

// Leave a clear perimeter around each 12x10 sector. Even the widest
// outcrop has a diggable path around it without storing a navigation map.
static bool outcrop(int x, int y, unsigned level)
{
    const unsigned key = (unsigned)(x/12)*2654435761u ^
        (unsigned)(y/10)*2246822519u ^ level*3266489917u;
    const int dx = x%12 - 4 - (int)((key >> 12) % 4);
    const int dy = y%10 - 4 - (int)((key >> 20) % 3);
    // Keep the outside bank passable where a lake meets the west wall.
    return x > 1 && x < 93 && y < 61 && dx*dx + 2*dy*dy <= 2 + (int)(key >> 29);
}

// Interpolate alternating bends. The maximum step is one row per column.
// Rendering uses this same centreline to keep the valley floor level.
int mini_bombers_valley(int sector, unsigned level)
{
    return 10 + sector*20 + (int)((level+sector*7u)%3u);
}

int mini_bombers_river_row(int x, int sector, unsigned level)
{
    const unsigned seed = level*3266489917u ^ sector*2246822519u;
    const unsigned t = (unsigned)(x+1) + (seed>>27);
    const int run = 9 + (int)((seed>>16)%6);
    const unsigned leg = t/run;
    const int u = t%run;
    const int a = 1 + (int)(((leg*2654435761u)^seed)%3);
    const int b = 1 + (int)((((leg+1)*2654435761u)^seed)%3);
    const int shift = (a*(run-u) - b*u + 3*run + run/2)/run-3;
    return mini_bombers_valley(sector,level) + (leg&1 ? -shift : shift);
}

static bool track(int tile)
{
    return tile == MINI_BOMBERS_TARMAC || tile == MINI_BOMBERS_BRIDGE;
}

static bool beside_water(const MiniBombersGame *g, int x, int y)
{
    return mini_bombers_deep_water(g->tiles[y-1][x]) ||
        mini_bombers_deep_water(g->tiles[y+1][x]) ||
        mini_bombers_deep_water(g->tiles[y][x-1]) ||
        mini_bombers_deep_water(g->tiles[y][x+1]);
}

// A single haul track curves in runs. Keep the approaches to bridges
// straight and leave room for the spawn and exit fallback at the edges.
static void carve_track(MiniBombersGame *game)
{
    int x = 8 + (int)(random_value(game) % 18u);
    int direction = 1, remaining = 0;
    for (int y = 1; y < MINI_BOMBERS_ROWS-1; y++)
    {
        game->tiles[y][x] = MINI_BOMBERS_TARMAC;
        if (abs(y-mini_bombers_valley(y/20,game->level)) <= 4 || y == MINI_BOMBERS_ROWS-2) continue;
        if (!remaining)
        {
            remaining = 4 + (int)(random_value(game) % 7u);
            direction = x < 15 ? 1 : x > MINI_BOMBERS_COLUMNS-16 ? -1 :
                (random_value(game) >> 29) < 3 ? -1 : 1;
            continue;
        }
        remaining--;
        int steps = (int)(random_value(game) % 3u);
        while (steps-- > 0)
        {
            if (x + direction < 3 || x + direction > MINI_BOMBERS_COLUMNS-4)
            {
                remaining = 0;
                break;
            }
            x += direction;
            game->tiles[y][x] = MINI_BOMBERS_TARMAC;
        }
    }
}

// Cluster loose soil into seams with open pockets between them. The
// previous row is read before its replacement so the result has no scan bias.
static void join_soil(MiniBombersGame *g)
{
    for (int y=2; y<MINI_BOMBERS_ROWS-2; y++)
        for (int x=2; x<MINI_BOMBERS_COLUMNS-2; x++)
        {
            if (spawn_clearance(x,y) || g->tiles[y][x]==MINI_BOMBERS_ROCK) continue;
            int dirt=0;
            for (int j=y-1; j<=y+1; j++)
                for (int i=x-1; i<=x+1; i++)
                    dirt += g->tiles[j][i]==MINI_BOMBERS_DIRT;
            if (dirt>=6 || (dirt==5 && g->tiles[y][x]==MINI_BOMBERS_DIRT))
                set_revealed(g,x,y);
        }
    for (int y=2; y<MINI_BOMBERS_ROWS-2; y++)
        for (int x=2; x<MINI_BOMBERS_COLUMNS-2; x++)
            if (g->tiles[y][x]!=MINI_BOMBERS_ROCK)
                g->tiles[y][x]=mini_bombers_game_is_revealed(g,x,y) ?
                    MINI_BOMBERS_DIRT : MINI_BOMBERS_FLOOR;
    memset(g->revealed,0,sizeof(g->revealed));
}

static void generate_map(MiniBombersGame *game)
{
    const unsigned dirt_chance = 65u +
        (game->level > 6 ? 6u : game->level);
    for (int y = 0; y < MINI_BOMBERS_ROWS; y++)
    {
        for (int x = 0; x < MINI_BOMBERS_COLUMNS; x++)
        {
            if (x == 0 || y == 0 || x == MINI_BOMBERS_COLUMNS - 1 ||
                y == MINI_BOMBERS_ROWS - 1)
                game->tiles[y][x] = MINI_BOMBERS_ROCK;
            else if (spawn_clearance(x, y))
                game->tiles[y][x] = MINI_BOMBERS_FLOOR;
            else if (outcrop(x, y, game->level))
                game->tiles[y][x] = MINI_BOMBERS_ROCK;
            else
                game->tiles[y][x] = (random_value(game) % 100u) < dirt_chance
                    ? MINI_BOMBERS_DIRT : MINI_BOMBERS_FLOOR;
        }
    }
    join_soil(game);
    carve_track(game);
}

static bool can_hide_item(const MiniBombersGame *game, int x, int y)
{
    return (game->tiles[y][x] == MINI_BOMBERS_DIRT ||
            game->tiles[y][x] == MINI_BOMBERS_FLOOR) &&
        !beside_water(game,x,y) &&
        !spawn_clearance(x, y);
}

static void place_treasures(MiniBombersGame *game, uint8_t target_count)
{
    for (size_t attempts = 0;
         game->treasures_remaining < target_count &&
             attempts < 8192;
         attempts++)
    {
        const int x = 1 + (int)(random_value(game) %
            (MINI_BOMBERS_COLUMNS - 2));
        const int y = 1 + (int)(random_value(game) %
            (MINI_BOMBERS_ROWS - 2));
        if (can_hide_item(game, x, y) &&
            game->tiles[y][x] != MINI_BOMBERS_TREASURE &&
            game->tiles[y][x] != MINI_BOMBERS_HIDDEN_EXIT)
        {
            game->tiles[y][x] = MINI_BOMBERS_TREASURE;
            game->treasures_remaining++;
        }
    }
}

static void place_exit(MiniBombersGame *game)
{
    for (size_t attempts = 0; attempts < 4096; attempts++)
    {
        const int x = MINI_BOMBERS_COLUMNS / 2 + (int)(random_value(game) %
            (MINI_BOMBERS_COLUMNS / 2 - 2));
        const int y = MINI_BOMBERS_ROWS / 3 + (int)(random_value(game) %
            (MINI_BOMBERS_ROWS * 2 / 3 - 2));
        if (can_hide_item(game, x, y))
        {
            game->tiles[y][x] = MINI_BOMBERS_HIDDEN_EXIT;
            game->exit_x = (int8_t)x;
            game->exit_y = (int8_t)y;
            return;
        }
    }
    game->exit_x = MINI_BOMBERS_COLUMNS - 2;
    game->exit_y = MINI_BOMBERS_ROWS - 2;
    game->tiles[game->exit_y][game->exit_x] = MINI_BOMBERS_HIDDEN_EXIT;
}

// Keep spawns on dry, reachable ground without cutting through cliffs.
static void place_enemy(MiniBombersGame *game, int region, int slot)
{
    const int left = 5 + 19*(region%5), top = 5 + 31*(region/5);
    const int sx = random_value(game)%11, sy = random_value(game)%23;
    int x = 0, y = 0;
    for (int n=0; n<11*23; n++)
    {
        x = left + (sx + n%11)%11;
        y = top + (sy + n/11)%23;
        if (region == 0 && y < 15) y += 10;
        const int tile = game->tiles[y][x];
        if (!beside_water(game,x,y) && (tile == MINI_BOMBERS_DIRT ||
            tile == MINI_BOMBERS_FLOOR || tile == MINI_BOMBERS_TREASURE)) break;
    }
    game->enemies[slot] = (MiniBombersEnemy){
        .x = (int8_t)x, .y = (int8_t)y, .alive = true, .kind = slot % MINI_ENEMY_KINDS,
    };
    static const int8_t offsets[][2] = {
        {0, 0}, {0, -1}, {0, 1}, {-1, 0}, {1, 0},
    };
    for (size_t i = 0; i < sizeof(offsets) / sizeof(offsets[0]); i++)
    {
        const int cell_x = x + offsets[i][0];
        const int cell_y = y + offsets[i][1];
        if (cell_x > 0 && cell_y > 0 &&
            cell_x < MINI_BOMBERS_COLUMNS - 1 &&
            cell_y < MINI_BOMBERS_ROWS - 1 &&
            (game->tiles[cell_y][cell_x] == MINI_BOMBERS_DIRT ||
             game->tiles[cell_y][cell_x] == MINI_BOMBERS_TREASURE))
        {
            if (game->tiles[cell_y][cell_x] == MINI_BOMBERS_TREASURE &&
                game->treasures_remaining > 0)
                game->treasures_remaining--;
            game->tiles[cell_y][cell_x] = MINI_BOMBERS_FLOOR;
        }
    }
}

// A dry apron surrounds the sealed room. Keep the ledge to the left
// of the waterfall clear so the crack is reachable from the riverbank.
static void alcove(MiniBombersGame *g, int x, int y)
{
    const int roof=MINI_BOMBERS_CAVE_DEPTH+1, side=MINI_BOMBERS_CAVE_HALF_WIDTH+1;
    for (int j=-roof-1; j<=0; j++)
        for (int i=-side-1; i<=side+1; i++)
        {
            const bool apron=abs(i)>side || j < -roof || (j==0 && i < -1);
            const bool shell=abs(i)==side || j==-roof || j==0;
            g->tiles[y+j][x+i]=apron ? MINI_BOMBERS_FLOOR :
                shell ? MINI_BOMBERS_ROCK : MINI_BOMBERS_SEALED;
        }
    g->tiles[y][x-1]=MINI_BOMBERS_CRACK;
    g->tiles[y+1][x]=MINI_BOMBERS_FALL_POOL;
}

static void open_alcove(MiniBombersGame *g, int x, int y)
{
    g->tiles[y][x]=MINI_BOMBERS_FLOOR;
    // Keep an open aisle from the seam to the chest. Colonies grow along
    // the walls, leaving space for two miners to pass each other.
    const int side=MINI_BOMBERS_CAVE_HALF_WIDTH+1;
    for (int j=0; j<=MINI_BOMBERS_CAVE_DEPTH+1; j++)
        for (int i=-side; i<=side; i++)
        {
            const int col=x+1+i, row=y-j;
            if (!inside_map(col,row)) continue;
            // Reveal the enclosing shell too, even at the far corner.
            set_revealed(g,col,row);
            if (g->tiles[row][col]!=MINI_BOMBERS_SEALED) continue;
            const bool fungus=(abs(i)==MINI_BOMBERS_CAVE_HALF_WIDTH && j!=2) ||
                (i==1 && j==2);
            g->tiles[row][col]=(i==0 && j==2) ? MINI_BOMBERS_RELIC :
                fungus ? MINI_BOMBERS_FUNGUS : MINI_BOMBERS_FLOOR;
        }
    reveal_around(g,x,y);
}

static void add_water(MiniBombersGame *g)
{
    for (int sector=0; sector<3; sector++)
    {
        const int base = mini_bombers_valley(sector,g->level);
        int bridge = 0, prev = 0;
        for (int x=1; x<MINI_BOMBERS_COLUMNS-1; x++)
        {
            const int y = mini_bombers_river_row(x,sector,g->level);
            const bool deck = track(g->tiles[y][x]);
            if (deck) bridge = x;
            g->tiles[y][x] = deck ? MINI_BOMBERS_BRIDGE : MINI_BOMBERS_STREAM;
            // Fill diagonal gaps on the side away from the bridge.
            if (prev && prev != y)
            {
                if (deck) g->tiles[y][x-1] = MINI_BOMBERS_STREAM;
                else g->tiles[prev][x] = MINI_BOMBERS_STREAM;
            }
            prev = y;
        }
        // Broad, asymmetric basins with undisturbed bridge approaches.
        const int start = 10 + random_value(g)%8;
        for (int x=start; x<89; x+=23+(int)(random_value(g)%8))
        {
            if (abs(x-bridge)<9) continue;
            const int radius = 4 + random_value(g)%3;
            for (int i=-radius; i<=radius; i++)
            {
                const int y = mini_bombers_river_row(x+i,sector,g->level);
                const int span = 1+(radius*radius-i*i)*2/(radius*radius);
                const int north = y-span < base-5 ? base-5 : y-span;
                const int south = y+span > base+5 ? base+5 : y+span;
                for (int j=north; j<=south; j++)
                    if (!track(g->tiles[j][x+i])) g->tiles[j][x+i] = MINI_BOMBERS_LAKE;
            }
        }
        // Reserve a level waterfall shelf clear of the track and the spawn.
        // On the lower rivers the rooms have space for a full rock roof.
        if (sector)
        {
            int x = 16 + random_value(g)%64;
            for (int n=0; n<64; n++, x=x==79 ? 16 : x+1)
            {
                if (abs(x-bridge)<10) continue;
                int y = base-3;
                for (int i=-4; i<=4; i++)
                {
                    const int lip = mini_bombers_river_row(x+i,sector,g->level)-3;
                    if (lip < y) y = lip;
                }
                bool clear = true;
                for (int j=y-MINI_BOMBERS_CAVE_DEPTH-2; j<=base+3; j++)
                    for (int i=x-MINI_BOMBERS_CAVE_HALF_WIDTH-2; i<=x+MINI_BOMBERS_CAVE_HALF_WIDTH+2; i++)
                        if (track(g->tiles[j][i])) clear = false;
                if (!clear) continue;
                for (int i=-3; i<=3; i++)
                {
                    const int end = mini_bombers_river_row(x+i,sector,g->level);
                    for (int j=y+1+(abs(i)>1); j<=end; j++)
                        g->tiles[j][x+i] = MINI_BOMBERS_LAKE;
                }
                alcove(g,x,y);
                break;
            }
        }
    }
}

// Use the still-empty fog bitset as scratch during generation. Two sweeping
// passes per iteration cover long corridors without a flood-fill queue.
static void seal_pockets(MiniBombersGame *g)
{
    set_revealed(g,1,1);
    bool changed;
    do
    {
        changed = false;
        for (int d=1; d>=-1; d-=2)
            for (int y=d>0 ? 1 : MINI_BOMBERS_ROWS-2; y>0 && y<MINI_BOMBERS_ROWS-1; y+=d)
                for (int x=d>0 ? 1 : MINI_BOMBERS_COLUMNS-2; x>0 && x<MINI_BOMBERS_COLUMNS-1; x+=d)
                {
                    if (mini_bombers_blocks_miner(g->tiles[y][x]) ||
                        mini_bombers_game_is_revealed(g,x,y)) continue;
                    if (mini_bombers_game_is_revealed(g,x-d,y) ||
                        mini_bombers_game_is_revealed(g,x,y-d))
                    {
                        set_revealed(g,x,y);
                        changed = true;
                    }
                }
    } while (changed);
    for (int y=1; y<MINI_BOMBERS_ROWS-1; y++)
        for (int x=1; x<MINI_BOMBERS_COLUMNS-1; x++)
            if (!mini_bombers_blocks_miner(g->tiles[y][x]) && !mini_bombers_game_is_revealed(g,x,y))
                g->tiles[y][x] = MINI_BOMBERS_ROCK;
    memset(g->revealed,0,sizeof(g->revealed));
}

static void grow_caverns(MiniBombersGame *g)
{
    // Soft silt collects on the margins of broad pools, away from the road.
    for (int y=2; y<MINI_BOMBERS_ROWS-2; y++)
        for (int x=2; x<MINI_BOMBERS_COLUMNS-2; x++)
        {
            if (x+y<=6) continue;
            const int t = g->tiles[y][x];
            if (t!=MINI_BOMBERS_FLOOR && t!=MINI_BOMBERS_DIRT) continue;
            if (beside_water(g,x,y))
                g->tiles[y][x] = ((x/5+y/3+g->level)%3==0) ? MINI_BOMBERS_MARSH : MINI_BOMBERS_FLOOR;
            else if (t==MINI_BOMBERS_FLOOR && random_value(g)%43==7)
                g->tiles[y][x] = MINI_BOMBERS_PUDDLE;
        }
    // Beetles inhabit colonies rather than roaming deep water.
    for (int i=0; i<g->enemies_remaining; i++)
    {
        const MiniBombersEnemy *e = &g->enemies[i];
        if (e->kind != MINI_BEETLE && e->kind != MINI_SLIME) continue;
        for (int dy=-3; dy<=3; dy++)
            for (int dx=-5; dx<=5; dx++)
            {
                const int x=e->x+dx, y=e->y+dy;
                if (x<=0 || x>=MINI_BOMBERS_COLUMNS-1 || y<=0 || y>=MINI_BOMBERS_ROWS-1 ||
                    dx*dx+3*dy*dy > 17+(int)(random_value(g)%11)) continue;
                const int tile = g->tiles[y][x];
                if (tile == MINI_BOMBERS_FLOOR || tile == MINI_BOMBERS_DIRT)
                    g->tiles[y][x] = MINI_BOMBERS_FUNGUS;
            }
    }
}

void mini_bombers_game_init(
    MiniBombersGame *game,
    MiniBombersRandomSource random_source,
    void *random_context)
{
    memset(game, 0, sizeof(*game));
    game->random_source = random_source;
    game->random_context = random_context;
    game->lives = 3;
    game->cash = 500;
    game->bomb_fuse_ms = DEFAULT_BOMB_FUSE_MS;
    game->blast_radius = DEFAULT_BLAST_RADIUS;
    game->bomb_capacity = DEFAULT_BOMB_CAPACITY;
    mini_bombers_game_start_level(game, 1);
}

void mini_bombers_game_start_level(MiniBombersGame *game, uint8_t level)
{
    MiniBombersRandomSource random_source = game->random_source;
    void *random_context = game->random_context;
    const uint32_t cash = game->cash;
    const uint16_t bomb_fuse_ms = game->bomb_fuse_ms;
    const uint8_t blast_radius = game->blast_radius;
    const uint8_t bomb_capacity = game->bomb_capacity;
    const uint8_t lives = game->lives;
    memset(game, 0, sizeof(*game));
    game->random_source = random_source;
    game->random_context = random_context;
    game->cash = cash;
    game->bomb_fuse_ms = bomb_fuse_ms;
    game->blast_radius = blast_radius;
    game->bomb_capacity = bomb_capacity;
    game->lives = lives;
    game->level = level == 0 ? 1 : level;
    game->miner.player_x = 1;
    game->miner.player_y = 1;
    game->miner.player_facing = MINI_BOMBERS_DIRECTION_DOWN;
    game->miner.facing_y = 1;
    game->miner.tnt = 2;
    game->status = MINI_BOMBERS_PLAYING;
    const unsigned speed_increase = (unsigned)(game->level - 1u) * 18u;
    game->enemy_step_ms = speed_increase >=
        INITIAL_ENEMY_STEP_MS - MINIMUM_ENEMY_STEP_MS
        ? MINIMUM_ENEMY_STEP_MS
        : (uint16_t)(INITIAL_ENEMY_STEP_MS - speed_increase);
    generate_map(game);
    add_water(game);
    seal_pockets(game);
    place_exit(game);
    const unsigned requested_treasure = 28u + (unsigned)game->level * 4u;
    const uint8_t treasure_target = requested_treasure >
        MINI_BOMBERS_TREASURE_COUNT
        ? MINI_BOMBERS_TREASURE_COUNT : (uint8_t)requested_treasure;
    place_treasures(game, treasure_target);

    // Sample without replacement from ten separated regions. The margins
    // leave eight or more cells between neighbours even at maximum density.
    uint8_t regions[] = {0,1,2,3,4,5,6,7,8,9};
    _Static_assert(sizeof(regions) == MINI_BOMBERS_MAX_ENEMIES, "spawn regions");
    unsigned enemy_count = 4u + game->level * 2u;
    if (enemy_count > MINI_BOMBERS_MAX_ENEMIES)
        enemy_count = MINI_BOMBERS_MAX_ENEMIES;
    for (size_t i = 0; i < enemy_count; i++)
    {
        const size_t pick = i + random_value(game) % (MINI_BOMBERS_MAX_ENEMIES-i);
        const int region = regions[pick];
        regions[pick] = regions[i];
        place_enemy(game,region,i);
    }
    game->enemies_remaining = enemy_count;
    place_treasures(game, treasure_target);
    grow_caverns(game);
    // Use existing dry clearings. A dug tile must never sprout a fire.
    for (int y = 2; y < MINI_BOMBERS_ROWS-2; y++)
    {
        for (int x = 2; x < MINI_BOMBERS_COLUMNS-2; x++)
        {
            if (game->tiles[y][x] != MINI_BOMBERS_FLOOR || beside_water(game,x,y)) continue;
            if ((x == 3 && y == 2) ||
                (x+y > 7 && random_value(game)%65 == 1 &&
                 game->tiles[y-1][x] != MINI_BOMBERS_CAMPFIRE &&
                 game->tiles[y][x-1] != MINI_BOMBERS_CAMPFIRE))
            {
                bool occupied = false;
                for (unsigned i = 0; i < enemy_count; i++)
                    occupied |= game->enemies[i].x == x && game->enemies[i].y == y;
                if (!occupied) game->tiles[y][x] = MINI_BOMBERS_CAMPFIRE;
            }
        }
    }
    reveal_around(game, game->miner.player_x, game->miner.player_y);
}

static void direction_delta(
    MiniBombersDirection direction, int *dx, int *dy)
{
    *dx = 0;
    *dy = 0;
    if (direction == MINI_BOMBERS_DIRECTION_UP) *dy = -1;
    if (direction == MINI_BOMBERS_DIRECTION_DOWN) *dy = 1;
    if (direction == MINI_BOMBERS_DIRECTION_LEFT) *dx = -1;
    if (direction == MINI_BOMBERS_DIRECTION_RIGHT) *dx = 1;
}

void mini_bombers_swap_miners(MiniBombersGame *g)
{
    MiniBombersMiner tmp = g->miner;
    g->miner = g->partner;
    g->partner = tmp;
}

static void damage_player(MiniBombersGame *game, MiniBombersMiner *miner)
{
    if (game->status != MINI_BOMBERS_PLAYING || miner->invulnerable_ms > 0)
        return;
    miner->dig_ms = 0;
    if (game->lives > 0) game->lives--;
    if (game->lives == 0)
    {
        game->status = MINI_BOMBERS_LOST;
        return;
    }
    miner->player_x = 1 + miner->id;
    miner->player_y = 1;
    miner->invulnerable_ms = PLAYER_INVULNERABLE_MS;
    miner->offset_x = miner->offset_y = 0;
    miner->remainder_x = miner->remainder_y = 0;
    reveal_around(game, miner->player_x, miner->player_y);
}

static void check_enemy_contact(MiniBombersGame *game)
{
    for (size_t i = 0; i < MINI_BOMBERS_MAX_ENEMIES; i++)
    {
        if (game->enemies[i].alive &&
            game->enemies[i].x == game->miner.player_x &&
            game->enemies[i].y == game->miner.player_y)
        {
            damage_player(game, &game->miner);
            return;
        }
    }
}

bool mini_bombers_game_move(
    MiniBombersGame *game, MiniBombersDirection direction)
{
    if (game->status != MINI_BOMBERS_PLAYING) return false;
    game->miner.player_facing = direction;
    int dx;
    int dy;
    direction_delta(direction, &dx, &dy);
    const int x = game->miner.player_x + dx;
    const int y = game->miner.player_y + dy;
    if ((dx == 0 && dy == 0) || !inside_map(x, y) ||
        mini_bombers_blocks_miner(game->tiles[y][x]))
        return false;

    const MiniBombersTile tile = mini_bombers_terrain(game->tiles[y][x]);
    if (tile == MINI_BOMBERS_DIRT || tile == MINI_BOMBERS_HIDDEN_EXIT || tile == MINI_BOMBERS_CRACK)
    {
        // Two axis crossings during one diagonal step share a single swing.
        if (game->miner.dig_ms <= 45) game->miner.dig_ms = 165;
    }
    else if (game->miner.dig_ms < 150)
        game->miner.dig_ms = 0;
    if (tile == MINI_BOMBERS_CRACK)
        open_alcove(game,x,y);
    else if (tile == MINI_BOMBERS_RELIC)
    {
        game->tiles[y][x] = MINI_BOMBERS_FLOOR;
        game->cash += 300;
        game->miner.tnt++;
    }
    else if (tile == MINI_BOMBERS_DIRT)
    {
        game->tiles[y][x] = MINI_BOMBERS_FLOOR;
        game->cash += 1;
    }
    else if (tile == MINI_BOMBERS_TREASURE)
    {
        game->tiles[y][x] = MINI_BOMBERS_FLOOR;
        if (game->treasures_remaining > 0) game->treasures_remaining--;
        game->cash += 100;
    }
    else if (tile == MINI_BOMBERS_HIDDEN_EXIT)
    {
        game->tiles[y][x] = MINI_BOMBERS_OPEN_EXIT;
        reveal_around(game, x, y);
        return true;
    }

    game->miner.player_x = (int8_t)x;
    game->miner.player_y = (int8_t)y;
    reveal_around(game, x, y);
    if (game->tiles[y][x] == MINI_BOMBERS_OPEN_EXIT)
        game->status = MINI_BOMBERS_WON;
    check_enemy_contact(game);
    return true;
}

// Sweep a small footprint one axis at a time. A blocked axis leaves the
// other free to slide, and the footprint prevents diagonal corner cuts.
static bool walk_axis(MiniBombersGame *g, bool vertical, int delta, bool preview)
{
    if (!delta || g->status != MINI_BOMBERS_PLAYING) return false;
    int16_t *offset = vertical ? &g->miner.offset_y : &g->miner.offset_x;
    const int other = vertical ? g->miner.offset_x : g->miner.offset_y;
    const int sign = delta > 0 ? 1 : -1;
    int next = *offset + delta;
    if (sign*next >= 88)
    {
        const int edge = other >= 88 ? 1 : other <= -88 ? -1 : 0;
        for (int i = 0; i <= 1; i++)
        {
            const int x = g->miner.player_x + (vertical ? i*edge : sign);
            const int y = g->miner.player_y + (vertical ? sign : i*edge);
            if (!inside_map(x,y) || mini_bombers_blocks_miner(g->tiles[y][x]))
                return false;
        }
    }
    if (sign*next >= 128)
    {
        const MiniBombersDirection dir = vertical
            ? (sign > 0 ? MINI_BOMBERS_DIRECTION_DOWN : MINI_BOMBERS_DIRECTION_UP)
            : (sign > 0 ? MINI_BOMBERS_DIRECTION_RIGHT : MINI_BOMBERS_DIRECTION_LEFT);
        if (preview)
        {
            const int x = g->miner.player_x + (vertical ? 0 : sign);
            const int y = g->miner.player_y + (vertical ? sign : 0);
            // Only step onto known ground. Crossing into an interaction
            // needs a confirmed turn, even on the disposable render copy.
            if (!mini_bombers_game_is_revealed(g,x,y) ||
                mini_bombers_game_has_flame(g,x,y)) return false;
            const MiniBombersTile tile = mini_bombers_terrain(g->tiles[y][x]);
            if (tile == MINI_BOMBERS_DIRT || tile == MINI_BOMBERS_HIDDEN_EXIT ||
                tile == MINI_BOMBERS_OPEN_EXIT || tile == MINI_BOMBERS_TREASURE ||
                tile == MINI_BOMBERS_CRACK || tile == MINI_BOMBERS_RELIC) return false;
            for (int i=0; i<MINI_BOMBERS_MAX_ENEMIES; i++)
                if (g->enemies[i].alive && g->enemies[i].x == x && g->enemies[i].y == y)
                    return false;
            g->miner.player_x = x;
            g->miner.player_y = y;
        }
        else
        {
            const int old = vertical ? g->miner.player_y : g->miner.player_x;
            const bool changed = mini_bombers_game_move(g, dir);
            if ((vertical ? g->miner.player_y : g->miner.player_x) != old + sign)
                return changed;
        }
        next -= sign * 256;
    }
    *offset = (int16_t)next;
    g->miner.stride += (uint16_t)(sign*delta);
    g->miner.player_step = (uint8_t)(g->miner.stride / 160);
    return true;
}

static bool walk(MiniBombersGame *g, int sx, int sy,
    bool iso, uint32_t elapsed_ms, bool preview)
{
    if (g->status != MINI_BOMBERS_PLAYING || !elapsed_ms) return false;
    const int magnitude = (int)sqrtf((float)(sx*sx + sy*sy));
    if (magnitude <= 400)
    {
        g->miner.remainder_x = g->miner.remainder_y = 0;
        return false;
    }
    const int speed = magnitude >= 1900 ? 1536 : (magnitude-400)*1536/1500;
    // Invert the 2:1 projection, then normalize in world space.
    const int x = iso ? sx + 2*sy : sx;
    const int y = iso ? 2*sy - sx : sy;
    const int length = (int)sqrtf((float)(x*x + y*y));
    const int vx = x*speed/length, vy = y*speed/length;
    const uint8_t lives = g->lives;
    bool changed = false;
    if (elapsed_ms > 100) elapsed_ms = 100;
    while (elapsed_ms && g->status == MINI_BOMBERS_PLAYING)
    {
        const int dt = elapsed_ms > 12 ? 12 : (int)elapsed_ms;
        elapsed_ms -= dt;
        const bool mud = mini_bombers_mud(mini_bombers_terrain(
            g->tiles[(int)g->miner.player_y][(int)g->miner.player_x]));
        const int dx = (mud ? vx*3/5 : vx)*dt + g->miner.remainder_x;
        const int dy = (mud ? vy*3/5 : vy)*dt + g->miner.remainder_y;
        g->miner.remainder_x = dx % 1000;
        g->miner.remainder_y = dy % 1000;
        changed |= walk_axis(g, false, dx/1000, preview);
        if (g->lives != lives) break;
        changed |= walk_axis(g, true, dy/1000, preview);
        if (g->lives != lives) break;
    }
    const int fx = sx*5/magnitude, fy = sy*5/magnitude;
    const int facing_x = (fx >= 2) - (fx <= -2);
    const int facing_y = (fy >= 2) - (fy <= -2);
    changed |= g->miner.facing_x != facing_x || g->miner.facing_y != facing_y;
    g->miner.facing_x = facing_x;
    g->miner.facing_y = facing_y;
    g->miner.player_facing = facing_x ? (facing_x > 0 ? MINI_BOMBERS_DIRECTION_RIGHT :
        MINI_BOMBERS_DIRECTION_LEFT) : (facing_y > 0 ? MINI_BOMBERS_DIRECTION_DOWN :
        MINI_BOMBERS_DIRECTION_UP);
    return changed;
}

bool mini_bombers_walk(MiniBombersGame *g, int sx, int sy, bool iso, uint32_t elapsed_ms)
{
    return walk(g,sx,sy,iso,elapsed_ms,false);
}

void mini_bombers_preview_walk(MiniBombersGame *g, int sx, int sy, bool iso, uint32_t elapsed_ms)
{
    walk(g,sx,sy,iso,elapsed_ms,true);
}

bool mini_bombers_can_plant(const MiniBombersGame *game)
{
    if (game->status != MINI_BOMBERS_PLAYING) return false;
    uint8_t active_bombs = 0;
    for (size_t i = 0; i < MINI_BOMBERS_MAX_BOMBS; i++)
    {
        if (game->bombs[i].active)
        {
            active_bombs++;
            if (game->bombs[i].x == game->miner.player_x &&
                game->bombs[i].y == game->miner.player_y)
                return false;
        }
    }
    return active_bombs < game->bomb_capacity;
}

static bool place_charge(MiniBombersGame *game, unsigned aim)
{
    if (!mini_bombers_can_plant(game)) return false;
    for (size_t i = 0; i < MINI_BOMBERS_MAX_BOMBS; i++)
    {
        if (!game->bombs[i].active)
        {
            game->bombs[i] = (MiniBombersBomb){
                .fuse_ms = aim ? DEFAULT_BOMB_FUSE_MS : game->bomb_fuse_ms,
                .aim = aim,
                .x = game->miner.player_x,
                .y = game->miner.player_y,
                .active = true,
            };
            return true;
        }
    }
    return false;
}

bool mini_bombers_game_place_bomb(MiniBombersGame *game)
{
    return place_charge(game,0);
}

static bool tunnel_cell(const MiniBombersGame *g, int x, int y)
{
    if (x<=0 || x>=MINI_BOMBERS_COLUMNS-1 || y<=0 || y>=MINI_BOMBERS_ROWS-1)
        return false;
    const int t=g->tiles[y][x];
    return t!=MINI_BOMBERS_SEALED && !mini_bombers_deep_water(t) &&
        !(t==MINI_BOMBERS_ROCK && g->tiles[y+1][x]==MINI_BOMBERS_FALL_POOL);
}

// One trace for the targeting overlay, placement validation and detonation.
// Cut one shoulder of a diagonal through solid stone so the miner can follow.
unsigned mini_bombers_tnt_path(const MiniBombersGame *g, int x, int y,
    unsigned aim, BlastCell cells[MINI_BOMBERS_TNT_CELLS])
{
    static const BlastCell step[]={{0,0},{0,-1},{1,-1},{1,0},{1,1},
        {0,1},{-1,1},{-1,0},{-1,-1}};
    if (!aim || aim>8) return 0;
    const int dx=step[aim].x, dy=step[aim].y;
    const int range=MINI_BOMBERS_TNT_RANGE-(dx && dy);
    unsigned count=0;
    for (int i=0; i<range; i++)
    {
        if (!tunnel_cell(g,x+dx,y+dy)) break;
        if (dx && dy && mini_bombers_blocks_miner(g->tiles[y][x+dx]) &&
            mini_bombers_blocks_miner(g->tiles[y+dy][x]))
        {
            if (tunnel_cell(g,x+dx,y)) cells[count++]=(BlastCell){x+dx,y};
            else if (tunnel_cell(g,x,y+dy)) cells[count++]=(BlastCell){x,y+dy};
            else break;
        }
        x+=dx;
        y+=dy;
        cells[count++]=(BlastCell){x,y};
    }
    return count;
}

bool mini_bombers_place_tnt(MiniBombersGame *game, unsigned aim)
{
    BlastCell path[MINI_BOMBERS_TNT_CELLS];
    if (!game->miner.tnt || !mini_bombers_tnt_path(game,game->miner.player_x,
        game->miner.player_y,aim,path) || !place_charge(game,aim)) return false;
    game->miner.tnt--;
    return true;
}

int mini_bombers_step_left(const MiniBombersGame *g)
{
    if (!g->enemy_step_ms) return 0;
    const int left = 256 - g->enemy_elapsed_ms*384/g->enemy_step_ms;
    return left > 0 ? left : 0;
}

static void eliminate_at(MiniBombersGame *game, int x, int y)
{
    if (game->miner.player_x == x && game->miner.player_y == y) damage_player(game, &game->miner);
    if (game->coop && game->partner.player_x == x && game->partner.player_y == y)
        damage_player(game, &game->partner);
    for (size_t i = 0; i < MINI_BOMBERS_MAX_ENEMIES; i++)
    {
        MiniBombersEnemy *enemy = &game->enemies[i];
        // A moving sprite overlaps its departure tile until its trailing
        // edge clears it. Keep direct hits on the destination lethal too.
        if (!enemy->alive) continue;
        const bool trailing = enemy->x-enemy->dx == x && enemy->y-enemy->dy == y &&
            mini_bombers_step_left(game) >= 64;
        if ((enemy->x == x && enemy->y == y) || trailing)
        {
            enemy->alive = false;
            if (game->enemies_remaining > 0) game->enemies_remaining--;
            game->cash += 250;
        }
    }
}

static void explode_bomb(MiniBombersGame *game, size_t bomb_index);

// Shared by the centre, round blast, TNT path and chain reactions. A
// destroyed floor decoration must not grow back when the ash disappears.
static void burn_ground(MiniBombersGame *game, int x, int y)
{
    uint8_t *cell = &game->tiles[y][x];
    MiniBombersTile tile = mini_bombers_terrain(*cell);
    if (tile == MINI_BOMBERS_FLOOR && mini_bombers_cave_door(game,x,y,tile)) return;
    if (tile == MINI_BOMBERS_FLOOR || tile == MINI_BOMBERS_FUNGUS)
        tile = MINI_BOMBERS_BARE;
    else if (tile == MINI_BOMBERS_CAMPFIRE)
        tile = MINI_BOMBERS_CHARRED_LOGS;
    else if (tile == MINI_BOMBERS_MARSH)
        tile = MINI_BOMBERS_BURNT_MARSH;
    else if (tile != MINI_BOMBERS_BARE && tile != MINI_BOMBERS_BURNT_MARSH &&
             tile != MINI_BOMBERS_CHARRED_LOGS && tile != MINI_BOMBERS_TARMAC)
        return;
    *cell = tile | (MINI_BOMBERS_SCORCH_STAGES * MINI_BOMBERS_SCORCH_STEP);
    game->scorch_steps = MINI_BOMBERS_SCORCH_STAGES;
}

static bool fade_scorches(MiniBombersGame *game, uint32_t elapsed_ms)
{
    if (!game->scorch_steps) return false;
    const uint32_t elapsed = game->scorch_elapsed_ms + elapsed_ms;
    const unsigned steps = elapsed / SCORCH_STEP_MS;
    game->scorch_elapsed_ms = elapsed % SCORCH_STEP_MS;
    if (!steps) return false;
    // At most one map pass per interval, even after a long update.
    for (int y = 0; y < MINI_BOMBERS_ROWS; ++y)
        for (int x = 0; x < MINI_BOMBERS_COLUMNS; ++x)
        {
            uint8_t *cell = &game->tiles[y][x];
            const unsigned age = mini_bombers_scorch(*cell);
            if (age) *cell -= (steps < age ? steps : age) * MINI_BOMBERS_SCORCH_STEP;
        }
    game->scorch_steps = steps >= game->scorch_steps ? 0 : game->scorch_steps - steps;
    if (!game->scorch_steps) game->scorch_elapsed_ms = 0;
    return true;
}

static void ignite_cell(MiniBombersGame *game, int x, int y)
{
    burn_ground(game,x,y);
    for (size_t i = 0; i < game->flame_count; i++)
    {
        if (game->flames[i].ticks > 0 &&
            game->flames[i].cell == y*MINI_BOMBERS_COLUMNS+x)
        {
            game->flames[i].ticks = MINI_BOMBERS_FLAME_TICKS;
            goto flame_recorded;
        }
    }
    if (game->flame_count < MINI_BOMBERS_MAX_FLAMES)
    {
        game->flames[game->flame_count++] = (MiniBombersFlame){
            .cell = y*MINI_BOMBERS_COLUMNS+x, .ticks = MINI_BOMBERS_FLAME_TICKS,
        };
    }
flame_recorded:
    set_revealed(game, x, y);
    eliminate_at(game, x, y);
    for (size_t i = 0; i < MINI_BOMBERS_MAX_BOMBS; i++)
    {
        if (game->bombs[i].active && game->bombs[i].x == x &&
            game->bombs[i].y == y)
            explode_bomb(game, i);
    }
}

static bool blast_wall(int tile)
{
    return tile == MINI_BOMBERS_ROCK || tile == MINI_BOMBERS_SEALED;
}

// Traverse from centre to centre. Solid corners stop diagonal travel.
static bool blast_reaches(const MiniBombersGame *g, int x, int y, int dx, int dy)
{
    const int sx = dx < 0 ? -1 : 1, sy = dy < 0 ? -1 : 1;
    const int nx = dx*sx, ny = dy*sy;
    if (!inside_map(x+dx, y+dy)) return false;
    int ix = 0, iy = 0;
    while (ix < nx || iy < ny)
    {
        const int cmp = (2*ix+1)*ny - (2*iy+1)*nx;
        if (cmp == 0 && (blast_wall(g->tiles[y][x+sx]) ||
                         blast_wall(g->tiles[y+sy][x])))
            return false;
        if (cmp <= 0) { x += sx; ix++; }
        if (cmp >= 0) { y += sy; iy++; }
        const MiniBombersTile tile = mini_bombers_terrain(g->tiles[y][x]);
        if (blast_wall(tile)) return false;
        if (ix == nx && iy == ny) return true;
        if (tile == MINI_BOMBERS_DIRT || tile == MINI_BOMBERS_TREASURE ||
            tile == MINI_BOMBERS_HIDDEN_EXIT || tile == MINI_BOMBERS_CRACK) return false;
    }
    return false;
}

static void blast_cell(MiniBombersGame *game, int x, int y)
{
    const MiniBombersTile tile = mini_bombers_terrain(game->tiles[y][x]);
    if (tile == MINI_BOMBERS_ROCK) game->tiles[y][x] = MINI_BOMBERS_FLOOR;
    else if (tile == MINI_BOMBERS_CRACK) open_alcove(game,x,y);
    else if (tile == MINI_BOMBERS_DIRT)
    {
        game->tiles[y][x] = MINI_BOMBERS_FLOOR;
        game->cash += 2;
    }
    else if (tile == MINI_BOMBERS_TREASURE)
    {
        game->tiles[y][x] = MINI_BOMBERS_FLOOR;
        if (game->treasures_remaining > 0)
            game->treasures_remaining--;
    }
    else if (tile == MINI_BOMBERS_HIDDEN_EXIT)
        game->tiles[y][x] = MINI_BOMBERS_OPEN_EXIT;
    ignite_cell(game, x, y);
}

static void explode_bomb(MiniBombersGame *game, size_t bomb_index)
{
    MiniBombersBomb *bomb = &game->bombs[bomb_index];
    if (!bomb->active) return;
    const int origin_x = bomb->x;
    const int origin_y = bomb->y;
    bomb->active = false;
    ignite_cell(game, origin_x, origin_y);

    if (bomb->aim)
    {
        BlastCell path[MINI_BOMBERS_TNT_CELLS];
        const unsigned n=mini_bombers_tnt_path(game,origin_x,origin_y,bomb->aim,path);
        for (unsigned i=0; i<n; i++) blast_cell(game,path[i].x,path[i].y);
        return;
    }

    // Snapshot visibility before destroying cover or triggering other bombs.
    const int r = game->blast_radius;
    uint16_t visible[2 * MINI_BOMBERS_MAX_RANGE + 1] = {0};
    for (int dy = -r; dy <= r; dy++)
    {
        for (int dx = -r; dx <= r; dx++)
        {
            if ((!dx && !dy) || dx*dx + dy*dy > r*r) continue;
            if (blast_reaches(game, origin_x, origin_y, dx, dy))
                visible[dy+r] |= (uint16_t)(1u << (dx+r));
        }
    }
    for (int dy = -r; dy <= r; dy++)
    {
        for (int dx = -r; dx <= r; dx++)
        {
            if (!(visible[dy+r] & (1u << (dx+r)))) continue;
            const int x = origin_x + dx, y = origin_y + dy;
            blast_cell(game,x,y);
        }
    }
}

static bool enemy_can_enter(const MiniBombersGame *game, int x, int y, int kind)
{
    if (!inside_map(x, y) || mini_bombers_game_has_flame(game, x, y))
        return false;
    const MiniBombersTile tile = mini_bombers_terrain(game->tiles[y][x]);
    for (size_t i = 0; i < MINI_BOMBERS_MAX_ENEMIES; i++)
        if (game->enemies[i].alive && game->enemies[i].x == x &&
            game->enemies[i].y == y) return false;
    if (kind == MINI_BAT && (tile == MINI_BOMBERS_DIRT ||
        tile == MINI_BOMBERS_HIDDEN_EXIT)) return true;
    if (mini_bombers_deep_water(tile)) return kind == MINI_BAT || kind == MINI_SLIME;
    return tile == MINI_BOMBERS_FLOOR || tile == MINI_BOMBERS_CAMPFIRE ||
        tile == MINI_BOMBERS_BARE || tile == MINI_BOMBERS_CHARRED_LOGS ||
        tile == MINI_BOMBERS_FUNGUS || mini_bombers_mud(tile) ||
        tile == MINI_BOMBERS_PUDDLE || tile == MINI_BOMBERS_TARMAC || tile == MINI_BOMBERS_BRIDGE ||
        tile == MINI_BOMBERS_TREASURE || tile == MINI_BOMBERS_OPEN_EXIT;
}

uint8_t mini_bombers_flame_ticks(
    const MiniBombersGame *game, int x, int y)
{
    for (size_t i = 0; i < game->flame_count; i++)
    {
        if (game->flames[i].ticks > 0 &&
            game->flames[i].cell == y*MINI_BOMBERS_COLUMNS+x)
            return game->flames[i].ticks;
    }
    return 0;
}

bool mini_bombers_game_has_flame(const MiniBombersGame *game, int x, int y)
{
    return mini_bombers_flame_ticks(game,x,y) != 0;
}

static int player_distance(const MiniBombersGame *g, int x, int y)
{
    const int dx = x-g->miner.player_x, dy = y-g->miner.player_y;
    const int distance = (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
    if (!g->coop) return distance;
    const int px = x-g->partner.player_x, py = y-g->partner.player_y;
    const int other = (px < 0 ? -px : px) + (py < 0 ? -py : py);
    return other < distance ? other : distance;
}

static void move_enemies(MiniBombersGame *game)
{
    game->enemy_turn++;
    static const MiniBombersDirection directions[] = {
        MINI_BOMBERS_DIRECTION_UP, MINI_BOMBERS_DIRECTION_DOWN,
        MINI_BOMBERS_DIRECTION_LEFT, MINI_BOMBERS_DIRECTION_RIGHT,
    };
    for (size_t i = 0; i < MINI_BOMBERS_MAX_ENEMIES; i++)
    {
        MiniBombersEnemy *enemy = &game->enemies[i];
        if (!enemy->alive) continue;
        const uint32_t roll = random_value(game);
        if (enemy->kind == MINI_SLIME ? !(game->enemy_turn & 1) :
            (roll >> 24) < 51)
        {
            enemy->dx = enemy->dy = 0;
            continue;
        }
        const int distance = player_distance(game,enemy->x,enemy->y);
        int best = -100, move_x = 0, move_y = 0;
        const uint32_t start = (roll >> 8) & 3u;
        for (size_t attempt = 0; attempt < 4; attempt++)
        {
            int dx;
            int dy;
            direction_delta(directions[(start + attempt) % 4u], &dx, &dy);
            const int x = enemy->x + dx;
            const int y = enemy->y + dy;
            if (!enemy_can_enter(game, x, y, enemy->kind)) continue;
            int score = 0;
            if (enemy->kind == MINI_SPIDER && distance <= 6 &&
                (distance <= 2 || (roll & 3u)))
                score = -player_distance(game,x,y);
            else if (enemy->kind == MINI_BEETLE)
                score = distance<=3 ? -player_distance(game,x,y) :
                    game->tiles[y][x] == MINI_BOMBERS_FUNGUS ? 3 : 0;
            else if (enemy->kind == MINI_SLIME && mini_bombers_deep_water(game->tiles[y][x]))
                score = 2;
            else if (enemy->kind == MINI_BAT && dx == enemy->dx && dy == enemy->dy && (roll & 4u))
                score = 1;
            if (score > best)
            {
                best = score;
                move_x = dx;
                move_y = dy;
            }
        }
        enemy->dx = move_x;
        enemy->dy = move_y;
        enemy->x += move_x;
        enemy->y += move_y;
    }
    check_enemy_contact(game);
    if (game->coop)
    {
        mini_bombers_swap_miners(game);
        check_enemy_contact(game);
        mini_bombers_swap_miners(game);
    }
}

static bool reduce_timer(uint16_t *timer, uint32_t elapsed_ms)
{
    const uint16_t previous = *timer;
    *timer = elapsed_ms >= *timer ? 0 : (uint16_t)(*timer - elapsed_ms);
    return previous != *timer;
}

bool mini_bombers_game_update(MiniBombersGame *game, uint32_t elapsed_ms)
{
    if (game->status != MINI_BOMBERS_PLAYING) return false;
    bool changed = reduce_timer(&game->miner.invulnerable_ms, elapsed_ms);
    changed |= fade_scorches(game, elapsed_ms);
    if (game->miner.dig_ms)
    {
        game->miner.dig_ms = elapsed_ms >= game->miner.dig_ms ? 0 : game->miner.dig_ms-elapsed_ms;
        changed = true;
    }
    if (game->coop)
    {
        changed |= reduce_timer(&game->partner.invulnerable_ms, elapsed_ms);
        uint8_t *dig = &game->partner.dig_ms;
        *dig = elapsed_ms >= *dig ? 0 : *dig-elapsed_ms;
    }
    game->flame_elapsed_ms = (uint16_t)(game->flame_elapsed_ms + elapsed_ms);
    while (game->flame_elapsed_ms >= FLAME_TICK_MS)
    {
        game->flame_elapsed_ms -= FLAME_TICK_MS;
        for (size_t i = game->flame_count; i > 0; i--)
        {
            if (--game->flames[i-1].ticks == 0)
                game->flames[i-1] = game->flames[--game->flame_count];
            changed = true;
        }
    }
    for (size_t i = 0; i < MINI_BOMBERS_MAX_BOMBS; i++)
    {
        MiniBombersBomb *bomb = &game->bombs[i];
        if (!bomb->active) continue;
        if (elapsed_ms >= bomb->fuse_ms)
        {
            explode_bomb(game, i);
            changed = true;
        }
        else
        {
            bomb->fuse_ms = (uint16_t)(bomb->fuse_ms - elapsed_ms);
            changed = true;
        }
    }
    game->enemy_elapsed_ms = (uint16_t)(game->enemy_elapsed_ms + elapsed_ms);
    while (game->enemy_elapsed_ms >= game->enemy_step_ms)
    {
        game->enemy_elapsed_ms -= game->enemy_step_ms;
        move_enemies(game);
        changed = true;
    }
    return changed;
}

uint16_t mini_bombers_game_upgrade_cost(
    const MiniBombersGame *game, MiniBombersEquipment equipment)
{
    if (equipment == MINI_BOMBERS_EQUIPMENT_BLAST)
    {
        if (game->blast_radius >= MAXIMUM_BLAST_RADIUS) return 0;
        return (uint16_t)(200u +
            (uint16_t)(game->blast_radius - DEFAULT_BLAST_RADIUS) * 200u);
    }
    if (equipment == MINI_BOMBERS_EQUIPMENT_FUSE)
    {
        if (game->bomb_fuse_ms <= MINIMUM_BOMB_FUSE_MS) return 0;
        return (uint16_t)(150u +
            (DEFAULT_BOMB_FUSE_MS - game->bomb_fuse_ms) / 250u * 150u);
    }
    if (equipment == MINI_BOMBERS_EQUIPMENT_CAPACITY)
    {
        if (game->bomb_capacity >= MAXIMUM_BOMB_CAPACITY) return 0;
        return (uint16_t)(250u +
            (uint16_t)(game->bomb_capacity - DEFAULT_BOMB_CAPACITY) * 250u);
    }
    return 0;
}

bool mini_bombers_game_buy_upgrade(
    MiniBombersGame *game, MiniBombersEquipment equipment)
{
    const uint16_t cost = mini_bombers_game_upgrade_cost(game, equipment);
    if (cost == 0 || game->cash < cost) return false;
    game->cash -= cost;
    if (equipment == MINI_BOMBERS_EQUIPMENT_BLAST)
        game->blast_radius++;
    else if (equipment == MINI_BOMBERS_EQUIPMENT_FUSE)
        game->bomb_fuse_ms -= 250;
    else if (equipment == MINI_BOMBERS_EQUIPMENT_CAPACITY)
        game->bomb_capacity++;
    else
        return false;
    return true;
}
