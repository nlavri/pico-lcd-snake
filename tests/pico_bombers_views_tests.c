#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "pico_bombers_app.h"
#include "pico_bombers_game.h"
#include "platform/network.h"

#include "platform/mine_save.h"

static MineSave saves[2];
static unsigned writes[2];
static uint8_t legacy;
uint8_t platform_mine_region(void) { return legacy; }
bool platform_mine_load(bool coop,MineSave *out)
{
    *out=saves[coop];
    return out->lives!=0;
}
bool platform_mine_save(bool coop,const MineSave *save)
{
    saves[coop]=*save;
    ++writes[coop];
    return true;
}

static int starts, stops;
static bool start_peer(bool host)
{
    assert(host == (starts % 2 == 0));
    starts++;
    return true;
}
static void stop_peer(void) { stops++; }

uint16_t display_font_height(DisplayFont font) { (void)font; return 16; }

static void check_pairing(const Application *app)
{
    const NetworkServiceApi net = {
        .peer_start=start_peer,.peer_stop=stop_peer};
    AppContext context = {.network=&net,.analog_stick=true,.display_width=480,.display_height=320};
    void *state = calloc(1,app->state_size);
    assert(app->start(state,&context));
    max_align_t unused[2];
    assert(!app->capture_render(state,unused,sizeof(unused)));
    for (int i=0;i<2;i++)
    {
        const InputEvent side={.button=i ? INPUT_RIGHT : INPUT_LEFT,.action=INPUT_PRESSED};
        assert(app->handle_event(state,&side)==APP_RESULT_CONTINUE && starts==stops);
        for (int j=0;j<=i;j++)
            app->handle_event(state,&(InputEvent){.button=INPUT_DOWN,.action=INPUT_PRESSED});
        app->handle_event(state,&(InputEvent){.button=INPUT_CLICK,.action=INPUT_PRESSED});
        assert(starts==stops+1);
        app->handle_event(state,&(InputEvent){.button=INPUT_B,.action=INPUT_PRESSED});
        assert(starts==stops);
    }
    app->stop(state);
    assert(starts==stops);
    free(state);
}

static uint32_t seed;
uint32_t platform_random_u32(void)
{
    seed = seed * 1664525u + 1013904223u;
    return seed;
}

void display_clear(DisplaySurface *s, DisplayColor c)
{
    display_fill_rectangle(s, 0, 0, s->width, s->height, c);
}

// Host test exercises the real terrain and sprite primitives without board fonts.
static const char *wanted_label;
static bool found_label;
void display_draw_text_with_font(DisplaySurface *s, uint16_t x, uint16_t y,
    const char *t, DisplayFont f, DisplayColor a, DisplayColor b)
{
    (void)s; (void)x; (void)y; (void)f; (void)a; (void)b;
    if (wanted_label && !strcmp(t,wanted_label)) found_label=true;
}
uint16_t display_text_width(const char *t, DisplayFont f)
{
    (void)f;
    return (uint16_t)(strlen(t) * 6);
}
void display_draw_rectangle(DisplaySurface *s, uint16_t x, uint16_t y,
    uint16_t u, uint16_t v, DisplayColor c, uint8_t w)
{
    (void)s; (void)x; (void)y; (void)u; (void)v; (void)c; (void)w;
}

static void check_views(uint16_t width, uint16_t height)
{
    const Application *views[] = {&pico_bombers_application, &pico_bombers_iso_application};
    AppContext context = {.display_width = width, .display_height = height};
    const size_t size = views[0]->state_size;
    assert(size == views[1]->state_size && size <= 8192);
    const size_t bytes = (size_t)width * height * sizeof(uint16_t);
    void *states[2];
    DisplaySurface surfaces[2];
    for (int i = 0; i < 2; i++)
    {
        seed = 1;
        states[i] = calloc(1, size);
        surfaces[i] = (DisplaySurface){malloc(bytes), width, height};
        assert(views[i]->start(states[i], &context));
        PicoBombersGame *game = states[i];
        game->miner.player_x=game->miner.player_y=1;
        for (int j=1;j<=6;j++)
            for (int k=1;k<=6;k++) game->tiles[j][k]=PICO_BOMBERS_FLOOR;
        memset(game->revealed,255,sizeof(game->revealed));
        game->tiles[1][3] = PICO_BOMBERS_TREASURE;
    }
    const InputButton buttons[] = {INPUT_A, INPUT_B, INPUT_RIGHT, INPUT_A, INPUT_DOWN};
    for (size_t k = 0; k < sizeof(buttons)/sizeof(buttons[0]); k++)
    {
        const InputEvent event = {.button = buttons[k], .action = INPUT_PRESSED};
        for (int i = 0; i < 2; i++)
        {
            views[i]->handle_event(states[i], &event);
            views[i]->update(states[i], 60);
            views[i]->render(states[i], &surfaces[i]);
        }
        if (k < 2) assert(memcmp(states[0], states[1], size) == 0);
        if (k == 2)
        {
            const PicoBombersGame *top = states[0], *iso = states[1];
            assert(top->miner.offset_x > 0 && top->miner.offset_y == 0);
            assert(iso->miner.offset_x > 0 && iso->miner.offset_y < 0);
        }
        if (k == 1)
        {
            for (int i = 0; i < 2; i++)
            {
                PicoBombersGame *game = states[i];
                void *before = malloc(bytes);
                memcpy(before,surfaces[i].pixels,bytes);
                game->tiles[1][3] = PICO_BOMBERS_FLOOR;
                views[i]->render(states[i], &surfaces[i]);
                assert(memcmp(before,surfaces[i].pixels,bytes) != 0);
                game->tiles[1][3] = PICO_BOMBERS_TREASURE;
                for (int col=1; col<=5; col++) game->tiles[2][col]=PICO_BOMBERS_STREAM;
                views[i]->render(states[i], &surfaces[i]);
                memcpy(before,surfaces[i].pixels,bytes);
                assert(views[i]->update(states[i], 90) == APP_RESULT_REDRAW);
                views[i]->render(states[i], &surfaces[i]);
                assert(memcmp(before,surfaces[i].pixels,bytes) != 0);
                for (int col=1; col<=5; col++) game->tiles[2][col]=PICO_BOMBERS_FLOOR;
                const InputEvent pause = {.button = INPUT_B, .action = INPUT_PRESSED};
                views[i]->handle_event(states[i], &pause);
                assert(views[i]->update(states[i], 90) == APP_RESULT_CONTINUE);
                views[i]->handle_event(states[i], &pause);
                free(before);
            }
        }
        if (k >= 1) assert(memcmp(surfaces[0].pixels, surfaces[1].pixels, bytes) != 0);
    }
    for (int i = 0; i < 2; i++)
    {
        PicoBombersGame *game = states[i];
        const InputEvent release = {.button=INPUT_RIGHT, .action=INPUT_RELEASED};
        const InputEvent down = {.button=INPUT_DOWN, .action=INPUT_RELEASED};
        views[i]->handle_event(states[i], &release);
        views[i]->handle_event(states[i], &down);
        game->enemy_elapsed_ms = 0;
        game->enemy_step_ms = 5000;
        game->bombs[0].active = false;
        game->tiles[2][3] = PICO_BOMBERS_FLOOR;
        // Isolate the sprite from torch and water animation.
        memset(game->revealed, 0, sizeof(game->revealed));
        const int cell = 2*PICO_BOMBERS_COLUMNS + 3;
        game->revealed[cell/8] = 1u << (cell%8);
        void *before = malloc(bytes);
        for (int kind = 0; kind < PB_ENEMY_KINDS; kind++)
        {
            game->enemies[0] = (PicoBombersEnemy){.alive=true,.x=3,.y=2,.kind=kind};
            views[i]->render(states[i], &surfaces[i]);
            memcpy(before,surfaces[i].pixels,bytes);
            views[i]->update(states[i], kind == PB_BAT ? 90 : 180);
            views[i]->render(states[i], &surfaces[i]);
            assert(memcmp(before,surfaces[i].pixels,bytes) != 0);
        }
        game->enemies[0].alive = false;
        game->miner.dig_ms = 165;
        views[i]->render(states[i], &surfaces[i]);
        memcpy(before,surfaces[i].pixels,bytes);
        game->miner.dig_ms = 55;
        views[i]->render(states[i], &surfaces[i]);
        assert(memcmp(before,surfaces[i].pixels,bytes) != 0);
        game->miner.dig_ms = 0;
        views[i]->render(states[i], &surfaces[i]);
        assert(memcmp(before,surfaces[i].pixels,bytes) != 0);
        game->tiles[2][3] = PICO_BOMBERS_FALL_POOL;
        game->tiles[1][3] = PICO_BOMBERS_ROCK;
        game->revealed[(cell-PICO_BOMBERS_COLUMNS)/8] |= 1u << (cell%8);
        views[i]->render(states[i], &surfaces[i]);
        memcpy(before,surfaces[i].pixels,bytes);
        views[i]->update(states[i],90);
        views[i]->render(states[i], &surfaces[i]);
        assert(memcmp(before,surfaces[i].pixels,bytes) != 0);
        if (i == 1)
        {
            game->miner.player_x = game->miner.player_y = 1;
            game->miner.offset_x = game->miner.offset_y = 0;
            memset(game->revealed,0,sizeof(game->revealed));
            views[i]->render(states[i], &surfaces[i]);
            memcpy(before,surfaces[i].pixels,bytes);
            const int front = 2*PICO_BOMBERS_COLUMNS+2;
            // Exercise a high ridge. An isolated boulder is low enough
            // that the sprite can be entirely above its silhouette.
            game->tiles[1][2] = game->tiles[3][2] = PICO_BOMBERS_ROCK;
            game->tiles[2][1] = game->tiles[2][3] = PICO_BOMBERS_ROCK;
            game->tiles[2][2] = PICO_BOMBERS_ROCK;
            game->revealed[front/8] = 1u << (front%8);
            views[i]->render(states[i], &surfaces[i]);
            const int center = (height+(height >= 300 ? 40 : 27))/2;
            // A single dark boot pixel can match the rock after RGB565
            // rounding. Check the overlap across the sprite, then change
            // the coat to prove the miner still shows through the cliff.
            const int sprite=height>=300 ? 32 : height==135 ? 22 : 16;
            int changed = 0, visible = 0;
            for (int pass=0; pass<2; pass++)
            {
                for (int j=sprite/8; j<sprite*10/16; j++)
                    for (int k=-sprite/4; k<sprite/4; k++)
                    {
                        const int index = (center-j)*width + width/2+k;
                        if (((uint16_t *)before)[index] == surfaces[i].pixels[index]) continue;
                        if (pass) visible++;
                        else changed++;
                    }
                if (!pass)
                {
                    memcpy(before,surfaces[i].pixels,bytes);
                    game->miner.id ^= 1;
                    views[i]->render(states[i], &surfaces[i]);
                }
            }
            assert(changed >= sprite/2 && visible >= sprite/8);
        }
        free(before);
        free(states[i]);
        free(surfaces[i].pixels);
    }
}

