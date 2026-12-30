#pragma once

#include "app_manager.h"

typedef struct {
    uint32_t duration_us;
    uint32_t led_rgb;
    unsigned core;
    bool presented;
    bool probe;
} RenderResult;

bool render_service_start(void);
#if APP_COOP_SELFTEST
void render_service_test_overlap(bool enable);
#endif
// Returns -1 on a single-core build or before the worker has run.
int render_service_worker_core(void);
// Poll only from the UI task. Worker completion is nonblocking. An inline
// ordered renderer may yield while DMA releases the next rows.
RenderResult render_service_poll(AppManager *manager);

#if APP_ENABLE_SMP
// One off-screen timing sample using the existing worker slot. A successful
// request completes via poll with probe=true and presented=false.
bool render_service_probe(AppManager *manager, const Application *app,
    bool (*prepare)(void *snapshot, size_t capacity));
#endif
