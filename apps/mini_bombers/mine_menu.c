#include "mine_menu.h"
#include <stdio.h>
#include <stdlib.h>

#define RGB(r,g,b) ((DisplayColor)(((r) >> 3) << 11 | ((g) >> 2) << 5 | ((b) >> 3)))
enum {
    NIGHT = RGB(11,16,25), PANEL = RGB(23,33,47), LINE = RGB(63,80,96),
    GOLD = RGB(255,201,87), MUTED = RGB(174,199,210), WHITE = RGB(247,248,239),
    RED = RGB(255,87,68), BLUE = RGB(52,217,255), GEM = RGB(255,222,72),
    EXIT = RGB(109,255,140), FOE = RGB(248,105,213), EARTH = RGB(120,76,45),
    ROCK = RGB(62,71,86), FLOOR = RGB(164,156,132), WATER = RGB(36,124,179),
    TIMBER = RGB(255,172,78), GATE = RGB(255,115,37)
};

typedef struct { int x,y,w,h; } Rect;

static Rect button(int width, int height, int count, int i)
{
    const int k = width >= 400 ? 2 : 1;
    const int pitch = (width-4*k)/count;
    // A second tap where Leave was must cancel, never discard the run.
    if (count == 2) i = 1-i;
    return (Rect){(4*k)+i*pitch, height-34*k, pitch-4*k, 23*k};
}

AppResult mine_menu_input(MineMenu *m, const InputEvent *e, int width, int height)
{
    if (e->action != INPUT_PRESSED) return APP_RESULT_CONTINUE;
    const bool tap = e->button == INPUT_TOUCH;
    const bool accept = e->button == INPUT_CLICK || e->button == INPUT_A;
    const bool back = e->button == INPUT_B;
    const bool confirm = m->page == MENU_CONFIRM;
    if (m->page == MENU_HELP || m->page == MENU_LOOT || back)
    {
        if (!tap && !accept && !back) return APP_RESULT_CONTINUE;
        m->page = m->page == MENU_MAP ? MENU_CLOSED : MENU_MAP;
        m->selected = 0;
        return APP_RESULT_REDRAW;
    }
    const int count = confirm ? 2 : width>=400 ? 5 : 4;
    if (tap)
    {
        int i = 0;
        for (; i<count; i++)
        {
            const Rect b = button(width,height,count,i);
            if (e->x >= b.x && e->x < b.x+b.w && e->y >= b.y && e->y < b.y+b.h) break;
        }
        if (i == count) return APP_RESULT_CONTINUE;
        m->selected = i;
    }
    else if (!accept)
    {
        if (e->button == INPUT_LEFT || e->button == INPUT_UP)
            m->selected = (m->selected + count-1)%count;
        else if (e->button == INPUT_RIGHT || e->button == INPUT_DOWN)
            m->selected = (m->selected + 1)%count;
        else return APP_RESULT_CONTINUE;
        return APP_RESULT_REDRAW;
    }
    if (confirm && m->selected) return APP_RESULT_HOME;
    m->page = confirm ? MENU_MAP : m->selected == 0 ? MENU_CLOSED :
        m->selected == 1 ? MENU_HELP : m->selected == 2 ? MENU_TNT :
        width>=400 && m->selected==3 ? MENU_LOOT : MENU_CONFIRM;
    m->selected = 0;
    return APP_RESULT_REDRAW;
}

static void label(DisplaySurface *s, int cx, int cy, const char *text, DisplayFont font,
    DisplayColor ink, DisplayColor bg)
{
    display_draw_text_with_font(s,cx-display_text_width(text,font)/2,
        cy-display_font_height(font)/2,text,font,ink,bg);
}

static DisplayColor terrain(int tile)
{
    switch (tile)
    {
        case MINI_BOMBERS_SEALED:
        case MINI_BOMBERS_ROCK: return ROCK;
        case MINI_BOMBERS_CRACK: return RGB(255,174,64);
        case MINI_BOMBERS_RELIC: return GEM;
        case MINI_BOMBERS_BURNT_MARSH:
        case MINI_BOMBERS_MARSH: return RGB(70,116,76);
        case MINI_BOMBERS_FUNGUS: return RGB(71,142,132);
        case MINI_BOMBERS_HIDDEN_EXIT:
        case MINI_BOMBERS_DIRT: return EARTH;
        case MINI_BOMBERS_STREAM:
        case MINI_BOMBERS_LAKE:
        case MINI_BOMBERS_FALL_POOL: return WATER;
        case MINI_BOMBERS_PUDDLE: return RGB(112,158,161);
        case MINI_BOMBERS_TARMAC: return RGB(225,154,83);
        case MINI_BOMBERS_BRIDGE: return TIMBER;
        case MINI_BOMBERS_CAMPFIRE: return RGB(255,121,45);
        default: return FLOOR;
    }
}

