#ifndef PICO_LCD_MINI_BOMBERS_GAME_H
#define PICO_LCD_MINI_BOMBERS_GAME_H

#include <stdbool.h>
#include <stdint.h>

enum
{
    MINI_REGION_SIZE = 3,
    MINI_REGIONS = 5,
    MINI_MINES = MINI_REGIONS * MINI_REGION_SIZE,
    MINI_MAX_CAVES = 3,
    MINI_BOMBERS_COLUMNS = 96,
    MINI_BOMBERS_ROWS = 64,
    MINI_BOMBERS_CAVE_HALF_WIDTH = 2,
    MINI_BOMBERS_CAVE_DEPTH = 3,
    MINI_BOMBERS_MAX_BOMBS = 8,
    MINI_BOMBERS_TNT_RANGE = 4,
    MINI_BOMBERS_TNT_CELLS = MINI_BOMBERS_TNT_RANGE * 2,
    MINI_BOMBERS_FLAME_TICKS = 4,
    MINI_BOMBERS_MAX_ENEMIES = 10,
    MINI_BOMBERS_TREASURE_COUNT = 48,
    MINI_BOMBERS_MAX_RANGE = 5,
    MINI_BOMBERS_MAX_CAPACITY = 4,
    // A filled radius-five disk contains 81 tile centres.
    MINI_BOMBERS_MAX_FLAMES = MINI_BOMBERS_MAX_CAPACITY * 81,
    MINI_BOMBERS_REVEALED_BYTES =
        (MINI_BOMBERS_COLUMNS * MINI_BOMBERS_ROWS + 7) / 8,
};

typedef enum MiniBombersTile
{
    MINI_BOMBERS_FLOOR,
    MINI_BOMBERS_DIRT,
    MINI_BOMBERS_ROCK,
    MINI_BOMBERS_TREASURE,
    MINI_BOMBERS_HIDDEN_EXIT,
    MINI_BOMBERS_OPEN_EXIT,
    MINI_BOMBERS_TARMAC,
    MINI_BOMBERS_STREAM,
    MINI_BOMBERS_BRIDGE,
    MINI_BOMBERS_CAMPFIRE,
    MINI_BOMBERS_PUDDLE,
    MINI_BOMBERS_LAKE,
    MINI_BOMBERS_FALL_POOL,
    MINI_BOMBERS_MARSH,
    MINI_BOMBERS_FUNGUS,
    MINI_BOMBERS_CRACK,
    MINI_BOMBERS_SEALED,
    MINI_BOMBERS_RELIC,
    MINI_BOMBERS_BARE,
    MINI_BOMBERS_BURNT_MARSH,
    MINI_BOMBERS_CHARRED_LOGS,
    MINI_FEATURE,
} MiniBombersTile;

// Keep the persistent terrain in five bits and the fading ash in three.
// No additional map or per-cell timers in the 8 KiB render snapshot.
enum { MINI_BOMBERS_SCORCH_STEP = 32, MINI_BOMBERS_SCORCH_STAGES = 7 };
_Static_assert(MINI_FEATURE < (int)MINI_BOMBERS_SCORCH_STEP, "terrain must fit");

static inline MiniBombersTile mini_bombers_terrain(uint8_t cell)
{
    return (MiniBombersTile)(cell & (MINI_BOMBERS_SCORCH_STEP - 1));
}

static inline unsigned mini_bombers_scorch(uint8_t cell)
{
    return cell / MINI_BOMBERS_SCORCH_STEP;
}

static inline bool mini_bombers_mud(MiniBombersTile tile)
{
    return tile == MINI_BOMBERS_MARSH || tile == MINI_BOMBERS_BURNT_MARSH;
}

static inline bool mini_bombers_deep_water(MiniBombersTile tile)
{
    return tile == MINI_BOMBERS_STREAM || tile == MINI_BOMBERS_LAKE ||
        tile == MINI_BOMBERS_FALL_POOL;
}

static inline bool mini_bombers_blocks_miner(MiniBombersTile tile)
{
    return tile == MINI_BOMBERS_ROCK || tile == MINI_BOMBERS_SEALED || mini_bombers_deep_water(tile);
}

typedef enum MiniBombersDirection
{
    MINI_BOMBERS_DIRECTION_NONE,
    MINI_BOMBERS_DIRECTION_UP,
    MINI_BOMBERS_DIRECTION_DOWN,
    MINI_BOMBERS_DIRECTION_LEFT,
    MINI_BOMBERS_DIRECTION_RIGHT,
} MiniBombersDirection;

