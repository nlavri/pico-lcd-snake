#include "mini_bombers_app.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mini_bombers_game.h"
#include "arena.h"
#include "ui.h"
#include "platform/time.h"

#define RGB565(red, green, blue) ((DisplayColor)( \
    (((uint16_t)(red) & 0xf8u) << 8) | \
    (((uint16_t)(green) & 0xfcu) << 3) | \
    ((uint16_t)(blue) >> 3)))

enum
{
    DIRECTION_UP = 1u << 0,
    DIRECTION_DOWN = 1u << 1,
    DIRECTION_LEFT = 1u << 2,
    DIRECTION_RIGHT = 1u << 3,
};

typedef struct MiniBombersAppState
{
    MiniBombersGame game;
    Arena arena;
    UiTextInput keypad;
    bool touch_pin;
    bool multiplayer;
    AppContext *context;
    uint32_t scenery_ms;
    uint8_t held_directions;
    uint8_t shop_selection;
    bool help_visible;
    bool help_to_shop;
    bool shop_visible;
    bool paused;
} MiniBombersAppState;

_Static_assert(
    sizeof(MiniBombersAppState) <= 8192,
    "Mini Bombers state must stay inside its 8 KiB budget");

bool mini_bombers_stats(const void *memory, MiniBombersStats *stats)
{
    const MiniBombersAppState *s = memory;
    if (!s->multiplayer) return false;
    const Arena *a = &s->arena;
    *stats = (MiniBombersStats){
        .phase = !a->playing ? "lobby" : a->launching && a->shopping ? "launch" :
            a->shopping ? (a->done ? "ready" : "shop") : "mine",
        .host = a->host, .tick = a->tick, .received = a->link.received,
        .stale_ms = a->stale, .stalled = a->stalled,
        .pending = arena_pending(a),
    };
    return true;
}

static uint32_t game_random(void *context)
{
    (void)context;
    return platform_random_u32();
}

static void reset_game(MiniBombersAppState *state, bool advance)
{
    if (advance)
    {
        const uint8_t level = state->game.level;
        mini_bombers_game_start_level(&state->game, level == UINT8_MAX ? level : level+1);
    }
    else
        mini_bombers_game_init(&state->game, game_random, NULL);
    state->held_directions = 0;
    state->shop_visible = true;
    state->paused = true;
}

static bool mini_bombers_start(void *state_memory, AppContext *context)
{
    MiniBombersAppState *state = state_memory;
    state->context = context;
    state->multiplayer = false;
    state->scenery_ms = 0;
    reset_game(state, false);
    state->help_visible = true;
    state->help_to_shop = true;
    state->shop_visible = false;
    state->shop_selection = 0;
    state->paused = true;
    return true;
}

static MiniBombersDirection button_direction(InputButton button)
{
    if (button == INPUT_UP) return MINI_BOMBERS_DIRECTION_UP;
    if (button == INPUT_DOWN) return MINI_BOMBERS_DIRECTION_DOWN;
    if (button == INPUT_LEFT) return MINI_BOMBERS_DIRECTION_LEFT;
    if (button == INPUT_RIGHT) return MINI_BOMBERS_DIRECTION_RIGHT;
    return MINI_BOMBERS_DIRECTION_NONE;
}

static uint8_t direction_mask(MiniBombersDirection direction)
{
    if (direction == MINI_BOMBERS_DIRECTION_UP) return DIRECTION_UP;
    if (direction == MINI_BOMBERS_DIRECTION_DOWN) return DIRECTION_DOWN;
    if (direction == MINI_BOMBERS_DIRECTION_LEFT) return DIRECTION_LEFT;
    if (direction == MINI_BOMBERS_DIRECTION_RIGHT) return DIRECTION_RIGHT;
    return 0;
}

static void stop_game(void *memory)
{
    MiniBombersAppState *s = memory;
    if (s->multiplayer && (s->arena.discovering || (!s->arena.editing && !s->arena.busy)))
        s->context->network->peer_stop();
}

static uint16_t keypad_top(uint16_t height)
{
    return height >= 300 ? 94 : 49;
}

static void start_link(MiniBombersAppState *s)
{
    Arena *a = &s->arena;
    a->editing = false;
    a->busy = !s->context->network->peer_start(a->host,a->pin);
    if (!a->busy) a->discovering = false;
    a->link.status = PEER_STARTING;
}

static AppResult mini_bombers_handle_event(
    void *state_memory,
    const InputEvent *event)
{
    MiniBombersAppState *state = state_memory;
    const NetworkServiceApi *net = state->context->network;
    if (state->multiplayer)
    {
        Arena *a = &state->arena;
        if (event->action != INPUT_PRESSED && event->action != INPUT_REPEAT)
            return APP_RESULT_CONTINUE;
        // Analog movement is sampled in update_view. Direction events and
        // repeats must not force another expensive frame while waiting.
        if (a->playing && !a->shopping &&
            button_direction(event->button) != MINI_BOMBERS_DIRECTION_NONE)
            return APP_RESULT_CONTINUE;
        if (a->stalled && event->button != INPUT_B) return APP_RESULT_CONTINUE;
        if (!a->stalled && a->playing && a->shopping)
        {
            if (event->action != INPUT_PRESSED || a->done) return APP_RESULT_CONTINUE;
            const int count = MINI_BOMBERS_EQUIPMENT_COUNT;
            if (event->button == INPUT_B || (event->button == INPUT_TOUCH &&
                event->y >= state->context->display_height-50))
                arena_action(a,&state->game);
            else if (event->button == INPUT_UP || event->button == INPUT_DOWN)
                state->shop_selection = (state->shop_selection +
                    (event->button == INPUT_UP ? count-1 : 1)) % count;
            else if (event->button == INPUT_A || event->button == INPUT_CLICK)
                arena_buy(a,&state->game,state->shop_selection);
            else if (event->button == INPUT_TOUCH)
            {
                const bool large = state->context->display_height >= 300;
                const int y = event->y-(large ? 92 : 55);
                const int height = large ? 52 : 31;
                const int margin = large ? 24 : 6;
                if (y >= 0 && y < height*count && y%height < height-6 &&
                    event->x >= margin && event->x < state->context->display_width-margin)
                {
                    state->shop_selection = y/height;
                    arena_buy(a,&state->game,state->shop_selection);
                }
            }
            return APP_RESULT_REDRAW;
        }
        if (event->button == INPUT_B && event->action == INPUT_PRESSED)
        {
            stop_game(state);
            return mini_bombers_start(state,state->context) ? APP_RESULT_REDRAW : APP_RESULT_HOME;
        }
        const bool confirm = event->action == INPUT_PRESSED &&
            (event->button == INPUT_CLICK || event->button == INPUT_A);
        if (a->editing)
        {
            UiTextInput *pad = &state->keypad;
            if (state->touch_pin && event->action == INPUT_REPEAT) return APP_RESULT_CONTINUE;
            if (event->button == INPUT_TOUCH && event->action == INPUT_PRESSED)
            {
                const UiTextInputResult result = ui_text_input_handle_touch(
                    pad,event->x,event->y,state->context->display_width,
                    state->context->display_height,keypad_top(state->context->display_height));
                if (result == UI_TEXT_INPUT_CHANGED)
                {
                    state->touch_pin = true;
                    a->pin = 0;
                    for (size_t i=0; i<pad->length; i++)
                        a->pin = a->pin*10 + pad->value[i]-'0';
                }
                if (pad->length == PEER_PIN_DIGITS && (result == UI_TEXT_INPUT_SUBMIT ||
                    (PEER_PIN_DIGITS == 1 && result == UI_TEXT_INPUT_CHANGED))) start_link(state);
                return APP_RESULT_REDRAW;
            }
            if (confirm && state->touch_pin && pad->length != PEER_PIN_DIGITS)
                return APP_RESULT_CONTINUE;
            if (state->touch_pin && button_direction(event->button) != MINI_BOMBERS_DIRECTION_NONE)
            {
                for (size_t i=pad->length; i<PEER_PIN_DIGITS; i++) a->pin *= 10;
                a->digit = pad->length % PEER_PIN_DIGITS;
                state->touch_pin = false;
            }
            static const int place[] = {1000,100,10,1};
            const int unit = place[4-PEER_PIN_DIGITS+a->digit], old = a->pin/unit%10;
            if (event->button == INPUT_UP || event->button == INPUT_DOWN)
                a->pin += (((old+(event->button == INPUT_UP ? 1 : 9))%10)-old)*unit;
            if (event->button == INPUT_LEFT) a->digit = (a->digit+PEER_PIN_DIGITS-1)%PEER_PIN_DIGITS;
            if (event->button == INPUT_RIGHT) a->digit = (a->digit+1)%PEER_PIN_DIGITS;
            // A tap after joystick entry replaces the selected digit.
            if (!state->touch_pin && PEER_PIN_DIGITS == 1) ui_text_input_clear(pad);
            else if (!state->touch_pin)
            {
                snprintf(pad->value,sizeof(pad->value),"%0*u",PEER_PIN_DIGITS,(unsigned)a->pin);
                pad->length = PEER_PIN_DIGITS;
            }
            if (confirm) start_link(state);
        }
        else if (confirm && a->link.status == PEER_LINKED) arena_action(a,&state->game);
        return APP_RESULT_REDRAW;
    }
    if (state->help_visible && state->help_to_shop && net && net->peer_start &&
        state->context->analog_stick && event->action == INPUT_PRESSED &&
        (event->button == INPUT_LEFT || event->button == INPUT_RIGHT))
    {
        const bool host = event->button == INPUT_LEFT;
        state->multiplayer = true;
        state->paused = false;
        state->help_visible = false;
        arena_init(&state->arena,host,0);
        ui_pin_input_init(&state->keypad,PEER_PIN_DIGITS);
        state->touch_pin = true;
        if (host) start_link(state);
        else if (net->peer_discover) state->arena.discovering = net->peer_discover();
        return APP_RESULT_REDRAW;
    }
    if (event->button == INPUT_TOUCH && event->action == INPUT_PRESSED)
    {
        if (state->help_visible)
        {
            state->help_visible = false;
            state->shop_visible = state->help_to_shop;
            state->paused = false;
            return APP_RESULT_REDRAW;
        }
        if (state->shop_visible)
        {
            if (event->y >= state->context->display_height - 50)
            {
                state->shop_visible = false;
                state->paused = false;
                return APP_RESULT_REDRAW;
            }
            const int first_y = state->context->display_height >= 300
                ? 92 : 55;
            const int row_height = state->context->display_height >= 300
                ? 52 : 31;
            const int selection = ((int)event->y - first_y) / row_height;
            if (selection >= 0 &&
                selection < MINI_BOMBERS_EQUIPMENT_COUNT)
            {
                state->shop_selection = (uint8_t)selection;
                mini_bombers_game_buy_upgrade(
                    &state->game, (MiniBombersEquipment)selection);
                return APP_RESULT_REDRAW;
            }
            return APP_RESULT_CONTINUE;
        }
        const uint16_t hud_height = state->context->display_height >= 300
            ? 40 : 27;
        if (event->y < hud_height &&
            event->x > state->context->display_width - 90)
        {
            return mini_bombers_game_place_bomb(&state->game)
                ? APP_RESULT_REDRAW : APP_RESULT_CONTINUE;
        }
        return APP_RESULT_CONTINUE;
    }

    const MiniBombersDirection direction = button_direction(event->button);
    if (state->help_visible)
    {
        if (event->action != INPUT_PRESSED)
        {
            return APP_RESULT_CONTINUE;
        }
        if (event->button == INPUT_CLICK || event->button == INPUT_A)
        {
            state->help_visible = false;
            state->shop_visible = state->help_to_shop;
            state->paused = false;
            return APP_RESULT_REDRAW;
        }
        if (event->button == INPUT_B)
        {
            return APP_RESULT_HOME;
        }
        return APP_RESULT_CONTINUE;
    }
    if (state->shop_visible)
    {
        if (event->action != INPUT_PRESSED) return APP_RESULT_CONTINUE;
        if (direction == MINI_BOMBERS_DIRECTION_UP)
        {
            state->shop_selection = state->shop_selection == 0
                ? MINI_BOMBERS_EQUIPMENT_COUNT - 1
                : (uint8_t)(state->shop_selection - 1);
            return APP_RESULT_REDRAW;
        }
        if (direction == MINI_BOMBERS_DIRECTION_DOWN)
        {
            state->shop_selection = (uint8_t)(
                (state->shop_selection + 1) % MINI_BOMBERS_EQUIPMENT_COUNT);
            return APP_RESULT_REDRAW;
        }
        if (event->button == INPUT_CLICK || event->button == INPUT_A)
        {
            mini_bombers_game_buy_upgrade(
                &state->game,
                (MiniBombersEquipment)state->shop_selection);
            return APP_RESULT_REDRAW;
        }
        if (event->button == INPUT_B)
        {
            state->shop_visible = false;
            state->paused = false;
            return APP_RESULT_REDRAW;
        }
        return APP_RESULT_CONTINUE;
    }
    if (direction != MINI_BOMBERS_DIRECTION_NONE)
    {
        const uint8_t mask = direction_mask(direction);
        if (event->action == INPUT_RELEASED)
        {
            state->held_directions &= (uint8_t)~mask;
            return APP_RESULT_CONTINUE;
        }
        if (event->action == INPUT_PRESSED)
        {
            state->held_directions |= mask;
            return APP_RESULT_REDRAW;
        }
        return APP_RESULT_CONTINUE;
    }

    if (event->action != INPUT_PRESSED)
    {
        return APP_RESULT_CONTINUE;
    }
    if (event->button == INPUT_CLICK || event->button == INPUT_A)
    {
        if (state->paused)
        {
            state->help_visible = true;
            state->help_to_shop = false;
            return APP_RESULT_REDRAW;
        }
        if (state->game.status != MINI_BOMBERS_PLAYING)
        {
            reset_game(state, state->game.status == MINI_BOMBERS_WON);
            return APP_RESULT_REDRAW;
        }
        if (!state->paused && mini_bombers_game_place_bomb(&state->game))
        {
            return APP_RESULT_REDRAW;
        }
    }
    else if (event->button == INPUT_B)
    {
        state->paused = !state->paused;
        state->held_directions = 0;
        return APP_RESULT_REDRAW;
    }
    return APP_RESULT_CONTINUE;
}

