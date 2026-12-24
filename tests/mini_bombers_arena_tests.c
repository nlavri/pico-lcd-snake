#include "arena.h"
#include <assert.h>
#include <string.h>

static PeerSnapshot wire[2];
static int side;
static bool drop;
static void exchange(const uint8_t *out, PeerSnapshot *in)
{
    if (!drop) memcpy(wire[1-side].bytes,out,PEER_BYTES);
    *in = wire[side];
}

int main(void)
{
    Arena a[2];
    const NetworkServiceApi api = {.peer_exchange=exchange};
    for (int i=0; i<2; i++)
    {
        arena_init(&a[i],!i,42);
        a[i].editing = false;
        wire[i].status = PEER_LINKED;
    }
    a[0].ready = true;
    for (int tick=0; tick<100; tick++)
    {
        if (tick==5) a[1].ready = true;
        drop = tick>=12 && tick<25;
        if (tick==40) wire[0].status = wire[1].status = PEER_WAITING;
        if (tick==45) wire[0].status = wire[1].status = PEER_LINKED;
        for (side=0; side<2; side++)
            arena_update(&a[side],&api,side==1,tick<30 ? 1900 : 0,0,33);
        if (tick==4 || tick==41) assert(!a[0].playing && !a[1].playing);
        if (tick==10) assert(a[0].playing && a[1].playing);
        if (tick==20) assert(a[0].stale >= 150);
    }
    assert(a[0].playing && a[1].playing);
    assert(a[0].players[0].x > -512 && a[0].players[0].y == 0);
    assert(a[0].players[1].x > 512 && a[0].players[1].y < 0);
    for (int i=0;i<2;i++)
    {
        assert(a[0].players[i].x == a[1].players[i].x);
        assert(a[0].players[i].y == a[1].players[i].y);
    }
}