static AppResult press(const Application *app, void *state, InputButton button, int x, int y)
{
    const InputEvent e = {.button=button,.action=INPUT_PRESSED,.x=x,.y=y};
    return app->handle_event(state,&e);
}

static bool shows(const Application *app,void *state,DisplaySurface *screen,const char *label)
{
    wanted_label=label;
    found_label=false;
    app->render(state,screen);
    wanted_label=NULL;
    return found_label;
}

static void check_inventory(const Application *app,bool iso)
{
    AppContext ctx={.display_width=480,.display_height=320,.analog_stick=true};
    DisplaySurface screen={calloc(480*320,2),480,320};
    void *state=calloc(1,app->state_size);
    assert(app->start(state,&ctx));
    assert(!strcmp(app->name,iso ? "Pico Bombers ISO" : "Pico Bombers"));
    assert(shows(app,state,&screen,app->name));
    press(app,state,INPUT_CLICK,0,0);
    press(app,state,INPUT_B,0,0);
    PicoBombersGame *g=state;
    assert(shows(app,state,&screen,"TNT x2"));
    assert(shows(app,state,&screen,"Armor 0"));
    assert(shows(app,state,&screen,"Boots --"));
    press(app,state,INPUT_TOUCH,348,25);
    assert(shows(app,state,&screen,"TNT") && shows(app,state,&screen,"x2"));
    press(app,state,INPUT_B,0,0);
    g->miner.kit=(PicoBombersKit){.boots=1,.lantern=1,.armor=2,.cluster=4};
    assert(shows(app,state,&screen,"Armor 2"));
    assert(shows(app,state,&screen,"Boots On") && shows(app,state,&screen,"Lamp On"));
    press(app,state,INPUT_TOUCH,348,25);
    assert(shows(app,state,&screen,"Armor 2/2   Boots On   Lantern On"));
    assert(shows(app,state,&screen,"x4"));
    press(app,state,INPUT_B,0,0);
    memset(g->enemies,0,sizeof(g->enemies));
    g->miner.player_x=g->miner.player_y=20;
    g->tiles[20][20]=PICO_BOMBERS_FLOOR;
    g->tiles[20][21]=PICO_BOMBERS_TREASURE;
    ctx.stick_x=1900;
    ctx.stick_y=iso ? 950 : 0;
    app->update(state,100);
    assert(shows(app,state,&screen,"Gem  +$100"));
    ctx.stick_x=ctx.stick_y=0;
    app->update(state,2200);
    assert(!shows(app,state,&screen,"Gem  +$100"));
    press(app,state,INPUT_B,0,0);
    press(app,state,INPUT_TOUCH,337,274);
    assert(shows(app,state,&screen,"Recent pickups") && shows(app,state,&screen,"Gem  +$100"));
    press(app,state,INPUT_B,0,0);
    assert(shows(app,state,&screen,"LOOT"));
    free(screen.pixels);
    free(state);
}

