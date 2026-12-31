// Included by pico_bombers_game.c. Both peers consume exactly one simulation
// RNG value for geography. Rejection sampling never advances the combat RNG.
enum { WORKS, DELTA, HALL, FLOOD, MAZE, RUINS, SHAFTS };
static const PicoBombersMission missions[PB_MINES] = {
    // layout, streams, vaults, objective, quota (solo HP for bosses), north/south flow
    {WORKS,  1,2,FIND_EXIT,   0,false},
    {SHAFTS, 0,1,GATHER_GEMS, 6,true},
    {HALL,   1,2,DEFEAT_BOSS, 2,true},
    {DELTA,  3,2,GATHER_GEMS, 8,false},
    {FLOOD,  4,3,FIND_RELIC,  1,true},
    {HALL,   2,1,DEFEAT_BOSS, 2,false},
    {MAZE,   1,3,GATHER_GEMS,10,true},
    {SHAFTS, 2,2,HUNT,        3,false},
    {WORKS,  0,2,DEFEAT_BOSS, 3,false},
    {RUINS,  2,3,FIND_RELIC,  2,true},
    {MAZE,   1,2,HUNT,        4,false},
    {HALL,   3,2,DEFEAT_BOSS, 3,true},
    {SHAFTS, 1,3,GATHER_GEMS,12,false},
    {RUINS,  2,3,HUNT,        5,false},
    {DELTA,  3,2,DEFEAT_BOSS, 4,true},
};

const PicoBombersMission *pb_mission(unsigned level)
{
    return &missions[level && level<=PB_MINES ? level-1 : 0];
}

unsigned pb_region(unsigned level)
{
    return level && level<=PB_MINES ? (level-1)/PB_REGION_SIZE : 0;
}

const char *pb_region_name(unsigned level)
{
    static const char *const names[] = {"Abandoned Mines","Flooded Depths",
        "Crystal Caverns","Forgotten Kingdom","Infernal Depths"};
    return names[pb_region(level)];
}

const char *pb_boss_name(unsigned level)
{
    static const char *const names[] = {"Web Queen","Mire King","Shardwing","Iron Guard","Ash Queen"};
    return names[pb_region(level)];
}

unsigned pb_remaining(const PicoBombersGame *g)
{
    const PicoBombersMission *m=pb_mission(g->level);
    unsigned done;
    switch (m->objective)
    {
        case DEFEAT_BOSS: return g->boss_hp;
        case GATHER_GEMS: done=g->gems; break;
        case HUNT: done=g->kills; break;
        case FIND_RELIC: done=g->relics; break;
        default: return 0;
    }
    return done<m->target ? m->target-done : 0;
}

static unsigned gem_count(unsigned level) { return 32 + 4*pb_region(level); }

unsigned pb_exit_hint(const PicoBombersGame *g)
{
    if (g->tiles[g->exit_y][g->exit_x]==PICO_BOMBERS_OPEN_EXIT ||
        (pb_mission(g->level)->objective!=FIND_EXIT && !pb_remaining(g))) return 4;
    return g->gems*4/gem_count(g->level);
}

bool pb_at_exit(const PicoBombersGame *g)
{
    return g->tiles[g->miner.player_y][g->miner.player_x]==PICO_BOMBERS_OPEN_EXIT;
}

uint8_t pb_next_level(const PicoBombersGame *g)
{
    if (g->status==PICO_BOMBERS_LOST) return 1+pb_region(g->level)*PB_REGION_SIZE;
    return g->level>=PB_MINES ? 1 : g->level+1;
}

static uint32_t mix(uint32_t v)
{
    v ^= v>>16;
    v *= 0x7feb352du;
    v ^= v>>15;
    v *= 0x846ca68bu;
    return v ^ (v>>16);
}

static unsigned pick(uint32_t *seed, unsigned limit)
{
    *seed += 0x9e3779b9u;
    return mix(*seed)%limit;
}

enum { W=PICO_BOMBERS_COLUMNS, H=PICO_BOMBERS_ROWS };

