#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "mini_bombers_app.h"
#include "mini_bombers_game.h"
#include "platform/network.h"

static int starts, stops, cancellations;
static uint16_t expected_pin = PEER_PIN_DIGITS == 1 ? 9 : 19;
static bool start_peer(bool host, uint16_t pin)
{
    assert(host == (starts % 2 == 0));
    assert(pin == (host ? 0 : expected_pin));
    starts++;
    return true;
}

static void stop_peer(void) { stops++; }

static int discoveries;
static bool discover_peer(void) { discoveries++; return true; }

uint16_t display_font_height(DisplayFont font) { (void)font; return 16; }

static void check_pairing(const Application *app)
{
    const NetworkServiceApi net = {
        .peer_start=start_peer,.peer_stop=stop_peer,.peer_discover=discover_peer};
    AppContext context = {.network=&net,.analog_stick=true,.display_width=480,.display_height=320};
    void *state = calloc(1,app->state_size);
    assert(app->start(state,&context));
    max_align_t unused[2];
    assert(!app->capture_render(state,unused,sizeof(unused)));
    // Host, cancel, then enter the PIN with wraparound on the final digit.
#if APP_COOP_QUICK_PIN
    const InputButton keys[] = {INPUT_LEFT,INPUT_B,INPUT_RIGHT,INPUT_DOWN,INPUT_A,INPUT_B};
#else
    const InputButton keys[] = {INPUT_LEFT,INPUT_B,INPUT_RIGHT,INPUT_RIGHT,
        INPUT_RIGHT,INPUT_UP,INPUT_RIGHT,INPUT_DOWN,INPUT_A,INPUT_B};
#endif
    for (size_t i=0; i<sizeof(keys)/sizeof(keys[0]); i++)
    {
        const InputEvent e = {.button=keys[i],.action=INPUT_PRESSED};
        app->handle_event(state,&e);
    }
    app->stop(state);
    assert(starts+cancellations == stops);
    assert(app->start(state,&context));
    const InputEvent host = {.button=INPUT_LEFT,.action=INPUT_PRESSED};
    const InputEvent back = {.button=INPUT_B,.action=INPUT_PRESSED};
    const InputEvent join = {.button=INPUT_RIGHT,.action=INPUT_PRESSED};
    app->handle_event(state,&host);
    app->handle_event(state,&back);
    const int initial_discoveries = discoveries;
    app->handle_event(state,&join);
    assert(discoveries == initial_discoveries+1);
    int before = starts;
#if APP_COOP_QUICK_PIN
    expected_pin = 0;
    const int taps[] = {11,10}; // Empty Enter is ignored. Zero joins.
#else
    // 00, premature Enter, 12, Delete, 9, Enter.
    const int taps[] = {10,10,11,0,1,9,8,11};
#endif
    for (size_t i=0; i<sizeof(taps)/sizeof(taps[0]); i++)
    {
        assert(starts == before);
        const InputEvent tap = {.button=INPUT_TOUCH,.action=INPUT_PRESSED,
            .x=80+157*(taps[i]%3),.y=117+46*(taps[i]/3)};
        app->handle_event(state,&tap);
    }
    assert(starts == before+1);
    expected_pin = PEER_PIN_DIGITS == 1 ? 9 : 19;
    app->stop(state);
    assert(starts+cancellations == stops);
    // The guest owns the pending scan even before PIN confirmation.
    assert(app->start(state,&context));
    app->handle_event(state,&join);
    assert(discoveries==initial_discoveries+2);
    app->handle_event(state,&back);
    app->stop(state);
    cancellations++;
    assert(stops==starts+cancellations);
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
void display_draw_text_with_font(DisplaySurface *s, uint16_t x, uint16_t y,
    const char *t, DisplayFont f, DisplayColor a, DisplayColor b)
{
    (void)s; (void)x; (void)y; (void)t; (void)f; (void)a; (void)b;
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
    const Application *views[] = {&mini_bombers_application, &mini_bombers_iso_application};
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
        MiniBombersGame *game = states[i];
        game->tiles[1][3] = MINI_BOMBERS_TREASURE;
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
            const MiniBombersGame *top = states[0], *iso = states[1];
            assert(top->miner.offset_x > 0 && top->miner.offset_y == 0);
            assert(iso->miner.offset_x > 0 && iso->miner.offset_y < 0);
        }
        if (k == 1)
        {
            for (int i = 0; i < 2; i++)
            {
                MiniBombersGame *game = states[i];
                void *before = malloc(bytes);
                memcpy(before,surfaces[i].pixels,bytes);
                game->tiles[1][3] = MINI_BOMBERS_FLOOR;
                views[i]->render(states[i], &surfaces[i]);
                assert(memcmp(before,surfaces[i].pixels,bytes) != 0);
                game->tiles[1][3] = MINI_BOMBERS_TREASURE;
                game->tiles[2][1] = MINI_BOMBERS_STREAM;
                views[i]->render(states[i], &surfaces[i]);
                memcpy(before,surfaces[i].pixels,bytes);
                assert(views[i]->update(states[i], 90) == APP_RESULT_REDRAW);
                views[i]->render(states[i], &surfaces[i]);
                assert(memcmp(before,surfaces[i].pixels,bytes) != 0);
                game->tiles[2][1] = MINI_BOMBERS_FLOOR;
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
        MiniBombersGame *game = states[i];
        const InputEvent release = {.button=INPUT_RIGHT, .action=INPUT_RELEASED};
        const InputEvent down = {.button=INPUT_DOWN, .action=INPUT_RELEASED};
        views[i]->handle_event(states[i], &release);
        views[i]->handle_event(states[i], &down);
        game->enemy_elapsed_ms = 0;
        game->enemy_step_ms = 5000;
        game->bombs[0].active = false;
        game->tiles[2][3] = MINI_BOMBERS_FLOOR;
        // Isolate the sprite from torch and water animation.
        memset(game->revealed, 0, sizeof(game->revealed));
        const int cell = 2*MINI_BOMBERS_COLUMNS + 3;
        game->revealed[cell/8] = 1u << (cell%8);
        void *before = malloc(bytes);
        for (int kind = 0; kind < MINI_ENEMY_KINDS; kind++)
        {
            game->enemies[0] = (MiniBombersEnemy){.alive=true,.x=3,.y=2,.kind=kind};
            views[i]->render(states[i], &surfaces[i]);
            memcpy(before,surfaces[i].pixels,bytes);
            views[i]->update(states[i], kind == MINI_BAT ? 90 : 180);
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
        game->tiles[2][3] = MINI_BOMBERS_FALL_POOL;
        game->tiles[1][3] = MINI_BOMBERS_ROCK;
        game->revealed[(cell-MINI_BOMBERS_COLUMNS)/8] |= 1u << (cell%8);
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
            const int front = 2*MINI_BOMBERS_COLUMNS+2;
            game->tiles[2][2] = MINI_BOMBERS_ROCK;
            game->revealed[front/8] = 1u << (front%8);
            views[i]->render(states[i], &surfaces[i]);
            const int center = (height+(height >= 300 ? 40 : 27))/2;
            const int index = (center-3)*width + width/2;
            assert(((uint16_t *)before)[index] != surfaces[i].pixels[index]);
        }
        free(before);
        free(states[i]);
        free(surfaces[i].pixels);
    }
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
    MiniBombersGame *g = state;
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
    const Application *app = &mini_bombers_iso_application;
    void *state = calloc(1,app->state_size);
    assert(mini_bombers_prepare_benchmark(state,app->state_size));
    MiniBombersGame *g = state;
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

static void check_coop(void)
{
    const NetworkServiceApi net = {.peer_start=start_peer,.peer_stop=stop_peer,.peer_exchange=exchange};
    AppContext context = {.network=&net,.analog_stick=true,.display_width=480,.display_height=320};
    const Application *apps[] = {&mini_bombers_application,&mini_bombers_iso_application};
    void *states[2];
    DisplaySurface screen = {calloc(480*320,sizeof(uint16_t)),480,320};
#if APP_COOP_QUICK_PIN
    const InputButton join[] = {INPUT_RIGHT,INPUT_DOWN,INPUT_A};
#else
    const InputButton join[] = {INPUT_RIGHT,INPUT_RIGHT,INPUT_RIGHT,INPUT_UP,
        INPUT_RIGHT,INPUT_DOWN,INPUT_A};
#endif
    for (int i=0;i<2;i++)
    {
        links[i] = (PeerSnapshot){.status=PEER_LINKED,.room=4381};
        states[i] = calloc(1,apps[i]->state_size);
        assert(apps[i]->start(states[i],&context));
        for (size_t j=0;j<(i ? sizeof(join)/sizeof(join[0]) : 1);j++)
        {
            const InputEvent e = {.button=i ? join[j] : INPUT_LEFT,.action=INPUT_PRESSED};
            apps[i]->handle_event(states[i],&e);
        }
    }
    for (int tick=0;tick<75;tick++)
    {
        for (current=0;current<2;current++)
        {
            const Application *app = apps[current];
            void *state = states[current];
            if (tick==6 && current==1)
            {
                const InputEvent tap = {.button=INPUT_TOUCH,.action=INPUT_PRESSED,.x=100,.y=110};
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
            if (tick==3 || tick==15)
            {
                const InputEvent press = {.button=INPUT_A,.action=INPUT_PRESSED};
                app->handle_event(state,&press);
            }
            app->update(state,33);
            if (tick%4==0)
            {
                max_align_t snapshot[8192/sizeof(max_align_t)];
                const bool captured = app->capture_render(state,snapshot,sizeof(snapshot));
                if (tick>=12) assert(captured);
                if (captured)
                {
                    assert(!app->capture_render(state,snapshot,app->state_size-1));
                    const MiniBombersGame *copy = (const MiniBombersGame *)snapshot;
                    assert(!copy->random_context && !copy->random_source);
                    MiniBombersGame *live = state;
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
                MiniBombersGame *g = state;
                assert(g->bombs[0].active && g->bombs[1].active);
                uint16_t *before = malloc(480*320*sizeof(*before));
                memcpy(before,screen.pixels,480*320*sizeof(*before));
                g->bombs[0].active = g->bombs[1].active = false;
                app->render(state,&screen);
                const int x = current ? 234 : 32, y = current ? 124 : 41;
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
        const MiniBombersGame *game = states[i];
        assert(game->coop && game->miner.id==i && game->lives==4 && game->blast_radius==3);
        check_ally_pointer(apps[i],states[i],&screen,i==1);
        DisplaySurface small = {screen.pixels,240,160};
        check_ally_pointer(apps[i],states[i],&small,i==1);
        apps[i]->stop(states[i]);
        free(states[i]);
    }
    free(screen.pixels);
    assert(starts+cancellations==stops);
}

int main(void)
{
    check_pairing(&mini_bombers_application);
    check_pairing(&mini_bombers_iso_application);
    assert(starts == 8);
    check_coop();
    check_ally_height();
    check_views(480, 320);
    check_views(240, 160);
    check_views(240, 135);
    check_views(240, 240);
    max_align_t snapshot[8192/sizeof(max_align_t)];
    assert(!mini_bombers_prepare_benchmark(snapshot,1));
    assert(mini_bombers_prepare_benchmark(snapshot,sizeof(snapshot)));
    DisplaySurface screen = {calloc(480*320,sizeof(uint16_t)),480,320};
    mini_bombers_iso_application.render(snapshot,&screen);
    free(screen.pixels);
    return 0;
}