typedef enum MiniBombersStatus
{
    MINI_BOMBERS_PLAYING,
    MINI_BOMBERS_WON,
    MINI_BOMBERS_LOST,
} MiniBombersStatus;

typedef enum MiniBombersEquipment
{
    MINI_BOMBERS_EQUIPMENT_BLAST,
    MINI_BOMBERS_EQUIPMENT_FUSE,
    MINI_BOMBERS_EQUIPMENT_CAPACITY,
    MINI_REMOTE, MINI_MINE, MINI_CLUSTER, MINI_MEGA,
    MINI_ARMOR, MINI_BOOTS, MINI_LANTERN, MINI_PACK,
    MINI_BOMBERS_EQUIPMENT_COUNT,
} MiniBombersEquipment;

typedef uint32_t (*MiniBombersRandomSource)(void *context);

// Inventory is saved by miner ID, independent of camera or peer order.
typedef struct {
    uint8_t remote, mine, cluster, mega, armor, boots, lantern, extra_tnt;
} MiniKit;
enum { TOOL_REMOTE=9, TOOL_MINE, TOOL_CLUSTER, TOOL_MEGA, TOOL_TRIGGER };
enum { MINI_GEM_CASH=100, MINI_CART_CASH=75, MINI_CHEST_CASH=300 };
// Local presentation only. Never include these entries in a peer snapshot.
enum { MINI_PICKUP_COUNT=5, PICKUP_TNT=1, PICKUP_SPECIAL=2 };
typedef struct {
    uint8_t tile, x, y, awards, special;
} MiniPickup;
typedef struct {
    MiniPickup recent[MINI_PICKUP_COUNT];
    uint16_t remaining_ms;
} MiniPickupLog;

typedef struct MiniBombersBomb
{
    uint16_t fuse_ms;
    int8_t x;
    int8_t y;
    bool active;
    uint8_t aim; // 1..8 run clockwise from grid north.
    uint8_t tool, owner;
} MiniBombersBomb;

enum { MINI_SPIDER, MINI_BAT, MINI_SLIME, MINI_BEETLE, MINI_ENEMY_KINDS };

typedef struct MiniBombersEnemy
{
    int8_t x;
    int8_t y;
    bool alive;
    uint8_t kind;
    int8_t dx : 4, dy : 4;
} MiniBombersEnemy;

typedef struct MiniBombersFlame
{
    uint16_t cell : 13;
    uint16_t ticks : 3;
} MiniBombersFlame;

typedef struct MiniBombersMiner
{
    uint16_t invulnerable_ms, down_ms, web_ms;
    int8_t player_x;
    int8_t player_y;
    uint8_t player_step;
    uint8_t dig_ms;
    int16_t offset_x, offset_y; // 256 units per cell, relative to its centre.
    int16_t remainder_x, remainder_y;
    uint16_t stride;
    int8_t facing_x, facing_y;
    uint8_t player_facing;
    uint8_t id, tnt;
    MiniKit kit;
} MiniBombersMiner;

typedef enum { FIND_EXIT, GATHER_GEMS, HUNT, FIND_RELIC, DEFEAT_BOSS } MiniObjective;
typedef struct
{
    uint8_t layout, rivers, caves, objective, target;
    bool vertical;
} MiniMission;

typedef struct MiniBombersGame
{
    uint8_t tiles[MINI_BOMBERS_ROWS][MINI_BOMBERS_COLUMNS];
    uint8_t revealed[MINI_BOMBERS_REVEALED_BYTES];
    MiniBombersBomb bombs[MINI_BOMBERS_MAX_BOMBS];
    MiniBombersEnemy enemies[MINI_BOMBERS_MAX_ENEMIES];
    MiniBombersFlame flames[MINI_BOMBERS_MAX_FLAMES];
    uint16_t flame_count;
    uint16_t scorch_elapsed_ms;
    MiniBombersMiner miner, partner;
    bool coop;
    uint8_t scorch_steps;
    MiniBombersRandomSource random_source;
    void *random_context;
    uint32_t cash;
    uint16_t bomb_fuse_ms;
    uint16_t enemy_elapsed_ms;
    uint16_t enemy_step_ms;
    uint8_t enemy_turn;
    uint16_t flame_elapsed_ms;
    int8_t exit_x;
    int8_t exit_y;
    uint8_t lives;
    uint8_t treasures_remaining;
    uint8_t enemies_remaining;
    uint8_t blast_radius;
    uint8_t bomb_capacity;
    uint8_t level;
    int8_t spawn_x, spawn_y;
    uint8_t gems, kills, relics, boss_hp;
    uint16_t boss_stun_ms, warning_ms, cooldown_ms, region_ms;
    int8_t target_x, target_y;
    uint8_t status;
} MiniBombersGame;

