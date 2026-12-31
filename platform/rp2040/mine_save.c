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
#define SAVE_V1 0x31424d50u
#define SAVE_MAGIC 0x32424d50u /* PMB2 */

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

_Static_assert(sizeof(MineSave)==28 && sizeof(Record)<=FLASH_PAGE_SIZE, "save format");

static uint32_t checksum(const void *record, size_t length)
{
    const uint8_t *bytes=(const uint8_t *)record;
    uint32_t sum=2166136261u;
    for (size_t i=0; i<length; ++i) sum=(sum^bytes[i])*16777619u;
    return sum;
}

static bool read_slot(unsigned slot, Record *out)
{
    const uint8_t *page=(const uint8_t *)(XIP_BASE + SAVE_BASE + slot*FLASH_SECTOR_SIZE);
    uint32_t magic;
    memcpy(&magic,page,4);
    if (magic==SAVE_V1)
    {
        // PMB1 stored just the first 12 bytes of each profile.
        uint32_t sum;
        memcpy(&sum,page+32,4);
        if (sum!=checksum(page,32)) return false;
        *out=(Record){.magic=SAVE_MAGIC};
        memcpy(&out->sequence,page+4,4);
        for (int i=0;i<2;i++) memcpy(&out->profiles[i],page+8+12*i,12);
        return true;
    }
    if (magic!=SAVE_MAGIC) return false;
    memcpy(out,page,sizeof(*out));
    return out->checksum==checksum(out,offsetof(Record,checksum));
}

static bool storage_available(void)
{
    return (uintptr_t)&__flash_binary_end - (uintptr_t)XIP_BASE <= SAVE_BASE;
}

static bool latest(unsigned *slot, Record *out)
{
    Record b;
    const bool valid=read_slot(0,out);
    *slot=read_slot(1,&b) && (!valid || (int32_t)(b.sequence-out->sequence)>0);
    if (*slot) *out=b;
    return valid || *slot;
}

bool platform_mine_load(bool coop, MineSave *out)
{
    if (!out || !storage_available()) return false;
    unsigned slot;
    Record r;
    if (!latest(&slot,&r) || !r.profiles[coop].lives) return false;
    *out=r.profiles[coop];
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
    Record prev;
    const bool valid=latest(&slot,&prev);
    if (valid && !memcmp(&prev.profiles[coop],save,sizeof(*save))) return true;

    // Always retain one complete generation, even during the sector erase.
    slot^=1;
    Write w={.offset=SAVE_BASE+slot*FLASH_SECTOR_SIZE};
    if (valid) w.record=prev;
    w.record.magic=SAVE_MAGIC;
    ++w.record.sequence;
    w.record.profiles[coop]=*save;
    w.record.checksum=checksum(&w.record,offsetof(Record,checksum));
    if (flash_safe_execute(program,&w,1000)!=PICO_OK) return false;
    return read_slot(slot,&prev) && !memcmp(&prev,&w.record,sizeof(prev));
}
