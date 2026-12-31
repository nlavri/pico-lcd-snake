// The host picks the run. Guests always join the host's shop, regardless
// of their own checkpoint. Both boards save their own copy at the exit.
enum { RUN_CONTINUE, RUN_NEW, RUN_HOST, RUN_JOIN, RUN_REGIONS, RUN_GUIDE, RUN_COUNT };
enum { START_RUN, START_REGIONS, START_GUIDE };

static MineSave load_profile(bool coop)
{
#if !APP_COOP_SELFTEST
    MineSave save;
    if (platform_mine_load(coop,&save) && save.level<=PB_MINES &&
        save.region<PB_REGIONS && save.lives && save.lives<=(coop ? 6 : 3) &&
        save.radius>=2 && save.radius<=PICO_BOMBERS_MAX_RANGE &&
        save.capacity>=(coop ? 2 : 1) && save.capacity<=PICO_BOMBERS_MAX_CAPACITY &&
        save.fuse_ms>=pb_minimum_fuse(save.radius) && save.fuse_ms<=1500 &&
        save.fuse_ms%250==0) return save;
#else
    (void)coop;
#endif
    return (MineSave){0};
}

static void select_profile(PicoBombersAppState *s, bool coop)
{
    s->hosting=coop;
    s->profile=load_profile(coop);
    s->unlocked=s->profile.region;
#if !APP_COOP_SELFTEST
    const uint8_t legacy=platform_mine_region();
    if (legacy<PB_REGIONS && legacy>s->unlocked) s->unlocked=legacy;
#endif
    s->start_page=START_RUN;
    s->cursor=s->profile.level ? RUN_CONTINUE : RUN_NEW;
}

static void checkpoint_win(PicoBombersAppState *s)
{
#if !APP_COOP_SELFTEST
    const PicoBombersGame *g=&s->game;
    if (g->status!=PICO_BOMBERS_WON || s->saved_win) return;
    s->saved_win=true;
    const bool final=g->level==PB_MINES;
    const uint8_t next=final ? 0 : g->level+1;
    const unsigned region=pb_region(final ? g->level : next);
    if (region>s->unlocked) s->unlocked=region;
    MineSave save={
        .level=next,.region=s->unlocked,.cash=g->cash,
        .lives=final ? g->lives : pb_shop_lives(g,next),
        .fuse_ms=g->bomb_fuse_ms,.radius=g->blast_radius,.capacity=g->bomb_capacity,
    };
    memcpy(save.kits[0],&g->miner.kit,sizeof(PicoBombersKit));
    if (g->coop) memcpy(save.kits[1],&g->partner.kit,sizeof(PicoBombersKit));
    s->save_failed=!platform_mine_save(g->coop,&save);
#else
    (void)s;
#endif
}

static void start_run(PicoBombersAppState *s, bool join, uint8_t level, bool resume)
{
    s->start_visible=false;
    if (s->hosting || join)
    {
        s->multiplayer=true;
        arena_init(&s->arena,!join);
        s->arena.start_level=level;
        if (resume) s->arena.resume=s->profile;
        s->arena.busy=!s->context->network->peer_start(!join);
        s->arena.link.status=PEER_STARTING;
    }
    else
    {
        if (level!=s->game.level) pb_begin(&s->game,game_random,NULL,false,level);
        if (resume) pb_restore_shop(&s->game,&s->profile);
        s->shop_visible=true;
    }
}

static bool has_peers(const PicoBombersAppState *s)
{
    return s->context->network && s->context->network->peer_start;
}

// Use the same row list and geometry for focus, drawing and touch.
typedef struct {
    int top, step, bottom, margin, count, first, visible;
    uint8_t items[RUN_COUNT > PB_REGIONS ? RUN_COUNT : PB_REGIONS];
} StartLayout;