static AppResult update_view(void *memory, uint32_t elapsed_ms, bool iso)
{
    MiniBombersAppState *state = memory;
    if (state->multiplayer)
    {
        Arena *a = &state->arena;
        const bool stalled = a->stalled;
        const bool shopping = a->shopping;
        const bool other_done = a->other_done;
        const uint8_t receipt = a->receipt;
        const uint32_t cash = state->game.cash;
        const uint32_t tick = a->tick;
        const PeerStatus status = a->link.status;
        const bool playing = a->playing;
        const uint16_t room = a->link.room;
        arena_update(a,&state->game,state->context->network,iso,state->context->stick_x,
            state->context->stick_y,elapsed_ms);
        if (a->playing) state->scenery_ms = a->tick*ARENA_TICK;
        return stalled != a->stalled || shopping != a->shopping || other_done != a->other_done ||
            receipt != a->receipt || cash != state->game.cash || tick != a->tick || status != a->link.status || playing != a->playing ||
            room != a->link.room ? APP_RESULT_REDRAW : APP_RESULT_CONTINUE;
    }
    if (state->paused || state->help_visible || state->shop_visible ||
        state->game.status != MINI_BOMBERS_PLAYING)
        return APP_RESULT_CONTINUE;
    int x = state->context->stick_x, y = state->context->stick_y;
    if (!state->context->analog_stick)
    {
        const unsigned held = state->held_directions;
        x = 1900 * (!!(held & DIRECTION_RIGHT) - !!(held & DIRECTION_LEFT));
        y = 1900 * (!!(held & DIRECTION_DOWN) - !!(held & DIRECTION_UP));
    }
    bool changed = mini_bombers_game_update(&state->game, elapsed_ms);
    const unsigned frame = state->scenery_ms / 90;
    state->scenery_ms += elapsed_ms;
    changed |= frame != state->scenery_ms / 90;
    changed |= mini_bombers_walk(&state->game, x, y, iso, elapsed_ms);
    return changed ? APP_RESULT_REDRAW : APP_RESULT_CONTINUE;
}

static AppResult mini_bombers_update(void *memory, uint32_t elapsed_ms)
{
    return update_view(memory, elapsed_ms, false);
}

static AppResult iso_update(void *memory, uint32_t elapsed_ms)
{
    return update_view(memory, elapsed_ms, true);
}

// Each shard has a bright cap, a pale left edge and a deep blue right face.
// Anchor the cluster at its feet so the ISO tips rise above the tile.
static void draw_crystals(DisplaySurface *s, int cx, int bottom, int size, unsigned key)
{
    static const DisplayColor palettes[][8] = {
        {
        0, RGB565(10,15,28), RGB565(23,54,104), RGB565(16,111,164),
        RGB565(8,184,199), RGB565(62,241,226), RGB565(166,255,249),
        DISPLAY_COLOR_WHITE,
        },
        {0,0x1083,0x30ab,0x61d3,0x99de,0xd3df,0xeebf,0xffff},
        {0,0x1083,0x41a2,0xaac2,0xe4c3,0xff07,0xffb5,0xffff},
        {0,0x1083,0x0948,0x032b,0x054d,0x2f91,0xaffa,0xffff},
        {0,0x1083,0x4807,0x984d,0xe871,0xfc15,0xfe59,0xffff},
    };
    static const uint8_t cluster[] = {
        0,0,0,0,0,0,7,0,0,0,0,0,
        0,0,0,0,0,7,6,5,0,0,0,0,
        0,0,0,0,6,7,5,4,0,0,0,0,
        0,0,0,0,7,6,4,3,2,0,0,0,
        0,6,0,0,6,5,4,3,2,0,0,0,
        0,7,6,4,6,5,4,3,2,0,7,0,
        0,5,7,4,3,5,4,3,2,6,5,0,
        0,0,6,5,3,4,4,3,6,7,4,0,
        0,0,5,4,3,4,3,2,5,4,3,0,
        0,1,1,4,3,2,3,6,4,3,1,1,
        1,1,2,3,2,3,2,4,3,2,1,1,
        0,0,1,1,1,2,2,1,1,1,0,0,
    };
    static const uint8_t small[] = {
        0,0,0,0,7,0,0,0,
        0,0,0,7,5,3,0,0,
        0,0,0,6,4,3,0,0,
        0,7,0,5,4,2,0,7,
        0,6,4,5,3,2,6,4,
        0,0,5,3,3,5,4,0,
        0,1,3,2,2,4,2,1,
        0,0,1,1,1,1,1,0,
    };
    const int width = size < 12 ? 8 : 12;
    const int scale = size >= 24 ? 2 : 1;
    const DisplayColor *palette = palettes[(key >> 8) % 5];
    const int shape = (key >> 16) % 3;
    if (shape == 0)
    {
        display_blit_indexed_scaled(s, cx-width*scale/2, bottom-width*scale,
            width == 8 ? small : cluster, width, width, palette, 8, 0, key & 1, scale);
        return;
    }
    // Single spear or a pair of outward-leaning prisms.
    const int height = width*scale;
    display_fill_rectangle(s,cx-height/2,bottom-scale,height,scale,palette[1]);
    for (int n = 0; n < shape; n++)
    {
        const int length = height - (n ? height/4 : 0);
        const int radius = shape == 1 ? height/3 : height/5;
        for (int i = 0; i < length-1; i++)
        {
            const int mid = cx + (shape == 1 ? 0 :
                (n ? 1 : -1)*(radius + (length-i)/8));
            const int cap = length/3;
            const int w = i < cap ? i*radius/cap : radius;
            const int y = bottom-length+i;
            display_fill_rectangle(s,mid-w,y,w+1,1,palette[i < cap ? 6 : 5]);
            display_fill_rectangle(s,mid+1,y,w,1,palette[i < cap ? 4 : 3]);
            display_fill_rectangle(s,mid-w,y,1,1,palette[i <= cap ? 7 : 6]);
            if (i > length*2/3)
                display_fill_rectangle(s,mid-w,y,1+w/2,1,palette[4]);
        }
    }
}

static DisplayColor lit(int r, int g, int b, int light);

static unsigned scenery(int col, int row, int level)
{
    unsigned n = col*2654435761u ^ row*2246822519u ^ level*3266489917u;
    n ^= n >> 16;
    n *= 0x7feb352du;
    return n ^ (n >> 15);
}

static DisplayColor stone(unsigned key, int brightness, int light)
{
    static const uint8_t colors[][3] = {
        {158,166,182}, {188,134,96}, {107,143,147}, {141,118,156},
        {198,183,148}, {93,108,136}, {145,145,116},
    };
    const uint8_t *c = colors[key % 7];
    return lit(c[0]*brightness/100, c[1]*brightness/100, c[2]*brightness/100, light);
}

static void vegetation(DisplaySurface *s, int x, int y, int h,
    unsigned key, int light, bool moss)
{
    for (int i = 0; i < h; i++)
    {
        const int tip = (int)((key >> (2*i)) & 3);
        const int xx = x+i-h/2, yy = y + (moss ? i/2 : 0);
        const int length = 1 + tip*h/7;
        display_fill_rectangle(s, xx, moss ? yy : yy-length, 1, length+1,
            lit(44,88+tip*12,48,light));
        display_fill_rectangle(s, xx, moss ? yy : yy-length, 1, 1,
            lit(141,183,71,light));
    }
}

static bool has_torch(int col, int row, unsigned key)
{
    return (col == 0 && row == 2) || key % 13 == 0;
}

static int flicker(unsigned phase)
{
    static const int values[] = {0,8,3,12,6,2,9,5};
    return values[phase & 7];
}

static void wall_torch(DisplaySurface *s, int x, int y, int scale, unsigned phase)
{
    display_fill_rectangle(s,x-2*scale,y,4*scale,2*scale,RGB565(41,25,23));
    display_fill_rectangle(s,x-scale,y,scale,2*scale,RGB565(184,103,43));
    display_fill_rectangle(s,x-2*scale,y-3*scale,4*scale,3*scale,RGB565(202,48,17));
    const int heat = flicker(phase);
    const int height = (3 + heat/5)*scale;
    const int lean = (int)((phase/2)%3)-1;
    display_fill_rectangle(s,x-scale,y-height,2*scale,height,RGB565(255,119+heat*5,26));
    display_fill_rectangle(s,x+lean*scale,y-height-scale,scale,2*scale,RGB565(255,191,57));
    display_fill_rectangle(s,x-scale,y-(1+heat/6)*scale,2*scale,(1+heat/6)*scale,RGB565(255,248,166));
}

static void campfire(DisplaySurface *s, int x, int y, int h, unsigned phase)
{
    const int unit = h >= 10 ? 2 : 1;
    const int base = y + h/3;
    for (int side = -1; side <= 1; side += 2)
    {
        for (int i = 1-h; i < h; i++)
        {
            const int yy = base + side*i/3;
            display_fill_rectangle(s,x+i,yy-unit,1,2*unit+1,RGB565(60,29,17));
            display_fill_rectangle(s,x+i,yy-unit,1,unit,RGB565(163,85,36));
        }
        display_fill_rectangle(s,x+side*(h-2)-unit,base+h/3-unit,2*unit,2*unit,
            RGB565(232,157,83));
    }
    for (int i = -1; i <= 1; i++)
    {
        const int heat = flicker(phase+3*i);
        const int height = h/2 + heat*h/24 + (i == 0 ? h/3 : 0);
        const int cx = x+i*h/3;
        for (int j = 0; j < height; j++)
        {
            const int w = (height-j)*h/(4*height);
            const int lean = (heat-6)*j/(3*height);
            display_fill_rectangle(s,cx+lean-w,base-j,2*w+1,1,
                j < height/3 ? RGB565(255,235,112) :
                j < 2*height/3 ? RGB565(255,145,24) : RGB565(249,62,12));
        }
    }
}

