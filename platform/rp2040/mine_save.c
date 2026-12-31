#include "platform/mine_save.h"
#include <stddef.h>
#include <string.h>

#ifndef MINE_SAVE_TEST
#include "hardware/flash.h"
#include "pico/flash.h"
#include "pico/platform.h"
extern uint8_t __flash_binary_end;
#endif

// Stay below the Doom settings/saves on 4 MiB boards, and below the
// preferences and Wi-Fi sectors on 2 MiB boards.
#define SAVE_LIMIT (PICO_FLASH_SIZE_BYTES >= 0x400000u ? 0x3c0000u : \
                    PICO_FLASH_SIZE_BYTES - 2u * FLASH_SECTOR_SIZE)
#define SAVE_BASE (SAVE_LIMIT - 2u * FLASH_SECTOR_SIZE)
#define SAVE_MAGIC 0x31424d50u /* PMB1 */

typedef struct {
    uint32_t magic, sequence;
    MineSave profiles[2];
    uint32_t checksum;
} Record;

typedef struct {
    uint32_t offset;
    union {
        Record record;
        uint8_t page[FLASH_PAGE_SIZE];
    };
} Write;

_Static_assert(sizeof(MineSave)==12 && sizeof(Record)<=FLASH_PAGE_SIZE, "save format");

static uint32_t checksum(const Record *record)
{
    const uint8_t *bytes=(const uint8_t *)record;
    uint32_t sum=2166136261u;
    for (size_t i=0; i<offsetof(Record,checksum); ++i) sum=(sum^bytes[i])*16777619u;
    return sum;
}

static const Record *read_slot(unsigned slot)
{
    const Record *r=(const Record *)(XIP_BASE + SAVE_BASE + slot*FLASH_SECTOR_SIZE);
    return r->magic==SAVE_MAGIC && r->checksum==checksum(r) ? r : NULL;
}

static bool storage_available(void)
{
    return (uintptr_t)&__flash_binary_end - (uintptr_t)XIP_BASE <= SAVE_BASE;
}

static const Record *latest(unsigned *slot)
{
    const Record *a=read_slot(0), *b=read_slot(1);
    *slot=b && (!a || (int32_t)(b->sequence-a->sequence)>0);
    return *slot ? b : a;
}

bool platform_mine_load(bool coop, MineSave *out)
{
    if (!out || !storage_available()) return false;
    unsigned slot;
    const Record *r=latest(&slot);
    if (!r || !r->profiles[coop].lives) return false;
    *out=r->profiles[coop];
    return true;
}

static void program(void *data)
{
    const Write *w=data;
    flash_range_erase(w->offset,FLASH_SECTOR_SIZE);
    flash_range_program(w->offset,w->page,sizeof(w->page));
}

bool platform_mine_save(bool coop, const MineSave *save)
{
    if (!save || !save->lives || !storage_available()) return false;
    unsigned slot;
    const Record *prev=latest(&slot);
    if (prev && !memcmp(&prev->profiles[coop],save,sizeof(*save))) return true;

    // Always retain one complete generation, even during the sector erase.
    slot^=1;
    Write w={.offset=SAVE_BASE+slot*FLASH_SECTOR_SIZE};
    if (prev) w.record=*prev;
    w.record.magic=SAVE_MAGIC;
    ++w.record.sequence;
    w.record.profiles[coop]=*save;
    w.record.checksum=checksum(&w.record);
    if (flash_safe_execute(program,&w,1000)!=PICO_OK) return false;
    const Record *written=read_slot(slot);
    return written && !memcmp(written,&w.record,sizeof(*written));
}