static StartLayout start_layout(const PicoBombersAppState *s, int height)
{
    const bool big=height>=300;
    StartLayout l={.top=big ? 64 : 21, .step=big ? 39 : 18,
        .bottom=height-(big ? 47 : 21),.margin=big ? 24 : 5};
    if (s->start_page==START_REGIONS)
    {
        for (int i=0;i<=s->unlocked;i++) l.items[l.count++]=i;
    }
    else
    {
        if (s->profile.level) l.items[l.count++]=RUN_CONTINUE;
        l.items[l.count++]=RUN_NEW;
        if (!s->hosting && has_peers(s))
        {
            l.items[l.count++]=RUN_HOST;
            l.items[l.count++]=RUN_JOIN;
        }
        if (s->unlocked) l.items[l.count++]=RUN_REGIONS;
        l.items[l.count++]=RUN_GUIDE;
    }
    l.visible=l.count;
    if (big)
    {
        if (l.count==5) l.step=37;
        if (l.count==6) l.step=34;
    }
    else if (s->start_page!=START_REGIONS && l.top+l.count*l.step+15>l.bottom)
    {
        // Keep the text full size and scroll only when saves add rows.
        l.visible=(l.bottom-l.top-15)/l.step;
        for (int i=l.visible;i<l.count;i++)
            if (l.items[i]==s->cursor) l.first=i-l.visible+1;
    }
    return l;
}

static AppResult start_input(PicoBombersAppState *s, const InputEvent *e)
{
    if (e->action!=INPUT_PRESSED) return APP_RESULT_CONTINUE;
    InputButton key=e->button;
    if (s->start_page==START_GUIDE)
    {
        if (s->context->display_height==135 && (key==INPUT_UP || key==INPUT_DOWN))
            s->help_page=(s->help_page+(key==INPUT_UP ? GUIDE_PAGES-1 : 1))%GUIDE_PAGES;
        else if (key==INPUT_A || key==INPUT_B || key==INPUT_CLICK || key==INPUT_TOUCH)
            s->start_page=START_RUN;
        return APP_RESULT_REDRAW;
    }
    const StartLayout l=start_layout(s,s->context->display_height);
    const bool regions=s->start_page==START_REGIONS;
    if (key==INPUT_TOUCH)
    {
        const int width=s->context->display_width;
        if (e->y>=l.bottom)
            key=INPUT_B;
        else
        {
            const int y=(int)e->y-l.top;
            if (e->x<l.margin || e->x>=width-l.margin || y<0 ||
                y>=l.step*l.visible || y%l.step>=l.step-(s->context->display_height>=300 ? 4 : 1)) return APP_RESULT_CONTINUE;
            s->cursor=l.items[l.first+y/l.step];
            key=INPUT_A;
        }
    }
    if (key==INPUT_B)
    {
        if (regions) { s->start_page=START_RUN; s->cursor=RUN_REGIONS; }
        else if (s->hosting) { select_profile(s,false); s->cursor=RUN_HOST; }
        else return APP_RESULT_HOME;
    }
    else if (key==INPUT_UP || key==INPUT_DOWN)
    {
        int i=0;
        while (i<l.count && l.items[i]!=s->cursor) ++i;
        s->cursor=l.items[(i+(key==INPUT_UP ? l.count-1 : 1))%l.count];
    }
    else if (key==INPUT_CLICK || key==INPUT_A)
    {
        if (regions) start_run(s,false,1+s->cursor*PB_REGION_SIZE,false);
        else if (s->cursor==RUN_HOST || s->cursor==RUN_JOIN)
        {
            const bool join=s->cursor==RUN_JOIN;
            select_profile(s,true);
            if (join || (!s->profile.lives && !s->unlocked)) start_run(s,join,1,false);
        }
        else if (s->cursor==RUN_REGIONS) { s->start_page=START_REGIONS; s->cursor=s->unlocked; }
        else if (s->cursor==RUN_GUIDE) { s->start_page=START_GUIDE; s->help_page=0; }
        else if (s->cursor==RUN_CONTINUE) start_run(s,false,s->profile.level,true);
        else start_run(s,false,1,false);
    }
    else return APP_RESULT_CONTINUE;
    return APP_RESULT_REDRAW;
}

