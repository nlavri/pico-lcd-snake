#include <assert.h>
#include <stdint.h>
#include <string.h>

#define MINE_SAVE_TEST 1
#define FLASH_SECTOR_SIZE 4096u
#define FLASH_PAGE_SIZE 256u
#define PICO_OK 0
static _Alignas(4) uint8_t flash[PICO_FLASH_SIZE_BYTES];
#define XIP_BASE ((uintptr_t)flash)
static unsigned image_size, writes, prefix;
#define __flash_binary_end flash[image_size]
static int flash_safe_execute(void (*fn)(void *),void *data,unsigned timeout)
{
    assert(timeout>0);
    fn(data);
    return 0;
}
static void flash_range_erase(unsigned offset,unsigned length)
{
    assert(offset%FLASH_SECTOR_SIZE==0 && length==FLASH_SECTOR_SIZE);
    memset(flash+offset,0xff,length);
    writes++;
}
static void flash_range_program(unsigned offset,const uint8_t *page,unsigned length)
{
    assert(length==FLASH_PAGE_SIZE);
    memcpy(flash+offset,page,prefix);
}
#include "../platform/rp2040/mine_save.c"

int main(void)
{
    assert(SAVE_BASE==(sizeof(flash)==0x400000 ? 0x3be000 : 0x1fc000));
    memset(flash,0xff,sizeof(flash));
    flash[SAVE_LIMIT]=0x42;
    flash[SAVE_BASE-1]=0x11;
    prefix=FLASH_PAGE_SIZE;
    MineSave solo={.cash=555,.level=2,.lives=2,.radius=3,.capacity=1,.fuse_ms=1250};
    MineSave team={.cash=813,.level=4,.lives=5,.radius=4,.capacity=2,.fuse_ms=1500,.region=1};
    MineSave out;
    assert(!platform_mine_load(false,&out));
    // Previous two-profile PMB1 journal plus an interrupted migration.
    uint32_t legacy[9]={SAVE_V1,81};
    memcpy(legacy+2,&solo,12);
    memcpy(legacy+5,&team,12);
    legacy[8]=checksum(legacy,32);
    memcpy(flash+SAVE_BASE,legacy,sizeof(legacy));
    assert(platform_mine_load(false,&out) && !memcmp(&out,&solo,sizeof(out)));
    assert(platform_mine_load(true,&out) && !memcmp(&out,&team,sizeof(out)));
    solo.kits[0][3]=2;
    team.kits[1][6]=1;
    prefix=16;
    assert(!platform_mine_save(false,&solo));
    assert(platform_mine_load(false,&out) && !out.kits[0][3]);
    prefix=FLASH_PAGE_SIZE;
    assert(platform_mine_save(false,&solo));
    assert(platform_mine_load(true,&out) && out.cash==team.cash);
    memset(flash+SAVE_BASE,0xff,SAVE_LIMIT-SAVE_BASE);
    writes=0;
    assert(platform_mine_save(false,&solo));
    assert(!platform_mine_load(true,&out));
    assert(platform_mine_save(true,&team));
    assert(platform_mine_save(false,&solo) && writes==2);
    // Reset after erasing or after each partial prefix of a new generation.
    MineSave next=solo;
    next.level++;
    for (prefix=0;prefix<sizeof(Record);prefix++)
    {
        assert(!platform_mine_save(false,&next));
        assert(platform_mine_load(false,&out) && !memcmp(&out,&solo,sizeof(out)));
        assert(platform_mine_load(true,&out) && !memcmp(&out,&team,sizeof(out)));
    }
    prefix=FLASH_PAGE_SIZE;
    assert(platform_mine_save(false,&next));
    assert(platform_mine_load(false,&out) && out.level==3);
    assert(platform_mine_load(true,&out) && out.cash==team.cash);
    unsigned slot;
    Record record;
    assert(latest(&slot,&record));
    flash[SAVE_BASE+slot*FLASH_SECTOR_SIZE+offsetof(Record,profiles)]^=1;
    assert(platform_mine_load(false,&out) && out.level==2);
    image_size=SAVE_BASE+1;
    assert(!platform_mine_save(true,&team) && !platform_mine_load(false,&out));
    assert(flash[SAVE_LIMIT]==0x42 && flash[SAVE_BASE-1]==0x11);
}