// A narrow channel crosses each bank at a shared height on the tile edge.
static void ground_detail(DisplaySurface *s, int x, int y, int h, int col,
    int row, int level, unsigned key, int light, bool iso, MiniBombersTile tile, unsigned frame)
{
    if (tile == MINI_BOMBERS_BRIDGE)
    {
        for (int i = -h; i < h; i++)
        {
            const DisplayColor plank = (i+h)%4 == 0 ? lit(59,35,22,light) :
                lit(168,112,62,light);
            if (iso)
            {
                for (int j = -h/2; j <= h/2; j++)
                    display_fill_rectangle(s,x-i+j,y+(i+j)/2,2,2,
                        j == -h/2 || j == h/2 ? lit(225,172,99,light) : plank);
            }
            else display_fill_rectangle(s,x-h/2,y+i,h,1,plank);
        }
        return;
    }
    if (tile != MINI_BOMBERS_STREAM)
    {
        if (key % 6 == 0 || mini_bombers_bank_distance(row,level) == 1)
            vegetation(s,x,y+h/3,h,key,light,false);
        return;
    }
    const int a = (int)(scenery(col,row,level)%5)-2;
    const int b = (int)(scenery(col+1,row,level)%5)-2;
    for (int i = 0; i < 2*h; i++)
    {
        const int t = i-h;
        const int bend = (a*(2*h-i)+b*i)/8;
        const int xx = x+t-(iso ? bend : 0);
        const int yy = y+(iso ? (t+bend)/2 : bend);
        display_fill_rectangle(s,xx,yy-h/3,iso ? 2 : 1,2*(h/3)+1,lit(18,46,57,light));
        display_fill_rectangle(s,xx,yy-h/4,iso ? 2 : 1,2*(h/4)+1,lit(38,131,160,light));
        const unsigned flow = (unsigned)(col*2*h+i) - frame*(iso ? 2u : 1u);
        if ((flow & 15) < 4)
            display_fill_rectangle(s,xx,yy-1,iso ? 2 : 1,1,lit(167,237,239,light));
        if (((flow+frame/3) & 7) < 2)
            display_fill_rectangle(s,xx,yy+1,1,1,lit(69,182,214,light));
    }
}

// Join the two connected edges with a rounded bend in local tile space.
static void draw_track(DisplaySurface *s, const MiniBombersGame *g,
    int x, int y, int h, int col, int row, int light, bool iso, unsigned key)
{
    static const int dirs[][2] = {{0,-1},{0,1},{-1,0},{1,0}};
    int ends[2] = {0,1}, count = 0;
    for (int d = 0; d < 4 && count < 2; d++)
    {
        const int tile = g->tiles[row+dirs[d][1]][col+dirs[d][0]];
        if (tile == MINI_BOMBERS_TARMAC || tile == MINI_BOMBERS_BRIDGE)
            ends[count++] = d;
    }
    if (count == 1) ends[1] = ends[0]^1;
    const int n = 2*h;
    for (int layer = 0; layer < 2; layer++)
    {
        for (int i = 0; i <= n; i++)
        {
            const int a = (n-i)*(n-i), b = i*i;
            const int u = (a*dirs[ends[0]][0]+b*dirs[ends[1]][0])/(2*n);
            const int v = (a*dirs[ends[0]][1]+b*dirs[ends[1]][1])/(2*n);
            const int cx = x + (iso ? u-v : u), cy = y + (iso ? (u+v)/2 : v);
            const int radius = h/2 + (layer ? 0 : 1 + (int)((key >> i)&1));
            const DisplayColor c = layer ? lit(111,98,80,light) : lit(65,53,43,light);
            display_fill_rectangle(s,cx-radius,cy-radius/2,2*radius,radius+1,c);
            if (layer && ((key >> i)&3)==0)
                display_fill_rectangle(s,cx-radius+1,cy,2,1,lit(167,142,107,light));
        }
    }
}

static void diamond(DisplaySurface *s, int x, int y, int h, DisplayColor color);

static void pool(DisplaySurface *s, int x, int y, int h, bool iso,
    MiniBombersTile tile, unsigned phase, int drop)
{
    const bool small = tile == MINI_BOMBERS_PUDDLE;
    const int r = small ? h*2/3 : h;
    if (small)
    {
        for (int j = -r/2; j <= r/2; j++)
        {
            const int w = (iso ? 2 : 1)*(r-j*j*2/r);
            display_fill_rectangle(s,x-w,y+j,2*w,1,RGB565(25,94,116));
        }
    }
    else if (iso) diamond(s,x,y,h,RGB565(10,77,107));
    else display_fill_rectangle(s,x-h,y-h,2*h,2*h,RGB565(10,77,107));
    const int wave = (phase/2)%r;
    const int w = 1+wave*(iso ? 2 : 1);
    const DisplayColor glint = RGB565(94,235,222);
    display_fill_rectangle(s,x-w/2,y-wave/3,w,1,RGB565(35,159,178));
    display_fill_rectangle(s,x-w/2,y+wave/3,w/2+1,1,glint);
    if (!small && (phase&15) < 3)
    {
        display_fill_rectangle(s,x+r/2-1,y-2,3,1,glint);
        display_fill_rectangle(s,x+r/2,y-3,1,3,DISPLAY_COLOR_WHITE);
    }
    if (drop <= 0) return;
    const int lip = iso ? x+h : x;
    const int foot = y-h/2;
    const int width = h/2;
    for (int i = -width; i <= width; i++)
    {
        const int offset = (int)((phase*3u + i*7u)%drop);
        display_fill_rectangle(s,lip+i,foot-drop,1,drop,
            i & 1 ? RGB565(27,156,194) : RGB565(60,208,211));
        display_fill_rectangle(s,lip+i,foot-drop+offset,1,1+h/4,RGB565(197,255,247));
    }
    const int spray = (int)(phase%4);
    display_fill_rectangle(s,lip-width-1,foot,2*width+2,2,DISPLAY_COLOR_WHITE);
    display_fill_rectangle(s,lip-width-spray,foot-spray,2,1,glint);
    display_fill_rectangle(s,lip+width+spray,foot-spray/2,1,1,glint);
}

static void draw_tile(
    DisplaySurface *surface,
    const MiniBombersGame *g,
    MiniBombersTile tile,
    int x,
    int y,
    int size, int col, int row, int level, unsigned frame)
{
    const unsigned key = scenery(col,row,level);
    const DisplayColor floor = RGB565(34, 29, 31);
    display_fill_rectangle(surface, x, y, size, size, floor);
    if (tile == MINI_BOMBERS_PUDDLE || tile == MINI_BOMBERS_LAKE ||
        tile == MINI_BOMBERS_FALL_POOL)
    {
        const bool falls = tile == MINI_BOMBERS_FALL_POOL &&
            mini_bombers_game_is_revealed(g,col,row-1);
        pool(surface,x+size/2,y+size/2,size/2,false,tile,frame+key,falls ? size : 0);
        return;
    }
    if (tile == MINI_BOMBERS_CAMPFIRE)
        campfire(surface,x+size/2,y+size/2,size/2,frame+key);
    if (tile == MINI_BOMBERS_TARMAC)
    {
        draw_track(surface,g,x+size/2,y+size/2,size/2,col,row,180,false,key);
    }
    if (tile == MINI_BOMBERS_ROCK)
    {
        for (int i = 1; i < size-1; i++)
        {
            const int inset = (i == 1 || i == size-2) ? 2 : 1;
            const int split = size/3 + (int)((key >> i) & 3);
            display_fill_rectangle(surface,x+inset,y+i,size-2*inset,1,stone(key,49,164));
            display_fill_rectangle(surface,x+inset,y+i,split-inset,1,
                stone(key,i < 3 ? 115 : 81,164));
        }
        if (key & 1) vegetation(surface,x+size/2,y+1,size/2,key,164,true);
        if (has_torch(col,row,key)) wall_torch(surface,x+size/2,y+size-2,1,frame+key);
    }
    else if (tile == MINI_BOMBERS_DIRT ||
             tile == MINI_BOMBERS_HIDDEN_EXIT)
    {
        display_fill_rectangle(
            surface, x + 1, y + 1, size - 2, size - 2,
            RGB565(113, 70, 43));
        const int grain = size >= 20 ? 3 : 2;
        display_fill_rectangle(
            surface, x + size / 4, y + size / 3, grain, grain,
            RGB565(165, 104, 55));
        display_fill_rectangle(
            surface, x + size * 2 / 3, y + size * 2 / 3, grain, grain,
            RGB565(76, 49, 38));
    }
    if (tile == MINI_BOMBERS_DIRT || tile == MINI_BOMBERS_HIDDEN_EXIT ||
        tile == MINI_BOMBERS_FLOOR || tile == MINI_BOMBERS_STREAM || tile == MINI_BOMBERS_BRIDGE)
        ground_detail(surface,x+size/2,y+size/2,size/2,col,row,level,key,170,false,tile,frame);
    else if (tile == MINI_BOMBERS_TREASURE)
    {
        draw_crystals(surface, x+size/2, y+size, size, key);
    }
    else if (tile == MINI_BOMBERS_OPEN_EXIT)
    {
        const int inset = size >= 10 ? 2 : 1;
        display_fill_rectangle(
            surface, x + inset, y + inset,
            size - inset * 2, size - inset,
            RGB565(46, 121, 67));
        display_fill_rectangle(
            surface, x + size / 2 - 1, y + inset + 1,
            2, size - inset * 2, RGB565(204, 236, 117));
    }
}

static void draw_bomb(
    DisplaySurface *surface,
    const MiniBombersBomb *bomb,
    int x,
    int y,
    int tile_size)
{
    if (!bomb->active) return;
    const int inset = tile_size / 5;
    const DisplayColor body = bomb->fuse_ms < 500
        ? RGB565(235, 70, 54) : RGB565(20, 22, 28);
    display_fill_rectangle(
        surface, x + inset, y + inset + 2,
        tile_size - inset * 2, tile_size - inset * 2 - 1, body);
    display_fill_rectangle(
        surface, x + tile_size / 2, y + inset - 1,
        tile_size / 5, tile_size / 5, RGB565(246, 184, 67));
}

// Draw after actors and cliff blending. Keep a bright outline even
// between pulses, and put the warning beside the miner at the top edge.
static void bomb_warning(DisplaySurface *s, const MiniBombersGame *g,
    const MiniBombersMiner *m, int cx, int head, int hud)
{
    if (cx < 0 || cx >= s->width || head > s->height || head < hud-32) return;
    for (int i=0; i<MINI_BOMBERS_MAX_BOMBS; i++)
    {
        const MiniBombersBomb *b = &g->bombs[i];
        if (!b->active || b->x != m->player_x || b->y != m->player_y) continue;
        const int k = s->height >= 300 ? 2 : 1;
        int y = head-12*k;
        if (y < hud)
        {
            y = hud+1;
            cx += cx < s->width/2 ? 10*k : -10*k;
        }
        const bool pulse = (b->fuse_ms/(b->fuse_ms < 500 ? 80 : 160))&1;
        const DisplayColor rim = pulse ? RGB565(255,230,88) : RGB565(255,125,32);
        const DisplayColor core = b->fuse_ms < 500 ? RGB565(215,32,28) : RGB565(26,17,28);
        display_fill_rectangle(s,cx,y+2*k,2*k,2*k,rim);
        display_fill_rectangle(s,cx+k,y+k,3*k,k,DISPLAY_COLOR_WHITE);
        display_fill_rectangle(s,cx+2*k,y, k,3*k,rim);
        display_fill_rectangle(s,cx-2*k,y+3*k,5*k,7*k,rim);
        display_fill_rectangle(s,cx-3*k,y+4*k,7*k,5*k,rim);
        display_fill_rectangle(s,cx-2*k,y+5*k,5*k,3*k,core);
        display_fill_rectangle(s,cx-k,y+4*k,3*k,5*k,core);
        display_fill_rectangle(s,cx-k,y+5*k,k,k,DISPLAY_COLOR_WHITE);
        break;
    }
}

