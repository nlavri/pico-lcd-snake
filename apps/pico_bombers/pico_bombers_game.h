#ifndef PICO_LCD_PICO_BOMBERS_GAME_H
#define PICO_LCD_PICO_BOMBERS_GAME_H

#include <stdbool.h>
#include <stdint.h>

enum
{
    PB_REGION_SIZE = 3,
    PB_REGIONS = 5,
    PB_MINES = PB_REGIONS * PB_REGION_SIZE,
    PB_MAX_CAVES = 3,
    PICO_BOMBERS_COLUMNS = 96,
    PICO_BOMBERS_ROWS = 64,
    PICO_BOMBERS_CAVE_HALF_WIDTH = 2,
    PICO_BOMBERS_CAVE_DEPTH = 3,
    PICO_BOMBERS_MAX_BOMBS = 8,
    PICO_BOMBERS_TNT_RANGE = 4,
    PICO_BOMBERS_TNT_CELLS = PICO_BOMBERS_TNT_RANGE * 2,
    PICO_BOMBERS_FLAME_TICKS = 4,
    PICO_BOMBERS_MAX_ENEMIES = 10,
    PICO_BOMBERS_TREASURE_COUNT = 48,
    PICO_BOMBERS_MAX_RANGE = 5,
    PICO_BOMBERS_MAX_CAPACITY = 4,
    // A filled radius-five disk contains 81 tile centres.
    PICO_BOMBERS_MAX_FLAMES = PICO_BOMBERS_MAX_CAPACITY * 81,
    PICO_BOMBERS_REVEALED_BYTES =
        (PICO_BOMBERS_COLUMNS * PICO_BOMBERS_ROWS + 7) / 8,
};

typedef enum PicoBombersTile
{
    PICO_BOMBERS_FLOOR,
    PICO_BOMBERS_DIRT,
    PICO_BOMBERS_ROCK,
    PICO_BOMBERS_TREASURE,
    PICO_BOMBERS_HIDDEN_EXIT,
    PICO_BOMBERS_OPEN_EXIT,
    PICO_BOMBERS_TARMAC,
    PICO_BOMBERS_STREAM,
    PICO_BOMBERS_BRIDGE,
    PICO_BOMBERS_CAMPFIRE,
    PICO_BOMBERS_PUDDLE,
    PICO_BOMBERS_LAKE,
    PICO_BOMBERS_FALL_POOL,
    PICO_BOMBERS_MARSH,
    PICO_BOMBERS_FUNGUS,
    PICO_BOMBERS_CRACK,
    PICO_BOMBERS_SEALED,
    PICO_BOMBERS_RELIC,
    PICO_BOMBERS_BARE,
    PICO_BOMBERS_BURNT_MARSH,
    PICO_BOMBERS_CHARRED_LOGS,
    PB_FEATURE,
} PicoBombersTile;

// Keep the persistent terrain in five bits and the fading ash in three.
// No additional map or per-cell timers in the 8 KiB render snapshot.
enum { PICO_BOMBERS_SCORCH_STEP = 32, PICO_BOMBERS_SCORCH_STAGES = 7 };
_Static_assert(PB_FEATURE < (int)PICO_BOMBERS_SCORCH_STEP, "terrain must fit");

static inline PicoBombersTile pico_bombers_terrain(uint8_t cell)
{
    return (PicoBombersTile)(cell & (PICO_BOMBERS_SCORCH_STEP - 1));
}

static inline unsigned pico_bombers_scorch(uint8_t cell)
{
    return cell / PICO_BOMBERS_SCORCH_STEP;
}

static inline bool pico_bombers_mud(PicoBombersTile tile)
{
    return tile == PICO_BOMBERS_MARSH || tile == PICO_BOMBERS_BURNT_MARSH;
}

static inline bool pico_bombers_deep_water(PicoBombersTile tile)
{
    return tile == PICO_BOMBERS_STREAM || tile == PICO_BOMBERS_LAKE ||
        tile == PICO_BOMBERS_FALL_POOL;
}

static inline bool pico_bombers_blocks_miner(PicoBombersTile tile)
{
    return tile == PICO_BOMBERS_ROCK || tile == PICO_BOMBERS_SEALED || pico_bombers_deep_water(tile);
}