static void check_weapons(const Application *app, bool iso, bool small)
{
    AppContext ctx={.display_width=small ? 240 : 480,.display_height=small ? 135 : 320,
        .analog_stick=!small};
    void *state=calloc(1,app->state_size);
    assert(app->start(state,&ctx));
    PicoBombersGame *g=state;
    press(app,state,INPUT_CLICK,0,0);
    press(app,state,INPUT_B,0,0);
    g->level=4; // Flat first river basin for the TNT marker fixture.
    g->miner.player_x=g->miner.player_y=10;
    memset(g->revealed,255,sizeof(g->revealed));
    for (int y=6; y<=14; y++)
        for (int x=6; x<=14; x++) g->tiles[y][x]=PICO_BOMBERS_FLOOR;
    if (small)
    {
        press(app,state,INPUT_CLICK,0,0);
        press(app,state,INPUT_CLICK,0,0);
        assert(!g->bombs[0].active && g->miner.tnt==2);
        press(app,state,INPUT_CLICK,0,0);
        press(app,state,INPUT_RIGHT,0,0);
    }
    else
    {
        press(app,state,INPUT_TOUCH,348,25);
        press(app,state,INPUT_B,0,0);
        assert(!g->bombs[0].active && g->miner.tnt==2);
        press(app,state,INPUT_B,0,0);
        press(app,state,INPUT_RIGHT,0,0);
        press(app,state,INPUT_RIGHT,0,0);
        press(app,state,INPUT_CLICK,0,0);
        press(app,state,INPUT_CLICK,0,0); // Select TNT from the full-size Kit.
        ctx.stick_x=ctx.stick_y=1650;
    }
    app->update(state,60);
    assert(!g->miner.offset_x && !g->miner.offset_y);
    DisplaySurface screen={calloc(ctx.display_width*ctx.display_height,2),ctx.display_width,ctx.display_height};
    app->render(state,&screen);
    // The first cell lies one step down-right on the flat valley floor.
    // At 12 pixels per tile, column 10 now centres the top-down camera.
    const int first=iso ? 85*240+136 : (81+12)*240+120+12;
    if (small) assert(screen.pixels[first]==__builtin_bswap16(0x6961));
    if (small && !iso)
    {
        // Check the farthest preview cell at both vertical limits, then
        // restore the southeast aim for the placement test below.
        for (int i=0;i<3;i++) press(app,state,INPUT_LEFT,0,0);
        app->render(state,&screen);
        assert(screen.pixels[(81-4*12)*240+120]==__builtin_bswap16(0x6961));
        for (int i=0;i<4;i++) press(app,state,INPUT_RIGHT,0,0);
        app->render(state,&screen);
        assert(screen.pixels[(81+4*12)*240+120]==__builtin_bswap16(0x6961));
        press(app,state,INPUT_LEFT,0,0);
    }
    press(app,state,small ? INPUT_A : INPUT_CLICK,0,0);
    assert(g->bombs[0].active && g->bombs[0].aim==(iso ? 3 : 4) && g->miner.tnt==1);
    app->render(state,&screen);
    if (small) assert(screen.pixels[first]==__builtin_bswap16(0xfaa4));
    g->bombs[0].active=false;
    press(app,state,small ? INPUT_A : INPUT_CLICK,0,0);
    assert(g->bombs[0].active && !g->bombs[0].aim && g->miner.tnt==1);
    g->bombs[0].active=false;
    g->miner.kit.remote=1;
    for (int row=1;row<=2;row++)
    {
        if (small) press(app,state,INPUT_CLICK,0,0);
        else press(app,state,INPUT_TOUCH,348,25);
        app->render(state,&screen);
        if (small)
        {
            for (int i=0;i<row;i++) press(app,state,INPUT_DOWN,0,0);
            press(app,state,INPUT_A,0,0);
        }
        else press(app,state,INPUT_TOUCH,80,54+38*row);
        assert(pb_has_remote(g)==(row==1));
    }
    assert(g->bombs[0].fuse_ms==1 && !g->miner.kit.remote);
    free(screen.pixels);
    free(state);
}

static void check_map(const Application *app, int w, int h)
{
    AppContext context = {.display_width=w,.display_height=h,.analog_stick=true,.stick_x=1800};
    const int k = w/240, bottom = h-20*k;
    const size_t bytes = w*h*sizeof(uint16_t);
    DisplaySurface screen = {calloc(w*h,2),w,h};
    void *state = calloc(1,app->state_size);
    void *before = malloc(bytes);
    assert(app->start(state,&context));
    press(app,state,INPUT_A,0,0);
    press(app,state,INPUT_B,0,0);
    press(app,state,INPUT_A,0,0);
    PicoBombersGame *g = state;
    assert(g->bombs[0].active);
    const PicoBombersGame paused = *g;
    press(app,state,INPUT_B,0,0);
    assert(app->update(state,2000)==APP_RESULT_CONTINUE);
    assert(!memcmp(&paused,g,sizeof(paused)));

    // Each entrance stays hidden until its own tile is explored. Its icon
    // stays identical through opening the door and collecting the chest.
    int gates=0;
    for (int y=2; y<PICO_BOMBERS_ROWS; ++y)
        for (int x=0; x<PICO_BOMBERS_COLUMNS-1; ++x)
        {
            if (g->tiles[y][x]!=PICO_BOMBERS_CRACK) continue;
            gates++;
            const bool iso=app==&pico_bombers_iso_application;
            const int cx=87*k+(iso ? (x-y-16)*k : (3*x+1)*k/2-72*k);
            const int cy=(h-21*k)/2+(iso ? (x+y)*k/2 : (5*y+2)*k/4)-40*k;
            const int post=cy*w+cx-3*k;
            const uint16_t orange=__builtin_bswap16(0xfb84);
            assert(!pico_bombers_game_is_revealed(g,x,y));
            app->render(state,&screen);
            assert(screen.pixels[post]!=orange && screen.pixels[post+6*k]!=orange);
            memcpy(before,screen.pixels,bytes);
            g->tiles[y][x]=PICO_BOMBERS_FLOOR;
            app->render(state,&screen);
            assert(!memcmp(before,screen.pixels,bytes));

            g->tiles[y][x]=PICO_BOMBERS_CRACK;
            const int door=y*PICO_BOMBERS_COLUMNS+x;
            g->revealed[door/8] |= 1u << (door%8);
            app->render(state,&screen);
            assert(screen.pixels[post]==orange && screen.pixels[post+6*k]==orange);
            memcpy(before,screen.pixels,bytes);
            g->tiles[y][x]=PICO_BOMBERS_FLOOR;
            const int chest=(y-2)*PICO_BOMBERS_COLUMNS+x+1;
            g->revealed[chest/8] |= 1u << (chest%8);
            for (int taken=0; taken<2; ++taken)
            {
                g->tiles[y-2][x+1]=taken ? PICO_BOMBERS_FLOOR : PICO_BOMBERS_RELIC;
                app->render(state,&screen);
                for (int j=-4*k; j<=4*k; ++j)
                {
                    const int start=(cy+j)*w+cx-4*k;
                    assert(!memcmp((uint16_t *)before+start,screen.pixels+start,
                        (8*k+1)*sizeof(uint16_t)));
                }
            }
            *g=paused;
        }
    assert(gates==2);
    // Other unknown tiles are indistinguishable and dug-out exits appear only
    // after discovery. A buried exit is the same colour as ordinary dirt.
    const int cell = 25*PICO_BOMBERS_COLUMNS+40;
    for (int known=0; known<2; known++)
    {
        if (known) g->revealed[cell/8] |= 1u << (cell%8);
        g->tiles[25][40] = PICO_BOMBERS_DIRT;
        app->render(state,&screen);
        memcpy(before,screen.pixels,bytes);
        g->tiles[25][40] = PICO_BOMBERS_HIDDEN_EXIT;
        app->render(state,&screen);
        assert(!memcmp(before,screen.pixels,bytes));
        g->tiles[25][40] = PICO_BOMBERS_OPEN_EXIT;
        app->render(state,&screen);
        assert((memcmp(before,screen.pixels,bytes)!=0)==known);
        g->tiles[25][40] = PICO_BOMBERS_BRIDGE;
        app->render(state,&screen);
        assert((memcmp(before,screen.pixels,bytes)!=0)==known);
    }
    // Open Controls, back out, then double-tap Leave. The second tap
    // must cancel the prompt. A press on Resume returns to the same game.
    press(app,state,INPUT_RIGHT,0,0);
    press(app,state,INPUT_A,0,0);
    app->render(state,&screen);
    assert(press(app,state,INPUT_B,0,0)==APP_RESULT_REDRAW);
    assert(press(app,state,INPUT_TOUCH,w-32*k,bottom)==APP_RESULT_REDRAW);
    app->render(state,&screen);
    assert(press(app,state,INPUT_TOUCH,w-32*k,bottom)==APP_RESULT_REDRAW);
    assert(press(app,state,INPUT_TOUCH,32*k,bottom)==APP_RESULT_REDRAW);
    app->update(state,90);
    assert(g->bombs[0].fuse_ms < paused.bombs[0].fuse_ms);
    press(app,state,INPUT_B,0,0);
    press(app,state,INPUT_LEFT,0,0);
    press(app,state,INPUT_CLICK,0,0);
    press(app,state,INPUT_LEFT,0,0);
    assert(press(app,state,INPUT_A,0,0)==APP_RESULT_HOME);
    app->stop(state);
    free(before);
    free(state);
    free(screen.pixels);
}