static void draw_flame(
    DisplaySurface *surface,
    int x,
    int y,
    int size, unsigned phase)
{
    const int heat = flicker(phase);
    for (int i = 0; i < size; i++)
    {
        const int edge = i < size/2 ? size/2-i : i-size/2;
        const int inset = edge*edge/size;
        display_fill_rectangle(surface, x+inset, y+i, size-2*inset, 1,
            RGB565(251, 56+heat*6, 22));
        if (edge < size/4+heat*size/60)
            display_fill_rectangle(surface, x+size/4+inset, y+i,
                size/2-2*inset, 1, RGB565(255, 194+heat*4, 60+heat*10));
    }
}

static void draw_pickaxe(DisplaySurface *s, const MiniBombersMiner *g,
    int cx, int cy, int size)
{
    if (!g->dig_ms) return;
    // Handle endpoints relative to the grip, in sixteenths of sprite height.
    static const int8_t arc[][2] = {{-2,-9},{4,-8},{8,-4},{9,2},{7,6},{6,4}};
    const int pose = (165-g->dig_ms)/28;
    const int side = g->facing_x < 0 ? -1 : 1;
    const int unit = size >= 24 ? 2 : 1;
    const int dx = arc[pose][0]*side;
    const int dy = arc[pose][1]+g->facing_y*2;
    const int grip_x = cx + side*size/5;
    const int grip_y = cy + (pose >= 3 ? size/8 : 0);
    const int tip_x = grip_x + dx*size/16;
    const int tip_y = grip_y + dy*size/16;
    const int length = size/2;
    for (int i = -length/4; i <= length; i++)
    {
        const int x = grip_x+(tip_x-grip_x)*i/length;
        const int y = grip_y+(tip_y-grip_y)*i/length;
        display_fill_rectangle(s,x,y,unit+1,unit+1,RGB565(65,32,18));
        display_fill_rectangle(s,x,y,unit,unit,RGB565(222,144,61));
    }
    const int span = size/4;
    for (int i = -span; i <= span; i++)
    {
        const int curve = i*i/(span*3);
        const int x = tip_x + (-dy*i-dx*curve)/9;
        const int y = tip_y + (dx*i-dy*curve)/9;
        display_fill_rectangle(s,x,y,unit+1,unit+1,RGB565(67,89,112));
        display_fill_rectangle(s,x,y,unit,unit,RGB565(219,248,255));
    }
    display_fill_rectangle(s,grip_x-unit,grip_y-unit,2*unit,2*unit,RGB565(246,175,97));
    if (pose >= 3)
    {
        const int spread = (pose-2)*unit;
        for (int i = -1; i <= 1; i++)
            display_fill_rectangle(s,tip_x+i*spread*2,tip_y-spread*(i ? 1 : 2),
                unit,unit,i ? RGB565(205,123,55) : RGB565(255,222,128));
    }
}

static void draw_miner(
    DisplaySurface *surface,
    int x,
    int y,
    int size,
    MiniBombersDirection facing,
    int tilt,
    uint8_t step,
    bool invulnerable)
{
    const DisplayColor skin = RGB565(230, 182, 139);
    const DisplayColor shirt = invulnerable
        ? RGB565(74, 181, 190) : RGB565(37, 109, 182);
    const DisplayColor trousers = RGB565(43, 48, 64);
    const DisplayColor hair = RGB565(79, 47, 31);
    const DisplayColor boots = RGB565(27, 23, 25);
    const int swing = step & 1u;
#define MINER_RECT(px, py, pw, ph, color) do { \
    int sx = x + (px) * size / 12; \
    int sy = y + (py) * size / 12; \
    int sw = ((pw) * size + 11) / 12; \
    int sh = ((ph) * size + 11) / 12; \
    display_fill_rectangle(surface, sx, sy, sw, sh, color); \
} while (0)

    MINER_RECT(2, 10, 8, 1, RGB565(17, 18, 22));
    if (facing == MINI_BOMBERS_DIRECTION_LEFT ||
        facing == MINI_BOMBERS_DIRECTION_RIGHT)
    {
        const bool right = facing == MINI_BOMBERS_DIRECTION_RIGHT;
        const int head_x = right ? 6 : 2;
        y += tilt * (size >= 12 ? 1 : 0);
        const int body_x = right ? 4 : 3;
        MINER_RECT(body_x, 5, 5, 5, shirt);
        MINER_RECT(head_x, 2, 4, 4, skin);
        MINER_RECT(head_x, 1, 4, 2, hair);
        MINER_RECT(right ? 9 : 1, 4, 2, 2, skin);
        MINER_RECT(right ? 3 : 7, 6 + swing, 2, 3, skin);
        MINER_RECT(4, 9 - swing, 2, 2 + swing, trousers);
        MINER_RECT(7, 9 + swing, 2, 2, trousers);
        if (tilt < 0)
            MINER_RECT(head_x, 3, 4, 2, hair);
        else
            MINER_RECT(right ? 8 : 3, 3 + tilt, 1, 1, RGB565(30, 27, 24));
    }
    else
    {
        const bool up = facing == MINI_BOMBERS_DIRECTION_UP;
        MINER_RECT(3, 5, 6, 5, shirt);
        MINER_RECT(1, 5 + swing, 2, 4, skin);
        MINER_RECT(9, 5 + (1 - swing), 2, 4, skin);
        MINER_RECT(3, 9 - swing, 2, 2 + swing, trousers);
        MINER_RECT(7, 9 + swing, 2, 2, trousers);
        MINER_RECT(3, 10 - swing, 2, 1, boots);
        MINER_RECT(7, 10, 2, 1, boots);
        MINER_RECT(4, 1, 4, 4, up ? hair : skin);
        MINER_RECT(3, 1, 6, 2, hair);
        if (!up)
        {
            MINER_RECT(4, 3, 1, 1, RGB565(30, 27, 24));
            MINER_RECT(7, 3, 1, 1, RGB565(30, 27, 24));
        }
        else
        {
            MINER_RECT(4, 5, 4, 2, RGB565(26, 67, 112));
        }
    }
#undef MINER_RECT
}

static void draw_enemy(
    DisplaySurface *surface,
    int x,
    int y,
    int size, const MiniBombersEnemy *enemy, unsigned phase)
{
    // Transparent, outline, shadow, body, highlight, eyes.
    static const DisplayColor colors[MINI_ENEMY_KINDS][6] = {
        {0,0x1082,0x6844,0xc166,0xfbec,0xffed},
        {0,0x1083,0x49b0,0x8b39,0xcdff,0xff20},
        {0,0x08c3,0x1b47,0x4d68,0xb7ec,0xfffc},
    };
    static const char sprites[MINI_ENEMY_KINDS][2][8][9] = {
        {
            {"02011020","10344301","02333220","11222211",
             "02355320","20122102","10200201","01000010"},
            {"20011002","02344320","11333211","02222220",
             "20355302","11222111","02000020","10000001"},
        },{
            {"40000004","34011043","23322332","02333320",
             "01255210","00122100","00100100","00000000"},
            {"00000000","00011000","00322300","04333340",
             "32255223","23122132","21000012","10000001"},
        },{
            {"00000000","00000000","00111100","01344310",
             "13433331","13533531","12233221","01111110"},
            {"00111100","01444310","01333310","13533531",
             "12333321","01222210","00111100","00000000"},
        },
    };
    const int kind = enemy->kind;
    const int pose = (phase / (kind == MINI_BAT ? 1 : 2)) & 1;
    display_fill_rectangle(surface,x+size/6,y+size-size/6,2*size/3,size/6,RGB565(16,12,22));
    if (kind == MINI_BAT) y -= size/4 + pose*size/8;
    if (kind == MINI_SLIME && pose) y -= size/8;
    for (int j = 0; j < 8; j++)
        for (int i = 0; i < 8; i++)
        {
            const int c = sprites[kind][pose][j][i]-'0';
            if (c)
                display_fill_rectangle(surface,x+i*size/8,y+j*size/8,
                    (i+1)*size/8-i*size/8,(j+1)*size/8-j*size/8,colors[kind][c]);
        }
}

static void draw_center_message(
    DisplaySurface *surface,
    const char *title,
    const char *detail)
{
    const DisplayFont font = surface->height >= 300
        ? DISPLAY_FONT_LARGE : DISPLAY_FONT_SMALL;
    const int width = surface->width * 3 / 4;
    const int height = surface->height >= 300 ? 86 : 54;
    const int x = (surface->width - width) / 2;
    const int y = (surface->height - height) / 2;
    display_fill_rectangle(
        surface, x, y, width, height, RGB565(16, 18, 25));
    display_draw_rectangle(
        surface, x, y, x + width - 1, y + height - 1,
        RGB565(255, 202, 71), 2);
    const uint16_t title_width = display_text_width(title, font);
    display_draw_text_with_font(
        surface,
        title_width < surface->width ? (surface->width - title_width) / 2 : 0,
        y + 8,
        title,
        font,
        DISPLAY_COLOR_WHITE,
        RGB565(16, 18, 25));
    const uint16_t detail_width = display_text_width(
        detail, DISPLAY_FONT_TINY);
    display_draw_text_with_font(
        surface,
        detail_width < surface->width
            ? (surface->width - detail_width) / 2 : 0,
        y + height - 17,
        detail,
        DISPLAY_FONT_TINY,
        RGB565(183, 194, 200),
        RGB565(16, 18, 25));
}

static void draw_help(DisplaySurface *surface, bool iso, bool online)
{
    const bool large = surface->height >= 300;
    const DisplayColor background = RGB565(12, 15, 19);
    const DisplayColor heading = RGB565(255, 202, 71);
    const DisplayColor text = RGB565(214, 223, 226);
    display_clear(surface, background);

    display_draw_text_with_font(
        surface,
        large ? 24 : 8,
        large ? 16 : 7,
        iso ? "MINI BOMBERS ISO" : "MINI BOMBERS - HOW TO PLAY",
        large ? DISPLAY_FONT_LARGE : DISPLAY_FONT_SMALL,
        heading,
        background);

    const DisplayFont font = large ? DISPLAY_FONT_SMALL : DISPLAY_FONT_TINY;
    const int x = large ? 28 : 8;
    const int first_y = large ? 62 : 30;
    const int spacing = large ? 27 : 15;
    static const char *const lines[] = {
        "GOAL: FIND AND ENTER THE HIDDEN EXIT",
        "EXPLORE THE LARGE MINE THROUGH THE FOG",
        "JOYSTICK: MOVE AND DIG BROWN EARTH",
        "BTN1: TIMED BOMB - ROUND BLAST",
        "BTN2: PAUSE    BTN1 WHILE PAUSED: HELP",
        "GEMS EARN CASH; MONSTERS HURT",
        "HOLD BTN1+BTN2: RETURN TO LAUNCHER",
    };
    for (size_t i = 0; i < sizeof(lines) / sizeof(lines[0]); i++)
    {
        display_draw_text_with_font(
            surface,
            x,
            (uint16_t)(first_y + (int)i * spacing),
            i == 1 ? "STEER ON SCREEN - TILT MORE TO RUN" : lines[i],
            font,
            text,
            background);
    }

    const char *start = online ? "LEFT HOST   BTN1 SOLO   RIGHT JOIN" : "BTN1 OR TAP: VISIT SHOP";
    const uint16_t start_width = display_text_width(start, font);
    display_draw_text_with_font(
        surface,
        start_width < surface->width
            ? (surface->width - start_width) / 2 : 0,
        surface->height - (large ? 28 : 13),
        start,
        font,
        heading,
        background);
}

