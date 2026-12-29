#pragma once

#include "app_manager.h"

typedef struct {
    uint32_t duration_us;
    unsigned core;
    bool presented;
    bool probe;
} RenderResult;

bool render_service_start(void);
// Returns -1 on a single-core build or before the worker has run.
int render_service_worker_core(void);
// Poll only from the UI task. Never block waiting for a worker or DMA.
RenderResult render_service_poll(AppManager *manager);

#if APP_ENABLE_SMP
// One off-screen timing sample using the existing worker slot. A successful
// request completes via poll with probe=true and presented=false.
bool render_service_probe(AppManager *manager, const Application *app,
    bool (*prepare)(void *snapshot, size_t capacity));
#endif
