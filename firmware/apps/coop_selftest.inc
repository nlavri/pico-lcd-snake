// USB lab preset only. Feed the regular launcher and game handlers.
#include "arena.h"
#include <string.h>
// Single-board throughput test. Replay the same camera path at both fog
// levels, including the normal UI tick and the final DMA drain in the time.
static void test_frames(bool iso, bool explored)
{
    static max_align_t scene[8192/sizeof(max_align_t)];
    const Application *app = iso ? &mini_bombers_iso_application : &mini_bombers_application;
    if (!mini_bombers_prepare_benchmark(scene,sizeof(scene))) return;
    MiniBombersGame *g = (void *)scene;
    if (!explored)
    {
        memset(g->revealed,0,sizeof(g->revealed));
        for (int row=23; row<=41; row++)
            memset(g->revealed+row*(MINI_BOMBERS_COLUMNS/8)+5,255,3);
    }
    enum { FRAMES = 36 };
    uint32_t draw = 0, slowest = 0;
    while (!display_present_complete()) vTaskDelay(pdMS_TO_TICKS(5));
    // The launcher stays paused. Exercise the real render service
    // without advancing the simulation or bringing up a Wi-Fi session.
    ManagedApplication *previous = manager.active_slot;
    ManagedApplication slot = {.application=app,.state=scene,.initialized=true};
    manager.active_slot = &slot;
    const uint32_t start = platform_time_us();
    manager.redraw_requested = false;
    for (int queued=0, sent=0; sent<FRAMES;)
    {
        // Queue one more position as soon as the worker has its snapshot.
        // Stop queuing before the last submit so no job outlives this slot.
        if (queued<FRAMES && !manager.redraw_requested)
        {
            g->miner.player_x = 44+queued/4;
            g->miner.offset_x = (queued%4)*64-96;
            manager.redraw_requested = true;
            queued++;
        }
        RenderResult result = render_service_poll(&manager);
        vTaskDelay(pdMS_TO_TICKS(5));
        if (!result.presented) continue;
        sent++;
        draw += result.duration_us;
        if (result.duration_us>slowest) slowest=result.duration_us;
    }
    while (!display_present_complete()) vTaskDelay(pdMS_TO_TICKS(5));
    manager.active_slot = previous;
    unsigned checked=0, damaged=0;
#if APP_DISPLAY_ROW_FENCE
    display_test_stats(&checked,&damaged);
#endif
    printf("BENCH iso=%u explored=%u frames=%u elapsedUs=%u drawUs=%u worstUs=%u "
        "checked=%u damaged=%u\n",iso,explored,FRAMES,(unsigned)(platform_time_us()-start),
        (unsigned)(draw/FRAMES),(unsigned)slowest,checked,damaged);
    manager.redraw_requested = true;
}
static bool test_driving;
static bool test_game(const Application *app)
{
    return app == &mini_bombers_iso_application || app == &mini_bombers_application;
}

static uint32_t test_start;

static void test_key(InputButton button, int x, int y)
{
    const InputEvent e = {.button=button,.action=INPUT_PRESSED,.x=x,.y=y};
    app_manager_handle_event(&manager,&e);
}

static void test_stick(uint32_t now)
{
    static InputButton held;
    static bool pressed;
    const unsigned phase=(now-test_start)/750%4;
    const InputButton directions[]={INPUT_RIGHT,INPUT_DOWN,INPUT_LEFT,INPUT_UP};
    const bool active=test_driving && now-test_start<60000 &&
        test_game(app_manager_active_application(&manager));
    if (pressed && (!active || directions[phase]!=held))
    {
        const InputEvent release={.button=held,.action=INPUT_RELEASED};
        app_manager_handle_event(&manager,&release);
        pressed=false;
    }
    if (!test_driving) return;
    if (!active)
    {
        test_driving = false;
        return;
    }
    if (!manager.context.analog_stick && !pressed)
    {
        held=directions[phase];
        test_key(held,0,0);
        pressed=true;
    }
    // Analog input or, on a digital board, a telemetry-only deflection.
    manager.context.stick_x = phase==0 ? 1800 : phase==2 ? -1800 : 0;
    manager.context.stick_y = phase==1 ? 1500 : phase==3 ? -1500 : 0;
}