static void draw_shop(
    DisplaySurface *surface,
    const MiniBombersAppState *state)
{
    const bool large = surface->height >= 300;
    const DisplayColor background = RGB565(15, 18, 23);
    const DisplayColor panel = RGB565(30, 35, 43);
    const DisplayColor selected = RGB565(54, 74, 91);
    const DisplayColor heading = RGB565(255, 202, 71);
    const DisplayFont row_font = large
        ? DISPLAY_FONT_SMALL : DISPLAY_FONT_TINY;
    display_clear(surface, background);
    display_draw_text_with_font(
        surface, large ? 24 : 8, large ? 14 : 5,
        state->multiplayer ? "TEAM EQUIPMENT SHOP" : "MINE EQUIPMENT SHOP",
        large ? DISPLAY_FONT_LARGE : DISPLAY_FONT_SMALL,
        heading, background);

    char cash[32];
    snprintf(cash, sizeof(cash), "LEVEL %u    CASH: $%lu",
        state->game.level, (unsigned long)state->game.cash);
    display_draw_text_with_font(
        surface, large ? 28 : 8, large ? 51 : 25,
        cash, row_font, DISPLAY_COLOR_WHITE, background);

    static const char *const names[MINI_BOMBERS_EQUIPMENT_COUNT] = {
        "BLAST RANGE", "SHORTER FUSE", "BOMB CAPACITY",
    };
    const int first_y = large ? 92 : 55;
    const int row_height = large ? 52 : 31;
    for (int i = 0; i < MINI_BOMBERS_EQUIPMENT_COUNT; i++)
    {
        const int y = first_y + i * row_height;
        const bool is_selected = state->shop_selection == i;
        display_fill_rectangle(
            surface, large ? 24 : 6, y,
            surface->width - (large ? 48 : 12), row_height - 6,
            is_selected ? selected : panel);
        char value[52];
        const uint16_t cost = mini_bombers_game_upgrade_cost(
            &state->game, (MiniBombersEquipment)i);
        if (i == MINI_BOMBERS_EQUIPMENT_BLAST)
            snprintf(value, sizeof(value), "%s  %u CELLS",
                names[i], state->game.blast_radius);
        else if (i == MINI_BOMBERS_EQUIPMENT_FUSE)
            snprintf(value, sizeof(value), "%s  %u.%02us",
                names[i], state->game.bomb_fuse_ms / 1000,
                (state->game.bomb_fuse_ms % 1000) / 10);
        else
            snprintf(value, sizeof(value), "%s  %u ACTIVE",
                names[i], state->game.bomb_capacity);
        display_draw_text_with_font(
            surface, large ? 38 : 12, y + (large ? 7 : 4),
            value, row_font, DISPLAY_COLOR_WHITE,
            is_selected ? selected : panel);

        char price[24];
        if (cost == 0)
            snprintf(price, sizeof(price), "MAX");
        else
            snprintf(price, sizeof(price), "UPGRADE $%u", cost);
        display_draw_text_with_font(
            surface, large ? 38 : 12, y + (large ? 27 : 16),
            price, DISPLAY_FONT_TINY,
            cost != 0 && state->game.cash < cost
                ? RGB565(218, 92, 82) : heading,
            is_selected ? selected : panel);
    }

    const char *controls = large
        ? "UP/DOWN: SELECT   BTN1: BUY   BTN2: ENTER MINE"
        : "BTN1 BUY  BTN2 START";
    if (state->multiplayer)
    {
        const Arena *a = &state->arena;
        if (a->done) controls = "READY - WAITING FOR TEAMMATE";
        else if (a->purchase != a->receipt && !a->host) controls = "BUYING...";
        else controls = a->other_done ? "ALLY READY   BTN1 BUY   BTN2 READY" :
            "UP/DOWN SELECT   BTN1 BUY   BTN2 READY";
    }
    const DisplayFont controls_font = DISPLAY_FONT_TINY;
    const uint16_t controls_width = display_text_width(
        controls, controls_font);
    display_draw_text_with_font(
        surface,
        controls_width < surface->width
            ? (surface->width - controls_width) / 2 : 0,
        surface->height - (large ? 26 : 12),
        controls, controls_font, RGB565(190, 201, 207), background);
}

static DisplayColor miner_color(const MiniBombersMiner *miner)
{
    return miner->id ? RGB565(50,212,255) : RGB565(255,73,53);
}

// Intersect the ray from the local miner to the ally with the inset playfield.
// The top-down camera stops at map edges, so its centre is not always the miner.
static void draw_ally_pointer(DisplaySurface *s, int hud, const MiniBombersMiner *ally,
    int x, int y, int target_x, int target_y)
{
    if (target_x >= 0 && target_x < s->width && target_y >= hud && target_y < s->height)
        return;
    const int dx = target_x-x, dy = target_y-y;
    const int scale = s->height >= 300 ? 2 : 1;
    const int inset = 7*scale;
    const int right = s->width-inset, bottom = s->height-inset;
    if (x < inset) x = inset;
    if (x > right) x = right;
    if (y < hud+inset) y = hud+inset;
    if (y > bottom) y = bottom;
    const int ax = abs(dx), ay = abs(dy);
    const int w = dx < 0 ? x-inset : right-x;
    const int h = dy < 0 ? y-hud-inset : bottom-y;
    if (ax && (!ay || w*ay <= h*ax))
    {
        x += dx < 0 ? -w : w;
        y += dy*w/ax;
    }
    else if (ay)
    {
        x += dx*h/ay;
        y += dy < 0 ? -h : h;
    }
    else return;

    // Rotate a small notched arrow using integer dot/cross products. The
    // dark outline and light leading edge remain legible on rock and fog.
    const int unit = ax > ay ? ax+3*ay/8 : ay+3*ax/8;
    const DisplayColor tint = miner_color(ally);
    for (int j=-6; j<=6; j++)
        for (int i=-6; i<=6; i++)
        {
            const int forward = i*dx+j*dy;
            const int side = abs(i*dy-j*dx);
            const int front = forward+2*side;
            const int back = 2*forward+side;
            if (front > 6*unit || back < -5*unit || side > 4*unit) continue;
            const DisplayColor color = front > 4*unit || back < -2*unit ?
                RGB565(7,10,19) : forward >= 2*unit ? DISPLAY_COLOR_WHITE : tint;
            display_fill_rectangle(s,x+i*scale,y+j*scale,scale,scale,color);
        }
}

static void draw_top_down(const MiniBombersGame *game, DisplaySurface *surface,
    int hud_height, int tile_size, int player_x_fp, int player_y_fp, unsigned frame)
{
    const int player_world_x = player_x_fp * tile_size / 256;
    const int player_world_y = player_y_fp * tile_size / 256;
    const int viewport_height = surface->height - hud_height;
    int camera_pixel_x = player_world_x + tile_size / 2 -
        surface->width / 2;
    int camera_pixel_y = player_world_y + tile_size / 2 -
        viewport_height / 2;
    const int maximum_camera_x =
        MINI_BOMBERS_COLUMNS * tile_size - surface->width;
    const int maximum_camera_y =
        MINI_BOMBERS_ROWS * tile_size - viewport_height;
    if (camera_pixel_x < 0) camera_pixel_x = 0;
    if (camera_pixel_y < 0) camera_pixel_y = 0;
    if (camera_pixel_x > maximum_camera_x)
        camera_pixel_x = maximum_camera_x;
    if (camera_pixel_y > maximum_camera_y)
        camera_pixel_y = maximum_camera_y;

    const int first_column = camera_pixel_x / tile_size;
    const int first_row = camera_pixel_y / tile_size;
    int last_column = (camera_pixel_x + surface->width + tile_size - 1) /
        tile_size;
    int last_row = (camera_pixel_y + viewport_height + tile_size - 1) /
        tile_size;
    if (last_column > MINI_BOMBERS_COLUMNS)
        last_column = MINI_BOMBERS_COLUMNS;
    if (last_row > MINI_BOMBERS_ROWS) last_row = MINI_BOMBERS_ROWS;

    display_clear(surface, RGB565(12, 15, 19));
    for (int map_y = first_row; map_y < last_row; map_y++)
    {
        const int screen_y = hud_height + map_y * tile_size - camera_pixel_y;
        for (int map_x = first_column; map_x < last_column; map_x++)
        {
            const int screen_x = map_x * tile_size - camera_pixel_x;
            if (mini_bombers_game_is_revealed(game, map_x, map_y))
            {
                draw_tile(
                    surface,
                    game,
                    (MiniBombersTile)game->tiles[map_y][map_x],
                    screen_x,
                    screen_y,
                    tile_size, map_x, map_y, game->level, frame);
            }
            else
            {
                display_fill_rectangle(
                    surface,
                    screen_x,
                    screen_y,
                    tile_size, tile_size, RGB565(3, 5, 7));
            }
        }
    }

    for (size_t i = 0; i < MINI_BOMBERS_MAX_BOMBS; i++)
    {
        const MiniBombersBomb *bomb = &game->bombs[i];
        const int screen_x = bomb->x * tile_size - camera_pixel_x;
        const int screen_y = hud_height +
            bomb->y * tile_size - camera_pixel_y;
        if (bomb->active && screen_x > -tile_size &&
            screen_y > hud_height - tile_size &&
            screen_x < surface->width && screen_y < surface->height)
        {
            draw_bomb(
                surface,
                bomb,
                screen_x,
                screen_y,
                tile_size);
        }
    }
    for (int map_y = first_row; map_y < last_row; map_y++)
    {
        for (int map_x = first_column; map_x < last_column; map_x++)
        {
            if (mini_bombers_game_has_flame(game, map_x, map_y))
            {
                draw_flame(
                    surface,
                    map_x * tile_size - camera_pixel_x,
                    hud_height + map_y * tile_size - camera_pixel_y,
                    tile_size, frame + map_x*3 + map_y);
            }
        }
    }
    for (size_t i = 0; i < MINI_BOMBERS_MAX_ENEMIES; i++)
    {
        if (game->enemies[i].alive)
        {
            const MiniBombersEnemy *enemy = &game->enemies[i];
            const int left = mini_bombers_step_left(game);
            const int screen_x = enemy->x * tile_size - camera_pixel_x -
                enemy->dx*tile_size*left/256;
            const int screen_y = hud_height +
                enemy->y * tile_size - camera_pixel_y - enemy->dy*tile_size*left/256;
            if (mini_bombers_game_is_revealed(
                    game, enemy->x, enemy->y) &&
                screen_x > -tile_size && screen_y > hud_height - tile_size &&
                screen_x < surface->width && screen_y < surface->height)
            {
                draw_enemy(
                    surface,
                    screen_x,
                    screen_y,
                    tile_size, enemy, frame + i*3);
            }
        }
    }
    for (int i=game->coop; i>=0; i--)
    {
        const MiniBombersMiner *m = i ? &game->partner : &game->miner;
        const int x = (m->player_x*256+m->offset_x)*tile_size/256-camera_pixel_x;
        const int y = hud_height+(m->player_y*256+m->offset_y)*tile_size/256-camera_pixel_y;
        draw_miner(surface,x,y,tile_size,m->player_facing,m->facing_y,
            m->player_step,m->invulnerable_ms > 0);
        draw_pickaxe(surface,m,x+tile_size/2,y+tile_size/2,tile_size);
        if (game->coop) display_fill_rectangle(surface,x+2,y-2,tile_size-4,2,miner_color(m));
    }
    for (int i=game->coop; i>=0; i--)
    {
        const MiniBombersMiner *m = i ? &game->partner : &game->miner;
        const int x = (m->player_x*256+m->offset_x)*tile_size/256-camera_pixel_x;
        const int y = hud_height+(m->player_y*256+m->offset_y)*tile_size/256-camera_pixel_y;
        if (i) draw_ally_pointer(surface,hud_height,m,
            player_world_x-camera_pixel_x+tile_size/2,
            hud_height+player_world_y-camera_pixel_y+tile_size/2,
            x+tile_size/2,y+tile_size/2);
        bomb_warning(surface,game,m,x+tile_size/2,y,hud_height);
    }
}

