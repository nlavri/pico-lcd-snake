// Shared by the simulation and both views. All miners see the same warning
// footprint even when the guardian moves during its wind-up.
bool mini_danger(const MiniBombersGame *g,int x,int y)
{
    if (!g->warning_ms || !g->boss_hp) return false;
    const int dx=abs(x-g->target_x),dy=abs(y-g->target_y);
    switch (mini_region(g->level))
    {
        case 0: return dx+dy<=1;                   // Web
        case 1: return dx+dy<=2 && dx+dy!=1;       // Undertow with a safe inner ring
        case 2: return dx==dy && dx<=3;            // Shard spray
        case 3: return (!dx || !dy) && dx+dy<=3;  // Hammer
        default: return dx*dx+dy*dy<=4;            // Cinders
    }
}

// 0 dormant, 1 warning, 2 active. Neighbouring vents have staggered cycles.
unsigned mini_trap_phase(const MiniBombersGame *g,int x,int y)
{
    if (mini_region(g->level)<3 || g->tiles[y][x]!=MINI_FEATURE) return 0;
    const unsigned phase=(g->region_ms+x*400+y*600)%3600;
    return phase<2100 ? 0 : phase<3000 ? 1 : 2;
}

static int range_to(const MiniBombersEnemy *e,const MiniBombersMiner *m)
{
    return m->down_ms ? 999 : abs(e->x-m->player_x)+abs(e->y-m->player_y);
}

static bool encounters(MiniBombersGame *g,uint32_t dt)
{
    const unsigned region=mini_region(g->level);
    bool changed=false;
    MiniBombersMiner *team[]={&g->miner,&g->partner};
    const int count=g->coop ? 2 : 1;
    if (region>=3) g->region_ms=(g->region_ms+dt)%3600;
    for (int i=0;i<count;i++)
    {
        MiniBombersMiner *m=team[i], *ally=team[1-i];
        changed |= reduce_timer(&m->web_ms,dt);
        if (m->down_ms)
        {
            changed=true;
            if (!ally->down_ms && abs(m->player_x-ally->player_x)+abs(m->player_y-ally->player_y)<=1)
            {
                m->down_ms=m->web_ms=0;
                m->invulnerable_ms=PLAYER_INVULNERABLE_MS;
                if (g->lives<6) g->lives++;
            }
            else if (dt>=m->down_ms) respawn(g,m);
            else m->down_ms-=dt;
        }
        if (mini_trap_phase(g,m->player_x,m->player_y)==2)
        {
            damage_player(g,m);
            changed=true;
        }
    }
    if (!g->boss_hp || g->boss_stun_ms || g->status!=MINI_BOMBERS_PLAYING) return changed;
    if (g->warning_ms)
    {
        if (dt<g->warning_ms) g->warning_ms-=dt;
        else
        {
            for (int i=0;i<count;i++)
            {
                MiniBombersMiner *m=team[i];
                if (!mini_danger(g,m->player_x,m->player_y) || m->down_ms || m->invulnerable_ms) continue;
                if (!region) m->web_ms=550;
                else damage_player(g,m);
            }
            g->warning_ms=0;
            g->cooldown_ms=g->boss_hp==1 ? 1800 : 3000;
        }
        return true;
    }
    reduce_timer(&g->cooldown_ms,dt);
    if (g->cooldown_ms) return changed;
    const MiniBombersEnemy *e=&g->enemies[0];
    const MiniBombersMiner *target=&g->miner;
    if (g->coop && range_to(e,&g->partner)<range_to(e,target)) target=&g->partner;
    if (range_to(e,target)>7) return changed;
    g->target_x=target->player_x;
    g->target_y=target->player_y;
    g->warning_ms=g->boss_hp==1 ? 1000 : 1400;
    return true;
}