static int current;
static PeerSnapshot links[2];
static void exchange(const uint8_t *out, PeerSnapshot *in, bool urgent)
{
    (void)urgent;
    if (out) memcpy(links[1-current].bytes,out,PEER_BYTES);
    if (in) *in = links[current];
}

// The display primitives store RGB565 in wire order, even on the host.
static void check_ally_pointer(const Application *app, void *state, DisplaySurface *screen, bool iso)
{
    PicoBombersGame *g = state;
    const uint16_t tint = g->partner.id ? 0x36bf : 0xfa46;
    const int hud = screen->height >= 300 ? 40 : 27;
    const int width = screen->width, height = screen->height;
    const int inset = height >= 300 ? 14 : 7;
    const int cx = width/2, cy = (height+hud)/2;
    // At the four edges, between them, and back in the viewport.
    const int cases[][4] = {
        {iso ? 20 : 32, iso ? -20 : 0, width-inset, cy},
        {iso ? -20 : -32, iso ? 20 : 0, inset, cy},
        {iso ? -20 : 0, -20, cx, hud+inset},
        {iso ? 20 : 0, 20, cx, height-inset},
        {32, iso ? -8 : 10, width-inset, cy+(width/2-inset)*3/10},
        {iso ? 1 : 0, iso ? 2 : 1, -1, -1},
    };
    g->miner.player_x = 48;
    g->miner.player_y = 32;
    g->miner.offset_x = g->miner.offset_y = 0;
    g->partner.offset_x = g->partner.offset_y = 0;
    memset(g->revealed,0,sizeof(g->revealed));
    for (size_t n=0; n<sizeof(cases)/sizeof(cases[0]); n++)
    {
        g->partner.player_x = 48+cases[n][0];
        g->partner.player_y = 32+cases[n][1];
        app->render(state,screen);
        const uint8_t *pixels = (const uint8_t *)screen->pixels;
        int count = 0;
        for (int y=0;y<height;y++)
            for (int x=0;x<width;x++)
            {
                if (x>=2*inset && x<width-2*inset && y>=hud+2*inset && y<height-2*inset)
                    continue;
                const int i = 2*(y*width+x);
                if ((pixels[i]*256+pixels[i+1]) != tint) continue;
                assert(y>=hud && cases[n][2] >= 0);
                assert(abs(x-cases[n][2]) <= inset);
                // Isometric terrain changes the projected vertical position.
                assert(abs(y-cases[n][3]) <= (iso ? 4*inset : inset));
                count++;
            }
        if (cases[n][2] < 0) assert(count==0);
        else assert(count>=8);
    }
    if (!iso)
    {
        // Near spawn the camera is clamped in both axes. The ally lies
        // directly to the right of the miner, far above the screen centre.
        g->miner.player_x = g->miner.player_y = g->partner.player_y = 2;
        g->partner.player_x = 80;
        app->render(state,screen);
        const int y = hud+5*(height>=300 ? 12 : 8)/2;
        const int i = 2*(y*width+width-inset);
        const uint8_t *pixels = (const uint8_t *)screen->pixels;
        assert(pixels[i]*256+pixels[i+1] == tint);
    }
}

// A step across the riverbank changes the tile address halfway through.
// The same world position must project to exactly the same screen pixels.
static void check_ally_height(void)
{
    const Application *app = &pico_bombers_iso_application;
    void *state = calloc(1,app->state_size);
    assert(pico_bombers_prepare_benchmark(state,app->state_size));
    PicoBombersGame *g = state;
    memset(g->revealed,0,sizeof(g->revealed));
    g->miner.player_x = 5;
    g->miner.player_y = 5;
    g->partner.player_x = 7;
    for (int scale=1; scale<=2; scale++)
    {
        const size_t bytes = 240*160*scale*scale*sizeof(uint16_t);
        DisplaySurface s = {malloc(bytes),240*scale,160*scale};
        void *before = malloc(bytes);
        for (int id=0; id<2; id++)
        {
            g->miner.id = id;
            g->partner.id = !id;
            g->partner.player_y = 4;
            g->partner.offset_y = 128;
            app->render(state,&s);
            memcpy(before,s.pixels,bytes);
            g->partner.player_y = 5;
            g->partner.offset_y = -128;
            app->render(state,&s);
            assert(memcmp(before,s.pixels,bytes)==0);
            g->partner.offset_y = 0;
            app->render(state,&s);
            assert(memcmp(before,s.pixels,bytes)!=0);
        }
        free(before);
        free(s.pixels);
    }
    free(state);
}

static void check_pocket_menu(const Application *app)
{
    const NetworkServiceApi net={.peer_start=start_peer,.peer_stop=stop_peer,
        .peer_exchange=exchange};
    AppContext ctx={.network=&net,.display_width=240,.display_height=135};
    void *state=calloc(1,app->state_size);
    DisplaySurface screen={calloc(240*135,2),240,135};
    PicoBombersStats stats;
    assert(app->start(state,&ctx));
    for (int i=0; i<5; i++)
    {
        app->render(state,&screen);
        assert(press(app,state,INPUT_DOWN,0,0)==APP_RESULT_REDRAW);
        assert(!pico_bombers_stats(state,&stats));
    }
    assert(press(app,state,INPUT_LEFT,0,0)==APP_RESULT_CONTINUE);
    press(app,state,INPUT_A,0,0);
    assert(pico_bombers_stats(state,&stats) && stats.host);
    app->render(state,&screen);
    press(app,state,INPUT_B,0,0);
    assert(press(app,state,INPUT_RIGHT,0,0)==APP_RESULT_CONTINUE);
    press(app,state,INPUT_DOWN,0,0);
    press(app,state,INPUT_DOWN,0,0);
    press(app,state,INPUT_CLICK,0,0);
    app->render(state,&screen);
    assert(pico_bombers_stats(state,&stats) && !stats.host);
    assert(starts==stops+1);
    press(app,state,INPUT_B,0,0);
    assert(!pico_bombers_stats(state,&stats));
    press(app,state,INPUT_A,0,0);
    app->render(state,&screen);
    press(app,state,INPUT_B,0,0);
    press(app,state,INPUT_B,0,0);
    press(app,state,INPUT_RIGHT,0,0);
    press(app,state,INPUT_A,0,0);
    for (int i=0; i<4; i++)
    {
        assert(press(app,state,INPUT_UP,0,0)==APP_RESULT_REDRAW);
        app->render(state,&screen);
    }
    press(app,state,INPUT_B,0,0);
    press(app,state,INPUT_B,0,0);
    press(app,state,INPUT_A,0,0);
    assert(((PicoBombersGame *)state)->bombs[0].active);
    app->stop(state);
    free(screen.pixels);
    free(state);
}