// A diamond extends 2*h pixels horizontally and h vertically from its centre.
static void diamond(DisplaySurface *s, int x, int y, int h, DisplayColor color)
{
    for (int i = 0; i < h; i++)
    {
        const int half = 2 * i + 1;
        display_fill_rectangle(s, x - half, y - h + i, half * 2, 1, color);
        display_fill_rectangle(s, x - half, y + h - i - 1, half * 2, 1, color);
    }
}

// Warm lamp light falls away to blue-grey ambient light in explored tunnels.
static DisplayColor lit(int r, int g, int b, int light)
{
    return RGB565(r * (72 + light) / 256, g * (94 + light * 7 / 8) / 256,
        b * (142 + light / 2) / 256);
}

static int terrace(int col, int row, int h, unsigned level)
{
    const int a = (col + 2) % 12, b = (row + 4) % 16;
    const int terrain = ((a < 6 ? a : 12-a) + (b < 8 ? b : 16-b)) * h / 4;
    const int distance = mini_bombers_bank_distance(row,level);
    const int bank = distance <= 1 ? 0 : (distance-1)*h*2/3;
    return terrain < bank ? terrain : bank;
}

// Both miners follow the same continuous surface. Interpolate the four
// surrounding heights, including the diagonal when crossing a riverbank.
static int projected_walk_y(int x, int y, int h, unsigned level)
{
    const int u = x/256, v = y/256, fx = x%256, fy = y%256;
    const int near = terrace(u,v,h,level)*(256-fx) + terrace(u+1,v,h,level)*fx;
    const int far = terrace(u,v+1,h,level)*(256-fx) + terrace(u+1,v+1,h,level)*fx;
    const int elevation = near*(256-fy) + far*fy;
    return ((x+y)*h*256 - elevation + 32768)/65536;
}

static int relief(const MiniBombersGame *g, int col, int row, int h)
{
    if (!mini_bombers_game_is_revealed(g, col, row)) return 0;
    const unsigned seed = (unsigned)col*2654435761u ^ (unsigned)row*2246822519u;
    switch (g->tiles[row][col])
    {
        case MINI_BOMBERS_ROCK: return 2*h + (int)(scenery(col,row,g->level) >> 29)*h*2/5;
        case MINI_BOMBERS_HIDDEN_EXIT:
        case MINI_BOMBERS_DIRT: return h + (int)(seed >> 30)*h/5;
        default: return 0;
    }
}

// Most floor edges and shadows are narrow vertical strips. Clip once and
// write the two pixels together, even when the camera is between tiles.
static inline void iso_column(DisplaySurface *s, int x, int y, int count,
    uint16_t first, uint16_t rest)
{
    if (x+1 < 0 || x >= s->width || y >= s->height || y+count <= 0) return;
    if (y < 0) { count += y; y = 0; first = rest; }
    if (count > s->height-y) count = s->height-y;
    if (x < 0 || x+1 == s->width)
    {
        int pos = y*s->width + (x < 0 ? 0 : x);
        s->pixels[pos] = first;
        for (int i=1; i<count; i++) s->pixels[pos+i*s->width] = rest;
        return;
    }
    uint16_t *p = s->pixels + y*s->width + x;
    p[0] = p[1] = first;
    for (int i=1; i<count; i++)
    {
        p += s->width;
        p[0] = p[1] = rest;
    }
}

// Follow the sloped lip of each face with irregular strata. Use the same
// layer heights at the front corner and separate fracture patterns per side.
static void cliff_faces(DisplaySurface *s, int x, int y, int h, int depth,
    bool rock, unsigned key, int light)
{
    const DisplayColor tones[] = {
        rock ? stone(key,19,light) : lit(37,20,20,light),
        rock ? stone(key,32,light) : lit(62,32,23,light),
        rock ? stone(key,46,light) : lit(86,45,26,light),
        rock ? stone(key,61,light) : lit(107,60,32,light),
        rock ? stone(key,76,light) : lit(127,75,41,light),
        rock ? stone(key,92,light) : lit(151,93,48,light),
        rock ? stone(key,107,light) : lit(172,113,62,light),
    };
    // Each stratum is two pixels wide. Emit its final colors once, without
    // painting over the same pixels for the lip, shadow and fracture.
    uint16_t wire[7];
    for (int i=0; i<7; i++) wire[i] = __builtin_bswap16(tones[i]);
    for (int side = 0; side < 2; side++)
    {
        const unsigned face = key ^ (side ? 0x9e3779b9u : 0u);
        for (int i = 0; i < h; i++)
        {
            const int xx = side ? x+2*i : x-2*i-2;
            const int top = y+h-1-i;
            if (xx+1 < 0 || xx >= s->width || top >= s->height || top+depth <= 0) continue;
            int z = 0;
            for (unsigned layer = 0; z < depth; layer++)
            {
                const unsigned band = key + layer*0x85ebca6bu;
                const unsigned grain = face ^ (layer*0xc2b2ae35u) ^ (i*0x27d4eb2du);
                const int slope = (band >> 29) & 1 ? i/4 : -i/5;
                int end = (int)(layer+1)*(rock ? 7 : 5) + (int)(band >> 30) + slope;
                if (end > depth) end = depth;
                const int tone = (side ? 2 : 4) + (int)((grain >> 28)&1)
                    - (z >= depth/2);
                const bool textured = end-z >= 3;
                const int chip = textured ? z+1+(int)((grain>>17) % (end-z-2)) : -1;
                const bool crack = textured && rock && (i+(int)(band>>27)+side)%5 == 0;
                // Common case: an entire unbroken band is on screen.
                // Paint the highlight, body and seam without branching per pixel.
                if (textured && !crack && xx >= 0 && xx+1 < s->width &&
                    top+z >= 0 && top+end <= s->height)
                {
                    uint16_t *p = s->pixels + (top+z)*s->width + xx;
                    p[0] = p[1] = wire[tone+1];
                    for (int k=z+1; k<end-1; k++)
                    {
                        p += s->width;
                        p[0] = p[1] = wire[tone];
                    }
                    p[s->width] = p[s->width+1] = wire[0];
                    s->pixels[(top+chip)*s->width+xx+(grain&1)] =
                        wire[(grain & 8) ? tone-1 : tone+1];
                    z = end;
                    continue;
                }
                const int last = end < s->height-top ? end : s->height-top;
                for (int k = z < -top ? -top : z; k < last; k++)
                {
                    int t = tone;
                    if (textured && k == z) t++;
                    if (textured && k == end-1) t = 0;
                    uint16_t left = wire[t], right = left;
                    if (crack)
                    {
                        if (k < chip) left = wire[0];
                        else right = wire[0];
                    }
                    else if (k == chip)
                    {
                        const uint16_t fleck = wire[(grain & 8) ? tone-1 : tone+1];
                        if (grain & 1) right = fleck;
                        else left = fleck;
                    }
                    uint16_t *row = s->pixels + (top+k)*s->width;
                    if (xx >= 0) row[xx] = left;
                    if (xx+1 < s->width) row[xx+1] = right;
                }
                z = end;
            }
        }
    }
}

// Most tile tops are wholly visible. Paint rim and interior in one pass
// and reserve general rectangle clipping for tiles crossing a screen edge.
static inline void tile_top(DisplaySurface *s, int x, int y, int h,
    DisplayColor rim, DisplayColor base, bool inside)
{
    if (!inside)
    {
        diamond(s,x,y,h,rim);
        diamond(s,x,y,h-1,base);
        return;
    }
    const uint16_t edge = __builtin_bswap16(rim);
    const uint16_t fill = __builtin_bswap16(base);
    for (int i=0; i<h; i++)
    {
        const int half = 2*i+1;
        uint16_t *a = s->pixels + (y-h+i)*s->width + (x-half);
        uint16_t *b = s->pixels + (y+h-1-i)*s->width + (x-half);
        a[0] = a[1] = b[0] = b[1] = edge;
        for (int k=2; k<2*half-2; k++)
            a[k] = b[k] = fill;
        a[2*half-2] = a[2*half-1] = b[2*half-2] = b[2*half-1] = edge;
    }
}

static void iso_tile(DisplaySurface *s, const MiniBombersGame *g,
    int x, int y, int h, int col, int row, int light, unsigned frame)
{
    const MiniBombersTile tile = g->tiles[row][col];
    const unsigned key = scenery(col,row,g->level);
    const bool torch = tile == MINI_BOMBERS_ROCK && has_torch(col,row,key);
    if (torch || tile == MINI_BOMBERS_CAMPFIRE) light = 160 + 2*flicker(frame+key);
    unsigned seed = (unsigned)col*2654435761u ^ (unsigned)row*2246822519u;
    const int soil = ((col + row/3)/6 + (row + col/4)/5) % 3;
    const bool rock = tile == MINI_BOMBERS_ROCK;
    const bool dirt = tile == MINI_BOMBERS_DIRT || tile == MINI_BOMBERS_HIDDEN_EXIT;
    const int rise = relief(g, col, row, h);
    // Extend exposed faces below the top to bridge the steepest terrace step.
    const int depth = rise + (2*h+2)/3;
    const DisplayColor right = rock ? stone(key,32,light) : lit(23,21,28,light);
    if (rock || dirt)
        cliff_faces(s,x,y-rise,h,depth,rock,key,light);
    else
    {
        const uint16_t left_wire = __builtin_bswap16(lit(47,39,35,light));
        const uint16_t right_wire = __builtin_bswap16(right);
        for (int i = 0; i < h; i++)
        {
            const int top = y+i-rise;
            iso_column(s,x-2*h+2*i,top,depth,left_wire,left_wire);
            iso_column(s,x+2*h-2*i-2,top,depth,right_wire,right_wire);
        }
    }
    y -= rise;
    if (tile == MINI_BOMBERS_LAKE || tile == MINI_BOMBERS_FALL_POOL)
    {
        int drop = 0;
        if (tile == MINI_BOMBERS_FALL_POOL && mini_bombers_game_is_revealed(g,col,row-1))
            drop = relief(g,col,row-1,h) + terrace(col,row-1,h,g->level);
        pool(s,x,y,h,true,tile,frame+key,drop);
        return;
    }
    const int v = (int)(seed >> 28);
    const DisplayColor rim = rock ? stone(key,120,light) :
        dirt ? lit(168,108,57,light) : lit(46,42,43,light);
    const DisplayColor base = rock ? stone(key,86,light) :
        dirt ? lit(144+v-18*soil,73+v+6*soil,43+v,light) : lit(76+v,67+v,60+v,light);
    const DisplayColor shade = rock ? stone(key,47,light) :
        dirt ? lit(89,49,30,light) : lit(51,46,46,light);
    const bool road = tile == MINI_BOMBERS_TARMAC;
    const bool inside = x >= 2*h && x+2*h <= s->width && y >= h && y+h <= s->height;
    tile_top(s,x,y,h,rim,base,inside);
    // Stable world-space chips, cracks and small ore veins.
    for (int i = 0; i < 2*h; i++)
    {
        seed = seed * 1664525u + 1013904223u;
        const int dy = (int)((seed >> 16) % (2*h-5)) - h + 2;
        const int span = 2*(h - (dy < 0 ? -dy : dy) - 1);
        const int dx = (int)((seed >> 8) % (2*span-2)) - span;
        if (inside)
        {
            uint16_t *p = s->pixels + (y+dy)*s->width + (x+dx);
            for (unsigned j=0; j<1+(seed&3); j++) p[j] = __builtin_bswap16(shade);
            if (i%3 == 0) p[-s->width] = p[1-s->width] = __builtin_bswap16(rim);
        }
        else
        {
            display_fill_rectangle(s, x+dx, y+dy, 1+(seed & 3), 1, shade);
            if (i % 3 == 0)
                display_fill_rectangle(s, x+dx, y+dy-1, 2, 1, rim);
        }
    }
    if (road)
        draw_track(s,g,x,y,h,col,row,light,true,key);
    // Project the silhouettes of the two uphill neighbours onto this surface.
    for (int side = 0; side < 2; side++)
    {
        const int u = col - (side == 0), vrow = row - (side == 1);
        const int drop = relief(g, u, vrow, h) + terrace(u,vrow,h,g->level)
            - rise - terrace(col,row,h,g->level);
        if (drop <= 0) continue;
        const int length = drop > 2*h ? h : (drop+1)/2;
        for (int i = 0; i < h; i++)
        {
            const int edge = side ? x+2*i : x-2*i-2;
            const int width = length < h-i ? length : h-i;
            iso_column(s,edge,y-h+i,width,__builtin_bswap16(RGB565(13,11,18)),
                __builtin_bswap16(lit(28,24,32,light)));
        }
    }
    if (rock)
    {
        // Width profiles from summit to foot: spire, slab, dome, stepped
        // ledge and fractured twin peaks. The ridge leans independently.
        static const uint8_t widths[][6] = {
            {1,2,4,5,7,9}, {6,8,8,9,10,10}, {3,6,8,9,10,10},
            {3,4,4,8,8,10}, {1,3,5,6,7,8},
        };
        const int shape = (key >> 8) % 5;
        const int lean = (int)((key >> 12) % 7)-3;
        for (int part = 0; part < (shape == 4 ? 2 : 1); part++)
        {
            const int peak = h/2 + (int)(key % h) - part*h/3;
            const int mid = x + (shape == 4 ? (part ? h/2 : -h/2) : 0);
            for (int i = 0; i < peak; i++)
            {
                const int w = 1 + widths[shape][i*6/peak]*h/10;
                const int ridge = mid + lean*(peak-i)/peak;
                const int yy = y-peak+i+part*2;
                display_fill_rectangle(s,ridge-w,yy,w,1,stone(key,104,light));
                display_fill_rectangle(s,ridge,yy,w,1,shade);
                display_fill_rectangle(s,ridge-w,yy,1,1,rim);
                if (i > peak/2) display_fill_rectangle(s,ridge+w/2,yy,w/2,1,right);
            }
        }
        if ((key >> 16)%3 == 0)
            vegetation(s,x-h,y+h/4,h,key,light,true);
        if (torch) wall_torch(s,x-h,y+h/2+rise/3,h >= 10 ? 2 : 1,frame+key);
    }
    if (tile == MINI_BOMBERS_PUDDLE)
        pool(s,x,y,h,true,tile,frame+key,0);
    if (tile == MINI_BOMBERS_CAMPFIRE)
        campfire(s,x,y,h,frame+key);
    if (dirt || tile == MINI_BOMBERS_FLOOR || tile == MINI_BOMBERS_STREAM ||
        tile == MINI_BOMBERS_BRIDGE)
        ground_detail(s,x,y,h,col,row,g->level,key,light,true,tile,frame);
    if (tile == MINI_BOMBERS_TREASURE)
    {
        diamond(s, x+2, y, h/2+1, RGB565(9,16,30));
        draw_crystals(s, x, y+h/3, h >= 10 ? 24 : 12, key);
    }
    else if (tile == MINI_BOMBERS_OPEN_EXIT)
    {
        diamond(s, x, y, h, RGB565(102,248,134));
        diamond(s, x, y, h-2, DISPLAY_COLOR_BLACK);
        for (int i = -2; i <= 2; i += 2)
            display_fill_rectangle(s, x-3, y+i, 6, 1, RGB565(102,248,134));
    }
}

