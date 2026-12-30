#include "mini_bombers_app.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mini_bombers_game.h"
#include "arena.h"
#include "mine_menu.h"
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
    MineMenu menu;
    uint8_t aim; // Clockwise screen direction, starting at up.
    bool click_switch; // BTN1 is INPUT_CLICK on the analog EP-0172.
    AppContext *context;
    uint32_t scenery_ms;
    uint8_t held_directions;
    uint8_t shop_selection;
    uint8_t help_page;
    bool help_visible;
    bool shop_visible;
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
            a->shopping ? (a->done ? "ready" : "shop") :
            s->menu.page==MENU_TNT ? "aim" : s->menu.page ? "map" : "mine",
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
}

static bool mini_bombers_start(void *state_memory, AppContext *context)
{
    MiniBombersAppState *state = state_memory;
    state->context = context;
    state->aim = 0;
    state->click_switch = !context->analog_stick && context->display_height==135;
    state->multiplayer = false;
    state->scenery_ms = 0;
    reset_game(state, false);
    state->help_visible = true;
    state->help_page = 0;
    state->menu = (MineMenu){0};
    state->shop_visible = false;
    state->shop_selection = 0;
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

static unsigned grid_aim(const MiniBombersAppState *s, bool iso)
{
    // Screen up is northwest in the diamond projection.
    return iso ? (s->aim+6)%8+1 : s->aim;
}

static uint8_t stick_aim(int x, int y, uint8_t previous)
{
    const int ax=abs(x), ay=abs(y);
    if (ax<550 && ay<550) return previous;
    if (ay*5<ax*2) return x>0 ? 3 : 7;
    if (ax*5<ay*2) return y>0 ? 5 : 1;
    return y<0 ? (x>0 ? 2 : 8) : (x>0 ? 4 : 6);
}

static AppResult aim_event(MiniBombersAppState *s, const InputEvent *e, bool iso)
{
    if (e->action!=INPUT_PRESSED) return APP_RESULT_CONTINUE;
    if (e->button==INPUT_B || (s->click_switch && e->button==INPUT_CLICK))
        s->menu.page=MENU_CLOSED;
    else if (e->button==INPUT_A || e->button==INPUT_CLICK)
    {
        if (s->context->analog_stick)
            s->aim=stick_aim(s->context->stick_x,s->context->stick_y,s->aim);
        const unsigned dir=grid_aim(s,iso);
        BlastCell cells[MINI_BOMBERS_TNT_CELLS];
        const MiniBombersMiner *m=&s->game.miner;
        if (!m->tnt || !mini_bombers_can_plant(&s->game) || !mini_bombers_tnt_path(&s->game,m->player_x,m->player_y,dir,cells))
            return APP_RESULT_CONTINUE;
        if (s->multiplayer ? arena_tnt(&s->arena,dir) : mini_bombers_place_tnt(&s->game,dir))
            s->menu.page=MENU_CLOSED;
    }
    else if (!s->context->analog_stick)
    {
        const MiniBombersDirection d=button_direction(e->button);
        if (!d) return APP_RESULT_CONTINUE;
        // A four-way pad can still select all eight bearings.
        s->aim=(s->aim+(d==MINI_BOMBERS_DIRECTION_LEFT || d==MINI_BOMBERS_DIRECTION_UP ? 6 : 0))%8+1;
    }
    return APP_RESULT_REDRAW;
}

// Digital and analog boards feed the same solo and network steering path.
static void steering(const MiniBombersAppState *s, int *x, int *y)
{
    if (s->context->analog_stick)
    {
        *x=s->context->stick_x;
        *y=s->context->stick_y;
        return;
    }
    const unsigned held=s->held_directions;
    *x=1900 * (!!(held & DIRECTION_RIGHT) - !!(held & DIRECTION_LEFT));
    *y=1900 * (!!(held & DIRECTION_DOWN) - !!(held & DIRECTION_UP));
}

enum { GUIDE_PAGES = 4 };

static AppResult handle_event(void *state_memory, const InputEvent *event, bool iso)
{
    MiniBombersAppState *state = state_memory;
    const NetworkServiceApi *net = state->context->network;
    if (state->menu.page==MENU_TNT) return aim_event(state,event,iso);
    if (state->click_switch && (state->help_visible || state->menu.page==MENU_HELP) &&
        (event->button==INPUT_UP || event->button==INPUT_DOWN))
    {
        if (event->action!=INPUT_PRESSED) return APP_RESULT_CONTINUE;
        // The start page is only useful before entering a mine.
        const int pages=GUIDE_PAGES+state->help_visible;
        state->help_page=(state->help_page+(event->button==INPUT_UP ? pages-1 : 1))%pages;
        return APP_RESULT_REDRAW;
    }
    if (state->menu.page != MENU_CLOSED)
    {
        const AppResult result=mine_menu_input(&state->menu,event,state->context->display_width,
            state->context->display_height);
        if (state->menu.page==MENU_HELP) state->help_page=0;
        if (state->menu.page==MENU_TNT)
        {
            if (state->game.status!=MINI_BOMBERS_PLAYING || !state->game.miner.tnt)
                state->menu=(MineMenu){.page=MENU_MAP,.selected=2};
            else state->aim=3;
        }
        return result;
    }
    const bool in_mine = state->multiplayer ? state->arena.playing && !state->arena.shopping :
        !state->help_visible && !state->shop_visible;
    if (in_mine && event->action==INPUT_PRESSED && state->game.status==MINI_BOMBERS_PLAYING &&
        ((state->click_switch && event->button==INPUT_CLICK) ||
         (event->button==INPUT_TOUCH && event->y<40 && state->context->display_width>=400 &&
          event->x>=state->context->display_width-166 && event->x<state->context->display_width-90)))
    {
        if (!state->game.miner.tnt) return APP_RESULT_CONTINUE;
        state->held_directions=0;
        state->menu=(MineMenu){.page=MENU_TNT};
        state->aim=3;
        return APP_RESULT_REDRAW;
    }
    if (in_mine && event->button == INPUT_B && event->action == INPUT_PRESSED)
    {
        state->held_directions = 0;
        state->menu = (MineMenu){.page=MENU_MAP};
        return APP_RESULT_REDRAW;
    }
    const MiniBombersDirection direction = button_direction(event->button);
    if (in_mine && direction != MINI_BOMBERS_DIRECTION_NONE)
    {
        const uint8_t mask=direction_mask(direction);
        if (event->action==INPUT_RELEASED) state->held_directions &= (uint8_t)~mask;
        if (event->action==INPUT_PRESSED) state->held_directions |= mask;
        // Network turns drive redraws. Holding a direction never queues frames.
        return !state->multiplayer && event->action==INPUT_PRESSED ?
            APP_RESULT_REDRAW : APP_RESULT_CONTINUE;
    }
    if (state->multiplayer)
    {
        Arena *a = &state->arena;
        if (event->action != INPUT_PRESSED && event->action != INPUT_REPEAT)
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
        else if (a->playing && (confirm || (event->button==INPUT_TOUCH && event->action==INPUT_PRESSED &&
            event->y<40 && event->x>=state->context->display_width-90 &&
            state->game.status==MINI_BOMBERS_PLAYING))) arena_action(a,&state->game);
        return APP_RESULT_REDRAW;
    }
    if (state->help_visible && net && net->peer_start && event->action == INPUT_PRESSED &&
        (event->button == INPUT_LEFT || event->button == INPUT_RIGHT))
    {
        const bool host = event->button == INPUT_LEFT;
        state->multiplayer = true;
        state->help_visible = false;
        arena_init(&state->arena,host,0);
        ui_pin_input_init(&state->keypad,PEER_PIN_DIGITS);
        state->touch_pin = state->context->analog_stick;
        if (host) start_link(state);
        else if (net->peer_discover) state->arena.discovering = net->peer_discover();
        return APP_RESULT_REDRAW;
    }
    if (event->button == INPUT_TOUCH && event->action == INPUT_PRESSED)
    {
        if (state->help_visible)
        {
            state->help_visible = false;
            state->shop_visible = true;
            return APP_RESULT_REDRAW;
        }
        if (state->shop_visible)
        {
            if (event->y >= state->context->display_height - 50)
            {
                state->shop_visible = false;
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
        const uint16_t hud_height = state->context->display_height >= 300 ? 40 : 27;
        if (event->y < hud_height && event->x >= state->context->display_width - 90)
        {
            return mini_bombers_game_place_bomb(&state->game)
                ? APP_RESULT_REDRAW : APP_RESULT_CONTINUE;
        }
        return APP_RESULT_CONTINUE;
    }

    if (state->help_visible)
    {
        if (event->action != INPUT_PRESSED)
        {
            return APP_RESULT_CONTINUE;
        }
        if (event->button == INPUT_CLICK || event->button == INPUT_A)
        {
            state->help_visible = false;
            state->shop_visible = true;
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
        if (state->game.status != MINI_BOMBERS_PLAYING)
        {
            reset_game(state, state->game.status == MINI_BOMBERS_WON);
            return APP_RESULT_REDRAW;
        }
        if (mini_bombers_game_place_bomb(&state->game))
        {
            return APP_RESULT_REDRAW;
        }
    }
    return APP_RESULT_CONTINUE;
}

static AppResult mini_bombers_handle_event(void *memory, const InputEvent *event)
{
    return handle_event(memory,event,false);
}

static AppResult iso_handle_event(void *memory, const InputEvent *event)
{
    return handle_event(memory,event,true);
}

static AppResult update_view(void *memory, uint32_t elapsed_ms, bool iso)
{
    MiniBombersAppState *state = memory;
    const bool aiming=state->menu.page==MENU_TNT;
    const uint8_t previous_aim=state->aim;
    if (aiming && state->context->analog_stick)
        state->aim=stick_aim(state->context->stick_x,state->context->stick_y,state->aim);
    int x=0, y=0;
    if (!state->menu.page) steering(state,&x,&y);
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
        // The menu is local. Continue exchanging turns with a centred stick.
        const bool menu = state->menu.page != MENU_CLOSED;
        const MiniBombersStatus previous = state->game.status;
        const uint16_t immunity=state->game.miner.invulnerable_ms;
        arena_update(a,&state->game,state->context->network,iso,x,y,elapsed_ms);
        if (!a->playing || a->shopping) state->held_directions=0;
        if (menu && (!a->playing || a->shopping || previous != state->game.status ||
            (aiming && state->game.miner.invulnerable_ms>immunity)))
            state->menu = (MineMenu){0};
        if (a->playing) state->scenery_ms = a->tick*ARENA_TICK;
        // The live map needs only five refreshes a second. Static submenus
        // redraw on input, and round changes immediately restore the game.
        if (menu)
            return !state->menu.page || stalled != a->stalled ||
                (aiming && (previous_aim!=state->aim || tick!=a->tick)) ||
                (state->menu.page == MENU_MAP && tick/6 != a->tick/6) ?
                APP_RESULT_REDRAW : APP_RESULT_CONTINUE;
        return stalled != a->stalled || shopping != a->shopping || other_done != a->other_done ||
            receipt != a->receipt || cash != state->game.cash || tick != a->tick || status != a->link.status || playing != a->playing ||
            room != a->link.room ? APP_RESULT_REDRAW : APP_RESULT_CONTINUE;
    }
    if (aiming && previous_aim!=state->aim) return APP_RESULT_REDRAW;
    if (state->menu.page || state->help_visible || state->shop_visible ||
        state->game.status != MINI_BOMBERS_PLAYING)
        return APP_RESULT_CONTINUE;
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

static int flicker(unsigned phase)
{
    static const int values[] = {0,8,3,12,6,2,9,5};
    return values[phase & 7];
}

// A black iron basket on a riveted plate, with a warm lip under the flame.
static void wall_lamp(DisplaySurface *s, int x, int y, int scale, unsigned phase)
{
    const DisplayColor iron=RGB565(29,23,26);
    const int k=scale;
    display_fill_rectangle(s,x-2*k,y-k,4*k,4*k,iron);
    display_fill_rectangle(s,x-k,y,2*k,3*k,RGB565(78,61,51));
    display_fill_rectangle(s,x,y+2*k,k,1,RGB565(187,151,97));
    display_fill_rectangle(s,x-3*k,y-k,6*k,2*k,iron);
    display_fill_rectangle(s,x-2*k,y-k,4*k,k,RGB565(235,131,45));
    const int heat=flicker(phase);
    const int lean=(int)((phase/2)%3)-1;
    const int height=(2+heat/5)*k;
    display_fill_rectangle(s,x-2*k,y-3*k,4*k,2*k,RGB565(196,57,14));
    display_fill_rectangle(s,x-k,y-k-height,2*k,height,RGB565(255,123+heat*5,26));
    display_fill_rectangle(s,x+lean*k,y-2*k-height,k,2*k,RGB565(255,201,57));
    display_fill_rectangle(s,x-k,y-3*k,2*k,2*k,RGB565(255,246,152));
}

static void campfire(DisplaySurface *s, int x, int y, int h, unsigned phase, bool burnt)
{
    const int unit = h >= 10 ? 2 : 1;
    const int base = y + h/3;
    for (int side = -1; side <= 1; side += 2)
    {
        for (int i = 1-h; i < h; i++)
        {
            const int yy = base + side*i/3;
            display_fill_rectangle(s,x+i,yy-unit,1,2*unit+1,
                burnt ? RGB565(10,9,13) : RGB565(60,29,17));
            display_fill_rectangle(s,x+i,yy-unit,1,unit,
                burnt ? (i%3 ? RGB565(101,90,81) : RGB565(43,38,38)) : RGB565(163,85,36));
        }
        display_fill_rectangle(s,x+side*(h-2)-unit,base+h/3-unit,2*unit,2*unit,
            burnt ? RGB565(144,132,119) : RGB565(232,157,83));
    }
    if (burnt) return;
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

static void diamond(DisplaySurface *s, int x, int y, int h, DisplayColor color);

// Water blends across a 3x3 neighbourhood. Project each horizontal pair
// of ISO pixels back onto the valley floor, then shade by bank proximity.
// Texture coordinates belong to the world, so ripples cross tile boundaries.
#if MINI_BOMBERS_POCKET && defined(PICO_ON_DEVICE) && PICO_ON_DEVICE
__attribute__((section(".time_critical.iso_water"),noinline))
#endif
static void water_surface(DisplaySurface *s, const MiniBombersGame *g,
    int x, int y, int h, int col, int row, bool iso, unsigned frame)
{
    int wet[9];
    for (int v=-1; v<=1; v++)
        for (int u=-1; u<=1; u++)
        {
            const int a=col+u, b=row+v;
            const int sample=a<0 ? 0 : a>=MINI_BOMBERS_COLUMNS ? MINI_BOMBERS_COLUMNS-1 : a;
            const int t = (unsigned)b<MINI_BOMBERS_ROWS ?
                mini_bombers_visible_tile(g,sample,b) : MINI_BOMBERS_ROCK;
            wet[4+3*v+u] = mini_bombers_deep_water(t) || t==MINI_BOMBERS_BRIDGE;
        }
    static const int8_t swell[] = {0,1,2,3,3,3,2,1,0,-1,-2,-3,-3,-3,-2,-1};
    const int n=2*h, area=n*n;
    const int stride=iso ? 2 : 1;
    const int fx=col*n, fy=row*n;
    const int outward=col<=0 ? -1 : col>=MINI_BOMBERS_COLUMNS-1 ? 1 : 0;
    for (int j=-h; j<h; j++)
    {
        if ((unsigned)(y+j)>=s->height) continue;
        const int half=iso ? n-abs(2*j+1) : h;
        uint16_t *dst=s->pixels+(y+j)*s->width;
        for (int i=-half; i<half; i+=stride)
        {
            const int u=iso ? (i+1)/2+j : i, v=iso ? j-(i+1)/2 : j;
            const int du=u<0 ? -1 : 1, dv=v<0 ? -3 : 3;
            const int a=abs(u), b=abs(v);
            const int wx=fx+u, wy=fy+v;
            const int warp=swell[((wx+wy*2)>>2)&15]+swell[((wx*3-wy)>>3)&15];
            // Bilinear shoreline with rounded outer corners and a narrow
            // exposed lip of wet gravel. Adjacent water has no internal rim.
            const int soil=(!wet[4+du])*a*(n-b)+(!wet[4+dv])*b*(n-a)+
                (!wet[4+du+dv])*a*b;
            const int d=area-2*soil + warp*h/2;
            const unsigned grain=(unsigned)(wx*31+wy*733) ^ (unsigned)(wx*wy*71);
            const int ripple=(wx + swell[(wy+frame/3)&15] - (int)frame*2)&31;
            DisplayColor color;
            if (d<area/10) color=(grain&7)<2 ? RGB565(98,92,60) : RGB565(47,49,39);
            else if (d<area/5) color=(grain&3) ? RGB565(36,105,95) : RGB565(100,166,135);
            else if (d<area/3) color=RGB565(25,118,123);
            else if (d<area/2) color=RGB565(18,97,113);
            else if (d<area*3/4) color=RGB565(13,79,99);
            else color=warp>1 ? RGB565(11,64,86) : RGB565(10,58,80);
            if (d>area/5 && ripple<5 && ((wy+((wx-(int)frame*2)>>5)*5)&7)==0)
                color=ripple<2 ? RGB565(116,214,199) : RGB565(49,151,154);
            if (outward)
            {
                // In ISO the current continues another diamond beyond the
                // map. In top-down the last cell reaches the LCD edge.
                const bool beyond=col<0 || col>=MINI_BOMBERS_COLUMNS;
                const int travel=h+u*outward+(beyond ? n : 0);
                const int length=iso ? 2*n : n;
                int fade=(travel*10+warp)/length;
                if (fade>8) fade=8;
                if (fade>0)
                {
                    const unsigned dark=RGB565(6,9,17);
                    const unsigned rb=((color&0xf81f)*(8-fade)+(dark&0xf81f)*fade)>>3;
                    const unsigned green=((color&0x07e0)*(8-fade)+(dark&0x07e0)*fade)>>3;
                    color=(rb&0xf81f)|(green&0x07e0);
                }
            }
            const uint16_t wire=__builtin_bswap16(color);
            if ((unsigned)(x+i)<s->width) dst[x+i]=wire;
            if (iso && (unsigned)(x+i+1)<s->width) dst[x+i+1]=wire;
        }
    }
}

static void bridge_deck(DisplaySurface *s, int x, int y, int h, int light, bool iso)
{
    const int n=2*h;
    const int half = h*2/3;
    const DisplayColor rail = lit(246,192,109,light);
    const DisplayColor seam = lit(75,42,23,light);
    for (int i=-h; i<h; i++)
    {
        const int plank = (i+h)*5/n;
        const DisplayColor wood = (i+h)*5%n < 5 ? seam :
            plank&1 ? lit(205,128,63,light) : lit(181,100,47,light);
        if (iso)
        {
            for (int j=-half; j<=half; j++)
                display_fill_rectangle(s,x-i+j,y+(i+j)/2,2,2,
                    j == -half || j == half ? rail : wood);
        }
        else
        {
            display_fill_rectangle(s,x-half,y+i,2*half+1,1,wood);
            display_fill_rectangle(s,x-half,y+i,1,1,rail);
            display_fill_rectangle(s,x+half,y+i,1,1,rail);
        }
    }
    // Four capped timber posts distinguish the crossing from a dirt path.
    const int r = h >= 10 ? 2 : 1;
    for (int u=-half; u<=half; u+=2*half)
        for (int v=1-h; v<h; v+=n-2)
        {
            const int xx = x+(iso ? u-v : u), yy = y+(iso ? (u+v)/2 : v);
            display_fill_rectangle(s,xx-r,yy-3*r,2*r+1,4*r,seam);
            display_fill_rectangle(s,xx-r,yy-3*r,2*r+1,r+1,rail);
        }
}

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

// Soften only the exposed sides of a burn. Work in map coordinates so
// adjacent tiles share one patch of soot in both projections.
static void scorch_ground(DisplaySurface *s, const MiniBombersGame *g,
    int col, int row, int x, int y, int h, bool iso, unsigned key, unsigned strength)
{
    const uint16_t soot = __builtin_bswap16(RGB565(15,10,15));
    const bool west = col && mini_bombers_scorch(g->tiles[row][col-1]);
    const bool east = col+1<MINI_BOMBERS_COLUMNS && mini_bombers_scorch(g->tiles[row][col+1]);
    const bool north = row && mini_bombers_scorch(g->tiles[row-1][col]);
    const bool south = row+1<MINI_BOMBERS_ROWS && mini_bombers_scorch(g->tiles[row+1][col]);
    for (int j=-h; j<h; ++j)
    {
        if ((unsigned)(y+j)>=s->height) continue;
        const int half = iso ? 2*h-abs(2*j+1) : h;
        uint16_t *line = s->pixels+(y+j)*s->width;
        for (int i=-half; i<half; ++i)
        {
            key = key*1664525u+1013904223u;
            if ((unsigned)(x+i)>=s->width) continue;
            const int u = iso ? (2*i+1)/2+2*j+1 : 2*i+1;
            const int v = iso ? 2*j+1-(2*i+1)/2 : 2*j+1;
            const int dx = (u<0 ? west : east) ? 0 : abs(u);
            const int dy = (v<0 ? north : south) ? 0 : abs(v);
            const int edge = dx*dx+dy*dy + (int)(key>>29)*h/2;
            if (edge>4*h*h) continue;
            const unsigned weight = edge>2*h*h ? strength/2 : (strength*(5+(key>>30)))/8;
            if (strength>=3 && (key>>26)==0)
                line[x+i] = __builtin_bswap16(RGB565(107,93,78));
            else if (weight)
                blend_cover((uint8_t *)(line+x+i),(const uint8_t *)&soot,weight);
        }
    }
}

// A small, feathered pool of light behind each cap. Clip before indexing
// the framebuffer, including when a camera move cuts through a colony.
static void fungus_glow(DisplaySurface *s, int x, int y, int r, bool violet, int pulse)
{
    const uint16_t tint=__builtin_bswap16(violet ? RGB565(148,68,227) : RGB565(13,197,173));
    const int outer=r*r, middle=outer*5/9, inner=outer/4;
    for (int j=-r; j<=r; j++)
    {
        if ((unsigned)(y+j)>=s->height) continue;
        uint16_t *line=s->pixels+(y+j)*s->width;
        for (int i=-r; i<=r; i++)
        {
            const int d=i*i+j*j;
            if (d>=outer || (unsigned)(x+i)>=s->width) continue;
            const unsigned weight=d<inner ? 3+(pulse>>3) : d<middle ? 2 : 1;
            blend_cover((uint8_t *)(line+x+i),(const uint8_t *)&tint,weight);
        }
    }
}

// The split planks come away when opened, leaving the iron-banded
// timber frame around a dark tunnel.
static void draw_portal(DisplaySurface *s, int x, int foot, int h, bool iso, bool sealed)
{
    const int k=iso && h>=10 ? 2 : 1;
    const int w=iso ? (h==8 ? 9 : 7*k) : h;
    const int height=iso ? 2*w : 2*h;
    const int post=iso ? 2*k : h>=6 ? 2 : 1;
    const DisplayColor dark=RGB565(16,10,19), grain=RGB565(154,54,17);
    const DisplayColor copper=RGB565(234,102,27), rim=RGB565(255,182,65);
    const DisplayColor iron=RGB565(67,63,74);
    for (int u=-w; u<w; u++)
    {
        const int px=x+u, y=foot-height+(iso ? (u+w)/3-w/3 : 0);
        const int edge=u<0 ? u+w : w-1-u;
        display_fill_rectangle(s,px,y,1,height,dark);
        if (edge>=k && edge<k+post)
        {
            display_fill_rectangle(s,px,y+2*k,1,height-3*k,edge==k ? rim : copper);
            if (iso)
            {
                display_fill_rectangle(s,px,y+4*k,1,k,iron);
                display_fill_rectangle(s,px,y+height-3*k,1,k,iron);
                if (edge==k) display_fill_rectangle(s,px,y+4*k,1,1,DISPLAY_COLOR_WHITE);
            }
        }
        else if (sealed && edge>=k+post)
        {
            display_fill_rectangle(s,px,y+3*k,1,height-4*k,
                (u+w)%(3*k) ? grain : copper);
        }
        if (iso && edge>=k+post && edge<k+post+3*k)
            display_fill_rectangle(s,px,y+2*k,1,4*k+post-edge,grain);
        display_fill_rectangle(s,px,y,1,k,rim);
        display_fill_rectangle(s,px,y+k,1,k,copper);
        if (iso && edge==2*k) display_fill_rectangle(s,px,y+k,1,k,iron);
    }
    if (sealed)
    {
        for (int j=3*k; j<height-k; j++)
        {
            const int u=(j*3/4/k)%3-1;
            display_fill_rectangle(s,x+u*k-k,foot-height+j,k+1,1,RGB565(255,220,65));
            display_fill_rectangle(s,x+u*k,foot-height+j,1,1,RGB565(255,255,177));
        }
    }
}

static void cave_detail(DisplaySurface *s, int x, int y, int h, int tile,
    unsigned key, int light, bool iso, unsigned frame)
{
    const int k=h>=10 ? 2 : 1;
    if (mini_bombers_mud(tile))
    {
        for (int i=-h/2; i<=h/2; ++i)
        {
            const int w=(iso ? 2 : 1)*(h-2*i*i/h)-(int)((key>>(i+h))&3);
            const int dx=(int)((key>>(i+h+3))&3)-1;
            display_fill_rectangle(s,x-w+dx,y+i,2*w,1,
                (key&1) ? RGB565(40,71,55) : RGB565(39,77,63));
        }
        if (tile == MINI_BOMBERS_BURNT_MARSH) return;
        for (int i=0; i<2+(int)(key%4); i++)
        {
            const unsigned bits=key>>(5*i);
            const int u=x+(int)(bits%(2*h-1))-h+1, v=y+(int)((bits>>3)%h)-h/2;
            const int len=k+(int)(bits%(h/2+1));
            display_fill_rectangle(s,u-k,v,2*k,1,RGB565(102,143,105));
            display_fill_rectangle(s,u,v-len,1,len,RGB565(123,143,67));
            display_fill_rectangle(s,u+1,v-len/2,1,len/2,RGB565(80,125,75));
            if ((bits&3)==1) display_fill_rectangle(s,u,v-len,k,k,RGB565(188,143,72));
        }
    }
    else if (tile == MINI_BOMBERS_FUNGUS)
    {
        const int phase=(frame+key)&31;
        const int pulse=phase<16 ? phase : 31-phase;
        const bool violet=(key&4)!=0;
        const int ox=(int)((key>>7)%h)-h/2, oy=(int)((key>>12)%h)-h/2;
        const int count=1+(int)((key>>4)%3);
        if (key%5<2) vegetation(s,x,y+h/3,h,key,light,true);
        for (int i=0; i<count; i++)
        {
            const int px=x+ox+(i==0 ? -h/3 : i==1 ? h/3 : 0);
            const int py=y+oy+(i==2 ? h/3 : 0);
            const int tall=k*(i==0 ? 4+(int)(key%4) : 2)+(int)((key>>(3*i))&1);
            const int r=i==0 ? 2*k+(int)((key>>6)%k) : k;
            const int cap=py-tall;
            if (!i) fungus_glow(s,px,cap-k,r+2*k+1,violet,pulse);
            display_fill_rectangle(s,px-r,py,2*r+1,k,RGB565(18,27,41));
            display_fill_rectangle(s,px-k/2,cap,k,tall,
                violet ? RGB565(183,139,220) : RGB565(108,210,177));
            display_fill_rectangle(s,px-r,cap,2*r+1,k,RGB565(46,45,73));
            display_fill_rectangle(s,px-r,cap-k,2*r+1,k,
                violet ? RGB565(163,76,216) : RGB565(20,163,152));
            display_fill_rectangle(s,px-r+1,cap-2*k,2*r-1,k,
                violet ? RGB565(209+pulse*2,139+pulse*3,255) : RGB565(69+pulse*4,223+pulse*2,203+pulse*3));
            display_fill_rectangle(s,px-k,cap-2*k,k+1,1,RGB565(237,255,234));
        }
        if ((key&3)==0) display_fill_rectangle(s,x+h/2,y-h-(int)((key+frame/2)%h),k,k,RGB565(142,255,218));
    }
    else if (tile == MINI_BOMBERS_RELIC)
    {
        display_fill_rectangle(s,x-4*k,y-4*k,8*k,6*k,RGB565(71,38,19));
        display_fill_rectangle(s,x-3*k,y-5*k,6*k,6*k,RGB565(178,88,24));
        display_fill_rectangle(s,x-4*k,y-3*k,8*k,k,RGB565(255,211,74));
        display_fill_rectangle(s,x-k,y-3*k,2*k,2*k,RGB565(255,251,156));
    }
    else if (key%7==0) vegetation(s,x,y+h/3,h,key,light,false);
}

// Broken mineral seams and fine roots hang off cliff lips.
static void cave_wall(DisplaySurface *s, int x, int y, int h, unsigned key)
{
    if (key%3==0)
    {
        for (int j=0; j<3; j++)
        {
            const int u=x+(j-1)*h/3;
            const int len=h/2+(int)((key>>(4*j))%h);
            for (int i=0; i<len; i++)
                display_fill_rectangle(s,u+(int)((key>>(i/3+j))&1),y+i,1,1,
                    i<len/2 ? RGB565(139,103,54) : RGB565(80,61,40));
        }
    }
    else if (key%5==1)
        for (int j=0;j<h;j++)
            display_fill_rectangle(s,x+j-h/2,y+j/2+(int)((key>>j)&1),2,1,
                j%3 ? RGB565(53,150,144) : RGB565(161,226,194));
}

static const int track_dirs[][2] = {{0,-1},{0,1},{-1,0},{1,0}};

static void track_ends(const MiniBombersGame *g, int col, int row, int ends[2])
{
    int count=0;
    for (int d=0; d<4 && count<2; d++)
    {
        const int tile=mini_bombers_terrain(g->tiles[row+track_dirs[d][1]][col+track_dirs[d][0]]);
        if (tile==MINI_BOMBERS_TARMAC || tile==MINI_BOMBERS_BRIDGE) ends[count++]=d;
    }
    if (count==1) ends[1]=ends[0]^1;
}

static void draw_track(DisplaySurface *s, const MiniBombersGame *g,
    int x, int y, int h, int col, int row, int light, unsigned key)
{
    int ends[2]={0,1};
    track_ends(g,col,row,ends);
    const int n = 2*h;
    for (int layer = 0; layer < 2; layer++)
    {
        for (int i = 0; i <= n; i++)
        {
            const int a = (n-i)*(n-i), b = i*i;
            const int u = (a*track_dirs[ends[0]][0]+b*track_dirs[ends[1]][0])/(2*n);
            const int v = (a*track_dirs[ends[0]][1]+b*track_dirs[ends[1]][1])/(2*n);
            const int cx = x+u, cy = y+v;
            const int radius = h/2 + (layer ? 0 : 1 + (int)((key >> i)&1));
            const DisplayColor c = layer ? lit(111,98,80,light) : lit(65,53,43,light);
            display_fill_rectangle(s,cx-radius,cy-radius/2,2*radius,radius+1,c);
            if (layer && ((key >> i)&3)==0)
                display_fill_rectangle(s,cx-radius+1,cy,2,1,lit(167,142,107,light));
        }
    }
}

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

// Waterfalls survive digging and TNT. Each of the two lower rivers has one
// chamber, so each roof row needs only its centre column (zero means none).
// Rebuild from the local snapshot: opening a door is shared, seeing in is not.
typedef struct
{
    const MiniBombersGame *game;
    uint8_t roof[MINI_BOMBERS_ROWS];
    int inside_col, inside_row;
} MineView;

static void prepare_view(MineView *view, const MiniBombersGame *g)
{
    *view=(MineView){.game=g};
    for (int row=MINI_BOMBERS_CAVE_DEPTH; row+1<MINI_BOMBERS_ROWS; row++)
    {
        const uint8_t *pool=memchr(g->tiles[row+1],MINI_BOMBERS_FALL_POOL,MINI_BOMBERS_COLUMNS);
        if (!pool) continue;
        const int col=(int)(pool-g->tiles[row+1]);
        if (!col || g->tiles[row][col-1]!=MINI_BOMBERS_FLOOR ||
            g->tiles[row-1][col]==MINI_BOMBERS_SEALED) continue;
        const int dx=g->miner.player_x-col, dy=row-g->miner.player_y;
        if ((dx==-1 && dy==0) ||
            (abs(dx)<=MINI_BOMBERS_CAVE_HALF_WIDTH && dy>0 && dy<=MINI_BOMBERS_CAVE_DEPTH))
        {
            view->inside_col=col;
            view->inside_row=row;
        }
        else
            memset(view->roof+row-MINI_BOMBERS_CAVE_DEPTH,col,MINI_BOMBERS_CAVE_DEPTH);
    }
}

static bool under_roof(const MineView *view, int col, int row)
{
    if ((unsigned)row>=MINI_BOMBERS_ROWS) return false;
    const int center=view->roof[row];
    return center && abs(col-center)<=MINI_BOMBERS_CAVE_HALF_WIDTH;
}

static MiniBombersTile view_tile(const MineView *view, int col, int row)
{
    return under_roof(view,col,row) ? MINI_BOMBERS_SEALED :
        mini_bombers_visible_tile(view->game,col,row);
}

static bool cave_ceiling(const MineView *view, int col, int row)
{
    return view->inside_col && abs(col-view->inside_col)<=MINI_BOMBERS_CAVE_HALF_WIDTH &&
        row<view->inside_row && row>=view->inside_row-MINI_BOMBERS_CAVE_DEPTH;
}

static bool cave_front(const MineView *view, int col, int row)
{
    if (!view->inside_col) return false;
    const int side=MINI_BOMBERS_CAVE_HALF_WIDTH+1;
    const int dx=col-view->inside_col, dy=view->inside_row-row;
    return (!dy && dx>=0 && dx<=side) ||
        (dx==side && dy>0 && dy<=MINI_BOMBERS_CAVE_DEPTH);
}

static bool rock_at(const MineView *view, int col, int row)
{
    if ((unsigned)col>=MINI_BOMBERS_COLUMNS || (unsigned)row>=MINI_BOMBERS_ROWS) return false;
    const int t=view_tile(view,col,row);
    return t==MINI_BOMBERS_ROCK || t==MINI_BOMBERS_SEALED;
}

// Masonry belongs to old haul routes, the entrance and waterfall galleries.
// Use permanent landmarks only, so digging never creates new ruins. The two
// bits correspond to the exposed south and east faces in the ISO projection.
static unsigned workings(const MineView *view, int col, int row)
{
    const MiniBombersGame *g=view->game;
    unsigned faces=0;
    if (row+1<MINI_BOMBERS_ROWS && !rock_at(view,col,row+1)) faces |= 1;
    if (col+1<MINI_BOMBERS_COLUMNS && !rock_at(view,col+1,row)) faces |= 2;
    if (!faces) return 0;
    if (col+row<=6) return faces;
    const int first=col>5 ? col-5 : 1;
    const int last=col+5<MINI_BOMBERS_COLUMNS-1 ? col+5 : MINI_BOMBERS_COLUMNS-2;
    for (int i=first; i<=last; i++)
    {
        const int t=mini_bombers_terrain(g->tiles[row][i]);
        if (t==MINI_BOMBERS_BRIDGE || t==MINI_BOMBERS_TARMAC) return faces;
        if (row+1<MINI_BOMBERS_ROWS && abs(col-i)<=2 &&
            g->tiles[row+1][i]==MINI_BOMBERS_FALL_POOL) return faces;
    }
    return 0;
}

// Select the same bracket and light source in both views. The entrance
// has one permanent lamp. Other sconces require a worked, dry face.
static unsigned lamp_face(const MineView *view, int col, int row, unsigned key)
{
    const MiniBombersGame *g=view->game;
    if (col+row<=6) return col==0 && row==3 ? 2 : 0;
    if (((col+row)&1) || key%3!=0) return 0;
    unsigned faces=workings(view,col,row);
    if ((faces&1) && (mini_bombers_deep_water(g->tiles[row+1][col]) || (key&3)==0)) faces &= ~1u;
    if ((faces&2) && (mini_bombers_deep_water(g->tiles[row][col+1]) || ((key>>9)&3)==0)) faces &= ~2u;
    return faces==3 ? 1u+((key>>8)&1) : faces;
}

// A narrow coping and a few offset courses remain legible on the small LCD.
static void overhead_wall(DisplaySurface *s, int x, int y, int size, unsigned faces,
    unsigned key, unsigned vein)
{
    const int height=size/2;
    const DisplayColor mortar=stone(vein,19,164);
    const DisplayColor face=stone(vein,60,164), rim=stone(vein,91,164);
    for (int side=0; side<2; side++)
    {
        if (!(faces&(1u<<side))) continue;
        display_fill_rectangle(s,side ? x+size-height : x,side ? y : y+size-height,
            side ? height : size,side ? size : height,mortar);
        for (int j=1; j<height; j++)
        {
            if (j%3==0) continue;
            const DisplayColor c=j%3==2 ? rim : face;
            for (int i=1-3*(j/3); i<size; i+=6)
            {
                const int from=i<0 ? 0 : i;
                const int len=(i+5>size ? size : i+5)-from;
                display_fill_rectangle(s,side ? x+size-1-j : x+from,side ? y+from : y+size-1-j,
                    side ? 1 : len,side ? len : 1,c);
            }
        }
    }
    if ((key&3)==0) display_fill_rectangle(s,x+size-3,y+size-3,3,3,RGB565(111,63,29));
}

static bool soil_at(const MiniBombersGame *g,int x,int y)
{
    if (!mini_bombers_game_is_revealed(g,x,y)) return false;
    const int t=g->tiles[y][x];
    return t==MINI_BOMBERS_DIRT || t==MINI_BOMBERS_HIDDEN_EXIT || t==MINI_BOMBERS_CRACK;
}

static void draw_tile(
    DisplaySurface *surface,
    const MineView *view,
    MiniBombersTile tile,
    int x,
    int y,
    int size, int col, int row, int level, unsigned frame)
{
    const MiniBombersGame *g=view->game;
    const unsigned key = scenery(col,row,level);
    const DisplayColor floor = RGB565(34, 29, 31);
    display_fill_rectangle(surface, x, y, size, size, floor);
    if (mini_bombers_deep_water(tile) || tile==MINI_BOMBERS_BRIDGE || tile==MINI_BOMBERS_PUDDLE)
    {
        const int h=size/2;
        if (tile != MINI_BOMBERS_PUDDLE) water_surface(surface,g,x+h,y+h,h,col,row,false,frame);
        if (tile == MINI_BOMBERS_BRIDGE) bridge_deck(surface,x+h,y+h,h,180,false);
        if (tile == MINI_BOMBERS_PUDDLE || tile == MINI_BOMBERS_FALL_POOL)
            pool(surface,x+h,y+h,h,false,tile,frame+key,
                tile==MINI_BOMBERS_FALL_POOL && mini_bombers_game_is_revealed(g,col,row-1) ? size : 0);
        return;
    }
    if (tile==MINI_BOMBERS_SEALED) tile=MINI_BOMBERS_ROCK;
    if (tile == MINI_BOMBERS_TARMAC)
    {
        draw_track(surface,g,x+size/2,y+size/2,size/2,col,row,180,key);
    }
    if (tile == MINI_BOMBERS_ROCK)
    {
        const unsigned vein=scenery(col/5,row/4,level);
        const bool west=rock_at(view,col-1,row), east=rock_at(view,col+1,row);
        for (int i=0;i<size;i++)
        {
            const int edge=abs(2*i+1-size)/3;
            const int l=west ? 0 : edge+(int)((key>>i)&1);
            const int r=east ? 0 : edge+(int)((key>>(i+5))&1);
            const int split=size/3+(int)((key>>(i/3))&3);
            display_fill_rectangle(surface,x+l,y+i,size-l-r,1,stone(vein,40+i,164));
            if (split>l) display_fill_rectangle(surface,x+l,y+i,split-l,1,
                stone(vein,i<3 ? 106 : 76,164));
        }
        cave_wall(surface,x+size/2,y+1,size/2,key);
        if (key & 1) vegetation(surface,x+size/2,y+1,size/2,key,164,true);
        const unsigned faces=workings(view,col,row);
        if (faces) overhead_wall(surface,x,y,size,faces,key,vein);
        const unsigned lamp=lamp_face(view,col,row,key);
        if (lamp) wall_lamp(surface,x+(lamp==2 ? size-3 : size/2),y+size-3,1,frame+key);
    }
    else if (tile == MINI_BOMBERS_DIRT || tile == MINI_BOMBERS_CRACK ||
             tile == MINI_BOMBERS_HIDDEN_EXIT)
    {
        const bool west=soil_at(g,col-1,row), east=soil_at(g,col+1,row);
        const bool north=soil_at(g,col,row-1), south=soil_at(g,col,row+1);
        for (int j=0;j<size;j++)
        {
            const int near=(!north && j<2) || (!south && j>=size-2);
            const int l=west ? 0 : near ? 3 : 1+(int)((key>>j)&1);
            const int r=east ? 0 : near ? 3 : 1+(int)((key>>(j+9))&1);
            display_fill_rectangle(surface,x+l,y+j,size-l-r,1,near ?
                RGB565(89,52,36) : RGB565(108+(key&7),67,42));
        }
        // Scatter grit independently of the tile corners.
        for (int i=0; i<(int)(key&3); i++)
        {
            const unsigned bits=key>>(i*7);
            const int u=2+(int)((bits>>3)%(size-4)), v=2+(int)((bits>>7)%(size-4));
            display_fill_rectangle(surface,x+u,y+v,1+(bits&1),1,
                (bits&4) ? RGB565(148,95,52) : RGB565(76,49,38));
        }
    }
    if (mini_bombers_cave_door(g,col,row,tile))
        draw_portal(surface,x+size/2,y+size,size/2,false,tile==MINI_BOMBERS_CRACK);
    else if (tile == MINI_BOMBERS_DIRT || tile == MINI_BOMBERS_HIDDEN_EXIT ||
        tile == MINI_BOMBERS_FLOOR || mini_bombers_mud(tile) ||
        tile == MINI_BOMBERS_FUNGUS || tile == MINI_BOMBERS_RELIC)
        cave_detail(surface,x+size/2,y+size/2,size/2,tile,key,170,false,frame);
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
    const unsigned ash = mini_bombers_scorch(g->tiles[row][col]);
    if (ash && tile != MINI_BOMBERS_ROCK)
        scorch_ground(surface,g,col,row,x+size/2,y+size/2,size/2,false,key,ash);
    if (tile == MINI_BOMBERS_CAMPFIRE || tile == MINI_BOMBERS_CHARRED_LOGS)
        campfire(surface,x+size/2,y+size/2,size/2,frame+key,tile==MINI_BOMBERS_CHARRED_LOGS);
}

static void draw_bomb(
    DisplaySurface *surface,
    const MiniBombersBomb *bomb,
    int x,
    int y,
    int tile_size)
{
    if (!bomb->active) return;
    if (bomb->aim)
    {
        const int k=tile_size>=20 ? 2 : 1;
        const int cx=x+tile_size/2, cy=y+tile_size/2;
        display_fill_rectangle(surface,cx-4*k,cy-3*k,8*k,7*k,RGB565(53,16,19));
        for (int i=-3; i<=3; i+=3)
        {
            display_fill_rectangle(surface,cx+i*k,cy-3*k,2*k,6*k,RGB565(197,37,28));
            display_fill_rectangle(surface,cx+i*k,cy-3*k,k,5*k,RGB565(255,104,57));
        }
        display_fill_rectangle(surface,cx-3*k,cy-k,8*k,2*k,RGB565(252,202,96));
        display_fill_rectangle(surface,cx,cy-5*k,2*k,2*k,DISPLAY_COLOR_WHITE);
        return;
    }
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
        {0,0x18a3,0x7102,0xd365,0xff07,0xffff},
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
        },{
            {"01000010","10255201","02322320","14422441",
             "02322320","13422431","02222220","01000010"},
            {"00100100","00255200","12322321","04422440",
             "12322321","03422430","12222221","10000001"},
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
        ? DISPLAY_FONT_LARGE : surface->height==135 ? DISPLAY_FONT_COMPACT : DISPLAY_FONT_SMALL;
    const int width = surface->height==135 ? 216 : surface->width * 3 / 4;
    const int height = surface->height >= 300 ? 86 : 54;
    const int x = (surface->width - width) / 2;
    const int y = (surface->height - height) / 2;
    const DisplayFont hint=surface->height==135 ? DISPLAY_FONT_SMALL : DISPLAY_FONT_TINY;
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
        detail, hint);
    display_draw_text_with_font(
        surface,
        detail_width < surface->width
            ? (surface->width - detail_width) / 2 : 0,
        y + height - 17,
        detail,
        hint,
        RGB565(183, 194, 200),
        RGB565(16, 18, 25));
}

// The 1.14-inch guide fits sixteen 14-pixel glyphs with a margin.
static void centered(DisplaySurface *s, int y, const char *text, DisplayFont font,
    DisplayColor ink, DisplayColor bg)
{
    const int width=display_text_width(text,font);
    display_draw_text_with_font(s,width<s->width ? (s->width-width)/2 : 0,y,text,font,ink,bg);
}

static void pocket_help(DisplaySurface *s, bool iso, bool online, bool in_mine, int page)
{
    static const char *const guide[][5]={
        {"EXPLORE", "Move to dig.", "Find and enter", "the hidden exit.", "Gems earn $100."},
        {"BOMBS AND TNT", "A drops a bomb.", "Click for TNT.", "L/R to rotate.", "A plant B cancel"},
        {"UNDERGROUND", "TNT cuts rock.", "Use bridges.", "Dig orange gates", "for $300 + TNT."},
        {"SHOP AND MAP", "Up/down selects.", "A buy   B start", "B opens the map.", "Hold A+B to quit"},
    };
    _Static_assert(sizeof(guide)/sizeof(guide[0])==GUIDE_PAGES,"guide page count");
    const DisplayColor bg=RGB565(10,16,24), panel=RGB565(26,39,55);
    const DisplayColor gold=RGB565(255,199,83), cyan=RGB565(103,229,242);
    const int index=page-(in_mine ? 0 : 1);
    const bool start=index<0;
    display_clear(s,bg);
    display_fill_rectangle(s,0,0,s->width,24,panel);
    display_draw_text_with_font(s,7,4,start ? (iso ? "MINI BOMBERS ISO" : "MINI BOMBERS") :
        guide[index][0],DISPLAY_FONT_COMPACT,gold,panel);
    char count[8];
    snprintf(count,sizeof(count),"%d/%d",page+1,GUIDE_PAGES+!in_mine);
    display_draw_text_with_font(s,211,6,count,DISPLAY_FONT_SMALL,cyan,panel);
    if (start)
    {
        const char *const keys[]={"A","LEFT","RIGHT"};
        const char *const modes[]={"Play solo","Host co-op","Join co-op"};
        const DisplayColor colors[]={gold,RGB565(255,131,105),cyan};
        for (int i=0; i<(online ? 3 : 1); ++i)
        {
            const int y=30+27*i;
            display_fill_rectangle(s,9,y,73,23,colors[i]);
            display_draw_text_with_font(s,45-display_text_width(keys[i],DISPLAY_FONT_MEDIUM)/2,
                y+1,keys[i],DISPLAY_FONT_MEDIUM,bg,colors[i]);
            display_draw_text_with_font(s,91,y+1,modes[i],DISPLAY_FONT_MEDIUM,DISPLAY_COLOR_WHITE,bg);
        }
        if (!online)
        {
            centered(s,64,"Dig through earth.",DISPLAY_FONT_COMPACT,DISPLAY_COLOR_WHITE,bg);
            centered(s,86,"Find the exit.",DISPLAY_FONT_COMPACT,DISPLAY_COLOR_WHITE,bg);
        }
    }
    else
        for (int i=0; i<4; ++i)
            display_draw_text_with_font(s,8,26+i*21,guide[index][i+1],
                DISPLAY_FONT_MEDIUM,DISPLAY_COLOR_WHITE,bg);
    display_fill_rectangle(s,0,113,s->width,22,panel);
    centered(s,116,in_mine ? "Up/Down Pages  B Map" :
        start ? "Up/Down Guide B Back" : "Up/Down Pages A Solo",
        DISPLAY_FONT_COMPACT,cyan,panel);
}

static void draw_help(DisplaySurface *surface, bool iso, bool online, bool in_mine, int page)
{
    if (surface->height==135)
    {
        pocket_help(surface,iso,online,in_mine,page);
        return;
    }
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
    const int spacing = large ? 27 : surface->height < 150 ? 13 : 15;
    const char *const lines[] = {
        "GOAL: FIND AND ENTER THE HIDDEN EXIT",
        "DIG ORANGE GATES FOR CASH AND TNT",
        "JOYSTICK: MOVE AND DIG BROWN EARTH",
        "BTN1: TIMED BOMB - ROUND BLAST",
        "BTN2: MAP / TNT. AIM THEN PRESS BTN1",
        "FOLLOW THE TRACK TO CROSS RIVERS",
        "HOLD BTN1+BTN2: RETURN TO LAUNCHER",
    };
    for (size_t i = 0; i < sizeof(lines) / sizeof(lines[0]); i++)
    {
        display_draw_text_with_font(
            surface,
            x,
            (uint16_t)(first_y + (int)i * spacing),
            lines[i],
            font,
            text,
            background);
    }

    const char *start = in_mine ? "BTN1, BTN2 OR TAP TO RETURN TO MAP" : online ? "LEFT HOST   BTN1 SOLO   RIGHT JOIN" : "BTN1 OR TAP: VISIT SHOP";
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

static void pocket_shop(DisplaySurface *s, const MiniBombersAppState *state)
{
    const MiniBombersGame *g=&state->game;
    const DisplayColor bg=RGB565(10,16,24), panel=RGB565(29,40,58);
    const DisplayColor gold=RGB565(255,199,83), selected=RGB565(43,83,103);
    char line[36];
    display_clear(s,bg);
    snprintf(line,sizeof(line),"%s $%lu",state->multiplayer ? "TEAM SHOP" : "SHOP",
        (unsigned long)g->cash);
    centered(s,4,line,DISPLAY_FONT_COMPACT,gold,bg);
    for (int i=0; i<MINI_BOMBERS_EQUIPMENT_COUNT; ++i)
    {
        const int y=25+26*i;
        const bool active=state->shop_selection==i;
        const DisplayColor row=active ? selected : panel;
        display_fill_rectangle(s,5,y,s->width-10,23,row);
        if (active) display_fill_rectangle(s,5,y,4,23,gold);
        if (i==MINI_BOMBERS_EQUIPMENT_BLAST)
            snprintf(line,sizeof(line),"Range %u",g->blast_radius);
        else if (i==MINI_BOMBERS_EQUIPMENT_FUSE)
            snprintf(line,sizeof(line),"Fuse %u.%02us",g->bomb_fuse_ms/1000,(g->bomb_fuse_ms%1000)/10);
        else snprintf(line,sizeof(line),"Bombs %u",g->bomb_capacity);
        display_draw_text_with_font(s,14,y+1,line,DISPLAY_FONT_MEDIUM,DISPLAY_COLOR_WHITE,row);
        const uint16_t cost=mini_bombers_game_upgrade_cost(g,(MiniBombersEquipment)i);
        if (cost) snprintf(line,sizeof(line),"$%u",cost);
        else strcpy(line,"MAX");
        display_draw_text_with_font(s,228-display_text_width(line,DISPLAY_FONT_MEDIUM),y+1,
            line,DISPLAY_FONT_MEDIUM,cost>g->cash ? RGB565(255,140,126) : gold,row);
    }
    const Arena *a=&state->arena;
    const char *hint="A Buy     B Start";
    if (state->multiplayer)
        hint=a->done ? "Waiting for teammate" : !a->host && a->purchase!=a->receipt ?
            "Buying..." : "A Buy     B Ready";
    centered(s,102,hint,DISPLAY_FONT_COMPACT,DISPLAY_COLOR_WHITE,bg);
    centered(s,121,state->multiplayer ? (a->other_done ? "Ally ready" : "Shared cash and upgrades") :
        "Up/down to select an upgrade",DISPLAY_FONT_SMALL,RGB565(163,202,223),bg);
}

static void draw_shop(
    DisplaySurface *surface,
    const MiniBombersAppState *state)
{
    const bool large = surface->height >= 300;
    if (surface->height==135)
    {
        pocket_shop(surface,state);
        return;
    }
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

static int camera_axis(int position, int size, int cells, int extent)
{
    const int start=position+size/2-extent/2, limit=cells*size-extent;
    return start<0 ? 0 : start>limit ? limit : start;
}

static unsigned draw_top_down(const MineView *view, DisplaySurface *surface,
    int hud_height, int tile_size, int player_x_fp, int player_y_fp, unsigned frame, WaitForRows wait_rows)
{
    const MiniBombersGame *game=view->game;
    unsigned heat = 0;
    const int player_world_x = player_x_fp * tile_size / 256;
    const int player_world_y = player_y_fp * tile_size / 256;
    const int viewport_height = surface->height - hud_height;
    const int camera_pixel_x = camera_axis(player_world_x,tile_size,MINI_BOMBERS_COLUMNS,surface->width);
    const int camera_pixel_y = camera_axis(player_world_y,tile_size,MINI_BOMBERS_ROWS,viewport_height);

    const int first_column = camera_pixel_x / tile_size;
    const int first_row = camera_pixel_y / tile_size;
    int last_column = (camera_pixel_x + surface->width + tile_size - 1) /
        tile_size;
    int last_row = (camera_pixel_y + viewport_height + tile_size - 1) /
        tile_size;
    if (last_column > MINI_BOMBERS_COLUMNS)
        last_column = MINI_BOMBERS_COLUMNS;
    if (last_row > MINI_BOMBERS_ROWS) last_row = MINI_BOMBERS_ROWS;

    // Every visible cell paints its own background. The HUD covers the rest.
    // Wait through the small decorative overhang below each row.
    for (int map_y = first_row; map_y < last_row; map_y++)
    {
        const int screen_y = hud_height + map_y * tile_size - camera_pixel_y;
        const int end = screen_y + tile_size + 4;
        if (wait_rows) wait_rows(end < surface->height ? end : surface->height);
        for (int map_x = first_column; map_x < last_column; map_x++)
        {
            const int screen_x = map_x * tile_size - camera_pixel_x;
            if (mini_bombers_game_is_revealed(game, map_x, map_y))
            {
                draw_tile(
                    surface,
                    view,
                    view_tile(view,map_x,map_y),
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

    if (wait_rows) wait_rows(surface->height);
    for (size_t i = 0; i < MINI_BOMBERS_MAX_BOMBS; i++)
    {
        const MiniBombersBomb *bomb = &game->bombs[i];
        const int screen_x = bomb->x * tile_size - camera_pixel_x;
        const int screen_y = hud_height +
            bomb->y * tile_size - camera_pixel_y;
        if (bomb->active && !under_roof(view,bomb->x,bomb->y) && screen_x > -tile_size &&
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
    for (unsigned i=0; i<game->flame_count; i++)
    {
        const MiniBombersFlame f = game->flames[i];
        const int x = f.cell % MINI_BOMBERS_COLUMNS, y = f.cell / MINI_BOMBERS_COLUMNS;
        if (f.ticks && !under_roof(view,x,y) && x >= first_column && x < last_column && y >= first_row && y < last_row)
        {
            if (f.ticks > heat) heat = f.ticks;
            draw_flame(surface,x*tile_size-camera_pixel_x,hud_height+y*tile_size-camera_pixel_y,
                tile_size,frame+x*3+y);
        }
    }
    for (size_t i = 0; i < MINI_BOMBERS_MAX_ENEMIES; i++)
    {
        if (game->enemies[i].alive)
        {
            const MiniBombersEnemy *enemy = &game->enemies[i];
            if (under_roof(view,enemy->x,enemy->y)) continue;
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
        if (i && under_roof(view,m->player_x,m->player_y)) continue;
        const int size=surface->height==135 ? 12 : tile_size;
        const int margin=(size-tile_size)/2;
        draw_miner(surface,x-margin,y-margin,size,m->player_facing,m->facing_y,
            m->player_step,m->invulnerable_ms > 0);
        draw_pickaxe(surface,m,x+tile_size/2,y+tile_size/2,size);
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
        if (!i || !under_roof(view,m->player_x,m->player_y))
            bomb_warning(surface,game,m,x+tile_size/2,y,hud_height);
    }
    return heat;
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

// Renderer-private data. Both views share one serial render worker. No
// cached pointers into a live application or a previous snapshot survive.
#if APP_ENABLE_SMP
enum { CHIP_SLOTS = 128, CHIP_COUNT = 22 };
typedef struct {
    uint16_t cell;
    int16_t offsets[CHIP_COUNT];
} ChipPattern;
#endif

#if APP_ENABLE_SMP || MINI_BOMBERS_POCKET
static struct {
#if APP_ENABLE_SMP
    ChipPattern pattern[CHIP_SLOTS];
#endif
    uint8_t elevation[MINI_BOMBERS_ROWS+2][12];
    uint8_t level, height;
} terrain;
#endif

// Grade the valley across the whole meander, including lake margins.
// Keep the original 12-column elevation cache and identical solo geometry.
static int valley_distance(int row,unsigned level)
{
    int distance=MINI_BOMBERS_ROWS;
    for (int i=0;i<3;i++)
    {
        const int d=abs(row-mini_bombers_valley(i,level));
        if (d<distance) distance=d;
    }
    return distance>5 ? distance-5 : 0;
}

static int terrain_height(int col, int row, int h, int distance)
{
    const int a = (col + 2) % 12, b = (row + 4) % 16;
    const int slope = ((a < 6 ? a : 12-a) + (b < 8 ? b : 16-b)) * h / 4;
    const int bank = distance <= 1 ? 0 : (distance-1)*h*2/3;
    return slope < bank ? slope : bank;
}

static int terrace(int col, int row, int h, unsigned level)
{
#if APP_ENABLE_SMP || MINI_BOMBERS_POCKET
    // Include the outer neighbours queried when projecting shadows.
    if (row >= -1 && row <= MINI_BOMBERS_ROWS && col >= -1)
        return terrain.elevation[row+1][(col+12)%12];
#endif
    return terrain_height(col,row,h,valley_distance(row,level));
}

#if APP_ENABLE_SMP || MINI_BOMBERS_POCKET
static void prepare_terrain(int h, unsigned level)
{
    if (terrain.height == h && terrain.level == level) return;
    terrain.height = h;
    terrain.level = level;
    for (int row=-1; row<=MINI_BOMBERS_ROWS; row++)
    {
        const int distance = valley_distance(row,level);
        for (int col=0; col<12; col++)
            terrain.elevation[row+1][col] = terrain_height(col,row,h,distance);
    }
}
#endif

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

// The perimeter slopes down to scree. Keep the ridge high where the
// formation continues, including beside still-sealed waterfall chambers.
static int ridge_height(const MineView *view, int col, int row, int h)
{
    const MiniBombersGame *g=view->game;
    const int neighbors=cave_ceiling(view,col,row) ? 4 :
        rock_at(view,col-1,row)+rock_at(view,col+1,row)+
        rock_at(view,col,row-1)+rock_at(view,col,row+1);
    // Keep the downstream bank low enough to see into the opening.
    if (col==0 || col==MINI_BOMBERS_COLUMNS-1)
    {
        if ((row>0 && mini_bombers_visible_tile(g,col,row-1)==MINI_BOMBERS_STREAM) ||
            (row+1<MINI_BOMBERS_ROWS && mini_bombers_visible_tile(g,col,row+1)==MINI_BOMBERS_STREAM))
            return h;
    }
    const int variation=scenery(col,row,g->level)>>29;
    return h+(neighbors*3+variation)*h/6;
}

static unsigned rock_vein(int col, int row, int level)
{
    // One mineral family for the whole outcrop generated in a 12x10 sector.
    return scenery(col/12,row/10,level);
}

static int relief(const MineView *view, int col, int row, int h)
{
    const MiniBombersGame *g=view->game;
    if (!mini_bombers_game_is_revealed(g, col, row)) return 0;
    switch (view_tile(view,col,row))
    {
        case MINI_BOMBERS_SEALED:
        case MINI_BOMBERS_ROCK: return ridge_height(view,col,row,h);
        case MINI_BOMBERS_CRACK:
        case MINI_BOMBERS_HIDDEN_EXIT:
        case MINI_BOMBERS_DIRT: return h;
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

// Blend directly into the chamber. Leave a solid sill on the front walls,
// but only a faint ridge on the overlapping ceiling tiles.
typedef enum { ROCK_SOLID, ROCK_FRONT, ROCK_CEILING } RockLayer;
static void faded_rock_column(DisplaySurface *s, int x, int top, int end, int foot,
    int h, const int ends[5], const uint16_t colors[5], RockLayer layer)
{
    // Only the upper facets belong to the roof. Full-height transparent
    // columns would stack over the same chest or mushroom several times.
    if (layer==ROCK_CEILING && top+2*h<end) end=top+2*h;
    int band=0;
    for (int y=top<0 ? 0 : top; y<end && y<s->height; y++)
    {
        while (y>=ends[band]) band++;
        const int above=foot-y;
        const int opacity=layer==ROCK_CEILING ? (y==top ? 3 : 1) :
            above<=h/2 ? 8 : above<h ? 5 : y==top ? 4 : 2;
        for (int i=0; i<2; i++)
        {
            if ((unsigned)(x+i)>=s->width) continue;
            uint16_t *dst=s->pixels+y*s->width+x+i;
            blend_cover((uint8_t *)dst,(const uint8_t *)&colors[band],opacity);
        }
    }
}

// A single silhouette joins each crest to the sloping footprint. Interpolate
// between an uneven skyline, the rock's shoulders and its buried lower edge.
#if MINI_BOMBERS_POCKET && defined(PICO_ON_DEVICE) && PICO_ON_DEVICE
__attribute__((section(".time_critical.iso_rock"),noinline))
#endif
static void rock_face(DisplaySurface *s, int x, int ground, int h, int rise,
    unsigned key, unsigned vein, int light, bool left, bool right, RockLayer layer)
{
    static const uint8_t brightness[] = {18,29,39,52,66,79,94,106,120};
    light=36+light*4/5;
    uint16_t wire[sizeof(brightness)/sizeof(*brightness)];
    for (unsigned i=0; i<sizeof(brightness)/sizeof(*brightness); i++)
        wire[i] = __builtin_bswap16(stone(vein,brightness[i],light));

    const int peak = (int)(key%(2*h))-h;
    const int crown = h/2+(int)((key>>8)%(h+h/2));
    const int spur = peak>0 ? -h : h;
    const int toe = (int)((key>>12)%h)-h/2;
    const int skirt = (2*h+2)/3;
    const int pitch=5+(int)((key>>5)&3);
    const int shoulder=ground-rise*2/3;
    // Two pixels per strip, with a handful of continuous color runs.
    // Each run clips once. No lighting math is needed inside the fill.
    for (int u=-2*h; u<2*h; u+=2)
    {
        const int xx=x+u;
        if (xx+1<0 || xx>=s->width) continue;
        const unsigned grain=key ^ ((unsigned)(u+2*h)*2654435761u);
        const int foot=ground+h-1-(u<0 ? -1-u : u)/2;
        const int end=foot+skirt;
        const int summit=crown-abs(u-peak)*pitch/5;
        const int side=crown*2/3-abs(u-spur)*5/4;
        const int crest=summit>side ? summit : side;
        const int rim=2*h-abs(u);
        const int outer=!(u<0 ? left : right);
        const int height=rise+(crest < -h/2 ? -h/2 : crest);
        const int slope=h/2+rim*2;
        const int top=ground-(outer && slope<height ? slope : height)+(int)((grain>>28)&1);
        if (top>=s->height || end<=0) continue;
        const int ridge=summit>side ? peak : spur;
        const int bend=shoulder+abs(u-toe)/3+(int)((grain>>20)&1);
        const int crease=bend<top ? top : bend>foot ? foot : bend;
        const int d=u-ridge;
        const int facet=d<0 ? (d < -h ? 5 : 7) : (d<h/2 ? 4 : 3);
        const int split=top+(crease-top)/2-d;
        const int join=split<top ? top : split>crease ? crease : split;
        const int edge=u-toe;
        const int streak=(int)((grain>>24)&3);
        const int tone=(edge<0 ? (edge < -h ? 3 : 5) : (edge < h ? 3 : 2))+
            (streak==0)-(streak==2);
        const int seam=crease+(foot-crease)/2+edge/3;
        const int base=seam<crease ? crease : seam>foot ? foot : seam;
        const int shadow=facet-(d<0 ? 2 : 1)+(streak==1)-(streak==3);
        const int lower=edge+(foot-crease)/3;
        const int bottom=(lower<0 ? (lower < -h ? 2 : 4) : (lower < h ? 2 : 1))+(streak==3);
        const int ends[]={join,crease,base,foot,end};
        const uint16_t colors[]={wire[facet],wire[shadow],wire[tone],wire[bottom],wire[0]};
        if (layer!=ROCK_SOLID)
        {
            faded_rock_column(s,xx,top,end,foot,h,ends,colors,layer);
            continue;
        }
        const bool inside=xx>=0 && xx+1<s->width && top>=0 && end<=s->height;
        int yy=top;
        for (int band=0; band<5; band++)
        {
            const uint16_t c=colors[band];
            if (inside)
            {
                for (; yy<ends[band]; yy++)
                {
                    uint16_t *out=s->pixels+yy*s->width+xx;
                    out[0]=out[1]=c;
                }
            }
            else
            {
                if (ends[band]>yy) iso_column(s,xx,yy,ends[band]-yy,c,c);
                yy=ends[band];
            }
        }
        if ((unsigned)top<s->height)
        {
            uint16_t *row=s->pixels+top*s->width;
            if (xx>=0) row[xx]=wire[8];
            if (xx+1<s->width) row[xx+1]=wire[8];
        }
        // Broken cracks and small mineral flecks break up the long planes.
        const int step=(foot-top)/4;
        for (int i=0; i<4; i++)
        {
            const unsigned bits=grain>>(i*6);
            const int dy=1+i*step+(int)((bits&15)*step>>4);
            const int fx=xx+(int)((bits>>4)&1);
            if ((unsigned)fx<s->width && (unsigned)(top+dy)<s->height)
                s->pixels[(top+dy)*s->width+fx]=wire[(bits&32) ? 2 : 6];
        }
        if (((grain>>14)&3)!=0)
        {
            const int z=join+(int)((grain>>13)%h);
            const int slash=d<0 ? 1 : -1;
            const int count=(int)((grain>>17)%h)+2;
            for (int j=0; j<count && z+j<foot; j++)
            {
                const int fx=xx+slash*(j/3);
                if ((unsigned)fx>=s->width-1u || (unsigned)(z+j)>=s->height) continue;
                uint16_t *q=s->pixels+(z+j)*s->width+fx;
                q[0]=wire[(grain&16) ? 2 : 6];
                q[1]=wire[(grain&16) ? 4 : 1];
            }
        }
    }
}

// Stagger locally quarried stone courses along the slope of each exposed face. The
// broken top course leaves the native rock visible above the retaining wall.
static void retaining_wall(DisplaySurface *s, int x, int y, int h, int rise,
    unsigned faces, unsigned lamp, unsigned key, unsigned vein, int light)
{
    const int course=h>=10 ? 6 : 4;
    const int count=rise<course ? 1 : rise>=4*course ? 4 : rise>=3*course ? 3 : 2;
    const int span=h>=10 ? 5 : 3;
    const int glow=64+light*3/4;
    // Match the ridge lighting, with deeper mortar and chipped, brighter edges.
    const int ambient=36+light*4/5;
    const DisplayColor joint=stone(vein,16,ambient);
    const DisplayColor face[]={stone(vein,34,ambient),stone(vein,46,ambient),
        stone(vein,58,ambient),stone(vein,71,ambient),stone(vein,91,ambient)};
    for (int side=0; side<2; side++)
    {
        if (!(faces&(1u<<side))) continue;
        const int dir=side ? 1 : -1;
        const unsigned bits=key>>(side*9);
        const bool mounted=lamp==(1u<<side);
        const bool brace=count>1 && !mounted && (bits&3)==0;
        for (int i=0; i<h; i++)
        {
            const int xx=side ? x+2*i : x-2*i-2;
            const int foot=y+h-1-i;
            const int missing=(i+(int)((bits>>3)%span))/span==(int)((bits>>7)%3);
            const int courses=count-(count>1 && missing && !(mounted && abs(2*i-h)<=h/2));
            for (int j=0; j<courses; j++)
            {
                const int pos=i+(j&1)*(span/2);
                const unsigned block=bits^(pos/span*2246822519u)^(j*2654435761u);
                const int k=2-side+(int)(block>>31)-(j==0 && count>1);
                const int top=foot-(j+1)*course;
                iso_column(s,xx,top,course-1,__builtin_bswap16(face[k+1]),
                    __builtin_bswap16(face[k]));
                iso_column(s,xx,top+course-1,1,__builtin_bswap16(joint),0);
                if (pos%span==0)
                    display_fill_rectangle(s,xx+side,top,1,course,joint);
                else if (((block>>i)&3)==0)
                    display_fill_rectangle(s,xx,top+2,1,1,face[k+1]);
            }
        }
        if (!brace) continue;
        // A weathered oak upright, iron straps and a diagonal knee brace.
        const int scale=h>=10 ? 2 : 1;
        const int px=x+dir*h, foot=y+h/2;
        const int beam=count*course+scale;
        const DisplayColor wood=lit(139,77,32,glow), rim=lit(210,144,72,glow);
        display_fill_rectangle(s,px-scale-1,foot-beam,2*scale+2,beam,joint);
        display_fill_rectangle(s,px-scale,foot-beam,2*scale,beam,wood);
        display_fill_rectangle(s,px-scale,foot-beam,1,beam,rim);
        for (int j=0; j<h; j++)
        {
            const int u=px+dir*j, v=foot-beam+h-j-j/2;
            display_fill_rectangle(s,u,v,1,2*scale,wood);
            display_fill_rectangle(s,u,v,1,1,rim);
        }
        for (int j=0; j<2; j++)
        {
            const int v=foot-(j ? beam-scale : 2*scale);
            display_fill_rectangle(s,px-scale-1,v,2*scale+2,scale,joint);
            display_fill_rectangle(s,px-1,v,1,1,lit(184,175,141,glow));
        }
    }
}

// Small fractured stones soften the boundary without concealing the path.
static void scree(DisplaySurface *s, int x, int y, int h, int side, unsigned key,
    unsigned vein, int light)
{
    const DisplayColor dark=stone(vein,30,light), face=stone(vein,73,light);
    const DisplayColor glint=stone(vein,109,light);
    for (int i=0; i<5; i++)
    {
        const unsigned n=key>>(5*i);
        const int u=(int)(n%h);
        const int px=x+(side ? 1 : -1)*(u*2+1);
        const int py=y-h+u+(int)((n>>3)%(h/2));
        const int r=1+(int)((n>>7)%(h/3));
        display_fill_rectangle(s,px-r,py,2*r+1,2,dark);
        display_fill_rectangle(s,px-r,py-r,2*r,r,face);
        display_fill_rectangle(s,px-r+1,py-r-1,r,1,glint);
    }
}

// Follow the sloped lip of each earth face with irregular strata.
static void cliff_faces(DisplaySurface *s, int x, int y, int h, int depth,
    unsigned key, int light)
{
    const DisplayColor tones[] = {
        lit(37,20,20,light), lit(62,32,23,light), lit(86,45,26,light),
        lit(107,60,32,light), lit(127,75,41,light), lit(151,93,48,light),
        lit(172,113,62,light),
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
                int end = (int)(layer+1)*5 + (int)(band >> 30) + slope;
                if (end > depth) end = depth;
                const int tone = (side ? 2 : 4) + (int)((grain >> 28)&1)
                    - (z >= depth/2);
                const bool textured = end-z >= 3;
                const int chip = textured ? z+1+(int)((grain>>17) % (end-z-2)) : -1;
                // Common case: an entire unbroken band is on screen.
                // Paint the highlight, body and seam without branching per pixel.
                if (textured && xx >= 0 && xx+1 < s->width &&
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
                    if (k == chip)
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
    if (y+h<=0 || y-h>=s->height) return;
    if (!inside)
    {
        diamond(s,x,y,h,rim);
        if (rim!=base) diamond(s,x,y,h-1,base);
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

// Grade the track to a shared height at each join. Round overlapping
// footprints have no end caps, even where the road changes direction.
static void iso_track(DisplaySurface *s, const MiniBombersGame *g,
    int x, int y, int h, int col, int row, int light, unsigned key)
{
    int ends[2]={0,1}, dx[2], dy[2];
    track_ends(g,col,row,ends);
    const int elevation=terrace(col,row,h,g->level);
    for (int k=0; k<2; k++)
    {
        const int u=track_dirs[ends[k]][0], v=track_dirs[ends[k]][1];
        dx[k]=(u-v)*h;
        dy[k]=(u+v)*h+elevation-terrace(col+u,row+v,h,g->level);
    }
    const int n=2*h, area=n*n;
    // A little ambient light keeps adjacent sections readable across
    // lantern shadows. Merge the brush footprints into horizontal spans.
    const int ambient=66+light/2;
    const DisplayColor dust=lit(137,113,80,ambient);
    const DisplayColor grain=lit(168,139,92,ambient);
    const DisplayColor rut=lit(105,88,68,ambient);
    const int radius=h>=10 ? 7 : h==8 ? 5 : 4;
    enum { PAD=14 }; // half a tile plus the steepest terrace and brush
    int8_t left[2*PAD+1], right[2*PAD+1];
    memset(left,127,sizeof(left));
    memset(right,-127,sizeof(right));
    for (int i=0; i<=n; i++)
    {
        const int a=(n-i)*(n-i), b=i*i;
        const int cx=(a*dx[0]+b*dx[1])/area;
        const int cy=(a*dy[0]+b*dy[1])/(2*area);
        for (int j=-radius/2; j<=radius/2; j++)
        {
            const int w=radius-3*j*j/radius;
            const int line=PAD+cy+j;
            if ((unsigned)line>=sizeof(left)) continue;
            if (cx-w<left[line]) left[line]=cx-w;
            if (cx+w>right[line]) right[line]=cx+w;
        }
    }
    for (int i=0; i<=2*PAD; i++)
        if (left[i]<=right[i])
            display_fill_rectangle(s,x+left[i],y+i-PAD,right[i]-left[i]+1,1,dust);
    // A few uneven pebbles within the strip, away from its joins.
    for (int i=0; i<5; i++)
    {
        const unsigned bits=key>>(5*i);
        const int t=h/2+(int)(bits%h), a=(n-t)*(n-t), b=t*t;
        const int cx=x+(a*dx[0]+b*dx[1])/area;
        const int cy=y+(a*dy[0]+b*dy[1])/(2*area);
        display_fill_rectangle(s,cx+(int)((bits>>3)%radius)-radius/2,
            cy+(int)((bits>>5)%3)-1,1+(bits&1),1,bits&4 ? grain : rut);
    }
}

static void iso_tile(DisplaySurface *s, const MineView *view,
    int x, int y, int h, int col, int row, int light, unsigned frame)
{
    const MiniBombersGame *g=view->game;
    const MiniBombersTile tile = view_tile(view,col,row);
    if (tile==MINI_BOMBERS_STREAM && (col==0 || col==MINI_BOMBERS_COLUMNS-1))
    {
        const int dir=col==0 ? -1 : 1;
        water_surface(s,g,x,y,h,col,row,true,frame);
        water_surface(s,g,x+dir*2*h,y+dir*h,h,col+dir,row,true,frame);
        return;
    }
    const unsigned key = scenery(col,row,g->level);
    const bool rock = tile == MINI_BOMBERS_ROCK || tile == MINI_BOMBERS_SEALED;
    const unsigned lamp = rock ? lamp_face(view,col,row,key) : 0;
    if (lamp || tile == MINI_BOMBERS_CAMPFIRE) light = 160 + 2*flicker(frame+key);
    unsigned seed = (unsigned)col*2654435761u ^ (unsigned)row*2246822519u;
    const int soil = ((col + row/3)/6 + (row + col/4)/5) % 3;
    const bool dirt = tile == MINI_BOMBERS_DIRT || tile == MINI_BOMBERS_HIDDEN_EXIT || tile == MINI_BOMBERS_CRACK;
    const int rise = relief(view, col, row, h);
    // Cull the long lower fringe of the projected viewport. A waterfall
    // may start on a taller neighbour, so keep its original clipping.
    if (y-rise-3*h >= s->height && tile != MINI_BOMBERS_FALL_POOL) return;
    const int level_y = rise + terrace(col,row,h,g->level);
    // Extend exposed faces below the top to bridge the steepest terrace step.
    const int depth = rise + (2*h+2)/3;
    if (rock)
    {
        const bool fade=cave_front(view,col,row);
        const unsigned vein=rock_vein(col,row,g->level);
        rock_face(s,x,y,h,rise,key,vein,light,
            rock_at(view,col-1,row) || rock_at(view,col,row+1),
            rock_at(view,col+1,row) || rock_at(view,col,row-1),fade ? ROCK_FRONT : ROCK_SOLID);
        if (fade)
        {
            // Keep a single continuous course along the cutaway.
            retaining_wall(s,x,y,h,h/2,3,0,key,vein,light<130 ? 130 : light);
            return;
        }
        cave_wall(s,x+h/2,y-rise+h/2,h,key);
        if ((key>>16)%3 == 0) vegetation(s,x-h,y-rise+h/4,h,key,light,true);
        const unsigned faces=workings(view,col,row);
        if (faces) retaining_wall(s,x,y,h,rise,faces,lamp,key,vein,light);
        if (lamp)
        {
            const int scale=h>=10 ? 2 : 1;
            const int height=rise>=12*scale ? 7*scale : 5*scale;
            wall_lamp(s,x+(lamp==2 ? h : -h),y+h/2-height,scale,frame+key);
        }
        return;
    }
    if (dirt)
        cliff_faces(s,x,y-rise,h,depth,key,light);
    else
    {
        const uint16_t left_wire = __builtin_bswap16(lit(47,39,35,light));
        const uint16_t right_wire = __builtin_bswap16(lit(23,21,28,light));
        for (int i = 0; i < h; i++)
        {
            const int top = y+i-rise;
            iso_column(s,x-2*h+2*i,top,depth,left_wire,left_wire);
            iso_column(s,x+2*h-2*i-2,top,depth,right_wire,right_wire);
        }
    }
    y -= rise;
    if (mini_bombers_deep_water(tile) || tile==MINI_BOMBERS_BRIDGE)
    {
        water_surface(s,g,x,y,h,col,row,true,frame);
        if (tile==MINI_BOMBERS_BRIDGE) bridge_deck(s,x,y,h,light,true);
        if (tile==MINI_BOMBERS_FALL_POOL && mini_bombers_game_is_revealed(g,col,row-1))
            pool(s,x,y,h,true,tile,frame+key,relief(view,col,row-1,h)+terrace(col,row-1,h,g->level));
        return;
    }
    const int v = (int)(seed >> 30);
    const DisplayColor rim = dirt ? lit(168,108,57,light) : lit(46,42,43,light);
    const DisplayColor base = dirt ? lit(138+v-9*soil,77+v+4*soil,46+v,light) : lit(76+v,67+v,60+v,light);
    const DisplayColor shade = dirt ? lit(89,49,30,light) : lit(51,46,46,light);
    const bool road = tile == MINI_BOMBERS_TARMAC;
    const bool inside = x >= 2*h && x+2*h <= s->width && y >= h && y+h <= s->height;
    tile_top(s,x,y,h,base,base,inside);
    // Stable world-space chips, cracks and small ore veins.
#if APP_ENABLE_SMP
    // The native tile geometry and stride are fixed. Cache only the scatter
    // pattern, so each frame can still change its palette and lighting.
    if (inside && h == 11 && s->width == 480)
    {
        const unsigned cell = row*MINI_BOMBERS_COLUMNS+col+1;
        ChipPattern *pattern = &terrain.pattern[(col+17*row)%CHIP_SLOTS];
        if (pattern->cell != cell)
        {
            pattern->cell = cell;
            for (int i=0; i<CHIP_COUNT; i++)
            {
                seed = seed * 1664525u + 1013904223u;
                const int dy = (int)((seed >> 16) % 17) - 9;
                const int span = 2*(10-abs(dy));
                const int dx = (int)((seed >> 8) % (2*span-2)) - span;
                pattern->offsets[i] = (dy*480+dx)*4 + (int)(seed&3);
            }
        }
        const uint16_t dark = __builtin_bswap16(shade), edge = __builtin_bswap16(rim);
        uint16_t *centre = s->pixels+y*480+x;
        for (int i=0; i<CHIP_COUNT; i++)
        {
            const int code = pattern->offsets[i];
            uint16_t *p = centre + ((code & ~3)/4);
            for (int j=0; j<1+(code&3); j++) p[j] = dark;
            if (i%3 == 0) p[-480] = p[1-480] = edge;
        }
    }
    else
#endif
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
    // Project the silhouettes of the two uphill neighbours onto this surface.
    for (int side = 0; side < 2; side++)
    {
        const int u = col - (side == 0), vrow = row - (side == 1);
        const int drop = relief(view, u, vrow, h) + terrace(u,vrow,h,g->level)
            - level_y;
        // A shallow slope within one patch should read as continuous ground.
        if (drop <= h/3) continue;
        const int length = drop > 2*h ? h : (drop+1)/2;
        for (int i = 0; i < h; i++)
        {
            const int edge = side ? x+2*i : x-2*i-2;
            const int width = length < h-i ? length : h-i;
            iso_column(s,edge,y-h+i,width,__builtin_bswap16(RGB565(13,11,18)),
                __builtin_bswap16(lit(28,24,32,light)));
        }
        if ((dirt || tile==MINI_BOMBERS_FLOOR || tile==MINI_BOMBERS_BARE) && rock_at(view,u,vrow))
            scree(s,x,y,h,side,key^(side*2246822519u),rock_vein(u,vrow,g->level),light);
    }
    if (road) iso_track(s,g,x,y,h,col,row,light,key);
    if (tile == MINI_BOMBERS_PUDDLE)
        pool(s,x,y,h,true,tile,frame+key,0);
    if (mini_bombers_cave_door(g,col,row,tile))
        draw_portal(s,x-h/3,y+rise+h/3,h,true,tile==MINI_BOMBERS_CRACK);
    else if (dirt || tile == MINI_BOMBERS_FLOOR || tile==MINI_BOMBERS_FUNGUS ||
        mini_bombers_mud(tile) || tile==MINI_BOMBERS_RELIC)
        cave_detail(s,x,y,h,tile,key,light,true,frame);
    const unsigned ash = mini_bombers_scorch(g->tiles[row][col]);
    if (ash) scorch_ground(s,g,col,row,x,y,h,true,key,ash);
    if (tile == MINI_BOMBERS_CAMPFIRE || tile == MINI_BOMBERS_CHARRED_LOGS)
        campfire(s,x,y,h,frame+key,tile==MINI_BOMBERS_CHARRED_LOGS);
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

// Keep the playfield, camera and TNT overlay on the same projection.
static int tile_unit(const DisplaySurface *s, bool iso)
{
    if (s->height==135) return iso ? 8 : 10;
    if (s->height>=300) return iso ? 11 : 12;
    return iso ? 6 : 8;
}

static int ranger_size(int h)
{
    return h>=10 ? 32 : h==8 ? 22 : 16;
}

static void draw_ranger(const MiniBombersMiner *g, DisplaySurface *s,
    int cx, int cy, int h);

// Keep the hot terrain loop independent of wireless and UI flash fetches.
#if (APP_ENABLE_SMP || MINI_BOMBERS_POCKET) && defined(PICO_ON_DEVICE) && PICO_ON_DEVICE
__attribute__((section(".time_critical.iso_scene"),noinline))
#endif
static unsigned draw_isometric(const MineView *view, DisplaySurface *s,
    int hud, int h, int px, int py, unsigned frame, WaitForRows wait_rows)
{
    const MiniBombersGame *g=view->game;
    const int cx = s->width / 2;
    const int cy = (s->height + hud) / 2;
    unsigned heat = 0;
    // Save just the area behind the foreground, including the miner.
    // Composite once, even when several cliffs overlap.
    uint16_t behind[40*40];
    const int radius = (ranger_size(h)*5+7)/8;
    const int width = radius*2;
    const int origin = (cy-radius*9/5)*s->width + cx-radius;
    const int player_row = g->miner.player_x + g->miner.player_y;
    bool saved = false;
#if APP_ENABLE_SMP || MINI_BOMBERS_POCKET
    prepare_terrain(h,g->level);
#endif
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
    // A row mask rejects all nine neighbour probes when no visible light
    // is nearby. Refresh from the snapshot so digging and fog take effect
    // immediately. Only three of the 96 columns are queried per tile.
    uint32_t lamps[MINI_BOMBERS_ROWS][3] = {0};
    // Bound the light search by the projected viewport plus one cell on
    // every side. A distant revealed tile cannot light a visible neighbour.
    // Neighbours can shift both sum and difference by two. Include the
    // renderer's vertical overhang and one half-diamond at each edge.
    const int min_sum=(hud-oy)/h-4, max_sum=(s->height-oy)/h+13;
    const int min_diff=-ox/(2*h)-3, max_diff=(s->width-ox)/(2*h)+3;
    for (int row=0; row<MINI_BOMBERS_ROWS; row++)
    {
        const int lo=min_sum-row > min_diff+row ? min_sum-row : min_diff+row;
        const int hi=max_sum-row < max_diff+row ? max_sum-row : max_diff+row;
        if (hi<lo || hi<0 || lo>=MINI_BOMBERS_COLUMNS) continue;
        const int end=hi<MINI_BOMBERS_COLUMNS ? hi/8 : MINI_BOMBERS_COLUMNS/8-1;
        for (int byte=lo>0 ? lo/8 : 0; byte<=end; byte++)
        {
            unsigned bits = g->revealed[row*(MINI_BOMBERS_COLUMNS/8)+byte];
            while (bits)
            {
                const int col = 8*byte+__builtin_ctz(bits);
                bits &= bits-1;
                const int t = view_tile(view,col,row);
                if (t == MINI_BOMBERS_CAMPFIRE || t==MINI_BOMBERS_RELIC ||
                    (t==MINI_BOMBERS_FUNGUS && (scenery(col,row,g->level)&3)==0) ||
                    ((t==MINI_BOMBERS_ROCK || t==MINI_BOMBERS_SEALED) && lamp_face(view,col,row,scenery(col,row,g->level))))
                    lamps[row][col/32] |= 1u << (col%32);
            }
        }
    }
    int cleared = 0;
    const DisplayColor dark = RGB565(6,9,17);
    // Paint back to front. On each diagonal x+y is constant and x-y
    // advances by two. Skip entire rows and columns outside the viewport.
    for (int sum = 0; sum <= MINI_BOMBERS_COLUMNS + MINI_BOMBERS_ROWS - 2; sum++)
    {
        const int baseline = oy + sum*h;
        if (baseline + 2*h < hud) continue;
        if (baseline - 11*h >= s->height) break;
        // A diagonal can reach below its baseline through cliffs, the
        // miner's pickaxe or a moving enemy. Release and clear only new rows.
        int end = baseline + 3*h;
        if (end > s->height) end = s->height;
        if (end > cleared)
        {
            if (wait_rows) wait_rows(end);
            display_fill_rectangle(s,0,cleared,s->width,end-cleared,dark);
            cleared = end;
        }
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
                const int lo = col ? col-1 : 0;
                const int hi = col+1 < MINI_BOMBERS_COLUMNS ? col+1 : col;
                for (int j = row ? row-1 : 0; j <= row+1 && j < MINI_BOMBERS_ROWS && light < 120; j++)
                {
                    if (!(lamps[j][lo/32] | lamps[j][hi/32])) continue;
                    for (int i=lo; i<=hi; i++)
                        if (lamps[j][i/32] & (1u << (i%32)))
                        {
                            const int glow = 96 + 2*flicker(frame+scenery(i,j,g->level));
                            if (glow > light) light = glow;
                        }
                }
            }
            iso_tile(s, view, x, y, h, col, row, light, frame);
            if (under_roof(view,col,row)) continue;
            if (cave_ceiling(view,col,row))
            {
                const unsigned key=scenery(col,row,g->level);
                const int rise=ridge_height(view,col,row,h);
                rock_face(s,x,y,h,rise,key,rock_vein(col,row,g->level),light,
                    true,true,ROCK_CEILING);
            }
            for (int i = 0; i < MINI_BOMBERS_MAX_BOMBS; i++)
            {
                const MiniBombersBomb *b = &g->bombs[i];
                if (b->active && b->x == col && b->y == row)
                    draw_bomb(s, b, x-h, y-2*h+2, 2*h);
            }
            const unsigned ticks = g->flame_count ? mini_bombers_flame_ticks(g,col,row) : 0;
            if (ticks)
            {
                if (ticks > heat && x+h > 0 && x-h < s->width &&
                    y+h > hud && y-2*h+3 < s->height) heat = ticks;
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
        if (g->coop && sum == p->player_x+p->player_y && !under_roof(view,p->player_x,p->player_y))
            draw_ranger(p,s,ally_x,ally_y,h);
        if (sum == player_row)
        {
            draw_ranger(&g->miner,s,cx,cy,h);
            for (int j = 0; j < width; j++)
                memcpy(behind+j*width,s->pixels+origin+j*s->width,width*sizeof(uint16_t));
            saved = true;
        }
    }
    if (wait_rows) wait_rows(s->height);
    if (cleared < s->height)
        display_fill_rectangle(s,0,cleared,s->width,s->height-cleared,dark);
    if (!saved) return heat;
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
    const int height = ranger_size(h);
    if (g->coop)
    {
        draw_ally_pointer(s,hud,p,cx,cy-height/2,ally_x,ally_y-height/2);
        if (!under_roof(view,p->player_x,p->player_y))
            bomb_warning(s,g,p,ally_x,ally_y-height,hud);
    }
    bomb_warning(s,g,&g->miner,cx,cy-height,hud);
    return heat;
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
    const int size=ranger_size(h);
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
            // Scale source pixel boundaries together so fractional zoom
            // leaves no gaps. Mirror around the same foot position.
            const int left=i*size/16, right=(i+1)*size/16;
            const int top=j*size/16, bottom=(j+1)*size/16;
            display_fill_rectangle(s,cx+lean*size/16+(east ? left-size/2 : size/2-right),
                cy+top-size+(1-lift+strike)*size/16,right-left,bottom-top,color);
        }
    }
    draw_pickaxe(s,g,cx,cy-7*size/16,size);
}

static void arena_text(DisplaySurface *s, int y, const char *text, DisplayColor color)
{
    const DisplayFont font = s->width >= 400 ? DISPLAY_FONT_COMPACT : DISPLAY_FONT_SMALL;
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
        if (!state->context->analog_stick)
        {
            const DisplayColor bg=RGB565(12,15,23);
            centered(s,35,line,DISPLAY_FONT_LARGE,DISPLAY_COLOR_WHITE,bg);
            if (a->editing)
            {
                const int glyph=display_text_width("0",DISPLAY_FONT_LARGE);
                const int left=(s->width-display_text_width(line,DISPLAY_FONT_LARGE))/2;
                display_fill_rectangle(s,left+(6+a->digit)*glyph,60,glyph,3,cyan);
                centered(s,68,"Up/down to change",DISPLAY_FONT_COMPACT,cyan,bg);
                if (PEER_PIN_DIGITS>1)
                    centered(s,87,"LEFT/RIGHT  Select digit",DISPLAY_FONT_SMALL,cyan,bg);
                centered(s,s->height-24,"A Join     B Back",DISPLAY_FONT_COMPACT,gold,bg);
            }
            else
            {
                const char *msg="Starting Wi-Fi";
                if (a->busy) msg="Wi-Fi busy";
                else switch (a->link.status)
                {
                    case PEER_SEARCHING: msg="Searching for host"; break;
                    case PEER_JOINING: msg="Connecting"; break;
                    case PEER_WAITING: msg="Waiting for player"; break;
                    case PEER_LINKED: msg="Opening team shop"; break;
                    case PEER_FAILED: msg="Check host and PIN"; break;
                    default: break;
                }
                centered(s,69,msg,DISPLAY_FONT_COMPACT,cyan,bg);
                if (a->link.room)
                {
                    snprintf(line,sizeof(line),"MB-%04u",a->link.room);
                    centered(s,91,line,DISPLAY_FONT_SMALL,DISPLAY_COLOR_WHITE,bg);
                }
                centered(s,s->height-24,"B Back",DISPLAY_FONT_COMPACT,gold,bg);
            }
            return;
        }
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
                case PEER_LINKED: msg = "OPENING TEAM SHOP"; break;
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

// Overlay the charge's footprint after the foreground, including any
// extra corner the miner must be able to pass through in a diagonal shaft.
static void draw_tnt_path(DisplaySurface *s, const MiniBombersGame *g, bool iso,
    int hud, int px, int py, const BlastCell *cells, unsigned count, bool armed)
{
    const int h=tile_unit(s,iso);
    const int ox=iso ? s->width/2-(px-py)*2*h/256 :
        h/2-camera_axis(px*h/256,h,MINI_BOMBERS_COLUMNS,s->width);
    const int oy=iso ? (s->height+hud)/2-projected_walk_y(px,py,h,g->level) :
        hud+h/2-camera_axis(py*h/256,h,MINI_BOMBERS_ROWS,s->height-hud);
    for (unsigned i=0; i<count; i++)
    {
        const int col=cells[i].x, row=cells[i].y;
        if (!mini_bombers_game_is_revealed(g,col,row)) continue;
        const int x=ox+(iso ? (col-row)*2*h : col*h);
        const int y=oy+(iso ? (col+row)*h-terrace(col,row,h,g->level)-h/2 : row*h);
        const int r=armed ? 1 : iso ? h/2 : h/3;
        if (y-r-1<hud) continue;
        const DisplayColor c=armed ? RGB565(255,87,38) : RGB565(255,207,69);
        for (int j=-r-1; j<=r+1; j++)
        {
            const int w=r+1-abs(j);
            display_fill_rectangle(s,x-w,y+j,2*w+1,1,RGB565(39,14,10));
            if (w) display_fill_rectangle(s,x-w+1,y+j,2*w-1,1,c);
        }
        if (!armed) display_fill_rectangle(s,x-1,y-1,3,3,RGB565(110,44,12));
    }
}

static uint32_t render_view(const MiniBombersAppState *state,
    DisplaySurface *surface, bool iso, WaitForRows wait_rows)
{
    if (wait_rows && ((state->menu.page && state->menu.page!=MENU_TNT) || state->help_visible || state->shop_visible ||
        (state->multiplayer && (!state->arena.playing || state->arena.shopping))))
        wait_rows(surface->height);
    if (state->menu.page && state->menu.page!=MENU_TNT)
    {
        if (state->menu.page == MENU_HELP)
            draw_help(surface,iso,false,true,state->help_page);
        else
            mine_menu_draw(&state->menu,surface,&state->game,iso,
                state->multiplayer && state->arena.stalled);
        return 0;
    }
    if (state->multiplayer && !state->arena.playing)
    {
        draw_arena(state,surface);
        return 0;
    }
    if (!state->multiplayer && state->help_visible)
    {
        const NetworkServiceApi *net = state->context->network;
        draw_help(surface,iso,net && net->peer_start,false,state->help_page);
        return 0;
    }
    if (state->shop_visible || (state->multiplayer && state->arena.shopping))
    {
        draw_shop(surface, state);
        if (state->multiplayer && state->arena.stalled)
            draw_center_message(surface,state->arena.link.status == PEER_WAITING ?
            "NO PACKETS" : "SYNCING",surface->height==135 ? "B  Leave" : "BTN2 LEAVE");
        return 0;
    }
    const MiniBombersGame *game = &state->game;
    const bool large = surface->height >= 300;
    const int hud_height = large ? 40 : 27;
    const int px = game->miner.player_x*256 + game->miner.offset_x;
    const int py = game->miner.player_y*256 + game->miner.offset_y;
    const unsigned frame = state->scenery_ms / 90;
    MineView view;
    prepare_view(&view,game);
    const int unit=tile_unit(surface,iso);
    const unsigned heat = iso ?
        draw_isometric(&view, surface, hud_height, unit, px, py, frame, wait_rows) :
        draw_top_down(&view, surface, hud_height, unit, px, py, frame, wait_rows);

    for (int i=0; i<MINI_BOMBERS_MAX_BOMBS; i++)
    {
        const MiniBombersBomb *b=&game->bombs[i];
        if (!b->active || !b->aim || under_roof(&view,b->x,b->y)) continue;
        BlastCell cells[MINI_BOMBERS_TNT_CELLS];
        unsigned count=mini_bombers_tnt_path(game,b->x,b->y,b->aim,cells);
        draw_tnt_path(surface,game,iso,hud_height,px,py,cells,count,true);
    }
    display_fill_rectangle(
        surface, 0, 0, surface->width, hud_height, RGB565(22, 27, 34));
    const bool pocket=surface->height==135;
    if (iso && !pocket)
    {
        display_fill_rectangle(surface, 0, hud_height-3, surface->width, 3, RGB565(97,56,30));
        display_fill_rectangle(surface, 0, hud_height-3, surface->width, 1, RGB565(221,173,85));
        for (int x = 12; x < surface->width; x += 24)
            diamond(surface, x, hud_height-2, 2, RGB565(250,203,106));
    }
    char status[80];
    if (state->menu.page==MENU_TNT)
    {
        const unsigned dir=grid_aim(state,iso);
        BlastCell cells[MINI_BOMBERS_TNT_CELLS];
        const int mx=game->miner.player_x, my=game->miner.player_y;
        const unsigned count=mini_bombers_tnt_path(game,mx,my,dir,cells);
        draw_tnt_path(surface,game,iso,hud_height,px,py,cells,count,false);
        static const char *const names[]={"","UP","UP-RIGHT","RIGHT","DOWN-RIGHT","DOWN","DOWN-LEFT","LEFT","UP-LEFT"};
        const bool available=mini_bombers_can_plant(game);
        snprintf(status,sizeof(status),"TNT x%u   %s   %s",game->miner.tnt,names[state->aim],
            !available ? "BOMB BUSY" : !count ? "BLOCKED" : large ? "1.5s FUSE" : "1.5s");
        display_draw_text_with_font(surface,6,pocket ? 1 : 3,status,
            large || pocket ? DISPLAY_FONT_SMALL : DISPLAY_FONT_TINY,
            count && available ? RGB565(255,203,75) : RGB565(255,99,66),RGB565(22,27,34));
        display_draw_text_with_font(surface,6,large ? 21 : pocket ? 14 : 15,
            pocket ? (available ? "L/R Aim    A Plant    B Cancel" : "B Cancel    Move or wait") :
            !available ? "BTN2 CANCEL   MOVE OR WAIT FOR BLAST" :
            "STICK AIM   BTN1 PLANT   BTN2 CANCEL",
            pocket ? DISPLAY_FONT_SMALL : DISPLAY_FONT_TINY,DISPLAY_COLOR_WHITE,RGB565(22,27,34));
    }
    else if (pocket)
    {
        const DisplayColor bg=RGB565(22,27,34);
        const DisplayColor accent=!game->coop ? RGB565(255,207,98) :
            game->miner.id ? RGB565(87,224,255) : RGB565(255,139,112);
        if (game->coop)
            snprintf(status,sizeof(status),"%s  L%u  Team %u  $%lu",
                game->miner.id ? "Blue" : "Red",game->level,game->lives,(unsigned long)game->cash);
        else
            snprintf(status,sizeof(status),"L%u Lives %u $%lu Gems %u Foes %u",
                game->level,game->lives,(unsigned long)game->cash,
                game->treasures_remaining,game->enemies_remaining);
        if (strlen(status)>33)
            snprintf(status,sizeof(status),"L%u HP%u $%lu G%u F%u",game->level,game->lives,
                (unsigned long)game->cash,game->treasures_remaining,game->enemies_remaining);
        display_draw_text_with_font(surface,4,1,status,DISPLAY_FONT_SMALL,accent,bg);
        if (game->coop)
        {
            const int dx=game->partner.player_x-game->miner.player_x;
            const int dy=game->partner.player_y-game->miner.player_y;
            snprintf(status,sizeof(status),"Ally %+d,%+d  Gems %u  TNT %u",
                iso ? dx-dy : dx,iso ? dx+dy : dy,game->treasures_remaining,game->miner.tnt);
        }
        else
            snprintf(status,sizeof(status),"Range %u Fuse %u.%02us Bombs %u TNT %u",
                game->blast_radius,game->bomb_fuse_ms/1000,(game->bomb_fuse_ms%1000)/10,
                game->bomb_capacity,game->miner.tnt);
        display_draw_text_with_font(surface,4,14,status,DISPLAY_FONT_SMALL,DISPLAY_COLOR_WHITE,bg);
    }
    else if (game->coop)
    {
        const int dx = game->partner.player_x-game->miner.player_x;
        const int dy = game->partner.player_y-game->miner.player_y;
        snprintf(status,sizeof(status),"%s  L%u  TEAM:%u  $%lu  GEMS:%u",
            game->miner.id ? "BLUE" : "RED",game->level,game->lives,
            (unsigned long)game->cash,game->treasures_remaining);
        display_draw_text_with_font(surface,4,3,status,large ? DISPLAY_FONT_SMALL : DISPLAY_FONT_TINY,
            game->miner.id ? RGB565(68,224,255) : RGB565(255,129,100),RGB565(22,27,34));
        snprintf(status,sizeof(status),"ALLY %+d,%+d   BTN1 BOMB   BTN2 MAP",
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
            "BLAST:%u  FUSE:%u.%02us  BOMBS:%u  BTN1 BOMB  BTN2 MAP",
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
            "BLAST:%u FUSE:%ums BOMBS:%u BTN2 TNT x%u",
            game->blast_radius, game->bomb_fuse_ms, game->bomb_capacity,game->miner.tnt);
        display_draw_text_with_font(
            surface, 3, 15, status, DISPLAY_FONT_TINY,
            RGB565(183, 194, 200), RGB565(22, 27, 34));
    }

    if (large && state->menu.page!=MENU_TNT && game->status==MINI_BOMBERS_PLAYING)
    {
        const int x=surface->width-166;
        const DisplayColor bg=RGB565(65,36,26);
        snprintf(status,sizeof(status),"TNT x%u",game->miner.tnt);
        display_fill_rectangle(surface,x,18,76,17,bg);
        display_draw_text_with_font(surface,x+14,20,status,DISPLAY_FONT_SMALL,
            game->miner.tnt ? RGB565(255,209,93) : RGB565(159,151,143),bg);
        display_draw_text_with_font(surface,x+101,20,"BOMB",DISPLAY_FONT_SMALL,
            DISPLAY_COLOR_WHITE,RGB565(22,27,34));
    }
    if (game->coop && state->arena.stalled)
        draw_center_message(surface,state->arena.link.status == PEER_WAITING ?
            "NO PACKETS" : "SYNCING",pocket ? "B  Menu" : "BTN2 MENU");
    else if (game->coop && game->status != MINI_BOMBERS_PLAYING)
    {
        draw_center_message(surface,game->status == MINI_BOMBERS_WON ? "MINE CLEARED!" : "TEAM OUT OF LIVES",
            state->arena.host ? (pocket ? "A  Continue" : "BTN1 CONTINUE") : "WAITING FOR HOST");
    }
    else if (game->status == MINI_BOMBERS_WON)
    {
        draw_center_message(surface, "MINE CLEARED!", pocket ? "A  Next level" : "BTN1: NEXT LEVEL");
    }
    else if (game->status == MINI_BOMBERS_LOST)
    {
        draw_center_message(surface, "OUT OF LIVES", pocket ? "A  Try again" : "BTN1 TO TRY AGAIN");
    }

    // Strongest visible flame wins, including late chain reactions. Four
    // 90 ms flame stages fade from warm yellow through orange to embers.
    static const uint32_t glow[] = {0, 0x040000, 0x0c0200, 0x1a0800, 0x281804};
    _Static_assert(sizeof(glow)/sizeof(*glow) == MINI_BOMBERS_FLAME_TICKS+1,
        "LED palette must match the flame lifetime");
    if (game->status != MINI_BOMBERS_PLAYING || (game->coop && state->arena.stalled))
        return 0;
    return glow[heat];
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
    if (copy->multiplayer && !copy->menu.page) arena_preview(&copy->arena,&copy->game);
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
    render_view(state, surface, false, NULL);
}

static uint32_t mini_bombers_rows(const void *state, DisplaySurface *surface, WaitForRows wait_rows)
{
    return render_view(state, surface, false, wait_rows);
}

static void iso_render(const void *state, DisplaySurface *surface)
{
    render_view(state, surface, true, NULL);
}

static uint32_t iso_rows(const void *state, DisplaySurface *surface, WaitForRows wait_rows)
{
    return render_view(state, surface, true, wait_rows);
}

const Application mini_bombers_iso_application = {
    .name = "Mini Bombers ISO",
    .required_capabilities = APP_CAP_DISPLAY | APP_CAP_INPUT,
    .state_size = sizeof(MiniBombersAppState),
    .state_policy = APP_STATE_TRANSIENT,
    .start = mini_bombers_start,
    .stop = stop_game,
    .capture_render = capture_game,
    .handle_event = iso_handle_event,
    .update = iso_update,
    .render = iso_render,
    .render_rows = iso_rows,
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
    .render_rows = mini_bombers_rows,
};
