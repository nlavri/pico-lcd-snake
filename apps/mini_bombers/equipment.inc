// Three visible rows on every display. The final page overlaps the
// preceding page by one row so there is never a blank purchase target.
static const char *const gear_names[]={
    "Blast","Fuse","Capacity","Remote","Proximity","Cluster","Mega TNT",
    "Armor","Boots","Lantern","TNT pack"
};
static const char *const gear_help[]={
    "Team blast radius","Team fuse time","Team active bombs","Trigger from Kit",
    "Arms in 1s near foes","Four bursts after 1.5s","Breaks rock in 1.5s",
    "Absorbs one hit","Faster in mud","Wider exploration","Two extra TNT"
};
_Static_assert(sizeof(gear_names)/sizeof(*gear_names)==MINI_BOMBERS_EQUIPMENT_COUNT,"shop rows");

static unsigned first_item(unsigned cursor)
{
    return cursor/3*3>MINI_BOMBERS_EQUIPMENT_COUNT-3 ? MINI_BOMBERS_EQUIPMENT_COUNT-3 : cursor/3*3;
}

static AppResult shop_input(MiniBombersAppState *s,const InputEvent *e)
{
    Arena *a=&s->arena;
    if (e->action!=INPUT_PRESSED || (s->multiplayer && a->done)) return APP_RESULT_CONTINUE;
    const int w=s->context->display_width,h=s->context->display_height;
    const bool tap=e->button==INPUT_TOUCH, big=h>=300;
    if (e->button==INPUT_B || (tap && e->y>=h-(big ? 36 : 20)))
    {
        if (s->multiplayer) arena_action(a,&s->game);
        else s->shop_visible=false;
        return APP_RESULT_REDRAW;
    }
    const int n=MINI_BOMBERS_EQUIPMENT_COUNT;
    int delta=e->button==INPUT_UP ? -1 : e->button==INPUT_DOWN ? 1 :
        e->button==INPUT_LEFT ? -3 : e->button==INPUT_RIGHT ? 3 : 0;
    if (tap && big && e->y>=240 && e->y<284) delta=e->x<w/2 ? -3 : 3;
    if (delta)
    {
        s->shop_selection=(s->shop_selection+n+delta)%n;
        return APP_RESULT_REDRAW;
    }
    if (tap)
    {
        const int pitch=big ? 48 : 25;
        const int y=(int)e->y-(big ? 92 : 24);
        if (y<0 || y>=3*pitch || y%pitch>=pitch-3 || e->x<6 || e->x>=w-6)
            return APP_RESULT_CONTINUE;
        s->shop_selection=first_item(s->shop_selection)+y/pitch;
    }
    else if (e->button!=INPUT_A && e->button!=INPUT_CLICK) return APP_RESULT_CONTINUE;
    if (s->multiplayer) arena_buy(a,&s->game,s->shop_selection);
    else mini_bombers_game_buy_upgrade(&s->game,s->shop_selection);
    return APP_RESULT_REDRAW;
}

static const unsigned tools[]={0,TOOL_REMOTE,TOOL_TRIGGER,TOOL_MINE,TOOL_CLUSTER,TOOL_MEGA};
static const char *const tool_names[]={"Aim TNT","Remote","Detonate","Proximity","Cluster","Mega TNT"};
enum { TOOL_COUNT=sizeof(tools)/sizeof(*tools) };

static unsigned stock(const MiniBombersGame *g,unsigned row)
{
    if (!row) return g->miner.tnt;
    if (row==2) return mini_remote_count(g);
    return ((const uint8_t *)&g->miner.kit)[tools[row]-TOOL_REMOTE];
}

static void open_kit(MiniBombersAppState *s)
{
    s->held_directions=0;
    s->aim=3;
    s->menu=(MineMenu){.page=MENU_KIT};
    if (s->context->display_height>=300 || !s->game.miner.tnt) return;
    // Keep the stick-click shortcut on the pocket display.
    s->menu.page=MENU_TNT;
    for (unsigned i=1;i<TOOL_COUNT;i++)
        if (stock(&s->game,i)) { s->menu.page=MENU_KIT; break; }
}