static void test_command(int command, uint32_t now, const Application *app,
    const MiniBombersStats *stats)
{
    if (app == &launcher_application && (command=='+' || command=='-'))
    {
        ui_preview_brightness(ui_brightness() + (command=='+' ? 10 : -10));
        manager.redraw_requested = true;
        printf("SELFTEST brightness=%u\n",ui_brightness());
        return;
    }
    if (app == &launcher_application && (command=='i' || command=='I' || command=='f' || command=='F'))
    {
        test_frames(command=='i' || command=='I',command=='I' || command=='F');
        return;
    }
    if (command == '[' || command == ']')
    {
        render_service_test_overlap(command == ']');
        printf("SELFTEST overlap=%u\n",command == ']');
        return;
    }
    if (command == '?')
    {
        printf("SELFTEST v1 launcher=%u digital=%u\n",app==&launcher_application,
            !manager.context.analog_stick);
        return;
    }
    // Inspect an actual solo start across USB reboots. Lab profiles never save.
    if (command=='m' && app==&launcher_application)
    {
        const int pitch=manager.context.display_height>=200 ? 28 : 20;
        test_key(INPUT_TOUCH,100,22+2*pitch+pitch/2);
        if (!test_game(app_manager_active_application(&manager))) return;
        test_key(INPUT_A,0,0);
        const MiniBombersGame *g=manager.active_slot->state;
        uint32_t hash=0;
        for (int y=0;y<MINI_BOMBERS_ROWS;y++)
            for (int x=0;x<MINI_BOMBERS_COLUMNS;x++) hash=hash*31+g->tiles[y][x];
        printf("SELFTEST mine=%u layout=%08lx spawn=%d,%d exit=%d,%d\n",
            g->level,(unsigned long)hash,g->spawn_x,g->spawn_y,g->exit_x,g->exit_y);
        test_key(INPUT_HOME,0,0);
        return;
    }
    if (command == 'w')
    {
        unsigned checked=0, errors=0;
#if APP_DISPLAY_ROW_FENCE
        display_test_stats(&checked,&errors);
#endif
        printf("SELFTEST checked=%u damaged=%u flashes=%u rgb=%u\n",
            checked,errors,led_flashes,(unsigned)led_rgb);
        return;
    }
    const bool top = command=='h' || command=='j';
    if ((top || command == 'H' || command == 'J') && app == &launcher_application)
    {
        // Top-down and ISO occupy rows two and three in both launchers.
        const int pitch=manager.context.display_height>=200 ? 28 : 20;
        test_key(INPUT_TOUCH,100,22+(top ? 1 : 2)*pitch+pitch/2);
        if (app_manager_active_application(&manager) == (top ? &mini_bombers_application : &mini_bombers_iso_application))
        {
            // Lab builds skip saves, so the first three rows are New, Host, Join.
            test_key(INPUT_DOWN,0,0);
            if (command=='J' || command=='j') test_key(INPUT_DOWN,0,0);
            test_key(INPUT_A,0,0);
        }
        return;
    }
    if (!stats || !test_game(app)) return;
    if (command == 'y') test_key(INPUT_A,0,0);
    else if (command == 'z') test_key(INPUT_B,0,0);
    else if (command == 'k') arena_test_report();
    else if (command == 'd' && stats->tick) network_service_test_blackout();
    else if (command == 'v' && stats->tick) { test_driving = true; test_start = now; }
    else if (command == 'x') test_driving = false;
    else if (command == 'q') { test_driving = false; test_key(INPUT_HOME,0,0); }
}