typedef struct { int x,y; } Point;
typedef struct { int cx,cy,k; bool iso; } Chart;

// At half size, odd and even ISO diagonals interleave on the same scanline.
// Keep the two projections aligned with the joystick, including at the edges.
static Point project(Chart c, int x, int y)
{
    if (c.iso)
        return (Point){c.cx+(x-y-16)*c.k, c.cy+(x+y)*c.k/2-40*c.k};
    return (Point){c.cx+(x*3+1)*c.k/2-72*c.k, c.cy+(y*5+2)*c.k/4-40*c.k};
}

static void mark(DisplaySurface *s, Point p, int r, DisplayColor color)
{
    display_fill_rectangle(s,p.x-r-1,p.y-r-1,2*r+3,2*r+3,NIGHT);
    display_fill_rectangle(s,p.x-r,p.y-r,2*r+1,2*r+1,color);
}

static void crossing(DisplaySurface *s, Point p, int k)
{
    display_fill_rectangle(s,p.x-3*k,p.y-3*k,6*k+1,6*k+1,NIGHT);
    for (int i=-2; i<=2; i+=2)
        display_fill_rectangle(s,p.x-2*k,p.y+i*k,4*k+1,k,TIMBER);
}

// Keep the posts and lintel distinct from a bridge even at 240 pixels.
static void cave_marker(DisplaySurface *s, Point p, int k)
{
    display_fill_rectangle(s,p.x-4*k,p.y-4*k,8*k+1,8*k+1,NIGHT);
    display_fill_rectangle(s,p.x-3*k,p.y-2*k,6*k+1,5*k+1,GATE);
    display_fill_rectangle(s,p.x-2*k,p.y-3*k,4*k+1,k,TIMBER);
    display_fill_rectangle(s,p.x-2*k+1,p.y-k,4*k-1,4*k+1,NIGHT);
}

static void locator(DisplaySurface *s, Point p, int k, DisplayColor color)
{
    display_fill_rectangle(s,p.x-7*k,p.y-k,14*k+1,2*k+1,NIGHT);
    display_fill_rectangle(s,p.x-k,p.y-7*k,2*k+1,14*k+1,NIGHT);
    for (int d=-1; d<=1; d+=2)
    {
        display_fill_rectangle(s,p.x+d*5*k-k,p.y-k/2,2*k+1,k,WHITE);
        display_fill_rectangle(s,p.x-k/2,p.y+d*5*k-k,k,2*k+1,WHITE);
    }
    mark(s,p,2*k,color);
}

