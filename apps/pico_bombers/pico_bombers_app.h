#ifndef PICO_LCD_PICO_BOMBERS_APP_H
#define PICO_LCD_PICO_BOMBERS_APP_H

#include "app.h"

extern const Application pico_bombers_application;
extern const Application pico_bombers_iso_application;

typedef struct {
    const char *phase;
    uint32_t tick, received, stale_ms, pending;
    bool host, stalled;
} PicoBombersStats;

bool pico_bombers_stats(const void *state, PicoBombersStats *stats);
bool pico_bombers_prepare_benchmark(void *snapshot, size_t capacity);

#endif
