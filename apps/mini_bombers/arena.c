#include "arena.h"
#include <math.h>

void arena_init(Arena *a, bool host, uint16_t pin)
{
    *a = (Arena){.host=host,.pin=pin,.editing=!host,
        .players={{.x=-512,.dy=1},{.x=512,.dy=1}}};
}

static void put16(uint8_t *p, int value)
{
    p[0] = (uint16_t)value >> 8;
    p[1] = (uint8_t)value;
}

static int get16(const uint8_t *p)
{
    return (int16_t)((p[0]<<8) | p[1]);
}

static int clamp(int x, int limit)
{
    return x < -limit ? -limit : x > limit ? limit : x;
}

static void move(ArenaMiner *m, int dx, int dy)
{
    if (dx*dx+dy*dy > 54*54) return;
    if (dx || dy)
    {
        m->x = clamp(m->x+dx, 6*256);
        m->y = clamp(m->y+dy, 4*256);
        m->dx = dx;
        m->dy = dy;
        m->step++;
    }
}

void arena_update(Arena *a, const NetworkServiceApi *net, bool iso,
    int sx, int sy, uint32_t elapsed)
{
    if (a->editing || a->busy) return;
    a->elapsed += elapsed;
    a->stale += elapsed;
    if (a->elapsed < 33) return;
    a->elapsed %= 33;
    const int magnitude = (int)sqrtf((float)(sx*sx+sy*sy));
    int dx = iso ? sx+2*sy : sx, dy = iso ? 2*sy-sx : sy;
    const int norm = (int)sqrtf((float)(dx*dx+dy*dy));
    const int speed = magnitude <= 400 ? 0 : clamp((magnitude-400)/30,50);
    dx = norm ? dx*speed/norm : 0;
    dy = norm ? dy*speed/norm : 0;

    // Both sides repeat readiness. The host sends complete positions every
    // tick so a missing datagram needs no retransmission or event replay.
    uint8_t out[PEER_BYTES] = {a->ready,a->playing};
    a->seq++;
    put16(out+2,a->seq>>16);
    put16(out+4,a->seq);
    if (a->host)
    {
        for (int i=0; i<2; i++)
        {
            const ArenaMiner *m = &a->players[i];
            uint8_t *p = out+6+i*7;
            put16(p,m->x); put16(p+2,m->y);
            p[4]=m->dx; p[5]=m->dy; p[6]=m->step;
        }
    }
    else { out[6]=dx; out[7]=dy; }
    net->peer_exchange(out,&a->link);
    if (a->link.status != PEER_LINKED)
    {
        a->playing = false;
        a->last_seq = 0;
        return;
    }
    const uint8_t *in = a->link.bytes;
    const uint32_t seq = ((uint32_t)(uint16_t)get16(in+2)<<16) | (uint16_t)get16(in+4);
    if (seq && (int32_t)(seq-a->last_seq)>0)
    {
        a->last_seq = seq;
        a->stale = 0;
        a->remote_dx = (int8_t)in[6];
        a->remote_dy = (int8_t)in[7];
        a->playing = a->ready && in[0] && (a->host || in[1]);
        if (!a->host && a->playing)
        {
            for (int i=0; i<2; i++)
            {
                const uint8_t *p = in+6+i*7;
                ArenaMiner *m = &a->players[i];
                m->x = clamp(get16(p),6*256);
                m->y = clamp(get16(p+2),4*256);
                m->dx = (int8_t)p[4]; m->dy = (int8_t)p[5]; m->step = p[6];
            }
        }
    }
    if (a->playing && a->host)
    {
        move(&a->players[0],dx,dy);
        if (a->stale < 150) move(&a->players[1],a->remote_dx,a->remote_dy);
    }
}
