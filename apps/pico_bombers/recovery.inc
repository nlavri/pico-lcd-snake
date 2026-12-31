// Full-state recovery is exceptional. The host freezes at a tick boundary
// and repeats each chunk until acknowledged. The guest reuses its live game
// as staging storage, with input, rendering and saves gated until verified.
// Both boards use the same firmware protocol and little-endian ARM layout.
// Skip process-local RNG pointers entirely, even when a chunk straddles them.
enum {
    SNAPSHOT=16, ACK=32, REQUEST=64,
    PREFIX=offsetof(PicoBombersGame,random_source),
    SUFFIX=offsetof(PicoBombersGame,cash),
    WIRE_SIZE=PREFIX+sizeof(PicoBombersGame)-SUFFIX,
    CHUNK_BYTES=PEER_BYTES-24, CHUNKS=(WIRE_SIZE+CHUNK_BYTES-1)/CHUNK_BYTES
};
_Static_assert(CHUNKS<256,"chunk number must fit in one byte");

unsigned arena_progress(const Arena *a) { return a->chunk*100u/CHUNKS; }

static uint16_t transfer_id(const uint8_t *p) { return (p[12]<<8)|p[13]; }

static void transfer_data(PicoBombersGame *g,uint8_t *payload,unsigned index,bool sending)
{
    uint8_t *bytes=(uint8_t *)g;
    unsigned offset=index*CHUNK_BYTES;
    for (unsigned i=0;i<CHUNK_BYTES && offset<WIRE_SIZE;i++,offset++)
    {
        const unsigned j=offset<PREFIX ? offset : offset+SUFFIX-PREFIX;
        if (sending) payload[i]=bytes[j];
        else bytes[j]=payload[i];
    }
}

static void reset_inputs(Arena *a)
{
    a->consumed=a->remote_bomb=a->bomb=0;
    a->tnt_seq=a->tnt_aim=a->remote_tnt=0;
    a->applied_seq=0;
    a->last_steer=(ArenaInput){0};
    memset(a->history,0,sizeof(a->history));
    memset(a->checks,0,sizeof(a->checks));
}

static void start_transfer(Arena *a,const PicoBombersGame *g)
{
    if (!++a->transfer) a->transfer++;
    a->chunk=0;
    a->syncing=true;
    a->snapshot_hash=state_hash(a,g);
    reset_inputs(a);
}

static void write_chunk(Arena *a,PicoBombersGame *g,uint8_t *out)
{
    if (a->request_sync)
    {
        out[10]|=REQUEST;
        put32(out+12,a->last_seq);
        return;
    }
    out[10]|=a->host ? SNAPSHOT : ACK;
    out[12]=a->transfer>>8;
    out[13]=a->transfer;
    out[14]=a->chunk;
    if (a->host)
    {
        put32(out+16,a->snapshot_hash);
        put32(out+20,a->random);
        transfer_data(g,out+24,a->chunk,true);
    }
    else put32(out+16,a->last_seq);
}

static bool valid_game(const PicoBombersGame *g)
{
    if (!g->level || g->level>PB_MINES || !g->enemy_step_ms ||
        g->status>PICO_BOMBERS_LOST || g->flame_count>PICO_BOMBERS_MAX_FLAMES ||
        g->blast_radius>PICO_BOMBERS_MAX_RANGE || g->miner.id || g->partner.id!=1 ||
        g->bomb_capacity>PICO_BOMBERS_MAX_CAPACITY || !g->coop ||
        g->exit_x<1 || g->exit_x>=PICO_BOMBERS_COLUMNS-1 ||
        g->exit_y<1 || g->exit_y>=PICO_BOMBERS_ROWS-1 ||
        g->spawn_x<1 || g->spawn_x>=PICO_BOMBERS_COLUMNS-2 ||
        g->spawn_y<1 || g->spawn_y>=PICO_BOMBERS_ROWS-1) return false;
    for (unsigned i=0;i<2;i++)
    {
        const PicoBombersMiner *m=i ? &g->partner : &g->miner;
        if (m->player_x<1 || m->player_x>=PICO_BOMBERS_COLUMNS-1 ||
            m->player_y<1 || m->player_y>=PICO_BOMBERS_ROWS-1) return false;
    }
    for (unsigned i=0;i<PICO_BOMBERS_MAX_BOMBS;i++)
    {
        const PicoBombersBomb *b=&g->bombs[i];
        if (b->active && (b->x<1 || b->x>=PICO_BOMBERS_COLUMNS-1 ||
            b->y<1 || b->y>=PICO_BOMBERS_ROWS-1 || b->aim>8 ||
            (b->tool && (b->tool<TOOL_REMOTE || b->tool>TOOL_MEGA)))) return false;
    }
    for (unsigned i=0;i<PICO_BOMBERS_MAX_ENEMIES;i++)
    {
        const PicoBombersEnemy *e=&g->enemies[i];
        if (e->alive && (e->x<1 || e->x>=PICO_BOMBERS_COLUMNS-1 ||
            e->y<1 || e->y>=PICO_BOMBERS_ROWS-1 || e->kind>=PB_ENEMY_KINDS)) return false;
    }
    for (unsigned i=0;i<g->flame_count;i++)
        if (!g->flames[i].ticks || g->flames[i].ticks>PICO_BOMBERS_FLAME_TICKS ||
            g->flames[i].cell>=PICO_BOMBERS_COLUMNS*PICO_BOMBERS_ROWS) return false;
    return true;
}

static void read_chunk(Arena *a,PicoBombersGame *g,const uint8_t *in,uint16_t round,uint32_t tick)
{
    if (!transfer_id(in) || in[14]>=CHUNKS) return;
    if (!a->syncing || transfer_id(in)!=a->transfer)
    {
        a->syncing=true;
        a->request_sync=a->shopping=false;
        a->transfer=transfer_id(in);
        a->chunk=0;
        a->round=round;
        a->tick=tick;
        reset_inputs(a);
    }
    if (in[14]!=a->chunk) return;
    // A restart from chunk zero must also refresh the checksum and RNG.
    if (!a->chunk)
    {
        a->random=get32(in+20);
        a->snapshot_hash=get32(in+16);
    }
    uint8_t data[CHUNK_BYTES];
    memcpy(data,in+24,sizeof(data));
    transfer_data(g,data,a->chunk,false);
    if (++a->chunk!=CHUNKS) return;
    if (state_hash(a,g)!=a->snapshot_hash || !valid_game(g))
    {
        a->chunk=0;
        return;
    }
    g->random_source=random_value;
    g->random_context=a;
    pico_bombers_swap_miners(g);
}