static void check_coop(bool digital_guest)
{
    const NetworkServiceApi net = {.peer_start=start_peer,.peer_stop=stop_peer,.peer_exchange=exchange};
    AppContext context = {.network=&net,.analog_stick=true,.display_width=480,.display_height=320};
    AppContext pocket={.network=&net,.display_width=240,.display_height=135};
    const Application *apps[] = {&pico_bombers_application,&pico_bombers_iso_application};
    void *states[2];
    DisplaySurface screen = {calloc(480*320,sizeof(uint16_t)),480,320};
    for (int i=0;i<2;i++)
    {
        links[i] = (PeerSnapshot){.status=PEER_LINKED,.room=4381};
        states[i] = calloc(1,apps[i]->state_size);
        assert(apps[i]->start(states[i],digital_guest && i ? &pocket : &context));
        for (int j=0;j<=i;j++) press(apps[i],states[i],INPUT_DOWN,0,0);
        press(apps[i],states[i],INPUT_A,0,0);
    }
    for (int tick=0;tick<75;tick++)
    {
        for (current=0;current<2;current++)
        {
            const Application *app = apps[current];
            void *state = states[current];
            if (tick==6 && current==1)
            {
                const InputEvent tap = {.button=digital_guest ? INPUT_A : INPUT_TOUCH,
                    .action=INPUT_PRESSED,.x=100,.y=110};
                app->handle_event(state,&tap);
            }
            if (tick==8)
            {
                const InputEvent ready = {.button=INPUT_B,.action=INPUT_PRESSED};
                app->handle_event(state,&ready);
            }
            if (tick==20)
            {
                const InputEvent hold = {.button=INPUT_RIGHT,.action=INPUT_REPEAT};
                assert(app->handle_event(state,&hold)==APP_RESULT_CONTINUE);
            }
            if (digital_guest && current==1)
            {
                if (tick==26 || tick==44) press(app,state,INPUT_RIGHT,0,0);
                if (tick==47) app->handle_event(state,&(InputEvent){
                    .button=INPUT_RIGHT,.action=INPUT_RELEASED});
            }
            if (tick==28 && current==1) press(app,state,INPUT_B,0,0);
            if (tick>=28 && tick<40 && current==1)
            {
                PicoBombersStats stats;
                assert(pico_bombers_stats(state,&stats) && !strcmp(stats.phase,"map"));
                context.stick_x = 1900;
            }
            else context.stick_x = 0;
            if (tick==40 && current==1) press(app,state,INPUT_B,0,0);
            if (tick==3)
            {
                PicoBombersStats stats;
                assert(pico_bombers_stats(state,&stats) && !strcmp(stats.phase,"shop"));
                assert(((PicoBombersGame *)state)->cash==500);
            }
            if (tick==15)
            {
                const InputEvent press = {.button=INPUT_A,.action=INPUT_PRESSED};
                app->handle_event(state,&press);
            }
            app->update(state,33);
            if (tick>=28 && tick<40 && current==1)
                assert(links[0].bytes[12]==0 && links[0].bytes[13]==0);
            if (digital_guest && current==1 && tick>=26)
            {
                const bool moving=tick<28 || (tick>=44 && tick<47);
                assert(links[0].bytes[12]==(moving ? 1900/16 : 0));
                assert(links[0].bytes[13]==0);
            }
            if (tick%4==0)
            {
                max_align_t snapshot[8192/sizeof(max_align_t)];
                const bool captured = app->capture_render(state,snapshot,sizeof(snapshot));
                if (tick>=12) assert(captured);
                if (captured)
                {
                    assert(!app->capture_render(state,snapshot,app->state_size-1));
                    const PicoBombersGame *copy = (const PicoBombersGame *)snapshot;
                    assert(!copy->random_context && !copy->random_source);
                    PicoBombersGame *live = state;
                    const int x = live->miner.player_x;
                    live->miner.player_x++;
                    assert(copy->miner.player_x==x);
                    app->render(snapshot,&screen);
                    live->miner.player_x = x;
                }
                else app->render(state,&screen);
            }
            if (tick==24)
            {
                // Both miners stand on bombs. Removing them must change
                // pixels outside the ground tiles, above the ISO miner or
                // beside the top-down miner near the HUD.
                PicoBombersGame *g = state;
                assert(g->bombs[0].active && g->bombs[1].active);
                uint16_t *before = malloc(480*320*sizeof(*before));
                memcpy(before,screen.pixels,480*320*sizeof(*before));
                g->bombs[0].active = g->bombs[1].active = false;
                app->render(state,&screen);
                // Project the variable spawn using the clamped 12px camera.
                int cx=12*g->miner.player_x+6, cy=12*g->miner.player_y+6;
                if (cx>240) cx=cx>96*12-240 ? cx-(96*12-480) : 240;
                if (cy>140) cy=cy>64*12-140 ? cy-(64*12-280) : 140;
                const int x=current ? 234 : cx-6, y=current ? 124 : cy+40-6-24;
                int changed = 0;
                for (int j=y;j<y+20;j++)
                    for (int i=x;i<x+14;i++)
                        changed += before[j*480+i] != screen.pixels[j*480+i];
                assert(changed > 20);
                free(before);
                g->bombs[0].active = g->bombs[1].active = true;
            }
        }
    }
    for (int i=0;i<2;i++)
    {
        const PicoBombersGame *game = states[i];
        assert(game->coop && game->miner.id==i && game->lives==4 && game->blast_radius==3);
        check_ally_pointer(apps[i],states[i],&screen,i==1);
        DisplaySurface small = {screen.pixels,240,160};
        check_ally_pointer(apps[i],states[i],&small,i==1);
        apps[i]->stop(states[i]);
        free(states[i]);
    }
    free(screen.pixels);
    assert(starts==stops);
}

// Stand in for a slow DMA reader. Until a row is handed over, its previous
// pixels must survive every step of the ordered render.
static DisplaySurface fenced;
static unsigned released;
static void release_rows(unsigned end)
{
    assert(end >= released && end <= fenced.height);
    for (unsigned i=released*fenced.width; i<end*fenced.width; i++)
        assert(fenced.pixels[i] == 0x55aa);
    released = end;
}