static void draw_ranger(const MiniBombersMiner *g, DisplaySurface *s,
    int cx, int cy, int h);

// The LCD buffer stores RGB565 high byte first. Blend the two packed
// colour groups separately so green cannot carry into red or blue.
static void blend_cover(uint8_t *dst, const uint8_t *back, unsigned weight)
{
    const unsigned a = (dst[0]<<8) | dst[1], b = (back[0]<<8) | back[1];
    if (a == b) return;
    const unsigned rb = ((a&0xf81f)*(8-weight)+(b&0xf81f)*weight)/8;
    const unsigned green = ((a&0x07e0)*(8-weight)+(b&0x07e0)*weight)/8;
    const unsigned color = (rb&0xf81f) | (green&0x07e0);
    dst[0] = color>>8;
    dst[1] = color;
}

static void draw_isometric(const MiniBombersGame *g, DisplaySurface *s,
    int hud, int h, int px, int py, unsigned frame)
{
    const int cx = s->width / 2;
    const int cy = (s->height + hud) / 2;
    // Save just the area behind the foreground, including the miner.
    // Composite once, even when several cliffs overlap.
    uint16_t behind[40*40];
    const int radius = h >= 10 ? 20 : 10;
    const int width = radius*2;
    const int origin = (cy-radius*9/5)*s->width + cx-radius;
    const int player_row = g->miner.player_x + g->miner.player_y;
    bool saved = false;
    const int ox = cx - (px - py) * (2*h) / 256;
    const int oy = cy - projected_walk_y(px,py,h,g->level);
    const MiniBombersMiner *p = &g->partner;
    int ally_x = 0, ally_y = 0;
    if (g->coop)
    {
        const int x = p->player_x*256+p->offset_x, y = p->player_y*256+p->offset_y;
        ally_x = ox+(x-y)*2*h/256;
        ally_y = oy+projected_walk_y(x,y,h,g->level);
    }
    display_clear(s, RGB565(6,9,17));
    // Paint back to front. On each diagonal x+y is constant and x-y
    // advances by two. Skip entire rows and columns outside the viewport.
    for (int sum = 0; sum <= MINI_BOMBERS_COLUMNS + MINI_BOMBERS_ROWS - 2; sum++)
    {
        const int baseline = oy + sum*h;
        if (baseline + 2*h < hud) continue;
        if (baseline - 11*h >= s->height) break;
        int first = (2*h*sum - ox - 2*h) / (4*h);
        if (first < 0) first = 0;
        if (first <= sum - MINI_BOMBERS_ROWS) first = sum - MINI_BOMBERS_ROWS + 1;
        for (int col = first; col <= sum && col < MINI_BOMBERS_COLUMNS; col++)
        {
            const int row = sum - col;
            const int x = ox + (col - row)*2*h;
            if (x - 2*h >= s->width) break;
            if (!mini_bombers_game_is_revealed(g, col, row)) continue;
            const int y = baseline - terrace(col,row,h,g->level);
            const int dx = x-cx, dy = sum*h - (px+py)*h/256;
            const int falloff = (dx*dx + 4*dy*dy) * 2 / (h*h);
            int light = falloff < 184 ? 184 - falloff : 0;
            if (light < 120)
            {
                for (int j = row-1; j <= row+1 && light < 120; j++)
                    for (int i = col-1; i <= col+1; i++)
                        if (mini_bombers_game_is_revealed(g,i,j) &&
                            (g->tiles[j][i] == MINI_BOMBERS_CAMPFIRE ||
                             (g->tiles[j][i] == MINI_BOMBERS_ROCK &&
                              has_torch(i,j,scenery(i,j,g->level)))))
                        {
                            const int glow = 96 + 2*flicker(frame+scenery(i,j,g->level));
                            if (glow > light) light = glow;
                        }
            }
            iso_tile(s, g, x, y, h, col, row, light, frame);
            for (int i = 0; i < MINI_BOMBERS_MAX_BOMBS; i++)
            {
                const MiniBombersBomb *b = &g->bombs[i];
                if (b->active && b->x == col && b->y == row)
                    draw_bomb(s, b, x-h, y-2*h+2, 2*h);
            }
            if (mini_bombers_game_has_flame(g, col, row))
            {
                diamond(s, x, y, h, RGB565(234,63,21));
                draw_flame(s, x-h, y-2*h+3, 2*h, frame + col*3 + row);
            }
            for (int i = 0; i < MINI_BOMBERS_MAX_ENEMIES; i++)
            {
                const MiniBombersEnemy *e = &g->enemies[i];
                if (e->alive && e->x == col && e->y == row)
                {
                    const int left = mini_bombers_step_left(g);
                    const int dz = terrace(col,row,h,g->level) -
                        terrace(col-e->dx,row-e->dy,h,g->level);
                    const int xx = x-(e->dx-e->dy)*2*h*left/256;
                    const int yy = y-((e->dx+e->dy)*h-dz)*left/256;
                    const int lift = e->kind == MINI_BAT ? h : 0;
                    draw_enemy(s,xx-h,yy-2*h+2-lift,2*h,e,frame+i*3);
                }
            }
        }
        if (g->coop && sum == p->player_x+p->player_y)
            draw_ranger(p,s,ally_x,ally_y,h);
        if (sum == player_row)
        {
            draw_ranger(&g->miner,s,cx,cy,h);
            for (int j = 0; j < width; j++)
                memcpy(behind+j*width,s->pixels+origin+j*s->width,width*sizeof(uint16_t));
            saved = true;
        }
    }
    if (!saved) return;
    for (int j = 0; j < width; j++)
        for (int i = 0; i < width; i++)
        {
            const int dx = i-radius, dy = j-radius;
            const int edge = (dx*dx+dy*dy)*16/(radius*radius);
            if (edge >= 19) continue;
            const int weight = edge <= 9 ? 6 : (20-edge)/2;
            blend_cover((uint8_t *)(s->pixels+origin+j*s->width+i),
                (const uint8_t *)(behind+j*width+i),weight);
        }
    const int height = h >= 10 ? 32 : 16;
    if (g->coop)
    {
        draw_ally_pointer(s,hud,p,cx,cy-height/2,ally_x,ally_y-height/2);
        bomb_warning(s,g,p,ally_x,ally_y-height,hud);
    }
    bomb_warning(s,g,&g->miner,cx,cy-height,hud);
}

static void draw_ranger(const MiniBombersMiner *g, DisplaySurface *s,
    int cx, int cy, int h)
{
    diamond(s, cx, cy, h/2, RGB565(20,18,26));
    const bool east = g->facing_x >= 0;
    const bool away = g->facing_y < 0;
    static const char ranger[][17] = {
        "      oooo      ",
        "     oGGggo     ",
        "    oGggggbo    ",
        "    oggbbGWo    ",
        "   obbbbGGGgo   ",
        "    obssosbo    ",
        "   orrbssbo     ",
        "  oRrrrbbbo     ",
        "  orraGGaao     ",
        " orbaaaabbsb    ",
        " orbsbgggbbo    ",
        "orrobbaabbo     ",
        "orrobbaabbo     ",
        "oro obboabo     ",
        "oo  obboobo     ",
        "    oooo ooo    ",
    };
    const int scale = h >= 10 ? 2 : 1;
    for (int j = 0; j < 16; j++)
    {
        for (int i = 0; i < 16; i++)
        {
            char p = ranger[j][i];
            if (p == ' ') continue;
            if (away && j >= 5 && j <= 6 && i >= 6 && i <= 10) p = 'b';
            if (away && j >= 8 && j <= 12 && i >= 5 && i <= 9) p = 'r';
            DisplayColor color;
            switch (p)
            {
                case 'G': color = RGB565(255,213,101); break;
                case 'g': color = RGB565(181,113,41); break;
                case 'W': color = RGB565(255,255,214); break;
                case 's': color = RGB565(239,169,102); break;
                case 'b': color = RGB565(92,54,36); break;
                case 'R': color = g->id ? RGB565(61,218,254) : RGB565(242,86,46); break;
                case 'r': color = g->invulnerable_ms ? RGB565(230,235,216) :
                    g->id ? RGB565(25,145,215) : RGB565(151,28,30); break;
                case 'a': color = RGB565(121,143,156); break;
                case 'A': color = RGB565(230,235,216); break;
                default: color = RGB565(21,15,22); break;
            }
            const int lift = j >= 13 && ((i < 8) == (g->player_step & 1)) ? 1 : 0;
            const int strike = g->dig_ms && g->dig_ms <= 81 && j < 10;
            const int lean = (j < 7 ? g->facing_x * (g->facing_y ? 1 : 2) : 0)
                + (strike ? (east ? 1 : -1) : 0);
            display_fill_rectangle(s, cx + (lean + (east ? i-8 : 7-i))*scale,
                cy + (j-15-lift+strike)*scale, scale, scale, color);
        }
    }
    draw_pickaxe(s,g,cx,cy-7*scale,16*scale);
}