static bool formation(int x, int y, int layout, uint32_t seed)
{
    if (x==0 || y==0 || x==W-1 || y==H-1) return true;
    if (x<3 || y<3 || x>=W-3 || y>=H-3) return false;
    const int w=layout==SHAFTS ? 9 : 14, h=layout==SHAFTS ? 19 : 11;
    x+=seed%w;
    y+=(seed>>8)%h;
    const unsigned r=mix(seed+(y/h)*97+x/w);
    const int u=x%w, v=y%h;
    // Leave connected aisles between offset clusters and galleries.
    if (!u || !v) return false;
    switch (layout)
    {
        case MAZE: return (r&1) ? u<=2 && v<10 : v<=2 && u<12;
        case RUINS: return (u==2 || u==11 || v==2 || v==8) &&
            u>=2 && u<=11 && v>=2 && v<=8 && abs(u-6)>1 && v!=5;
        case SHAFTS: return u<=3 && v<9+(int)(r%9);
        case HALL: return (r&1) && abs(u-7)+abs(v-5)<=3;
        default:
        {
            const int dx=u-5-(int)(r%5), dy=v-4-(int)((r>>8)%3);
            return dx*dx+2*dy*dy<8+(int)((r>>16)%21);
        }
    }
}

static uint8_t *channel(PicoBombersGame *g, bool vertical, int u, int v)
{
    return vertical ? &g->tiles[u][v] : &g->tiles[v][u];
}

static void waterways(PicoBombersGame *g, const PicoBombersMission *m, uint32_t *seed)
{
    const bool vertical=m->vertical;
    const int length=vertical ? H : W, width=vertical ? W : H;
    for (int i=0; i<m->rivers; i++)
    {
        const int base=width*(i+1)/(m->rivers+1);
        const int a=8+pick(seed,length/3-9), b=length-9-pick(seed,length/3-9);
        const int lake=length/2+(int)pick(seed,7)-3;
        int bend=0;
        for (int u=1; u<length-1; u++)
        {
            const bool bridge=u==a || u==b;
            const int prev=bend;
            if (abs(u-a)>2 && abs(u-b)>2 && pick(seed,3)==0)
            {
                const int next=bend+(pick(seed,2) ? 1 : -1);
                if (u>1 && u<length-2 && abs(next)<=3) bend=next;
            }
            const int v=base+bend;
            // Keep the entire deck and both landing pads straight.
            const int d=abs(lake-u);
            const int radius=(m->layout==FLOOD || m->layout==DELTA || i==0) &&
                d<6 && abs(u-a)>4 && abs(u-b)>4 ? (7-d)/2 : 0;
            for (int j=-radius-1; j<=radius+1; j++)
            {
                uint8_t *t=channel(g,vertical,u,v+j);
                if (abs(j)<=radius || bend+j==prev)
                    *t=bridge ? PICO_BOMBERS_BRIDGE : j ? PICO_BOMBERS_LAKE : PICO_BOMBERS_STREAM;
                else *t=PICO_BOMBERS_FLOOR;
            }
            if (bridge)
                for (int j=-4; j<=4; j++)
                    if (j) *channel(g,vertical,u,v+j)=PICO_BOMBERS_TARMAC;
        }
    }
    // A disused winding tramway. Never pave over a river or its landings.
    int y=8+pick(seed,H-16);
    for (int x=4; x<W-4; x++)
    {
        if (x%5==0 && y>3 && y<H-4)
        {
            if (g->tiles[y][x]<=PICO_BOMBERS_DIRT) g->tiles[y][x]=PICO_BOMBERS_TARMAC;
            y+=pick(seed,2) ? 1 : -1;
        }
        if (g->tiles[y][x]<=PICO_BOMBERS_DIRT) g->tiles[y][x]=PICO_BOMBERS_TARMAC;
    }
}

static bool spawn_clearance(const PicoBombersGame *g, int x, int y)
{
    return abs(g->spawn_x-x)+abs(g->spawn_y-y)<=5;
}

static bool carve_caves(PicoBombersGame *g, int count, uint32_t *seed)
{
    int rows[PB_MAX_CAVES];
    for (int n=0; n<count; n++)
    {
        bool placed=false;
        for (int attempt=0; attempt<512 && !placed; attempt++)
        {
            const int x=7+pick(seed,W-14), y=8+pick(seed,H-12);
            bool clear=true;
            for (int i=0; i<n; i++) if (abs(rows[i]-y)<8) clear=false;
            for (int j=y-5; clear && j<=y+1; j++)
                for (int k=x-4; k<=x+4; k++)
                    if (g->tiles[j][k]>PICO_BOMBERS_ROCK) { clear=false; break; }
            if (!clear) continue;
            for (int k=x-4;k<=x+4;k++) g->tiles[y+1][k]=PICO_BOMBERS_FLOOR;
            alcove(g,x,y);
            rows[n]=y;
            placed=true;
        }
        if (!placed) return false;
    }
    return true;
}

static bool dry_site(const PicoBombersGame *g,int x,int y)
{
    return g->tiles[y][x]<=PICO_BOMBERS_DIRT && !beside_water(g,x,y) && !spawn_clearance(g,x,y);
}