static void check_cave_view(const Application *app, int width, int height)
{
    void *state=calloc(1,app->state_size);
    AppContext context={.display_width=width,.display_height=height};
    assert(app->start(state,&context));
    press(app,state,INPUT_A,0,0);
    press(app,state,INPUT_B,0,0);
    PicoBombersGame *g=state;
    int x=0,y=0;
    for (int row=1; row<PICO_BOMBERS_ROWS-1 && !x; row++)
        for (int col=1; col<PICO_BOMBERS_COLUMNS-1; col++)
            if (g->tiles[row][col]==PICO_BOMBERS_CRACK) { x=col; y=row; break; }
    assert(x && y);
    const int pixels=width*height;
    DisplaySurface full={calloc(pixels,2),width,height};
    fenced=(DisplaySurface){calloc(pixels,2),width,height};
    g->miner.player_x=x-1;
    g->miner.player_y=y;
    memset(g->revealed,0,sizeof(g->revealed));
    assert(pico_bombers_game_move(g,PICO_BOMBERS_DIRECTION_RIGHT));
    // The camera crosses the room, then clips it at either edge.
    for (int i=-1; i<=5; i++)
    {
        g->miner.player_x=x+(i<0 ? -6 : i==5 ? 7 : i);
        g->miner.player_y=y-(i<0 ? 0 : i%3);
        released=0;
        for (int j=0; j<pixels; j++) fenced.pixels[j]=0x55aa;
        app->render_rows(state,&fenced,release_rows);
        assert(released==fenced.height);
        app->render(state,&full);
        assert(!memcmp(full.pixels,fenced.pixels,pixels*2));
    }
    // Looking from the apron, opening a door must leave the entire roof
    // intact, even with a teammate inside. Compare against actual sealed
    // stone at the same camera position, without changing the open door.
    g->miner.player_x=x-1;
    g->miner.player_y=y;
    g->coop=true;
    g->partner=g->miner;
    g->partner.id=1;
    g->partner.player_x=x+1;
    g->partner.player_y=y-2;
    PicoBombersGame original=*g;
    app->render(state,&full);
    assert(!memcmp(&original,g,sizeof(original)));
    g->partner.player_x=x+2;
    app->render(state,&fenced);
    assert(!memcmp(full.pixels,fenced.pixels,pixels*2));
    g->coop=false;
    app->render(state,&full);
    for (int j=1; j<=PICO_BOMBERS_CAVE_DEPTH; j++)
        for (int i=-PICO_BOMBERS_CAVE_HALF_WIDTH; i<=PICO_BOMBERS_CAVE_HALF_WIDTH; i++)
            g->tiles[y-j][x+1+i]=PICO_BOMBERS_SEALED;
    app->render(state,&fenced);
    assert(!memcmp(full.pixels,fenced.pixels,pixels*2));
    *g=original;
    // After looting the chest, walk in, out and back in. The far colony
    // affects the picture only while the local miner is under the roof.
    g->tiles[y-2][x+1]=PICO_BOMBERS_FLOOR;
    assert(g->tiles[y-1][x+3]==PICO_BOMBERS_FUNGUS);
    for (int step=0; step<5; step++)
    {
        const bool inside=step%2;
        if (step) assert(pico_bombers_game_move(g,inside ?
            PICO_BOMBERS_DIRECTION_RIGHT : PICO_BOMBERS_DIRECTION_LEFT));
        app->render(state,&full);
        g->tiles[y-1][x+3]=PICO_BOMBERS_FLOOR;
        app->render(state,&fenced);
        int changed=0;
        for (int j=0; j<pixels; j++) changed+=fenced.pixels[j]!=full.pixels[j];
        assert(inside ? changed>=12 : changed==0);
        g->tiles[y-1][x+3]=PICO_BOMBERS_FUNGUS;
    }
    free(full.pixels);
    free(fenced.pixels);
    free(state);
}

static void check_row_ownership(unsigned width, unsigned height)
{
    const Application *views[] = {&pico_bombers_application,&pico_bombers_iso_application};
    max_align_t snapshot[8192/sizeof(max_align_t)];
    assert(pico_bombers_prepare_benchmark(snapshot,sizeof(snapshot)));
    PicoBombersGame *g = (void *)snapshot;
    const unsigned pixels = width*height;
    DisplaySurface full = {calloc(pixels,2),width,height};
    fenced = (DisplaySurface){calloc(pixels,2),width,height};
    for (int n=0; n<48; n++)
    {
        g->miner.player_x = 1+n*11%94;
        g->miner.player_y = 1+n*7%62;
        g->miner.offset_x = n*37%256-128;
        g->miner.offset_y = n*61%256-128;
        g->miner.dig_ms = 1+n*5%165;
        g->miner.facing_y = 1;
        g->partner = g->miner;
        g->partner.id = 1;
        g->partner.player_x++;
        g->bombs[0] = (PicoBombersBomb){400,g->miner.player_x,g->miner.player_y,true,0};
        // Exercise scorch clipping and row ownership at viewport edges.
        for (int dy=-8; dy<=8; dy+=2)
            for (int dx=-10; dx<=10; dx+=2)
            {
                const int x=g->miner.player_x+dx, y=g->miner.player_y+dy;
                if (x<=0 || x>=PICO_BOMBERS_COLUMNS-1 || y<=0 || y>=PICO_BOMBERS_ROWS-1) continue;
                g->tiles[y][x]=(dx ? PICO_BOMBERS_BARE : PICO_BOMBERS_CHARRED_LOGS) |
                    ((n%7+1)*PICO_BOMBERS_SCORCH_STEP);
            }
        g->flame_count = 1;
        g->flames[0] = (PicoBombersFlame){g->miner.player_y*PICO_BOMBERS_COLUMNS+g->miner.player_x,3};
        for (int i=0; i<2; i++)
        {
            released = 0;
            for (unsigned j=0; j<pixels; j++) fenced.pixels[j] = 0x55aa;
            views[i]->render_rows(snapshot,&fenced,release_rows);
            assert(released == fenced.height);
            views[i]->render(snapshot,&full);
            assert(!memcmp(full.pixels,fenced.pixels,pixels*2));
        }
    }
    free(fenced.pixels);
    free(full.pixels);
}

static void check_exit_clue(const Application *app, int w, int h)
{
    AppContext context={.display_width=w,.display_height=h};
    void *state=calloc(1,app->state_size);
    assert(app->start(state,&context));
    press(app,state,INPUT_A,0,0);
    press(app,state,INPUT_B,0,0);
    PicoBombersGame *g=state;
    memset(g->tiles,PICO_BOMBERS_FLOOR,sizeof(g->tiles));
    memset(g->enemies,0,sizeof(g->enemies));
    memset(g->revealed,0,sizeof(g->revealed));
    g->miner.player_x=38;
    g->miner.player_y=g->exit_y=25;
    g->exit_x=40;
    const int cell=25*PICO_BOMBERS_COLUMNS+40;
    const int bytes=w*h*2;
    DisplaySurface a={calloc(w*h,2),w,h}, b={calloc(w*h,2),w,h};
    for (int known=0;known<2;++known)
    {
        if (known) g->revealed[cell/8]|=1u<<(cell%8);
        g->tiles[25][40]=PICO_BOMBERS_DIRT;
        app->render(state,&a);
        g->tiles[25][40]=PICO_BOMBERS_HIDDEN_EXIT;
        app->render(state,&b);
        int changed=0;
        for (int i=0;i<w*h;i++) changed+=a.pixels[i]!=b.pixels[i];
        assert(known ? changed>0 && changed<=40 : !changed);
    }
    // The survey still reveals the full marker without opening the exit.
    g->gems=24;
    app->render(state,&a);
    assert(g->tiles[25][40]==PICO_BOMBERS_HIDDEN_EXIT && memcmp(a.pixels,b.pixels,bytes));
    g->tiles[25][40]=PICO_BOMBERS_OPEN_EXIT;
    app->render(state,&b);
    assert(!memcmp(a.pixels,b.pixels,bytes));
    free(a.pixels);
    free(b.pixels);
    free(state);
}

