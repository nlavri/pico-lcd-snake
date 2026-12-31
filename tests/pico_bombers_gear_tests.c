#include "pico_bombers_game.h"
#include <assert.h>
#include <string.h>

static PicoBombersGame room(unsigned level,bool coop)
{
    PicoBombersGame g={.level=level,.coop=coop,.lives=coop ? 6 : 3,.cash=5000,
        .enemy_step_ms=30000,.bomb_capacity=1,.blast_radius=2,.bomb_fuse_ms=1500,
        .spawn_x=5,.spawn_y=5,.miner={.player_x=20,.player_y=20},
        .partner={.player_x=25,.player_y=20,.id=1}};
    return g;
}

static void equipment(void)
{
    PicoBombersGame g=room(1,true);
    for (int item=PB_REMOTE;item<=PB_PACK;item++)
        assert(pico_bombers_game_buy_upgrade(&g,item));
    assert(g.miner.tnt==4 && g.miner.kit.extra_tnt==2);
    assert(!pico_bombers_game_buy_upgrade(&g,PB_BOOTS));
    assert(!pico_bombers_game_buy_upgrade(&g,PB_LANTERN));
    assert(pb_use_tool(&g,TOOL_REMOTE));
    assert(!pico_bombers_can_plant(&g));
    pico_bombers_swap_miners(&g);
    assert(!pb_use_tool(&g,TOOL_TRIGGER));
    pico_bombers_swap_miners(&g);
    assert(pb_use_tool(&g,TOOL_TRIGGER));
    pico_bombers_game_update(&g,1);
    assert(g.lives==6 && !g.miner.kit.armor && g.miner.invulnerable_ms);
    assert(pb_use_tool(&g,TOOL_MINE));
    assert(pico_bombers_game_place_bomb(&g) && g.miner.kit.mine);
    assert(pb_use_tool(&g,TOOL_MINE));
    g.enemies[0]=(PicoBombersEnemy){.alive=true,.x=21,.y=20};
    g.miner.player_y=25;
    pico_bombers_game_update(&g,1000);
    assert(g.bombs[0].active);
    pico_bombers_game_update(&g,33);
    assert(!g.bombs[0].active && !g.enemies[0].alive);
    assert(pb_use_tool(&g,TOOL_CLUSTER));
    g.miner.player_y=30;
    pico_bombers_game_update(&g,1500);
    assert(pico_bombers_game_has_flame(&g,23,25) && pico_bombers_game_has_flame(&g,20,22));
    g.tiles[30][21]=PICO_BOMBERS_ROCK;
    g.tiles[31][20]=PICO_BOMBERS_STREAM;
    g.tiles[29][20]=PICO_BOMBERS_SEALED;
    assert(pb_use_tool(&g,TOOL_MEGA));
    g.miner.player_y=35;
    pico_bombers_game_update(&g,1500);
    assert(!pico_bombers_blocks_miner(g.tiles[30][21]));
    assert(g.tiles[31][20]==PICO_BOMBERS_STREAM && g.tiles[29][20]==PICO_BOMBERS_SEALED);
    assert(pb_use_tool(&g,1) && g.miner.tnt==3);
    pico_bombers_game_start_level(&g,2);
    assert(g.miner.tnt==3 && g.partner.tnt==2 && !g.partner.kit.boots);
    assert(g.miner.kit.lantern && g.miner.kit.boots && !g.miner.kit.mega);
}

static void collect(PicoBombersGame *g,PicoBombersPickupLog *log,PicoBombersTile tile)
{
    int x=g->miner.player_x+1;
    g->miner.offset_x=0;
    g->tiles[20][x]=tile;
    assert(pb_walk_collect(g,1900,0,false,100,log));
    assert(g->miner.player_x==x);
}