static void draw_start(const PicoBombersAppState *s, DisplaySurface *d, bool iso)
{
    const StartLayout l=start_layout(s,d->height);
    const bool big=d->height>=300, regions=s->start_page==START_REGIONS;
    const DisplayColor bg=RGB565(10,16,24), panel=RGB565(26,39,55);
    const DisplayColor gold=RGB565(255,199,83), cyan=RGB565(103,229,242);
    const DisplayFont font=big ? DISPLAY_FONT_MEDIUM : DISPLAY_FONT_COMPACT;
    const int w=d->width;
    display_clear(d,bg);
    const char *title=regions ? "Region select" : s->hosting ? "Host co-op" :
        iso ? pico_bombers_iso_application.name : pico_bombers_application.name;
    centered(d,big ? 10 : 2,title,big ? DISPLAY_FONT_LARGE : DISPLAY_FONT_COMPACT,gold,bg);
    char line[64];
    if (big)
    {
        const char *mode=s->hosting ? "TEAM" : "SOLO";
        if (regions) snprintf(line,sizeof(line),"%s   /   Fresh start at region entrance",mode);
        else if (s->cursor==RUN_HOST || s->cursor==RUN_JOIN)
            strcpy(line,"CO-OP   /   Direct Wi-Fi");
        else if (s->cursor==RUN_GUIDE) strcpy(line,"Controls and objectives");
        else if (s->cursor==RUN_CONTINUE) snprintf(line,sizeof(line),"%s   /   %s",mode,pb_region_name(s->profile.level));
        else snprintf(line,sizeof(line),"%s   /   %s",mode,s->profile.lives && !s->profile.level ? "Campaign cleared" : "15 mines   /   5 regions");
        centered(d,41,line,DISPLAY_FONT_SMALL,cyan,bg);
    }
    for (int i=0;i<l.visible;++i)
    {
        const int y=l.top+i*l.step, item=l.items[l.first+i];
        const bool focus=item==s->cursor;
        const DisplayColor fill=focus ? gold : panel;
        const char *label;
        if (regions) label=pb_region_name(1+item*PB_REGION_SIZE);
        else if (item==RUN_CONTINUE)
        {
            snprintf(line,sizeof(line),"Continue   Mine %u",s->profile.level);
            label=line;
        }
        else if (item==RUN_NEW) label="New Game";
        else if (item==RUN_HOST) label="Host Co-op";
        else if (item==RUN_JOIN) label="Join Co-op";
        else if (item==RUN_REGIONS) label="Region Select";
        else label="How to Play";
        display_fill_rectangle(d,l.margin,y,w-2*l.margin,l.step-(big ? 4 : 1),fill);
        centered(d,y+(big ? (l.step-24)/2 : 1),label,font,focus ? bg : DISPLAY_COLOR_WHITE,fill);
    }
    if (l.visible<l.count)
    {
        const int track=l.step*l.visible;
        display_fill_rectangle(d,w-4,l.top,3,track,panel);
        display_fill_rectangle(d,w-4,l.top+l.first*track/l.count,3,l.visible*track/l.count,cyan);
    }
    if (!regions)
    {
        if (big && l.count<=4) exit_legend(d,iso,(l.top+l.count*l.step+l.bottom)/2);
        else if (!big && l.count==2) exit_legend(d,iso,75);
        if (s->cursor==RUN_CONTINUE)
            snprintf(line,sizeof(line),"$%lu   Lives %u   Blast %u",(unsigned long)s->profile.cash,s->profile.lives,s->profile.radius);
        else if (s->cursor==RUN_HOST) strcpy(line,"Create a Wi-Fi game");
        else if (s->cursor==RUN_JOIN) strcpy(line,"Find a nearby host");
        else if (s->cursor==RUN_REGIONS) strcpy(line,"Start with fresh equipment");
        else if (s->cursor==RUN_GUIDE) strcpy(line,"Movement, gear and goals");
        else if (s->profile.level) strcpy(line,"Replaces save on mine clear");
        else if (s->profile.lives) strcpy(line,"Campaign cleared!");
        else strcpy(line,s->hosting ? "Start a new team game" : "Start a solo game");
        if (!big) centered(d,l.top+l.visible*l.step+3,line,DISPLAY_FONT_SMALL,cyan,bg);
    }
    display_fill_rectangle(d,0,l.bottom,w,d->height-l.bottom,panel);
    if (big && !regions)
        centered(d,l.bottom+4,line,DISPLAY_FONT_COMPACT,cyan,panel);
    centered(d,l.bottom+(big ? (regions ? 16 : 27) : 2),
        big ? "Up / Down   Select      BTN1   Confirm      BTN2   Back" : "A Select   B Back",
        big ? DISPLAY_FONT_SMALL : font,DISPLAY_COLOR_WHITE,panel);
}
