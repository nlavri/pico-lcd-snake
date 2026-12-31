#include "mini_bombers_game.h"

#include <stddef.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

enum
{
    DEFAULT_BOMB_FUSE_MS = 1500,
    FLAME_TICK_MS = 90,
    SCORCH_STEP_MS = 900,
    PLAYER_INVULNERABLE_MS = 900,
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

static void mini_reveal(MiniBombersGame *game, int center_x, int center_y,bool lantern)
{
    const int radius=REVEAL_RADIUS+(lantern ? 2 : 0);
    for (int dy = -radius; dy <= radius; dy++)
    {
        for (int dx = -radius; dx <= radius; dx++)
        {
            if (dx * dx + dy * dy <= radius * radius + 2)
                set_revealed(game, center_x + dx, center_y + dy);
        }
    }
}

static void reveal_around(MiniBombersGame *game, int x, int y)
{
    mini_reveal(game,x,y,game->miner.kit.lantern);
}

static bool beside_water(const MiniBombersGame *g, int x, int y)
{
    return mini_bombers_deep_water(g->tiles[y-1][x]) ||
        mini_bombers_deep_water(g->tiles[y+1][x]) ||
        mini_bombers_deep_water(g->tiles[y][x-1]) ||
        mini_bombers_deep_water(g->tiles[y][x+1]);
}

static void join_soil(MiniBombersGame *g)
{
    for (int y=2; y<MINI_BOMBERS_ROWS-2; y++)
        for (int x=2; x<MINI_BOMBERS_COLUMNS-2; x++)
        {
            if (g->tiles[y][x]==MINI_BOMBERS_ROCK) continue;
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

static void seal_pockets(MiniBombersGame *g)
{
    set_revealed(g,g->spawn_x,g->spawn_y);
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

#include "campaign.inc"

static void grow_caverns(MiniBombersGame *g, uint32_t *seed)
{
    // Soft silt collects on the margins of broad pools, away from the road.
    for (int y=2; y<MINI_BOMBERS_ROWS-2; y++)
        for (int x=2; x<MINI_BOMBERS_COLUMNS-2; x++)
        {
            if (spawn_clearance(g,x,y)) continue;
            const int t = g->tiles[y][x];
            if (t!=MINI_BOMBERS_FLOOR && t!=MINI_BOMBERS_DIRT) continue;
            if (beside_water(g,x,y))
                g->tiles[y][x] = ((x/5+y/3+g->level)%3==0) ? MINI_BOMBERS_MARSH : MINI_BOMBERS_FLOOR;
            else if (t==MINI_BOMBERS_FLOOR && pick(seed,43)==7)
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
                    dx*dx+3*dy*dy > 17+(int)(pick(seed,11))) continue;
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
    mini_begin(game,random_source,random_context,false,1);
}

void mini_begin(MiniBombersGame *g, MiniBombersRandomSource source, void *ctx, bool coop, uint8_t level)
{
    memset(g,0,sizeof(*g));
    g->random_source=source;
    g->random_context=ctx;
    g->coop=coop;
    g->lives=coop ? 6 : 3;
    g->cash=500+mini_region(level)*250;
    g->bomb_fuse_ms=DEFAULT_BOMB_FUSE_MS;
    g->blast_radius=DEFAULT_BLAST_RADIUS;
    g->bomb_capacity=coop ? 2 : DEFAULT_BOMB_CAPACITY;
    mini_bombers_game_start_level(g,level);
}

uint8_t mini_shop_lives(const MiniBombersGame *game, uint8_t level)
{
    const unsigned cap=game->coop ? 6 : 3;
    const unsigned recovery=game->status==MINI_BOMBERS_WON && level%MINI_REGION_SIZE==1 ? cap/3 : 0;
    const unsigned lives=game->lives+recovery;
    return lives>cap ? cap : lives;
}

void mini_refill(MiniBombersMiner *m)
{
    m->tnt=2+m->kit.extra_tnt;
}

void mini_bombers_game_start_level(MiniBombersGame *game, uint8_t level)
{
    MiniBombersRandomSource random_source = game->random_source;
    void *random_context = game->random_context;
    const uint32_t cash = game->cash;
    const uint16_t bomb_fuse_ms = game->bomb_fuse_ms;
    const uint8_t blast_radius = game->blast_radius;
    const uint8_t bomb_capacity = game->bomb_capacity;
    const bool coop=game->coop;
    const uint8_t lives=mini_shop_lives(game,level);
    const MiniKit kits[2]={game->miner.id ? game->partner.kit : game->miner.kit,
        game->miner.id ? game->miner.kit : game->partner.kit};
    memset(game, 0, sizeof(*game));
    game->random_source = random_source;
    game->random_context = random_context;
    game->cash = cash;
    game->bomb_fuse_ms = bomb_fuse_ms;
    game->blast_radius = blast_radius;
    game->bomb_capacity = bomb_capacity;
    game->coop=coop;
    game->lives=lives;
    game->level=level && level<=MINI_MINES ? level : 1;
    game->enemy_step_ms=440-10*(game->level-1);
    uint32_t seed=mix(random_value(game)^((unsigned)game->level*0x9e3779b9u));
    // Bound generation time on-device. The final attempt uses a known
    // good seed for all fifteen missions in both player modes.
    for (int attempt=0;attempt<8;attempt++)
    {
        if (attempt==7) seed=1;
        if (excavate(game,&seed)) break;
    }
    game->miner.player_x=game->spawn_x;
    game->miner.player_y=game->spawn_y;
    game->miner.player_facing=MINI_BOMBERS_DIRECTION_DOWN;
    game->miner.facing_y=1;
    game->miner.kit=kits[0];
    mini_refill(&game->miner);
    if (coop)
    {
        game->partner=game->miner;
        game->partner.id=1;
        game->partner.kit=kits[1];
        mini_refill(&game->partner);
        game->partner.player_x++;
    }
    const unsigned enemy_count=game->enemies_remaining;
    grow_caverns(game,&seed);
    // Use existing dry clearings. A dug tile must never sprout a fire.
    for (int y = 2; y < MINI_BOMBERS_ROWS-2; y++)
    {
        for (int x = 2; x < MINI_BOMBERS_COLUMNS-2; x++)
        {
            if (game->tiles[y][x] != MINI_BOMBERS_FLOOR || beside_water(game,x,y)) continue;
            if (!spawn_clearance(game,x,y) && pick(&seed,65) == 1 &&
                 game->tiles[y-1][x] != MINI_BOMBERS_CAMPFIRE &&
                 game->tiles[y][x-1] != MINI_BOMBERS_CAMPFIRE)
            {
                bool occupied = false;
                for (unsigned i = 0; i < enemy_count; i++)
                    occupied |= game->enemies[i].x == x && game->enemies[i].y == y;
                if (!occupied) game->tiles[y][x] = MINI_BOMBERS_CAMPFIRE;
            }
        }
    }
    // Regional objects replace ordinary floor only. Keep paths, vaults,
    // exits and enemy spawns intact, without consuming the combat RNG.
    unsigned placed=0;
    for (unsigned attempt=0;attempt<2200 && placed<20;attempt++)
    {
        const int x=2+pick(&seed,MINI_BOMBERS_COLUMNS-4);
        const int y=2+pick(&seed,MINI_BOMBERS_ROWS-4);
        if (game->tiles[y][x]!=MINI_BOMBERS_FLOOR || spawn_clearance(game,x,y) ||
            abs(x-game->exit_x)+abs(y-game->exit_y)<3 ||
            (mini_region(level)==1 && !beside_water(game,x,y))) continue;
        bool occupied=false;
        for (unsigned i=0;i<enemy_count;i++)
            occupied |= game->enemies[i].x==x && game->enemies[i].y==y;
        if (occupied) continue;
        game->tiles[y][x]=MINI_FEATURE;
        placed++;
    }
    // Both boards reveal the same starting area before the shop syncs kits.
    mini_reveal(game,game->miner.player_x,game->miner.player_y,false);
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

static void respawn(MiniBombersGame *game, MiniBombersMiner *miner)
{
    miner->down_ms=miner->web_ms=0;
    miner->player_x = game->spawn_x + miner->id;
    miner->player_y = game->spawn_y;
    miner->invulnerable_ms = PLAYER_INVULNERABLE_MS;
    miner->offset_x = miner->offset_y = 0;
    miner->remainder_x = miner->remainder_y = 0;
    mini_reveal(game,miner->player_x,miner->player_y,miner->kit.lantern);
}

static void damage_player(MiniBombersGame *game, MiniBombersMiner *miner)
{
    if (game->status != MINI_BOMBERS_PLAYING || miner->invulnerable_ms > 0 || miner->down_ms)
        return;
    if (miner->kit.armor)
    {
        miner->kit.armor--;
        miner->invulnerable_ms=PLAYER_INVULNERABLE_MS;
        return;
    }
    miner->dig_ms = 0;
    if (game->lives > 0) game->lives--;
    if (game->lives == 0)
    {
        game->status = MINI_BOMBERS_LOST;
        return;
    }
    if (game->coop)
    {
        MiniBombersMiner *other=miner==&game->miner ? &game->partner : &game->miner;
        if (!other->down_ms)
        {
            miner->down_ms=4000;
            return;
        }
        respawn(game,other);
    }
    respawn(game,miner);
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

static bool move_collect(MiniBombersGame *game, MiniBombersDirection direction, MiniPickupLog *log)
{
    if (game->status != MINI_BOMBERS_PLAYING) return false;
    if (game->miner.down_ms || game->miner.web_ms) return false;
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
    uint8_t awards=0,special=0;
    const bool cart=tile==MINI_FEATURE && mini_region(game->level)==0;
    if (tile == MINI_BOMBERS_CRACK)
        open_alcove(game,x,y);
    else if (cart)
    {
        game->tiles[y][x]=MINI_BOMBERS_BARE;
        game->cash+=MINI_CART_CASH;
    }
    else if (tile == MINI_BOMBERS_RELIC)
    {
        game->tiles[y][x] = MINI_BOMBERS_FLOOR;
        game->cash += MINI_CHEST_CASH;
        game->relics++;
        if (game->miner.kit.extra_tnt<7)
        {
            awards|=PICKUP_TNT;
            game->miner.kit.extra_tnt++;
            game->miner.tnt++;
        }
        MiniKit *kit=&game->miner.kit;
        uint8_t *loot[]={&kit->remote,&kit->mine,&kit->cluster,&kit->mega};
        special=(x+y+game->level)%4;
        uint8_t *item=loot[special];
        if (*item<5)
        {
            ++*item;
            awards|=PICKUP_SPECIAL;
        }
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
        game->cash += MINI_GEM_CASH;
        game->gems++;
    }
    else if (tile == MINI_BOMBERS_HIDDEN_EXIT)
    {
        game->tiles[y][x] = MINI_BOMBERS_OPEN_EXIT;
        reveal_around(game, x, y);
        return true;
    }

    if (log && (cart || tile==MINI_BOMBERS_TREASURE || tile==MINI_BOMBERS_RELIC))
    {
        memmove(log->recent+1,log->recent,sizeof(log->recent)-sizeof(MiniPickup));
        log->recent[0]=(MiniPickup){tile,x,y,awards,special};
        log->remaining_ms=tile==MINI_BOMBERS_RELIC ? 3600 : 2100;
    }
    game->miner.player_x = (int8_t)x;
    game->miner.player_y = (int8_t)y;
    reveal_around(game, x, y);
    check_enemy_contact(game);
    return true;
}

bool mini_bombers_game_move(MiniBombersGame *game, MiniBombersDirection direction)
{
    return move_collect(game,direction,NULL);
}

// Sweep a small footprint one axis at a time. A blocked axis leaves the
// other free to slide, and the footprint prevents diagonal corner cuts.
static bool walk_axis(MiniBombersGame *g, bool vertical, int delta, bool preview, MiniPickupLog *log)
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
            const bool changed = move_collect(g,dir,log);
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
    bool iso, uint32_t elapsed_ms, bool preview, MiniPickupLog *log)
{
    if (g->status != MINI_BOMBERS_PLAYING || g->miner.down_ms || g->miner.web_ms || !elapsed_ms) return false;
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
        const MiniBombersTile ground=mini_bombers_terrain(g->tiles[g->miner.player_y][g->miner.player_x]);
        const bool mud=mini_bombers_mud(ground) || (ground==MINI_FEATURE && mini_region(g->level)==1);
        const int traction=g->miner.kit.boots ? 9 : 6;
        const int dx = (mud ? vx*traction/10 : vx)*dt + g->miner.remainder_x;
        const int dy = (mud ? vy*traction/10 : vy)*dt + g->miner.remainder_y;
        g->miner.remainder_x = dx % 1000;
        g->miner.remainder_y = dy % 1000;
        changed |= walk_axis(g, false, dx/1000, preview, log);
        if (g->lives != lives) break;
        changed |= walk_axis(g, true, dy/1000, preview, log);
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

bool mini_walk_collect(MiniBombersGame *g, int sx, int sy, bool iso, uint32_t elapsed_ms,
    MiniPickupLog *log)
{
    bool expired=false;
    if (log && log->remaining_ms)
    {
        expired=elapsed_ms>=log->remaining_ms;
        log->remaining_ms=expired ? 0 : log->remaining_ms-elapsed_ms;
    }
    return walk(g,sx,sy,iso,elapsed_ms,false,log) || expired;
}

bool mini_bombers_walk(MiniBombersGame *g, int sx, int sy, bool iso, uint32_t elapsed_ms)
{
    return mini_walk_collect(g,sx,sy,iso,elapsed_ms,NULL);
}

void mini_bombers_preview_walk(MiniBombersGame *g, int sx, int sy, bool iso, uint32_t elapsed_ms)
{
    walk(g,sx,sy,iso,elapsed_ms,true,NULL);
}

bool mini_bombers_can_plant(const MiniBombersGame *game)
{
    if (game->status != MINI_BOMBERS_PLAYING) return false;
    if (game->miner.down_ms) return false;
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

unsigned mini_remote_count(const MiniBombersGame *g)
{
    unsigned count=0;
    for (int i=0;i<MINI_BOMBERS_MAX_BOMBS;i++)
        if (g->bombs[i].active && g->bombs[i].tool==TOOL_REMOTE &&
            g->bombs[i].owner==g->miner.id) count++;
    return count;
}

bool mini_use_tool(MiniBombersGame *g, unsigned tool)
{
    if (g->status!=MINI_BOMBERS_PLAYING || g->miner.down_ms) return false;
    if (tool<=8) return mini_bombers_place_tnt(g,tool);
    if (tool==TOOL_TRIGGER)
    {
        bool triggered=false;
        for (int i=0;i<MINI_BOMBERS_MAX_BOMBS;i++)
        {
            MiniBombersBomb *b=&g->bombs[i];
            if (b->active && b->tool==TOOL_REMOTE && b->owner==g->miner.id)
            {
                b->tool=0;
                b->fuse_ms=1;
                triggered=true;
            }
        }
        return triggered;
    }
    MiniKit *kit=&g->miner.kit;
    uint8_t *stock[]={&kit->remote,&kit->mine,&kit->cluster,&kit->mega};
    if (tool>TOOL_MEGA || !*stock[tool-TOOL_REMOTE] || !mini_bombers_can_plant(g)) return false;
    for (int i=0;i<MINI_BOMBERS_MAX_BOMBS;i++)
    {
        if (g->bombs[i].active) continue;
        g->bombs[i]=(MiniBombersBomb){.active=true,.x=g->miner.player_x,.y=g->miner.player_y,
            .owner=g->miner.id,.tool=tool,.fuse_ms=tool==TOOL_MINE ? 1000 : 1500};
        --*stock[tool-TOOL_REMOTE];
        return true;
    }
    return false;
}

bool mini_bombers_game_place_bomb(MiniBombersGame *game)
{
    if (game->status!=MINI_BOMBERS_PLAYING || game->miner.down_ms) return false;
    if (mini_at_exit(game))
    {
        if (mini_remaining(game) || game->partner.down_ms) return false;
        game->status=MINI_BOMBERS_WON;
        return true;
    }
    // Recover a placed trap so a miner with one slot cannot get stuck.
    for (unsigned i=0;i<MINI_BOMBERS_MAX_BOMBS;i++)
    {
        MiniBombersBomb *b=&game->bombs[i];
        if (b->active && b->tool==TOOL_MINE && b->owner==game->miner.id &&
            b->x==game->miner.player_x && b->y==game->miner.player_y)
        {
            b->active=false;
            if (game->miner.kit.mine<5) game->miner.kit.mine++;
            return true;
        }
    }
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
    if (game->miner.kit.extra_tnt) game->miner.kit.extra_tnt--;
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
            if (!i && game->boss_hp)
            {
                // Departure and arrival cells, plus chained blasts, count once.
                if (game->boss_stun_ms) continue;
                game->warning_ms=0;
                game->cooldown_ms=1800;
                if (--game->boss_hp)
                {
                    game->boss_stun_ms=700;
                    continue;
                }
            }
            game->kills++;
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

static void blast_cell(MiniBombersGame *game, int x, int y);

static void ignite_cell(MiniBombersGame *game, int x, int y)
{
    // Shattering a crystal sends a short burst along the four passages.
    // Mark it spent first and keep the splash non-recursive.
    if (game->tiles[y][x]==MINI_FEATURE && mini_region(game->level)==2)
    {
        game->tiles[y][x]=MINI_BOMBERS_BARE;
        for (int i=1;i<=4;i++)
        {
            int dx,dy;
            direction_delta((MiniBombersDirection)i,&dx,&dy);
            const int nx=x+dx,ny=y+dy;
            if (!inside_map(nx,ny) || mini_bombers_blocks_miner(game->tiles[ny][nx]) ||
                game->tiles[ny][nx]==MINI_FEATURE) continue;
            blast_cell(game,nx,ny);
        }
    }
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
        // Blasted gems count towards surveying and quotas but pay no cash.
        if (game->treasures_remaining > 0)
        {
            game->treasures_remaining--;
            game->gems++;
        }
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

    if (bomb->tool==TOOL_MEGA)
    {
        // A two-cell breach. Keep water, sealed rooms and the rim intact.
        for (int dy=-2;dy<=2;dy++) for (int dx=-2;dx<=2;dx++)
            if ((dx || dy) && dx*dx+dy*dy<=5 && tunnel_cell(game,origin_x+dx,origin_y+dy))
                blast_cell(game,origin_x+dx,origin_y+dy);
        return;
    }
    if (bomb->tool==TOOL_CLUSTER)
    {
        // Four secondary bursts. A wall between the shell and a burst blocks it.
        for (int i=1;i<=4;i++)
        {
            int dx,dy;
            direction_delta((MiniBombersDirection)i,&dx,&dy);
            if (!blast_reaches(game,origin_x,origin_y,2*dx,2*dy)) continue;
            const int x=origin_x+2*dx, y=origin_y+2*dy;
            blast_cell(game,x,y);
            for (int j=1;j<=4;j++)
            {
                int u,v;
                direction_delta((MiniBombersDirection)j,&u,&v);
                if (blast_reaches(game,x,y,u,v)) blast_cell(game,x+u,y+v);
            }
        }
        return;
    }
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
    return tile == MINI_FEATURE || tile == MINI_BOMBERS_FLOOR || tile == MINI_BOMBERS_CAMPFIRE ||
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
        const bool chief=!i && game->boss_hp;
        const int distance=player_distance(game,enemy->x,enemy->y);
        // Guardians hold their ground until approached. Short pursuit
        // bursts leave regular openings to plant a bomb and retreat.
        const unsigned region=chief ? mini_region(game->level) : 0;
        const bool rest=game->boss_stun_ms || distance>10 ||
            (game->enemy_turn%8 >= 4+region/2);
        if (chief ? rest : enemy->kind == MINI_SLIME ? !(game->enemy_turn & 1) :
            (roll >> 24) < 51)
        {
            enemy->dx = enemy->dy = 0;
            continue;
        }
        int best = -100, move_x = 0, move_y = 0;
        const uint32_t start = (roll >> 8) & 3u;
        for (size_t attempt = 0; attempt < 4; attempt++)
        {
            int dx;
            int dy;
            direction_delta(directions[(start + attempt) % 4u], &dx, &dy);
            const int x = enemy->x + dx;
            const int y = enemy->y + dy;
            if (!enemy_can_enter(game, x, y, chief ? MINI_SPIDER : enemy->kind)) continue;
            int score = 0;
            if (chief)
            {
                const int next=player_distance(game,x,y);
                // The Mire King skirts the banks, Shardwing circles at
                // medium range and the Iron Guard commits to straight runs.
                score=-next*3;
                if (region==1 && beside_water(game,x,y)) score+=3;
                if (region==2 && distance>=4 && game->enemy_turn%8<2) score=-abs(next-4);
                if (region==3 && dx==enemy->dx && dy==enemy->dy) score+=7;
                if (region==4 && game->enemy_turn%8==5) score=next;
            }
            else if (enemy->kind == MINI_SPIDER && distance <= 6 &&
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

#include "encounters.inc"

bool mini_bombers_game_update(MiniBombersGame *game, uint32_t elapsed_ms)
{
    if (game->status != MINI_BOMBERS_PLAYING) return false;
    bool changed = reduce_timer(&game->miner.invulnerable_ms, elapsed_ms);
    changed |= reduce_timer(&game->boss_stun_ms, elapsed_ms);
    changed |= fade_scorches(game, elapsed_ms);
    changed |= encounters(game,elapsed_ms);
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
        if (bomb->tool==TOOL_REMOTE) continue;
        if (bomb->tool==TOOL_MINE && !bomb->fuse_ms)
        {
            for (int j=0;j<MINI_BOMBERS_MAX_ENEMIES;j++)
            {
                const MiniBombersEnemy *e=&game->enemies[j];
                if (e->alive && abs(e->x-bomb->x)+abs(e->y-bomb->y)<=1)
                {
                    explode_bomb(game,i);
                    changed=true;
                    break;
                }
            }
            continue;
        }
        if (bomb->tool==TOOL_MINE && elapsed_ms>=bomb->fuse_ms)
        {
            bomb->fuse_ms=0;
            changed=true;
            continue;
        }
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

// Allow at least 250 ms to react before running out of the blast at
// six cells/second on dry ground. Round up to a shop step.
unsigned mini_minimum_fuse(unsigned radius)
{
    const unsigned travel_steps=(2*(radius+1)+2)/3;
    return 250*(travel_steps+1);
}

static const struct { uint16_t price; uint8_t limit, amount; } supplies[]={
    {150,5,1},{100,5,1},{200,5,1},{300,5,1},
    {250,2,1},{400,1,1},{350,1,1},{150,7,2},
};
_Static_assert(sizeof(supplies)/sizeof(*supplies)==sizeof(MiniKit) &&
    MINI_BOMBERS_EQUIPMENT_COUNT-MINI_REMOTE==sizeof(MiniKit),"kit order must match shop");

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
        if (game->bomb_fuse_ms <= mini_minimum_fuse(game->blast_radius)) return 0;
        return (uint16_t)(150u +
            (DEFAULT_BOMB_FUSE_MS - game->bomb_fuse_ms) / 250u * 150u);
    }
    if (equipment == MINI_BOMBERS_EQUIPMENT_CAPACITY)
    {
        if (game->bomb_capacity >= MAXIMUM_BOMB_CAPACITY) return 0;
        return (uint16_t)(250u +
            (uint16_t)(game->bomb_capacity - DEFAULT_BOMB_CAPACITY) * 250u);
    }
    if (equipment>=MINI_REMOTE && equipment<MINI_BOMBERS_EQUIPMENT_COUNT)
    {
        const unsigned i=equipment-MINI_REMOTE;
        const uint8_t *bag=(const uint8_t *)&game->miner.kit;
        if (bag[i]+supplies[i].amount<=supplies[i].limit) return supplies[i].price;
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
    {
        game->blast_radius++;
        const unsigned minimum=mini_minimum_fuse(game->blast_radius);
        if (game->bomb_fuse_ms<minimum) game->bomb_fuse_ms=minimum;
    }
    else if (equipment == MINI_BOMBERS_EQUIPMENT_FUSE)
        game->bomb_fuse_ms -= 250;
    else if (equipment == MINI_BOMBERS_EQUIPMENT_CAPACITY)
        game->bomb_capacity++;
    else
    {
        const unsigned i=equipment-MINI_REMOTE;
        uint8_t *bag=(uint8_t *)&game->miner.kit;
        const unsigned n=bag[i]+supplies[i].amount;
        bag[i]=n>supplies[i].limit ? supplies[i].limit : n;
        mini_refill(&game->miner);
    }
    return true;
}
