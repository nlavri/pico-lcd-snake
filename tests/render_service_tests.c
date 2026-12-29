#include <assert.h>
#include <setjmp.h>
#include <string.h>
#include "render_service.h"
#include "task.h"

static TaskHandle_t pending;
static jmp_buf suspended;
static bool dma_busy, reject, allow_capture = true;
static unsigned draws, submits, completions, drawn_value;
static uint32_t clock_us;

uint32_t platform_time_us(void) { return ++clock_us; }
bool display_present_complete(void) { return !dma_busy; }
bool display_present_async(DisplaySurface *surface)
{
    assert(surface && !dma_busy && !pending);
    if (reject) return false;
    submits++;
    return dma_busy = true;
}

void xTaskNotifyGive(TaskHandle_t worker)
{
    assert(!pending && !dma_busy);
    pending = worker;
}

void ulTaskNotifyTake(int clear, uint32_t timeout)
{
    assert(clear && timeout==portMAX_DELAY);
    if (!pending) longjmp(suspended,1);
    pending = NULL;
}

static void finish_frame(void)
{
    assert(pending);
    if (!setjmp(suspended)) pending(NULL);
}

static bool capture(const void *src, void *dest, size_t capacity)
{
    if (!allow_capture) return false;
    assert(capacity >= sizeof(unsigned));
    memcpy(dest,src,sizeof(unsigned));
    return true;
}

static void draw(const void *src, DisplaySurface *surface)
{
    assert(surface && !dma_busy);
    memcpy(&drawn_value,src,sizeof(unsigned));
    draws++;
}

static bool prepare(void *snapshot, size_t capacity)
{
    assert(capacity >= sizeof(unsigned));
    *(unsigned *)snapshot = 42;
    return true;
}

static void complete(void *state, uint32_t us)
{
    assert(state && us==1);
    completions++;
}

int main(void)
{
    const Application app = {.capture_render=capture,.render=draw,.render_complete=complete};
    unsigned live = 7;
    ManagedApplication slot = {.application=&app,.state=&live};
    DisplaySurface surface = {0};
    AppManager m = {.active_slot=&slot,.surface=&surface,.redraw_requested=true};
    assert(render_service_start());
    assert(!render_service_poll(&m).presented && pending);
    live = 9;
    m.redraw_requested = true;
    assert(!render_service_poll(&m).presented && draws==0);
    finish_frame();
    assert(drawn_value==7 && render_service_worker_core()==1);
    assert(render_service_poll(&m).core==1 && submits==1 && completions==1);
    assert(!render_service_poll(&m).presented && !pending && m.redraw_requested);
    dma_busy = false;
    assert(!render_service_poll(&m).presented && pending);
    // Restart the same app while the old snapshot is still rendering.
    m.generation++;
    live = 11;
    m.redraw_requested = true;
    finish_frame();
    assert(drawn_value==9);
    assert(!render_service_poll(&m).presented && pending && submits==1 && completions==1);
    finish_frame();
    assert(drawn_value==11);
    reject = true;
    assert(!render_service_poll(&m).presented && m.redraw_requested);
    reject = allow_capture = false;
    RenderResult r = render_service_poll(&m);
    assert(r.presented && r.core==0 && submits==2 && completions==2);
    assert(!render_service_probe(&m,&app,prepare));
    dma_busy = false;
    assert(render_service_probe(&m,&app,prepare));
    assert(!render_service_probe(&m,&app,prepare));
    m.generation++;
    finish_frame();
    r = render_service_poll(&m);
    assert(r.probe && !r.presented && r.duration_us==1 && drawn_value==42);
    assert(m.redraw_requested && submits==2 && completions==2 && live==11);
    return 0;
}