static void arena_text(DisplaySurface *s, int y, const char *text, DisplayColor color)
{
    const DisplayFont font = s->width >= 400 ? DISPLAY_FONT_COMPACT : DISPLAY_FONT_TINY;
    const int w = display_text_width(text,font);
    display_draw_text_with_font(s,w < s->width ? (s->width-w)/2 : 0,y,
        text,font,color,RGB565(12,15,23));
}

static void draw_arena(const MiniBombersAppState *state, DisplaySurface *s)
{
    const Arena *a = &state->arena;
    const DisplayColor gold = RGB565(252,193,78), cyan = RGB565(78,225,230);
    const int k = s->width >= 400 ? 2 : 1;
    display_clear(s,RGB565(12,15,23));
    char line[52];
    if (!a->playing)
    {
        arena_text(s,12*k,a->host ? "HOST  /  RED MINER" : "JOIN  /  BLUE MINER",gold);
        if (a->host && !a->link.room) strcpy(line,PEER_PIN_DIGITS == 1 ? "PIN   -" : "PIN   ----");
        else snprintf(line,sizeof(line),"PIN   %0*u",PEER_PIN_DIGITS,(unsigned)(a->host ? a->link.pin : a->pin));
        if (a->editing)
        {
            if (state->touch_pin)
            {
                strcpy(line,PEER_PIN_DIGITS == 1 ? "PIN   _" : "PIN   ____");
                memcpy(line+6,state->keypad.value,state->keypad.length);
            }
            arena_text(s,25*k,line,DISPLAY_COLOR_WHITE);
            if (!state->touch_pin)
            {
                char caret[] = "          ";
                caret[6+PEER_PIN_DIGITS] = '\0';
                caret[6+a->digit] = '^';
                arena_text(s,35*k,caret,cyan);
            }
            ui_draw_virtual_keyboard(s,&state->keypad,keypad_top(s->height));
        }
        else
        {
            arena_text(s,40*k,line,DISPLAY_COLOR_WHITE);
            const char *msg = "STARTING WI-FI";
            if (a->busy) msg = "WI-FI BUSY - BACK AND RETRY";
            else switch (a->link.status)
            {
                case PEER_SEARCHING: msg = "SEARCHING FOR HOST"; break;
                case PEER_JOINING: msg = "CONNECTING"; break;
                case PEER_WAITING: msg = "WAITING FOR OTHER PICO"; break;
                case PEER_LINKED: msg = a->ready ? "READY - WAITING FOR PEER" : "CONNECTED - BTN1 READY"; break;
                case PEER_FAILED: msg = "CHECK HOST AND PIN - BTN2 RETRY"; break;
                default: break;
            }
            arena_text(s,72*k,msg,cyan);
            if (a->link.room)
            {
                snprintf(line,sizeof(line),"MB-%04u    RX %lu",a->link.room,
                    (unsigned long)a->link.received);
                arena_text(s,92*k,line,DISPLAY_COLOR_WHITE);
            }
        }
        arena_text(s,s->height-16*k,"BTN2 BACK",gold);
        return;
    }
}

static void render_view(const MiniBombersAppState *state,
    DisplaySurface *surface, bool iso)
{
    if (state->multiplayer && !state->arena.playing)
    {
        draw_arena(state,surface);
        return;
    }
    if (!state->multiplayer && state->help_visible)
    {
        const NetworkServiceApi *net = state->context->network;
        draw_help(surface, iso, state->help_to_shop && net && net->peer_start &&
            state->context->analog_stick);
        return;
    }
    if (state->shop_visible || (state->multiplayer && state->arena.shopping))
    {
        draw_shop(surface, state);
        if (state->multiplayer && state->arena.stalled)
            draw_center_message(surface,state->arena.link.status == PEER_WAITING ?
            "NO PACKETS" : "SYNCING","BTN2 LEAVE");
        return;
    }
    const MiniBombersGame *game = &state->game;
    const bool large = surface->height >= 300;
    const int hud_height = large ? 40 : 27;
    const int px = game->miner.player_x*256 + game->miner.offset_x;
    const int py = game->miner.player_y*256 + game->miner.offset_y;
    const unsigned frame = state->scenery_ms / 90;
    if (iso)
        draw_isometric(game, surface, hud_height, large ? 11 : 6, px, py, frame);
    else
        draw_top_down(game, surface, hud_height, large ? 12 : 8, px, py, frame);

    display_fill_rectangle(
        surface, 0, 0, surface->width, hud_height, RGB565(22, 27, 34));
    if (iso)
    {
        display_fill_rectangle(surface, 0, hud_height-3, surface->width, 3, RGB565(97,56,30));
        display_fill_rectangle(surface, 0, hud_height-3, surface->width, 1, RGB565(221,173,85));
        for (int x = 12; x < surface->width; x += 24)
            diamond(surface, x, hud_height-2, 2, RGB565(250,203,106));
    }
    char status[80];
    if (game->coop)
    {
        const int dx = game->partner.player_x-game->miner.player_x;
        const int dy = game->partner.player_y-game->miner.player_y;
        snprintf(status,sizeof(status),"%s  L%u  TEAM:%u  $%lu  GEMS:%u",
            game->miner.id ? "BLUE" : "RED",game->level,game->lives,
            (unsigned long)game->cash,game->treasures_remaining);
        display_draw_text_with_font(surface,4,3,status,large ? DISPLAY_FONT_SMALL : DISPLAY_FONT_TINY,
            game->miner.id ? RGB565(68,224,255) : RGB565(255,129,100),RGB565(22,27,34));
        snprintf(status,sizeof(status),"ALLY %+d,%+d   BTN1 BOMB   BTN2 LEAVE",
            iso ? dx-dy : dx,iso ? dx+dy : dy);
        display_draw_text_with_font(surface,4,large ? 21 : 15,status,DISPLAY_FONT_TINY,
            DISPLAY_COLOR_WHITE,RGB565(22,27,34));
    }
    else if (large)
    {
        snprintf(
            status, sizeof(status),
            "LEVEL:%u   LIVES:%u   CASH:$%lu   TREASURE:%u   MONSTERS:%u",
            game->level, game->lives, (unsigned long)game->cash,
            game->treasures_remaining, game->enemies_remaining);
        display_draw_text_with_font(
            surface, 8, 4, status, DISPLAY_FONT_SMALL,
            DISPLAY_COLOR_WHITE, RGB565(22, 27, 34));
        snprintf(
            status, sizeof(status),
            "BLAST:%u   FUSE:%u.%02us   BOMBS:%u    BTN1:BOMB  BTN2:PAUSE",
            game->blast_radius,
            game->bomb_fuse_ms / 1000,
            (game->bomb_fuse_ms % 1000) / 10,
            game->bomb_capacity);
        display_draw_text_with_font(
            surface, 8, 22, status, DISPLAY_FONT_TINY,
            RGB565(183, 194, 200), RGB565(22, 27, 34));
    }
    else
    {
        snprintf(
            status, sizeof(status),
            "LV:%u LIVES:%u CASH:$%lu TREASURE:%u MONSTERS:%u",
            game->level, game->lives, (unsigned long)game->cash,
            game->treasures_remaining, game->enemies_remaining);
        display_draw_text_with_font(
            surface, 3, 3, status, DISPLAY_FONT_TINY,
            DISPLAY_COLOR_WHITE, RGB565(22, 27, 34));
        snprintf(
            status, sizeof(status),
            "BLAST:%u FUSE:%ums BOMBS:%u",
            game->blast_radius, game->bomb_fuse_ms, game->bomb_capacity);
        display_draw_text_with_font(
            surface, 3, 15, status, DISPLAY_FONT_TINY,
            RGB565(183, 194, 200), RGB565(22, 27, 34));
    }

    if (game->coop && state->arena.stalled)
        draw_center_message(surface,state->arena.link.status == PEER_WAITING ?
            "NO PACKETS" : "SYNCING","BTN2 LEAVE");
    else if (game->coop && game->status != MINI_BOMBERS_PLAYING)
    {
        draw_center_message(surface,game->status == MINI_BOMBERS_WON ? "MINE CLEARED!" : "TEAM OUT OF LIVES",
            state->arena.host ? "BTN1 CONTINUE" : "WAITING FOR HOST");
    }
    else if (state->paused)
    {
        draw_center_message(surface, "PAUSED", "BTN1 HELP  BTN2 RESUME");
    }
    else if (game->status == MINI_BOMBERS_WON)
    {
        draw_center_message(surface, "MINE CLEARED!", "BTN1: NEXT LEVEL");
    }
    else if (game->status == MINI_BOMBERS_LOST)
    {
        draw_center_message(surface, "OUT OF LIVES", "BTN1 TO TRY AGAIN");
    }
}

static bool capture_game(const void *memory, void *snapshot, size_t capacity)
{
    const MiniBombersAppState *state = memory;
    // Help and pairing consult the live app context and keyboard theme.
    if (capacity < sizeof(*state) || state->help_visible ||
        (state->multiplayer && !state->arena.playing)) return false;
    MiniBombersAppState *copy = snapshot;
    *copy = *state;
    copy->context = NULL;
    copy->game.random_source = NULL;
    copy->game.random_context = NULL;
    if (copy->multiplayer) arena_preview(&copy->arena,&copy->game);
    return true;
}

// Fixed co-op scene, with no live match, platform RNG or network dependency.
static uint32_t benchmark_random(void *ctx)
{
    uint32_t *seed = ctx;
    *seed = *seed*1664525u+1013904223u;
    return *seed;
}

bool mini_bombers_prepare_benchmark(void *snapshot, size_t capacity)
{
    MiniBombersAppState *state = snapshot;
    if (capacity < sizeof(*state)) return false;
    memset(state,0,sizeof(*state));
    MiniBombersGame *g = &state->game;
    uint32_t seed = 1245;
    mini_bombers_game_init(g,benchmark_random,&seed);
    g->random_context = NULL;
    g->random_source = NULL;
    memset(g->revealed,0xff,sizeof(g->revealed));
    g->coop = true;
    g->miner.player_x = 48;
    g->miner.player_y = 32;
    g->partner = g->miner;
    g->partner.id = 1;
    g->partner.player_x = 51;
    state->multiplayer = state->arena.playing = true;
    return true;
}

static void mini_bombers_render(const void *state, DisplaySurface *surface)
{
    render_view(state, surface, false);
}

static void iso_render(const void *state, DisplaySurface *surface)
{
    render_view(state, surface, true);
}

const Application mini_bombers_iso_application = {
    .name = "Mini Bombers ISO",
    .required_capabilities = APP_CAP_DISPLAY | APP_CAP_INPUT,
    .state_size = sizeof(MiniBombersAppState),
    .state_policy = APP_STATE_TRANSIENT,
    .start = mini_bombers_start,
    .stop = stop_game,
    .capture_render = capture_game,
    .handle_event = mini_bombers_handle_event,
    .update = iso_update,
    .render = iso_render,
};

const Application mini_bombers_application = {
    .name = "Mini Bombers",
    .required_capabilities = APP_CAP_DISPLAY | APP_CAP_INPUT,
    .state_size = sizeof(MiniBombersAppState),
    .state_policy = APP_STATE_TRANSIENT,
    .start = mini_bombers_start,
    .pause = NULL,
    .resume = NULL,
    .stop = stop_game,
    .capture_render = capture_game,
    .handle_event = mini_bombers_handle_event,
    .update = mini_bombers_update,
    .render = mini_bombers_render,
};