static int draw_chart(DisplaySurface *s, const MiniBombersGame *g, Chart c)
{
    int known = 0;
    const int k = c.k;
    Point gates[MINI_MAX_CAVES];
    int gate_count=0;
    for (int y=0; y<MINI_BOMBERS_ROWS; ++y)
        for (int x=0; x<MINI_BOMBERS_COLUMNS; ++x)
        {
            const Point p = project(c,x,y);
            const bool seen = mini_bombers_game_is_revealed(g,x,y);
            known += seen;
            const DisplayColor fog = (x%16 == 0 || y%16 == 0) ? RGB(40,54,70) : RGB(26,37,52);
            if (seen && gate_count<MINI_MAX_CAVES && mini_bombers_cave_door(g,x,y,g->tiles[y][x]))
                gates[gate_count++]=p;
            const DisplayColor color = seen ? terrain(mini_bombers_visible_tile(g,x,y)) : fog;
            if (c.iso)
                display_fill_rectangle(s,p.x-(k==2 ? 2 : 0),p.y,k*k,1,color);
            else
            {
                const Point end = project(c,x+1,y+1);
                display_fill_rectangle(s,p.x,p.y,end.x-p.x,end.y-p.y,color);
            }
        }
    for (int y=0; y<MINI_BOMBERS_ROWS; ++y)
        for (int x=0; x<MINI_BOMBERS_COLUMNS; ++x)
        {
            const int tile = g->tiles[y][x];
            if (tile != MINI_BOMBERS_TREASURE &&
                tile != MINI_BOMBERS_OPEN_EXIT &&
                tile != MINI_BOMBERS_BRIDGE) continue;
            if (!mini_bombers_game_is_revealed(g,x,y)) continue;
            if (tile == MINI_BOMBERS_BRIDGE)
                crossing(s,project(c,x,y),k);
            else
                mark(s,project(c,x,y),tile == MINI_BOMBERS_OPEN_EXIT ? 2*k : k,
                    tile == MINI_BOMBERS_OPEN_EXIT ? (g->boss_hp ? RED : EXIT) : GEM);
        }
    // A survey narrows the search without exposing unexplored terrain.
    const unsigned hint=mini_exit_hint(g);
    if (hint>=4) mark(s,project(c,g->exit_x,g->exit_y),2*k,g->boss_hp ? RED : EXIT);
    else if (hint>=2)
    {
        const int span=hint==2 ? 16 : 8;
        const int left=g->exit_x/span*span, top=g->exit_y/span*span;
        for (int i=0;i<span;i+=2)
            for (int j=0;j<2;j++)
            {
                const Point a=project(c,left+i,top+j*(span-1));
                const Point b=project(c,left+j*(span-1),top+i);
                display_fill_rectangle(s,a.x,a.y,k,k,EXIT);
                display_fill_rectangle(s,b.x,b.y,k,k,EXIT);
            }
    }
    // Draw discovered entrances above terrain and loot, below moving actors.
    for (int i=0; i<gate_count; i++) cave_marker(s,gates[i],k);
    for (int i=0; i<MINI_BOMBERS_MAX_ENEMIES; i++)
    {
        const MiniBombersEnemy *e = &g->enemies[i];
        if (!i && g->boss_hp) mark(s,project(c,e->x,e->y),3*k,FOE);
        else if (e->alive && mini_bombers_game_is_revealed(g,e->x,e->y))
            mark(s,project(c,e->x,e->y),k,FOE);
    }
    const Point me = project(c,g->miner.player_x,g->miner.player_y);
    locator(s,me,k,g->miner.id ? BLUE : RED);
    if (g->coop)
    {
        const Point ally = project(c,g->partner.player_x,g->partner.player_y);
        const DisplayColor color = g->partner.id ? BLUE : RED;
        // A shared tile still shows both colours inside the local crosshair.
        if (abs(ally.x-me.x) <= 3*k && abs(ally.y-me.y) <= 3*k)
            display_fill_rectangle(s,me.x+1,me.y-2*k,2*k,4*k+1,color);
        else mark(s,ally,2*k,color);
    }
    return known*100/(MINI_BOMBERS_ROWS*MINI_BOMBERS_COLUMNS);
}