static AppResult kit_input(MiniBombersAppState *s,const InputEvent *e)
{
    if (e->action!=INPUT_PRESSED) return APP_RESULT_CONTINUE;
    MineMenu *m=&s->menu;
    const bool big=s->context->display_height>=300;
    if (e->button==INPUT_B || (s->click_switch && e->button==INPUT_CLICK) ||
        (e->button==INPUT_TOUCH && e->y>=s->context->display_height-40))
        m->page=MENU_CLOSED;
    else if (e->button==INPUT_UP || e->button==INPUT_DOWN)
        m->selected=(m->selected+(e->button==INPUT_UP ? TOOL_COUNT-1 : 1))%TOOL_COUNT;
    else if (e->button==INPUT_CLICK || e->button==INPUT_A || e->button==INPUT_TOUCH)
    {
        if (e->button==INPUT_TOUCH)
        {
            const int y=(int)e->y-(big ? 42 : 18), pitch=big ? 38 : 16;
            if (y<0 || y>=TOOL_COUNT*pitch) return APP_RESULT_CONTINUE;
            m->selected=y/pitch;
        }
        const unsigned tool=tools[m->selected];
        if (!stock(&s->game,m->selected)) return APP_RESULT_REDRAW;
        if (!tool) m->page=MENU_TNT;
        else if (tool==TOOL_TRIGGER || mini_bombers_can_plant(&s->game))
        {
            if (s->multiplayer ? arena_tnt(&s->arena,tool) : mini_use_tool(&s->game,tool))
                m->page=MENU_CLOSED;
        }
    }
    return APP_RESULT_REDRAW;
}

static void draw_kit(DisplaySurface *d,const MiniBombersAppState *s)
{
    const bool big=d->height>=300;
    const DisplayColor dark=0x0883,gold=0xfe2a;
    const MiniKit *kit=&s->game.miner.kit;
    display_clear(d,dark);
    char line[52];
    if (big)
        snprintf(line,sizeof(line),"Armor %u/2   Boots %s   Lantern %s",kit->armor,
            kit->boots ? "On" : "Off",kit->lantern ? "On" : "Off");
    else
        snprintf(line,sizeof(line),"Armor %u   Boots %s   Lamp %s",kit->armor,kit->boots?"on":"-",kit->lantern?"on":"-");
    centered(d,big ? 12 : 2,line,big ? DISPLAY_FONT_COMPACT : DISPLAY_FONT_SMALL,gold,dark);
    for (int i=0;i<TOOL_COUNT;i++)
    {
        const bool active=s->menu.selected==i;
        const unsigned count=stock(&s->game,i);
        const int y=(big ? 42 : 18)+i*(big ? 38 : 16);
        const DisplayColor fill=active ? gold : 0x1926;
        display_fill_rectangle(d,6,y,d->width-12,big ? 34 : 15,fill);
        const DisplayColor ink=active ? dark : count ? DISPLAY_COLOR_WHITE : 0x8c50;
        if (big)
        {
            static const char *const usage[]={"Aim and plant","Plant here","Fire all","Enemy trap","Four bursts","Break rock"};
            display_draw_text_with_font(d,20,y+7,i ? tool_names[i] : "TNT",DISPLAY_FONT_MEDIUM,ink,fill);
            display_draw_text_with_font(d,192,y+9,usage[i],DISPLAY_FONT_COMPACT,ink,fill);
            snprintf(line,sizeof(line),i==2 ? "%u live" : "x%u",count);
            display_draw_text_with_font(d,d->width-22-display_text_width(line,DISPLAY_FONT_COMPACT),
                y+9,line,DISPLAY_FONT_COMPACT,active ? dark : count ? gold : ink,fill);
        }
        else
        {
            snprintf(line,sizeof(line),"%-10s %s%u",tool_names[i],i==2 ? "live " : "x",count);
            centered(d,y+2,line,DISPLAY_FONT_SMALL,ink,fill);
        }
    }
    const int i=s->menu.selected;
    const char *hint=!stock(&s->game,i) ? "Empty" : i!=2 && !mini_bombers_can_plant(&s->game) ?
        "Bomb busy" : i==2 ? "Fire remote" : i==0 ? "Aim TNT" : "Plant here";
    snprintf(line,sizeof(line),"%s%s %s   %s Back",big ? "Up/Down   " : "",big?"BTN1":"A",hint,big?"BTN2":"B");
    centered(d,d->height-(big ? 30 : 16),line,big ? DISPLAY_FONT_COMPACT : DISPLAY_FONT_SMALL,gold,dark);
}

