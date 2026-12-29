#ifndef PICO_LCD_MINI_BOMBERS_APP_H
#define PICO_LCD_MINI_BOMBERS_APP_H

#include "app.h"

extern const Application mini_bombers_application;
extern const Application mini_bombers_iso_application;

typedef struct {
    const char *phase;
    uint32_t tick, received, stale_ms, pending;
    bool host, stalled;
} MiniBombersStats;

bool mini_bombers_stats(const void *state, MiniBombersStats *stats);
bool mini_bombers_prepare_benchmark(void *snapshot, size_t capacity);

#endif