static void check_scorch_fade(const Application *app, int w, int h)
{
    AppContext context = {.display_width=w,.display_height=h};
    void *state = calloc(1,app->state_size);
    assert(app->start(state,&context));
    press(app,state,INPUT_A,0,0);
    press(app,state,INPUT_B,0,0);
    PicoBombersGame *g = state;
    memset(g->tiles,PICO_BOMBERS_FLOOR,sizeof(g->tiles));
    memset(g->enemies,0,sizeof(g->enemies));
    memset(g->revealed,255,sizeof(g->revealed));
    g->miner.player_x=29;
    g->miner.player_y=25;
    g->tiles[25][32]=PICO_BOMBERS_CAMPFIRE;
    g->tiles[25][33]=PICO_BOMBERS_FUNGUS;
    g->tiles[24][32]=PICO_BOMBERS_MARSH;
    g->bombs[0]=(PicoBombersBomb){1,32,25,true,0};
    pico_bombers_game_update(g,1);
    pico_bombers_game_update(g,400);
    DisplaySurface fresh={calloc(w*h,2),w,h}, faded={calloc(w*h,2),w,h};
    assert(!app_render_frame(app,state,&fresh,NULL));
    press(app,state,INPUT_B,0,0);
    app->update(state,7000);
    assert(pico_bombers_scorch(g->tiles[25][32])==7);
    press(app,state,INPUT_B,0,0);
    pico_bombers_game_update(g,6000);
    assert(!app_render_frame(app,state,&faded,NULL));
    assert(memcmp(fresh.pixels,faded.pixels,w*h*2));
    // The logs remain visible after the temporary soot is gone.
    g->tiles[25][32]=PICO_BOMBERS_BARE;
    app->render(state,&fresh);
    assert(memcmp(fresh.pixels,faded.pixels,w*h*2));
    free(fresh.pixels);
    free(faded.pixels);
    free(state);
}

static void check_explosion_led(const Application *app)
{
    DisplaySurface surface = {calloc(480*320,2),480,320};
    AppContext context = {.display_width=480,.display_height=320};
    void *state = calloc(1,app->state_size);
    assert(app->start(state,&context));
    PicoBombersGame *g = state;
    const InputEvent ok = {.button=INPUT_CLICK,.action=INPUT_PRESSED};
    const InputEvent back = {.button=INPUT_B,.action=INPUT_PRESSED};
    assert(!app_render_frame(app,state,&surface,NULL)); // Help.
    app->handle_event(state,&ok);
    assert(!app_render_frame(app,state,&surface,NULL)); // Shop.
    app->handle_event(state,&back);
    assert(!app_render_frame(app,state,&surface,NULL));
    app->handle_event(state,&ok);
    assert(!app_render_frame(app,state,&surface,NULL)); // Burning fuse.
    pico_bombers_game_update(g,g->bomb_fuse_ms);
    const uint32_t flash = app_render_frame(app,state,&surface,NULL);
    assert(flash==0x281804); // Half-power peak on the EP-0172 RGB LED.
    app->handle_event(state,&back);
    assert(!app_render_frame(app,state,&surface,NULL)); // Pause during an explosion.
    app->handle_event(state,&back);
    assert(app_render_frame(app,state,&surface,NULL)==flash);
    uint32_t previous=flash;
    for (int i=1; i<=PICO_BOMBERS_FLAME_TICKS; i++)
    {
        pico_bombers_game_update(g,90);
        const uint32_t rgb=app_render_frame(app,state,&surface,NULL);
        assert(rgb < previous && (rgb!=0)==(i<PICO_BOMBERS_FLAME_TICKS));
        previous=rgb;
    }
    g->miner.player_x=g->miner.player_y=1;
    // A distant explosion in a fully explored mine stays dark locally.
    memset(g->revealed,255,sizeof(g->revealed));
    g->flame_count=1;
    g->flames[0]=(PicoBombersFlame){55*PICO_BOMBERS_COLUMNS+85,4};
    assert(!app_render_frame(app,state,&surface,NULL));
    g->flame_count=3;
    g->flames[1]=(PicoBombersFlame){PICO_BOMBERS_COLUMNS+1,1};
    g->flames[2]=(PicoBombersFlame){PICO_BOMBERS_COLUMNS+2,4};
    assert(app_render_frame(app,state,&surface,NULL)==flash);
    g->status=PICO_BOMBERS_LOST;
    assert(!app_render_frame(app,state,&surface,NULL));
    free(state);
    free(surface.pixels);
}

static void check_resume_team(void)
{
    const NetworkServiceApi net={.peer_start=start_peer,.peer_stop=stop_peer,.peer_exchange=exchange};
    AppContext ctx={.network=&net,.display_width=480,.display_height=320,.analog_stick=true};
    const Application *app=&pico_bombers_iso_application;
    PicoBombersGame *g[2];
    saves[1]=(MineSave){.cash=881,.lives=3,.radius=4,.capacity=3,.fuse_ms=1250,.level=6,.region=1};
    // Six choices with both saves present. Reach the bottom from Continue,
    // go back, then cancel host setup without starting a radio session.
    AppContext pocket={.network=&net,.display_width=240,.display_height=135};
    void *state=calloc(1,app->state_size);
    DisplaySurface screen={calloc(240*135,2),240,135};
    assert(app->start(state,&pocket));
    const int sessions=starts;
    press(app,state,INPUT_UP,0,0);
    app->render(state,&screen);
    press(app,state,INPUT_A,0,0);
    app->render(state,&screen);
    assert(press(app,state,INPUT_B,0,0)==APP_RESULT_REDRAW);
    for (int i=0;i<3;i++) press(app,state,INPUT_UP,0,0);
    press(app,state,INPUT_A,0,0);
    app->render(state,&screen);
    assert(press(app,state,INPUT_B,0,0)==APP_RESULT_REDRAW);
    press(app,state,INPUT_UP,0,0); // Back from host focuses Host, one above is New Game.
    press(app,state,INPUT_A,0,0);
    assert(starts==sessions && ((PicoBombersGame *)state)->level==1);
    app->stop(state);
    free(screen.pixels);
    free(state);
    for (int i=0;i<2;i++)
    {
        links[i]=(PeerSnapshot){.status=PEER_LINKED,.room=3720};
        g[i]=calloc(1,app->state_size);
        assert(app->start(g[i],&ctx));
        // Continue, New Game, Host Co-op, Join Co-op, Regions, Help.
        press(app,g[i],INPUT_TOUCH,240,i ? 182 : 148);
        if (!i) press(app,g[i],INPUT_CLICK,0,0);
    }
    for (int tick=0;tick<20;tick++)
        for (current=0;current<2;current++)
        {
            if (tick==7) press(app,g[current],INPUT_B,0,0);
            app->update(g[current],34);
        }
    for (int i=0;i<2;i++)
    {
        assert(g[i]->coop && g[i]->level==6 && g[i]->cash==881 && g[i]->lives==3 &&
            g[i]->blast_radius==4 && g[i]->bomb_fuse_ms==1250 && g[i]->bomb_capacity==3);
        g[i]->boss_hp=0;
        PicoBombersMiner *host=i ? &g[i]->partner : &g[i]->miner;
        g[i]->tiles[host->player_y][host->player_x]=PICO_BOMBERS_OPEN_EXIT;
    }
    current=0;
    press(app,g[0],INPUT_CLICK,0,0);
    app->update(g[0],34);
    assert(writes[1]==1 && saves[1].level==7 && saves[1].lives==5);
    // Advance before the guest has seen the winning turn.
    press(app,g[0],INPUT_CLICK,0,0);
    for (int tick=0;tick<8;tick++)
        for (current=0;current<2;current++) app->update(g[current],34);
    assert(writes[1]==2 && saves[1].level==7 && saves[1].lives==5 && saves[1].cash==881);
    assert(saves[0].level==4 && saves[0].cash==1234 && writes[0]==1);
    for (int i=0;i<2;i++)
    {
        assert(g[i]->level==7 && g[i]->lives==5);
        app->stop(g[i]);
        free(g[i]);
    }
}