static void draw_shop(DisplaySurface *d,const MiniBombersAppState *s)
{
    const bool big=d->height>=300;
    const MiniBombersGame *g=&s->game;
    const int cursor=s->shop_selection, first=first_item(cursor);
    const DisplayColor dark=0x0883,gold=0xfe2a,cyan=0x7f3b,white=DISPLAY_COLOR_WHITE;
    char line[64];
    display_clear(d,dark);
    if (big) centered(d,5,mini_region_name(g->level),DISPLAY_FONT_MEDIUM,gold,dark);
    snprintf(line,sizeof(line),"Mine %u/15  $%lu  %u/11",g->level,(unsigned long)g->cash,cursor+1);
    centered(d,big ? 30 : 3,line,big ? DISPLAY_FONT_COMPACT : DISPLAY_FONT_SMALL,white,dark);
    mission_text(line,sizeof(line),g,false,!big);
    if (s->save_failed) strcpy(line,"Checkpoint save failed");
    centered(d,big ? 52 : 100,line,DISPLAY_FONT_SMALL,cyan,dark);
    if (big)
    {
        for (int i=0;i<MINI_MINES;i++)
        {
            const int x=36+i*27+6*(i/3);
            const DisplayColor c=i+1<g->level ? cyan : i+1==g->level ? gold : 0x422a;
            if (i%3==2) diamond(d,x,76,5,c);
            else display_fill_rectangle(d,x-9,72,18,8,c);
        }
    }
    for (int row=0;row<3;row++)
    {
        const int i=first+row,y=(big ? 92 : 24)+row*(big ? 48 : 25);
        const uint16_t cost=mini_bombers_game_upgrade_cost(g,i);
        const DisplayColor fill=i==cursor ? 0x2aab : 0x1926;
        display_fill_rectangle(d,6,y,d->width-12,big ? 45 : 22,fill);
        if (i==cursor) display_fill_rectangle(d,6,y,4,big ? 45 : 22,gold);
        if (i==MINI_BOMBERS_EQUIPMENT_FUSE)
            snprintf(line,sizeof(line),"Fuse %u.%02us",g->bomb_fuse_ms/1000,(g->bomb_fuse_ms%1000)/10);
        else snprintf(line,sizeof(line),"%s %u",gear_names[i],i==0 ? g->blast_radius : i==2 ?
            g->bomb_capacity : ((const uint8_t *)&g->miner.kit)[i-MINI_REMOTE]);
        display_draw_text_with_font(d,15,y+(big ? 4 : 3),line,DISPLAY_FONT_COMPACT,white,fill);
        const bool longer=i==0 && cost && g->bomb_fuse_ms<mini_minimum_fuse(g->blast_radius+1);
        if (big)
            display_draw_text_with_font(d,15,y+25,longer ? "Also extends fuse" : gear_help[i],
                DISPLAY_FONT_SMALL,cyan,fill);
        if (cost) snprintf(line,sizeof(line),"$%u%s",cost,!big && longer ? "+F" : "");
        else strcpy(line,i==1 ? "SAFE" : "MAX");
        const DisplayFont f=big ? DISPLAY_FONT_MEDIUM : DISPLAY_FONT_SMALL;
        display_draw_text_with_font(d,d->width-14-display_text_width(line,f),y+(big ? 12 : 5),
            line,f,cost>g->cash ? 0xfb6a : gold,fill);
    }
    if (big)
    {
        display_fill_rectangle(d,6,240,230,41,0x1926);
        display_fill_rectangle(d,244,240,230,41,0x1926);
        display_draw_text_with_font(d,49,252,"< Previous",DISPLAY_FONT_COMPACT,gold,0x1926);
        display_draw_text_with_font(d,326,252,"Next >",DISPLAY_FONT_COMPACT,gold,0x1926);
    }
    const Arena *a=&s->arena;
    const char *hint=s->multiplayer && a->done ? "Waiting for teammate" :
        s->multiplayer && !a->host && a->purchase!=a->receipt ? "Buying..." :
        big ? (s->multiplayer ? (cursor<3 ? "Team   BTN1 Buy   BTN2 Ready" : "Personal   BTN1 Buy   BTN2 Ready")
              : "BTN1 Buy    BTN2 Start") :
        s->multiplayer ? (cursor<3 ? "Team   A Buy   B Ready" : "Personal  A Buy  B Ready") : "A Buy   B Start   L/R Page";
    centered(d,d->height-(big ? 27 : 17),hint,big ? DISPLAY_FONT_COMPACT : DISPLAY_FONT_SMALL,white,dark);
}