// The waterfall pool remains diagonally adjacent after the gate is dug out.
static inline bool mini_bombers_cave_door(const MiniBombersGame *g, int col, int row, MiniBombersTile tile)
{
    return tile==MINI_BOMBERS_CRACK || (tile==MINI_BOMBERS_FLOOR &&
        col+1<MINI_BOMBERS_COLUMNS && row+1<MINI_BOMBERS_ROWS &&
        g->tiles[row+1][col+1]==MINI_BOMBERS_FALL_POOL);
}

// Extend the river visually through the boundary. Keep the simulation's
// solid rim intact, including for creatures that can fly or swim.
static inline MiniBombersTile mini_bombers_visible_tile(const MiniBombersGame *g,
    int x, int y)
{
    if (x==0 || x==MINI_BOMBERS_COLUMNS-1)
    {
        const int bank=x==0 ? 1 : MINI_BOMBERS_COLUMNS-2;
        if (mini_bombers_deep_water(g->tiles[y][bank])) return MINI_BOMBERS_STREAM;
    }
    if (y==0 || y==MINI_BOMBERS_ROWS-1)
    {
        const int bank=y==0 ? 1 : MINI_BOMBERS_ROWS-2;
        if (g->tiles[bank][x]==MINI_BOMBERS_STREAM) return MINI_BOMBERS_STREAM;
    }
    return mini_bombers_terrain(g->tiles[y][x]);
}

int mini_bombers_step_left(const MiniBombersGame *game);
void mini_bombers_swap_miners(MiniBombersGame *game);
void mini_bombers_game_init(
    MiniBombersGame *game,
    MiniBombersRandomSource random_source,
    void *random_context);
void mini_bombers_game_start_level(MiniBombersGame *game, uint8_t level);
const MiniMission *mini_mission(unsigned level);
unsigned mini_region(unsigned level);
const char *mini_region_name(unsigned level);
const char *mini_boss_name(unsigned level);
bool mini_danger(const MiniBombersGame *g,int x,int y);
unsigned mini_trap_phase(const MiniBombersGame *g,int x,int y);
unsigned mini_remaining(const MiniBombersGame *g);
unsigned mini_exit_hint(const MiniBombersGame *g);
bool mini_at_exit(const MiniBombersGame *g);
uint8_t mini_shop_lives(const MiniBombersGame *game, uint8_t level);
uint8_t mini_next_level(const MiniBombersGame *g);
void mini_begin(MiniBombersGame *g, MiniBombersRandomSource source, void *ctx, bool coop, uint8_t level);
bool mini_bombers_game_move(
    MiniBombersGame *game,
    MiniBombersDirection direction);
bool mini_bombers_can_plant(const MiniBombersGame *game);
bool mini_bombers_game_place_bomb(MiniBombersGame *game);
bool mini_use_tool(MiniBombersGame *g, unsigned tool);
unsigned mini_remote_count(const MiniBombersGame *g);
static inline bool mini_has_remote(const MiniBombersGame *g) { return mini_remote_count(g)!=0; }
void mini_refill(MiniBombersMiner *miner);
bool mini_bombers_place_tnt(MiniBombersGame *game, unsigned aim);
typedef struct { int8_t x, y; } BlastCell;
unsigned mini_bombers_tnt_path(const MiniBombersGame *game, int x, int y,
    unsigned aim, BlastCell cells[MINI_BOMBERS_TNT_CELLS]);
bool mini_walk_collect(MiniBombersGame *game, int sx, int sy,
    bool iso, uint32_t elapsed_ms, MiniPickupLog *log);
bool mini_bombers_walk(MiniBombersGame *game, int sx, int sy,
    bool iso, uint32_t elapsed_ms);
void mini_bombers_preview_walk(MiniBombersGame *snapshot, int sx, int sy,
    bool iso, uint32_t elapsed_ms);
bool mini_bombers_game_update(MiniBombersGame *game, uint32_t elapsed_ms);
bool mini_bombers_game_is_revealed(
    const MiniBombersGame *game,
    int x,
    int y);
uint8_t mini_bombers_flame_ticks(const MiniBombersGame *game, int x, int y);
bool mini_bombers_game_has_flame(
    const MiniBombersGame *game,
    int x,
    int y);
unsigned mini_minimum_fuse(unsigned radius);
uint16_t mini_bombers_game_upgrade_cost(
    const MiniBombersGame *game,
    MiniBombersEquipment equipment);
bool mini_bombers_game_buy_upgrade(
    MiniBombersGame *game,
    MiniBombersEquipment equipment);

#endif
