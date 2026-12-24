#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "mini_bombers_app.h"
#include "mini_bombers_game.h"
#include "platform/network.h"

static int starts, stops;
static bool start_peer(bool host, uint16_t pin)
{
    assert(host == (starts % 2 == 0));
    assert(pin == (host ? 0 : 19));
    starts++;
    return true;
}

static void stop_peer(void) { stops++; }

uint16_t display_font_height(DisplayFont font) { (void)font; return 16; }

static void check_pairing(const Application *app)
{
    const NetworkServiceApi net = {.peer_start=start_peer,.peer_stop=stop_peer};
    AppContext context = {.network=&net,.analog_stick=true,.display_width=480,.display_height=320};
    void *state = calloc(1,app->state_size);
    assert(app->start(state,&context));
    // Host, cancel, then enter 0019 with wraparound on the final digit.
    const InputButton keys[] = {INPUT_LEFT,INPUT_B,INPUT_RIGHT,INPUT_RIGHT,
        INPUT_RIGHT,INPUT_UP,INPUT_RIGHT,INPUT_DOWN,INPUT_A,INPUT_B};
    for (size_t i=0; i<sizeof(keys)/sizeof(keys[0]); i++)
    {
        const InputEvent e = {.button=keys[i],.action=INPUT_PRESSED};
        app->handle_event(state,&e);
    }
    app->stop(state);
    assert(starts == stops);
    assert(app->start(state,&context));
    const InputEvent host = {.button=INPUT_LEFT,.action=INPUT_PRESSED};
    const InputEvent back = {.button=INPUT_B,.action=INPUT_PRESSED};
    const InputEvent join = {.button=INPUT_RIGHT,.action=INPUT_PRESSED};
    app->handle_event(state,&host);
    app->handle_event(state,&back);
    app->handle_event(state,&join);
    int before = starts;
    // 00, premature Enter, 12, Delete, 9, Enter.
    const int taps[] = {10,10,11,0,1,9,8,11};
    for (int i=0; i<8; i++)
    {
        assert(starts == before);
        const InputEvent tap = {.button=INPUT_TOUCH,.action=INPUT_PRESSED,
            .x=80+157*(taps[i]%3),.y=117+46*(taps[i]/3)};
        app->handle_event(state,&tap);
    }
    assert(starts == before+1);
    app->stop(state);
    assert(starts == stops);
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
            assert(top->offset_x > 0 && top->offset_y == 0);
            assert(iso->offset_x > 0 && iso->offset_y < 0);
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
        game->dig_ms = 165;
        views[i]->render(states[i], &surfaces[i]);
        memcpy(before,surfaces[i].pixels,bytes);
        game->dig_ms = 55;
        views[i]->render(states[i], &surfaces[i]);
        assert(memcmp(before,surfaces[i].pixels,bytes) != 0);
        game->dig_ms = 0;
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
            game->player_x = game->player_y = 1;
            game->offset_x = game->offset_y = 0;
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

int main(void)
{
    check_pairing(&mini_bombers_application);
    check_pairing(&mini_bombers_iso_application);
    assert(starts == 8);
    check_views(480, 320);
    check_views(240, 160);
    check_views(240, 135);
    check_views(240, 240);
}