static void pickups(void)
{
    PicoBombersGame g=room(1,false);
    PicoBombersPickupLog log={0};
    collect(&g,&log,PB_FEATURE);
    assert(g.cash==5075 && log.recent[0].tile==PB_FEATURE);
    collect(&g,&log,PICO_BOMBERS_DIRT);
    assert(log.recent[0].tile==PB_FEATURE && !log.recent[1].tile);
    for (int i=0;i<5;i++) collect(&g,&log,PICO_BOMBERS_TREASURE);
    for (int i=0;i<5;i++)
        assert(log.recent[i].tile==PICO_BOMBERS_TREASURE && log.recent[i].x==27-i);
    assert(g.cash==5576 && log.remaining_ms==2100);
    pb_walk_collect(&g,0,0,false,2099,&log);
    assert(log.remaining_ms==1 && pb_walk_collect(&g,0,0,false,1,&log));
    assert(!log.remaining_ms && log.recent[0].x==27);
    collect(&g,&log,PICO_BOMBERS_RELIC);
    assert(log.remaining_ms==3600 && log.recent[0].awards==(PICKUP_TNT|PICKUP_SPECIAL));
    assert(g.cash==5876 && g.miner.tnt==1 && g.miner.kit.mine==1);
    g.miner.kit.extra_tnt=7;
    collect(&g,&log,PICO_BOMBERS_RELIC);
    assert(log.recent[0].awards==PICKUP_SPECIAL && g.miner.kit.cluster==1);
    g.miner.kit.mega=5;
    collect(&g,&log,PICO_BOMBERS_RELIC);
    assert(!log.recent[0].awards && g.miner.kit.mega==5 && g.miner.tnt==1);
    assert(pb_walk_collect(&g,0,0,false,3600,&log) && !log.remaining_ms);
    g.bombs[0]=g.bombs[1]=g.bombs[2]=(PicoBombersBomb){.active=true,.tool=TOOL_REMOTE};
    g.bombs[1].owner=1;
    assert(pb_remote_count(&g)==2);
    pico_bombers_swap_miners(&g);
    assert(pb_remote_count(&g)==1);
}

static void rescue(void)
{
    PicoBombersGame g=room(2,true);
    assert(pico_bombers_game_place_bomb(&g));
    pico_bombers_game_update(&g,1500);
    assert(g.miner.down_ms && g.lives==5);
    assert(!pico_bombers_game_place_bomb(&g) && !pico_bombers_walk(&g,1900,0,false,50));
    g.partner.player_x=21;
    pico_bombers_game_update(&g,33);
    assert(!g.miner.down_ms && g.miner.invulnerable_ms && g.lives==6);
    g.partner.player_x=25;
    assert(pico_bombers_game_place_bomb(&g));
    pico_bombers_game_update(&g,1500);
    pico_bombers_game_update(&g,4000);
    assert(g.lives==5 && !g.miner.down_ms && g.miner.player_x==g.spawn_x);
}

static void regions(void)
{
    for (int level=1;level<=PB_MINES;level++)
    {
        PicoBombersGame mine;
        pb_begin(&mine,NULL,NULL,false,level);
        assert(memchr(mine.tiles,PB_FEATURE,sizeof(mine.tiles)));
        if (level%3) continue;
        PicoBombersGame g=room(level,false);
        g.enemies[0]=(PicoBombersEnemy){.x=24,.y=20,.alive=true};
        g.boss_hp=2;
        g.gems=PICO_BOMBERS_TREASURE_COUNT;
        g.tiles[20][20]=PICO_BOMBERS_OPEN_EXIT;
        assert(!pico_bombers_game_place_bomb(&g));
        pico_bombers_game_update(&g,33);
        assert(pb_danger(&g,20,20) && !pb_danger(&g,26,26));
        pico_bombers_game_update(&g,g.warning_ms);
        assert(level==3 ? g.miner.web_ms>0 : g.lives==2);
        assert(!g.warning_ms);
    }
    PicoBombersGame g=room(1,false);
    g.tiles[20][21]=PB_FEATURE;
    assert(pico_bombers_game_move(&g,PICO_BOMBERS_DIRECTION_RIGHT) && g.cash==5075);
    g=room(4,false);
    g.tiles[20][20]=PB_FEATURE;
    PicoBombersGame boots=g;
    boots.miner.kit.boots=1;
    pico_bombers_walk(&g,1800,0,false,75);
    pico_bombers_walk(&boots,1800,0,false,75);
    assert(boots.miner.stride>g.miner.stride);
    g=room(7,false);
    g.tiles[20][22]=PB_FEATURE;
    g.tiles[19][22]=PICO_BOMBERS_ROCK;
    assert(pico_bombers_game_place_bomb(&g));
    pico_bombers_game_update(&g,1500);
    assert(pico_bombers_game_has_flame(&g,23,20) && g.tiles[19][22]==PICO_BOMBERS_ROCK);
    for (int level=10;level<=13;level+=3)
    {
        g=room(level,false);
        g.tiles[20][20]=PB_FEATURE;
        pico_bombers_game_update(&g,300);
        assert(pb_trap_phase(&g,20,20)==1 && g.lives==3);
        pico_bombers_game_update(&g,800);
        assert(g.lives==2);
    }
}

int main(void)
{
    equipment();
    pickups();
    rescue();
    regions();
}
