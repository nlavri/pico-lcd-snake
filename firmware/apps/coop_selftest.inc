// USB lab preset only. Feed the regular launcher, PIN pad and game handlers.
#include "arena.h"
static bool test_driving;
static uint32_t test_start;

static void test_key(InputButton button, int x, int y)
{
    const InputEvent e = {.button=button,.action=INPUT_PRESSED,.x=x,.y=y};
    app_manager_handle_event(&manager,&e);
}

static void test_stick(uint32_t now)
{
    if (!test_driving) return;
    if (now-test_start >= 60000 || app_manager_active_application(&manager) != &mini_bombers_iso_application)
    {
        test_driving = false;
        return;
    }
    const unsigned phase = (now-test_start)/750%4;
    manager.context.stick_x = phase==0 ? 1800 : phase==2 ? -1800 : 0;
    manager.context.stick_y = phase==1 ? 1500 : phase==3 ? -1500 : 0;
}

static void test_command(int command, uint32_t now, const Application *app,
    const MiniBombersStats *stats)
{
    if (command == '?')
    {
        printf("SELFTEST v1 launcher=%u\n",app==&launcher_application);
        return;
    }
    if ((command == 'H' || command == 'J') && app == &launcher_application)
    {
        // The EP-0172 launcher's third row is Mini Bombers ISO.
        test_key(INPUT_TOUCH,100,90);
        if (app_manager_active_application(&manager) == &mini_bombers_iso_application)
            test_key(command=='H' ? INPUT_LEFT : INPUT_RIGHT,0,0);
        return;
    }
    if (!stats || app != &mini_bombers_iso_application) return;
    if (command == 'P' && stats->host && !stats->tick)
    {
        PeerSnapshot snap;
        manager.context.network->peer_exchange(NULL,&snap,false);
        if (snap.room) printf("PAIR %u\n",(unsigned)snap.pin);
    }
    else if (command >= 'A' && command <= 'J' && !stats->host && !stats->tick)
    {
        const int n = command-'A', i = n ? n-1 : 10;
        test_key(INPUT_TOUCH,80+157*(i%3),117+46*(i/3));
    }
    else if (command == 'y') test_key(INPUT_A,0,0);
    else if (command == 'z') test_key(INPUT_B,0,0);
    else if (command == 'k') arena_test_report();
    else if (command == 'd' && stats->tick) network_service_test_blackout();
    else if (command == 'v' && stats->tick) { test_driving = true; test_start = now; }
    else if (command == 'x') test_driving = false;
    else if (command == 'q') { test_driving = false; test_key(INPUT_HOME,0,0); }
}