void mine_menu_draw(const MineMenu *m, DisplaySurface *s, const MiniBombersGame *g,
    bool iso, bool stalled)
{
    const int k = s->width >= 400 ? 2 : 1;
    const bool pocket=s->height==135;
    const DisplayFont small=k==2 || pocket ? DISPLAY_FONT_SMALL : DISPLAY_FONT_TINY;
    const DisplayFont font=k==2 ? DISPLAY_FONT_COMPACT : small;
    const int top = 15*k, bottom = s->height-36*k, cy = (top+bottom)/2;
    const int key = 173*k;
    const bool confirm = m->page == MENU_CONFIRM;
    char buf[32];
    display_clear(s,NIGHT);
    display_fill_rectangle(s,0,0,s->width,top-k,PANEL);
    if (pocket && !confirm)
        snprintf(buf,sizeof(buf),"X%02d Y%02d",g->miner.player_x+1,g->miner.player_y+1);
    else snprintf(buf,sizeof(buf),"MINE %u",g->level);
    label(s,33*k,7*k,buf,font,GOLD,PANEL);
    const char *status = g->status != MINI_BOMBERS_PLAYING ? "ROUND END" :
        !g->coop ? "PAUSED" : stalled ? "SYNCING" : pocket ? "CO-OP" : "CO-OP LIVE";
    label(s,205*k,7*k,status,font,stalled ? RED : g->coop ? EXIT : MUTED,PANEL);
    if (confirm)
    {
        label(s,s->width/2,cy-(pocket ? 19 : 10*k),"LEAVE THIS MINE?",
            k==2 ? DISPLAY_FONT_MEDIUM : pocket ? DISPLAY_FONT_COMPACT : DISPLAY_FONT_SMALL,RED,NIGHT);
        label(s,s->width/2,cy+5*k,pocket ? "You will lose this run." :
            "Return to launcher and lose this run?",small,WHITE,NIGHT);
        if (g->coop) label(s,s->width/2,cy+(pocket ? 21 : 17*k),"Your teammate will disconnect.",small,MUTED,NIGHT);
    }
    else
    {
        display_fill_rectangle(s,4*k,top,166*k,bottom-top,RGB(6,10,17));
        const int percent = draw_chart(s,g,(Chart){87*k,cy,k,iso});
        if (g->boss_hp) snprintf(buf,sizeof(buf),"BOSS HP %u",g->boss_hp);
        else if (mini_exit_hint(g)>=2) snprintf(buf,sizeof(buf),mini_exit_hint(g)==4 ? "EXIT MARKED" : "EXIT ZONE");
        else snprintf(buf,sizeof(buf),"%d%% EXPLORED",percent);
        label(s,113*k,7*k,buf,font,WHITE,PANEL);
        display_fill_rectangle(s,key,top,s->width-key-4*k,bottom-top,PANEL);
        // The narrow screen puts coordinates in the header to keep a full
        // 12-pixel row for each of the seven co-op symbols.
        if (!pocket)
        {
            snprintf(buf,sizeof(buf),"X%02d  Y%02d",g->miner.player_x+1,g->miner.player_y+1);
            label(s,204*k,top+7*k,buf,font,WHITE,PANEL);
        }
        const int legend=top+(pocket ? 0 : 14*k);
        const char *names[] = {"YOU","ALLY","BRIDGE","CAVE","GEM","EXIT","FOE"};
        const DisplayColor colors[] = {g->miner.id ? BLUE : RED,g->partner.id ? BLUE : RED,TIMBER,GATE,GEM,g->boss_hp ? RED : EXIT,FOE};
        const int n = g->coop ? 7 : 6;
        for (int i=0; i<n; i++)
        {
            const int j = !g->coop && i ? i+1 : i;
            const int y = legend+(2*i+1)*(bottom-legend)/(2*n);
            const Point p = {184*k,y};
            if (j == 0) locator(s,p,k,colors[j]);
            else if (j == 2) crossing(s,p,k);
            else if (j == 3) cave_marker(s,p,k);
            else mark(s,p,j == 1 || j == 5 ? 2*k : k,colors[j]);
            label(s,211*k,y,j==5 && g->boss_hp ? "LOCK" : names[j],font,WHITE,PANEL);
        }
    }
    const char *names[] = {confirm ? "CANCEL" : "RESUME",confirm ? "LEAVE" : "HELP",
        "KIT",k==2 ? "LOOT" : "LEAVE","LEAVE"};
    const int count = confirm ? 2 : k==2 ? 5 : 4;
    for (int i=0; i<count; ++i)
    {
        const Rect b = button(s->width,s->height,count,i);
        const bool selected = i == m->selected;
        const DisplayColor accent = i == count-1 ? RED : GOLD;
        const DisplayColor bg = selected ? accent : PANEL;
        display_fill_rectangle(s,b.x,b.y,b.w,b.h,selected ? WHITE : LINE);
        display_fill_rectangle(s,b.x+k,b.y+k,b.w-2*k,b.h-2*k,bg);
        label(s,b.x+b.w/2,b.y+b.h/2,names[i],k==2 ? DISPLAY_FONT_COMPACT : DISPLAY_FONT_SMALL,
            selected ? NIGHT : i == count-1 ? RED : WHITE,bg);
    }
    label(s,s->width/2,s->height-6*k,pocket ? (confirm ? "A Select    B Cancel" :
        "L/R Select   A OK   B Resume") : confirm ? "BTN1 SELECT   BTN2 CANCEL" :
        "MOVE TO SELECT   BTN1 OK   BTN2 RESUME",small,MUTED,NIGHT);
}