int main(void)
{
    for (int small=0; small<2; small++)
    {
        check_weapons(&pico_bombers_application,false,small);
        check_weapons(&pico_bombers_iso_application,true,small);
    }
    check_inventory(&pico_bombers_application,false);
    check_inventory(&pico_bombers_iso_application,true);
    check_explosion_led(&pico_bombers_application);
    check_explosion_led(&pico_bombers_iso_application);
    const int sizes[][2] = {{480,320},{240,135},{240,160},{240,240}};
    for (int i=0; i<4; i++)
    {
        check_exit_clue(&pico_bombers_application,sizes[i][0],sizes[i][1]);
        check_exit_clue(&pico_bombers_iso_application,sizes[i][0],sizes[i][1]);
        check_scorch_fade(&pico_bombers_application,sizes[i][0],sizes[i][1]);
        check_scorch_fade(&pico_bombers_iso_application,sizes[i][0],sizes[i][1]);
        check_cave_view(&pico_bombers_application,sizes[i][0],sizes[i][1]);
        check_cave_view(&pico_bombers_iso_application,sizes[i][0],sizes[i][1]);
        check_map(&pico_bombers_application,sizes[i][0],sizes[i][1]);
        check_map(&pico_bombers_iso_application,sizes[i][0],sizes[i][1]);
    }
    check_row_ownership(480,320);
    check_row_ownership(240,135);
    check_pairing(&pico_bombers_application);
    check_pairing(&pico_bombers_iso_application);
    assert(starts == 4);
    check_pocket_menu(&pico_bombers_application);
    check_pocket_menu(&pico_bombers_iso_application);
    check_coop(false);
    check_coop(true);
    check_ally_height();
    check_views(480, 320);
    check_views(240, 160);
    check_views(240, 135);
    check_views(240, 240);
    // Clearing the first guardian unlocks region two in both projections.
    const Application *solo=&pico_bombers_iso_application;
    AppContext ctx={.display_width=480,.display_height=320,.analog_stick=true};
    void *state=calloc(1,solo->state_size);
    assert(solo->start(state,&ctx));
    press(solo,state,INPUT_CLICK,0,0);
    press(solo,state,INPUT_B,0,0);
    PicoBombersGame *game=state;
    pico_bombers_game_start_level(game,3);
    game->lives=1;
    game->boss_hp=0;
    game->cash=1234;
    game->miner.kit=(PicoBombersKit){.boots=1,.remote=2,.extra_tnt=3};
    game->blast_radius=3;
    game->bomb_capacity=2;
    game->bomb_fuse_ms=1000;
    game->tiles[game->miner.player_y][game->miner.player_x]=PICO_BOMBERS_OPEN_EXIT;
    press(solo,state,INPUT_CLICK,0,0);
    assert(game->status==PICO_BOMBERS_WON && saves[0].level==4 && saves[0].lives==2);
    assert(writes[0]==1 && !writes[1]);
    solo->update(state,40);
    press(solo,state,INPUT_CLICK,0,0);
    assert(writes[0]==1 && game->level==4 && game->lives==2);
    solo->stop(state);
    solo=&pico_bombers_application;
    memset(state,0,solo->state_size);
    assert(solo->start(state,&ctx));
    press(solo,state,INPUT_TOUCH,80,80);
    assert(game->level==4 && game->cash==1234 && game->lives==2 &&
        game->bomb_fuse_ms==1000 && game->blast_radius==3 && game->bomb_capacity==2);
    assert(game->miner.kit.boots && game->miner.kit.remote==2 && game->miner.tnt==5);
    // New Game and region selection leave the checkpoint alone until a win.
    assert(solo->start(state,&ctx));
    press(solo,state,INPUT_DOWN,0,0);
    press(solo,state,INPUT_A,0,0);
    assert(game->level==1 && game->cash==500 && saves[0].level==4);
    legacy=3;
    assert(solo->start(state,&ctx));
    press(solo,state,INPUT_DOWN,0,0);
    press(solo,state,INPUT_DOWN,0,0);
    press(solo,state,INPUT_A,0,0);
    press(solo,state,INPUT_CLICK,0,0);
    assert(game->level==10 && game->cash==1250 && saves[0].level==4);
    legacy=0;
    solo->stop(state);
    free(state);
    check_resume_team();

    state=calloc(1,solo->state_size);
    game=state;
    assert(solo->start(state,&ctx));
    press(solo,state,INPUT_CLICK,0,0);
    press(solo,state,INPUT_B,0,0);
    pico_bombers_game_start_level(game,PB_MINES);
    game->boss_hp=0;
    game->tiles[game->miner.player_y][game->miner.player_x]=PICO_BOMBERS_OPEN_EXIT;
    press(solo,state,INPUT_TOUCH,460,10);
    assert(game->status==PICO_BOMBERS_WON && saves[0].level==0 &&
        saves[0].region==PB_REGIONS-1 && saves[1].level==7);
    assert(solo->start(state,&ctx));
    press(solo,state,INPUT_CLICK,0,0);
    assert(game->level==1 && game->cash==500);
    press(solo,state,INPUT_B,0,0);
    game->tiles[game->miner.player_y][game->miner.player_x]=PICO_BOMBERS_OPEN_EXIT;
    press(solo,state,INPUT_CLICK,0,0);
    assert(saves[0].level==2 && saves[0].region==PB_REGIONS-1);
    solo->stop(state);
    free(state);
    max_align_t snapshot[8192/sizeof(max_align_t)];
    assert(!pico_bombers_prepare_benchmark(snapshot,1));
    assert(pico_bombers_prepare_benchmark(snapshot,sizeof(snapshot)));
    DisplaySurface screen = {calloc(480*320,sizeof(uint16_t)),480,320};
    pico_bombers_iso_application.render(snapshot,&screen);
    free(screen.pixels);
    return 0;
}
