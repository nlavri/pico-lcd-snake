#include "render_service.h"
#include "platform/time.h"

#if APP_ENABLE_SMP
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include "pico/stdlib.h"

enum { SNAPSHOT_BYTES = 8192, RENDER_STACK_WORDS = 3072 };

static struct {
    const Application *app;
    DisplaySurface *surface;
    uint32_t generation;
    uint32_t duration_us;
    bool probe;
    union {
        max_align_t alignment;
        uint8_t bytes[SNAPSHOT_BYTES];
    } snapshot;
} job;

static StaticTask_t worker_storage;
static StackType_t worker_stack[RENDER_STACK_WORDS];
static TaskHandle_t worker;
static StaticSemaphore_t done_storage;
static SemaphoreHandle_t done;
static int worker_core = -1;
static bool in_flight; // UI task only.

// Ownership passes to the worker by notification and back by semaphore.
// The worker runs only the pure render callback. Core 0 owns SPI and DMA.
static void render_task(void *unused)
{
    (void)unused;
    hard_assert(get_core_num() == 1);
    taskENTER_CRITICAL();
    worker_core = get_core_num();
    taskEXIT_CRITICAL();
    for (;;)
    {
        ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
        const uint32_t start = platform_time_us();
        job.app->render(job.snapshot.bytes,job.surface);
        job.duration_us = platform_time_us()-start;
        xSemaphoreGive(done);
    }
}
#endif

int render_service_worker_core(void)
{
#if APP_ENABLE_SMP
    taskENTER_CRITICAL();
    const int core = worker_core;
    taskEXIT_CRITICAL();
    return core;
#else
    return -1;
#endif
}

bool render_service_start(void)
{
#if APP_ENABLE_SMP
    done = xSemaphoreCreateBinaryStatic(&done_storage);
    if (!done) return false;
    worker = xTaskCreateStaticAffinitySet(render_task,"render",RENDER_STACK_WORDS,
        NULL,2,worker_stack,&worker_storage,2u);
    return worker != NULL;
#else
    return true;
#endif
}

static RenderResult submit(AppManager *manager, uint32_t duration, unsigned core)
{
    ManagedApplication *slot = manager->active_slot;
    const bool sent = display_present_async(manager->surface);
    if (!sent) manager->redraw_requested = true;
    else if (slot->application->render_complete)
        slot->application->render_complete(slot->state,duration);
    return (RenderResult){.duration_us=duration,.core=core,.presented=sent};
}

RenderResult render_service_poll(AppManager *manager)
{
    const RenderResult idle = {0};
    ManagedApplication *slot = manager->active_slot;
#if APP_ENABLE_SMP
    if (in_flight)
    {
        if (xSemaphoreTake(done,0) != pdTRUE) return idle;
        in_flight = false;
        if (job.probe)
        {
            job.probe = false;
            manager->redraw_requested = true;
            return (RenderResult){.core=1,.duration_us=job.duration_us,.probe=true};
        }
        if (slot && manager->generation == job.generation && slot->application == job.app)
            return submit(manager,job.duration_us,1);
        // A switch or restart invalidated the frame. The new app is dirty.
    }
#endif
    // Even when clean, finish any outstanding SPI transfer and release CS.
    if (!display_present_complete() || !slot || !manager->redraw_requested ||
        !slot->application->render) return idle;
#if APP_ENABLE_SMP
    const Application *app = slot->application;
    if (app->capture_render &&
        app->capture_render(slot->state,job.snapshot.bytes,sizeof(job.snapshot.bytes)))
    {
        job.app = app;
        job.surface = manager->surface;
        job.generation = manager->generation;
        manager->redraw_requested = false;
        in_flight = true;
        xTaskNotifyGive(worker);
        return idle;
    }
#endif
    const uint32_t start = platform_time_us();
    if (!app_manager_render(manager)) return idle;
    return submit(manager,platform_time_us()-start,0);
}

#if APP_ENABLE_SMP
bool render_service_probe(AppManager *manager, const Application *app,
    bool (*prepare)(void *, size_t))
{
    if (in_flight || manager->redraw_requested || !display_present_complete() ||
        !prepare(job.snapshot.bytes,sizeof(job.snapshot.bytes))) return false;
    job.app = app;
    job.surface = manager->surface;
    job.probe = true;
    in_flight = true;
    xTaskNotifyGive(worker);
    return true;
}
#endif