static bool populate(PicoBombersGame *g, uint32_t *seed)
{
    const PicoBombersMission *m=pb_mission(g->level);
    const int region=pb_region(g->level);
    const bool boss=m->objective==DEFEAT_BOSS;
    g->boss_hp=boss ? m->target+g->coop : 0;
    g->enemies_remaining=5+region+g->coop;
    for (int n=0; n<g->enemies_remaining; n++)
    {
        bool placed=false;
        for (int attempt=0; attempt<512 && !placed; attempt++)
        {
            const int x=4+pick(seed,W-8),y=4+pick(seed,H-8);
            if (!dry_site(g,x,y) || abs(x-g->spawn_x)+abs(y-g->spawn_y)<(boss && !n ? 36 : 16)) continue;
            bool clear=true;
            for (int j=0; j<n; j++)
                if (abs(x-g->enemies[j].x)+abs(y-g->enemies[j].y)<10) clear=false;
            if (!clear) continue;
            static const uint8_t chiefs[]={PB_SPIDER,PB_SLIME,PB_BAT,PB_BEETLE,PB_SPIDER};
            const bool chief=boss && !n;
            g->enemies[n]=(PicoBombersEnemy){.alive=true,.x=x,.y=y,
                .kind=chief ? chiefs[region] : (n+region)%PB_ENEMY_KINDS};
            const int r=chief ? 3 : 1;
            for (int j=y-r;j<=y+r;j++)
                for (int k=x-r;k<=x+r;k++)
                    if (g->tiles[j][k]==PICO_BOMBERS_DIRT) g->tiles[j][k]=PICO_BOMBERS_FLOOR;
            placed=true;
        }
        if (!placed) return false;
    }
    g->treasures_remaining=0;
    for (int n=0; n<2048 && g->treasures_remaining<gem_count(g->level); n++)
    {
        const int x=1+pick(seed,W-2),y=1+pick(seed,H-2);
        if (!dry_site(g,x,y)) continue;
        bool occupied=false;
        for (int i=0;i<g->enemies_remaining;i++)
            if (g->enemies[i].x==x && g->enemies[i].y==y) occupied=true;
        if (occupied) continue;
        if (!g->exit_x)
        {
            if (abs(x-g->spawn_x)+abs(y-g->spawn_y)<52) continue;
            g->exit_x=x;
            g->exit_y=y;
            g->tiles[y][x]=PICO_BOMBERS_HIDDEN_EXIT;
        }
        else
        {
            g->tiles[y][x]=PICO_BOMBERS_TREASURE;
            g->treasures_remaining++;
        }
    }
    return g->treasures_remaining==gem_count(g->level);
}

static bool excavate(PicoBombersGame *g, uint32_t *seed)
{
    const PicoBombersMission *m=pb_mission(g->level);
    const unsigned salt=pick(seed,65536);
    g->exit_x=0;
    for (int y=0;y<H;y++)
        for (int x=0;x<W;x++)
            g->tiles[y][x]=formation(x,y,m->layout,salt) ?
                PICO_BOMBERS_ROCK : pick(seed,100)<(m->layout==HALL ? 46 : 64) ?
                PICO_BOMBERS_DIRT : PICO_BOMBERS_FLOOR;
    join_soil(g);
    waterways(g,m,seed);
    if (!carve_caves(g,m->caves,seed)) return false;
    for (int n=0;n<128;n++)
    {
        const int x=4+pick(seed,W-9),y=4+pick(seed,H-8);
        if (x>15 && x<W-16 && y>12 && y<H-13) continue;
        bool clear=true;
        for (int j=y-3;j<=y+3;j++)
            for (int i=x-3;i<=x+4;i++)
                if (g->tiles[j][i]>PICO_BOMBERS_ROCK) clear=false;
        if (!clear) continue;
        g->spawn_x=x;
        g->spawn_y=y;
        for (int j=y-3;j<=y+3;j++)
            for (int i=x-3;i<=x+4;i++) g->tiles[j][i]=PICO_BOMBERS_FLOOR;
        seal_pockets(g);
        int caves=0,bridges=0;
        for (int j=1;j<H-1;j++)
            for (int i=1;i<W-1;i++)
            {
                caves+=g->tiles[j][i]==PICO_BOMBERS_CRACK;
                bridges+=g->tiles[j][i]==PICO_BOMBERS_BRIDGE;
            }
        if (caves!=m->caves || bridges!=m->rivers*2) return false;
        return populate(g,seed);
    }
    return false;
}