typedef enum PicoBombersDirection
{
    PICO_BOMBERS_DIRECTION_NONE,
    PICO_BOMBERS_DIRECTION_UP,
    PICO_BOMBERS_DIRECTION_DOWN,
    PICO_BOMBERS_DIRECTION_LEFT,
    PICO_BOMBERS_DIRECTION_RIGHT,
} PicoBombersDirection;

typedef enum PicoBombersStatus
{
    PICO_BOMBERS_PLAYING,
    PICO_BOMBERS_WON,
    PICO_BOMBERS_LOST,
} PicoBombersStatus;

typedef enum PicoBombersEquipment
{
    PICO_BOMBERS_EQUIPMENT_BLAST,
    PICO_BOMBERS_EQUIPMENT_FUSE,
    PICO_BOMBERS_EQUIPMENT_CAPACITY,
    PB_REMOTE, PB_MINE, PB_CLUSTER, PB_MEGA,
    PB_ARMOR, PB_BOOTS, PB_LANTERN, PB_PACK,
    PICO_BOMBERS_EQUIPMENT_COUNT,
} PicoBombersEquipment;

typedef uint32_t (*PicoBombersRandomSource)(void *context);

// Inventory is saved by miner ID, independent of camera or peer order.
typedef struct {
    uint8_t remote, mine, cluster, mega, armor, boots, lantern, extra_tnt;
} PicoBombersKit;
enum { TOOL_REMOTE=9, TOOL_MINE, TOOL_CLUSTER, TOOL_MEGA, TOOL_TRIGGER };
enum { PB_GEM_CASH=100, PB_CART_CASH=75, PB_CHEST_CASH=300 };
// Local presentation only. Never include these entries in a peer snapshot.
enum { PB_PICKUP_COUNT=5, PICKUP_TNT=1, PICKUP_SPECIAL=2 };
typedef struct {
    uint8_t tile, x, y, awards, special;
} PicoBombersPickup;
typedef struct {
    PicoBombersPickup recent[PB_PICKUP_COUNT];
    uint16_t remaining_ms;
} PicoBombersPickupLog;

typedef struct PicoBombersBomb
{
    uint16_t fuse_ms;
    int8_t x;
    int8_t y;
    bool active;
    uint8_t aim; // 1..8 run clockwise from grid north.
    uint8_t tool, owner;
} PicoBombersBomb;

enum { PB_SPIDER, PB_BAT, PB_SLIME, PB_BEETLE, PB_ENEMY_KINDS };

typedef struct PicoBombersEnemy
{
    int8_t x;
    int8_t y;
    bool alive;
    uint8_t kind;
    int8_t dx : 4, dy : 4;
} PicoBombersEnemy;

typedef struct PicoBombersFlame
{
    uint16_t cell : 13;
    uint16_t ticks : 3;
} PicoBombersFlame;

typedef struct PicoBombersMiner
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
    PicoBombersKit kit;
} PicoBombersMiner;

typedef enum { FIND_EXIT, GATHER_GEMS, HUNT, FIND_RELIC, DEFEAT_BOSS } PicoBombersObjective;
typedef struct
{
    uint8_t layout, rivers, caves, objective, target;
    bool vertical;
} PicoBombersMission;

typedef struct PicoBombersGame
{
    uint8_t tiles[PICO_BOMBERS_ROWS][PICO_BOMBERS_COLUMNS];
    uint8_t revealed[PICO_BOMBERS_REVEALED_BYTES];
    PicoBombersBomb bombs[PICO_BOMBERS_MAX_BOMBS];
    PicoBombersEnemy enemies[PICO_BOMBERS_MAX_ENEMIES];
    PicoBombersFlame flames[PICO_BOMBERS_MAX_FLAMES];
    uint16_t flame_count;
    uint16_t scorch_elapsed_ms;
    PicoBombersMiner miner, partner;
    bool coop;
    uint8_t scorch_steps;
    PicoBombersRandomSource random_source;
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
} PicoBombersGame;

// The waterfall pool remains diagonally adjacent after the gate is dug out.
static inline bool pico_bombers_cave_door(const PicoBombersGame *g, int col, int row, PicoBombersTile tile)
{
    return tile==PICO_BOMBERS_CRACK || (tile==PICO_BOMBERS_FLOOR &&
        col+1<PICO_BOMBERS_COLUMNS && row+1<PICO_BOMBERS_ROWS &&
        g->tiles[row+1][col+1]==PICO_BOMBERS_FALL_POOL);
}

