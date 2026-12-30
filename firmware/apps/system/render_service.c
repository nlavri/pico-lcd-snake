#include "render_service.h"
#include "platform/time.h"

#if APP_COOP_SELFTEST
static bool overlap_enabled = true;
void render_service_test_overlap(bool enable) { overlap_enabled = enable; }
#else
#define overlap_enabled true
#endif

#if APP_ENABLE_SMP || APP_DISPLAY_ROW_FENCE
#include "FreeRTOS.h"
#include "task.h"
#endif

#if APP_ENABLE_SMP
#include "semphr.h"
#include "pico/stdlib.h"

enum { SNAPSHOT_BYTES = 8192, RENDER_STACK_WORDS = 3072 };

static struct {
    const Application *app;
    DisplaySurface *surface;
    uint32_t generation;
    uint32_t duration_us;
    uint32_t wait_us;
    uint32_t led_rgb;
    bool probe;
    WaitForRows wait_rows;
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
static bool ready;     // Worker finished before the final byte left SPI.
#endif

#if APP_DISPLAY_ROW_FENCE
static void wait_for_rows(unsigned end)
{
    if (display_released_rows() >= end) return;
#if APP_ENABLE_SMP
    const uint32_t start = platform_time_us();
#endif
    do { vTaskDelay(1); } while (display_released_rows() < end);
#if APP_ENABLE_SMP
    job.wait_us += platform_time_us()-start;
#endif
}
#endif

#if APP_ENABLE_SMP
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
        job.wait_us = 0;
        const uint32_t start = platform_time_us();
        job.led_rgb = app_render_frame(job.app,job.snapshot.bytes,job.surface,job.wait_rows);
        job.duration_us = platform_time_us()-start-job.wait_us;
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

static RenderResult submit(AppManager *manager, uint32_t duration, unsigned core, uint32_t led_rgb)
{
    ManagedApplication *slot = manager->active_slot;
    const bool sent = display_present_async(manager->surface);
    if (!sent) manager->redraw_requested = true;
    else if (slot->application->render_complete)
        slot->application->render_complete(slot->state,duration);
    return (RenderResult){.duration_us=duration,.core=core,.presented=sent,
        .led_rgb=sent ? led_rgb : 0};
}

RenderResult render_service_poll(AppManager *manager)
{
    RenderResult result = {0};
    ManagedApplication *slot = manager->active_slot;
    bool available = display_present_complete();
#if APP_ENABLE_SMP
    if (in_flight)
    {
        if (!ready) ready = xSemaphoreTake(done,0) == pdTRUE;
        if (!ready || !available) return result;
        ready = in_flight = false;
        if (job.probe)
        {
            job.probe = false;
            manager->redraw_requested = true;
            return (RenderResult){.core=1,.duration_us=job.duration_us,.probe=true};
        }
        if (slot && manager->generation == job.generation && slot->application == job.app)
        {
            result = submit(manager,job.duration_us,1,job.led_rgb);
            if (!result.presented) return result;
            available = display_present_complete();
        }
        // A different activation discards the old frame and keeps its redraw.
    }
#endif
    if (!slot || !manager->redraw_requested || !slot->application->render) return result;
#if APP_ENABLE_SMP
    const Application *app = slot->application;
    job.wait_rows = NULL;
#if APP_DISPLAY_ROW_FENCE
    if (!available && app->render_rows && overlap_enabled) job.wait_rows = wait_for_rows;
#endif
    if (!available && !job.wait_rows) return result;
    if (app->capture_render &&
        app->capture_render(slot->state,job.snapshot.bytes,sizeof(job.snapshot.bytes)))
    {
        job.app = app;
        job.surface = manager->surface;
        job.generation = manager->generation;
        manager->redraw_requested = false;
        in_flight = true;
        xTaskNotifyGive(worker);
        return result;
    }
#endif
    WaitForRows fence = NULL;
#if APP_DISPLAY_ROW_FENCE && !APP_ENABLE_SMP
    // On the single-core Pico W the previous transfer can keep running
    // during the next draw. Only ordered renderers can safely do this.
    if (!available && overlap_enabled && slot->application->render_rows)
        fence = wait_for_rows;
#endif
    if (!available && !fence) return result;
    const uint32_t start = platform_time_us();
    uint32_t led_rgb;
    if (!app_manager_render(manager,&led_rgb,fence)) return result;
#if APP_DISPLAY_ROW_FENCE && !APP_ENABLE_SMP
    // Even the last released DMA byte can still be in the SPI shifter.
    if (fence) while (!display_present_complete()) vTaskDelay(1);
#endif
    return submit(manager,platform_time_us()-start,0,led_rgb);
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
    job.wait_rows = NULL;
    in_flight = true;
    xTaskNotifyGive(worker);
    return true;
}
#endif