// Extend the river visually through the boundary. Keep the simulation's
// solid rim intact, including for creatures that can fly or swim.
static inline PicoBombersTile pico_bombers_visible_tile(const PicoBombersGame *g,
    int x, int y)
{
    if (x==0 || x==PICO_BOMBERS_COLUMNS-1)
    {
        const int bank=x==0 ? 1 : PICO_BOMBERS_COLUMNS-2;
        if (pico_bombers_deep_water(g->tiles[y][bank])) return PICO_BOMBERS_STREAM;
    }
    if (y==0 || y==PICO_BOMBERS_ROWS-1)
    {
        const int bank=y==0 ? 1 : PICO_BOMBERS_ROWS-2;
        if (g->tiles[bank][x]==PICO_BOMBERS_STREAM) return PICO_BOMBERS_STREAM;
    }
    return pico_bombers_terrain(g->tiles[y][x]);
}

int pico_bombers_step_left(const PicoBombersGame *game);
void pico_bombers_swap_miners(PicoBombersGame *game);
void pico_bombers_game_init(
    PicoBombersGame *game,
    PicoBombersRandomSource random_source,
    void *random_context);
void pico_bombers_game_start_level(PicoBombersGame *game, uint8_t level);
const PicoBombersMission *pb_mission(unsigned level);
unsigned pb_region(unsigned level);
const char *pb_region_name(unsigned level);
const char *pb_boss_name(unsigned level);
bool pb_danger(const PicoBombersGame *g,int x,int y);
unsigned pb_trap_phase(const PicoBombersGame *g,int x,int y);
unsigned pb_remaining(const PicoBombersGame *g);
unsigned pb_exit_hint(const PicoBombersGame *g);
bool pb_at_exit(const PicoBombersGame *g);
uint8_t pb_shop_lives(const PicoBombersGame *game, uint8_t level);
uint8_t pb_next_level(const PicoBombersGame *g);
void pb_begin(PicoBombersGame *g, PicoBombersRandomSource source, void *ctx, bool coop, uint8_t level);
bool pico_bombers_game_move(
    PicoBombersGame *game,
    PicoBombersDirection direction);
bool pico_bombers_can_plant(const PicoBombersGame *game);
bool pico_bombers_game_place_bomb(PicoBombersGame *game);
bool pb_use_tool(PicoBombersGame *g, unsigned tool);
unsigned pb_remote_count(const PicoBombersGame *g);
static inline bool pb_has_remote(const PicoBombersGame *g) { return pb_remote_count(g)!=0; }
void pb_refill(PicoBombersMiner *miner);
bool pico_bombers_place_tnt(PicoBombersGame *game, unsigned aim);
typedef struct { int8_t x, y; } BlastCell;
unsigned pico_bombers_tnt_path(const PicoBombersGame *game, int x, int y,
    unsigned aim, BlastCell cells[PICO_BOMBERS_TNT_CELLS]);
bool pb_walk_collect(PicoBombersGame *game, int sx, int sy,
    bool iso, uint32_t elapsed_ms, PicoBombersPickupLog *log);
bool pico_bombers_walk(PicoBombersGame *game, int sx, int sy,
    bool iso, uint32_t elapsed_ms);
void pico_bombers_preview_walk(PicoBombersGame *snapshot, int sx, int sy,
    bool iso, uint32_t elapsed_ms);
bool pico_bombers_game_update(PicoBombersGame *game, uint32_t elapsed_ms);
bool pico_bombers_game_is_revealed(
    const PicoBombersGame *game,
    int x,
    int y);
uint8_t pico_bombers_flame_ticks(const PicoBombersGame *game, int x, int y);
bool pico_bombers_game_has_flame(
    const PicoBombersGame *game,
    int x,
    int y);
unsigned pb_minimum_fuse(unsigned radius);
uint16_t pico_bombers_game_upgrade_cost(
    const PicoBombersGame *game,
    PicoBombersEquipment equipment);
bool pico_bombers_game_buy_upgrade(
    PicoBombersGame *game,
    PicoBombersEquipment equipment);

#endif
