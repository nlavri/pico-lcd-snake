#include "pico/bootrom.h"
#include "pico/stdlib.h"

#include "FreeRTOS.h"
#include "task.h"

#include "common/logger.h"
#include "app_manager.h"
#include "render_service.h"
#include "app_registry.h"
#include "input_events.h"
#include "launcher_app.h"
#include "network_service.h"
#if APP_ENABLE_MINI_BOMBERS && defined(CYW43_WL_GPIO_LED_PIN)
#include "mini_bombers_app.h"
#include "pico/stdio_usb.h"
#include <stdio.h>
#endif
#if APP_ENABLE_SSH
#include "ssh_service.h"
#endif
#include "platform/display.h"
#include "platform/input.h"
#include "platform/log.h"
#include "platform/rgb_led.h"
#include "platform/temperature.h"
#include "platform/time.h"
#include "ui.h"

static int enter_usb_bootloader(void)
{
    reset_usb_boot(0, 0);
    return 0;
}

#define UI_TASK_STACK_DEPTH 2048
#define UI_TASK_PRIORITY 2

static StaticTask_t ui_task_storage;
static StackType_t ui_task_stack[UI_TASK_STACK_DEPTH];
static AppManager manager;
static DisplaySurface *surface;
static uint32_t led_rgb;
#if APP_COOP_SELFTEST
static unsigned led_flashes;
#endif

// Core 0 applies only accepted frames. A stopped display must never leave
// a flash latched on the WS2812, even if the app stops requesting redraws.
static void update_led(RenderResult frame, uint32_t now)
{
    static uint32_t last_lit;
    if (!frame.presented && (!led_rgb || now-last_lit < 400)) return;
    const uint32_t next = frame.presented ? frame.led_rgb : 0;
    if (next) last_lit = now;
    if (next == led_rgb) return;
#if APP_COOP_SELFTEST
    if (!led_rgb && next) led_flashes++;
#endif
    led_rgb = next;
    platform_rgb_led_set(next >> 16, next >> 8, next);
}

#if APP_ENABLE_MINI_BOMBERS && defined(CYW43_WL_GPIO_LED_PIN)
#if APP_COOP_SELFTEST
#include "coop_selftest.inc"
#endif
// One report per USB request. No background stream when the reader stops.
static void poll_game_stats(uint32_t now, uint32_t elapsed, RenderResult result)
{
    static uint32_t last, frames, worst, gap, pending, stalls;
    static uint32_t moving_ms, render_max, worker_frames;
    static bool stalled;
    const Application *app = app_manager_active_application(&manager);
    MiniBombersStats stats;
    const bool active = (app == &mini_bombers_application || app == &mini_bombers_iso_application)
        && mini_bombers_stats(manager.active_slot->state,&stats);
    if (!active)
    {
        last = now;
        frames = worst = gap = pending = stalls = moving_ms = render_max = worker_frames = 0;
        stalled = false;
    }
    else
    {
        frames += result.presented;
        worker_frames += result.presented && result.core == 1;
        const uint32_t render_ms = result.duration_us/1000;
        int x = manager.context.stick_x, y = manager.context.stick_y;
        if (x*x+y*y > 400*400) moving_ms += elapsed;
        if (render_ms > render_max) render_max = render_ms;
        if (elapsed > worst) worst = elapsed;
        if (stats.stale_ms > gap) gap = stats.stale_ms;
        if (stats.pending > pending) pending = stats.pending;
        if (stats.stalled && !stalled) stalls++;
        stalled = stats.stalled;
    }
    if (!stdio_usb_connected()) return;
#if APP_ENABLE_SMP
    if (result.probe)
        printf("ISO benchmark renderUs=%u\n",(unsigned)result.duration_us);
#endif
    const int command = getchar_timeout_us(0);
#if APP_COOP_SELFTEST
    if (command >= 0) test_command(command,now,app,active ? &stats : NULL);
#endif
    if (command == '3' || command == '4' || command == 'n' || command == 'o')
    {
        puts(network_service_peer_radio(command) ? "MB radio queued" : "MB radio unavailable");
        return;
    }
    if (command == 'c')
    {
        const unsigned channel = network_service_cycle_peer_channel();
        if (channel) printf("MB next host channel=%u\n",channel);
        else puts("MB channel busy");
        return;
    }
#if APP_ENABLE_SMP
    if (command == 'b')
    {
        if (app != &launcher_application || !render_service_probe(&manager,
            &mini_bombers_iso_application,mini_bombers_prepare_benchmark))
            puts("ISO benchmark busy");
        return;
    }
#endif
    if (command == 'r')
    {
        printf("RENDER ui=%u worker=%d app=%s policy=%s\n",
            get_core_num(),render_service_worker_core(),app ? app->name : "none",
            APP_ENABLE_SMP && app && app->capture_render ? "snapshot" : "inline");
        return;
    }
    if (command != 't') return;
    if (!active) { puts("MB idle"); return; }
    PeerDiagnostics radio = {0};
    if (manager.context.network && manager.context.network->peer_diagnostics)
        manager.context.network->peer_diagnostics(&radio);
    printf("MB %s %s ms=%u frames=%u loopMax=%u tick=%u rx=%u gapMax=%u pendingMax=%u stalls=%u stalled=%u stickMs=%u renderMax=%u "
        "tx=%u txErr=%u rxErr=%u pollMax=%u rxAge=%u sta=%d rejoins=%u core1Frames=%u sendMax=%u "
        "channel=%u scanRssi=%d joinMs=%u firstPacketMs=%u "
        "mode=%d initialMode=%d roam=%d rssi=%d rssiAge=%u rssiErr=%u\n",
        stats.host ? "host" : "guest",stats.phase,(unsigned)(now-last),(unsigned)frames,
        (unsigned)worst,(unsigned)stats.tick,(unsigned)stats.received,(unsigned)gap,
        (unsigned)pending,(unsigned)stalls,(unsigned)stalled,
        (unsigned)moving_ms,(unsigned)render_max,
        (unsigned)radio.sent,(unsigned)radio.send_errors,(unsigned)radio.receive_errors,
        (unsigned)radio.poll_max_ms,(unsigned)radio.rx_age_ms,radio.station_link,
        (unsigned)radio.rejoin_attempts,(unsigned)worker_frames,(unsigned)radio.send_max_ms,
        (unsigned)radio.channel,(int)radio.scan_rssi,
        (unsigned)radio.join_ms,(unsigned)radio.first_packet_ms,
        radio.radio_mode,radio.initial_mode,radio.roaming,radio.live_rssi,
        (unsigned)radio.rssi_age_ms,(unsigned)radio.rssi_errors);
    last = now;
    frames = worst = gap = pending = stalls = moving_ms = render_max = worker_frames = 0;
}
#endif

static void ui_task(void *parameter)
{
    (void)parameter;
    InputEventSource input_source = {0};
    uint32_t previous_time_ms = platform_time_ms();

    while (true)
    {
        const uint32_t now_ms = platform_time_ms();
        const uint32_t elapsed_ms = now_ms - previous_time_ms;
        previous_time_ms = now_ms;

        const PlatformInputState input = platform_input_read();
        manager.context.stick_x = input.stick_x;
        manager.context.stick_y = input.stick_y;
        manager.context.analog_stick = input.analog_stick;
        InputEvent events[INPUT_EVENT_BATCH_CAPACITY];
        const size_t event_count = input_events_update(
            &input_source,
            &input,
            now_ms,
            events);

        for (size_t i = 0; i < event_count; i++)
        {
            app_manager_handle_event(&manager, &events[i]);
        }

#if APP_COOP_SELFTEST
        test_stick(now_ms);
#endif
        app_manager_update(&manager, elapsed_ms);
        const RenderResult result = render_service_poll(&manager);
        update_led(result,now_ms);
#if APP_ENABLE_MINI_BOMBERS && defined(CYW43_WL_GPIO_LED_PIN)
        poll_game_stats(now_ms,elapsed_ms,result);
#endif
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

void vApplicationMallocFailedHook(void)
{
    panic("FreeRTOS allocation failed");
}

void vApplicationStackOverflowHook(TaskHandle_t task, char *task_name)
{
    (void)task;
    panic("FreeRTOS stack overflow: %s", task_name);
}

void vApplicationGetIdleTaskMemory(
    StaticTask_t **task_buffer,
    StackType_t **stack_buffer,
    configSTACK_DEPTH_TYPE *stack_size)
{
    static StaticTask_t idle_task_storage;
    static StackType_t idle_task_stack[configMINIMAL_STACK_SIZE];

    *task_buffer = &idle_task_storage;
    *stack_buffer = idle_task_stack;
    *stack_size = configMINIMAL_STACK_SIZE;
}

#if APP_ENABLE_SMP
void vApplicationGetPassiveIdleTaskMemory(
    StaticTask_t **task_buffer, StackType_t **stack_buffer,
    configSTACK_DEPTH_TYPE *stack_size, BaseType_t index)
{
    (void)index;
    static StaticTask_t storage;
    static StackType_t stack[configMINIMAL_STACK_SIZE];
    *task_buffer = &storage;
    *stack_buffer = stack;
    *stack_size = configMINIMAL_STACK_SIZE;
}
#endif

void vApplicationGetTimerTaskMemory(
    StaticTask_t **task_buffer,
    StackType_t **stack_buffer,
    configSTACK_DEPTH_TYPE *stack_size)
{
    static StaticTask_t timer_task_storage;
    static StackType_t timer_task_stack[configTIMER_TASK_STACK_DEPTH];

    *task_buffer = &timer_task_storage;
    *stack_buffer = timer_task_stack;
    *stack_size = configTIMER_TASK_STACK_DEPTH;
}

int main(void)
{
    stdio_init_all();
    platform_log_init();
    platform_rgb_led_init();
    platform_rgb_led_set(0, 0, 24);

    if (!display_init())
    {
        platform_rgb_led_set(32, 0, 0);
        LOG_ERROR("main", "display initialization failed");
        return enter_usb_bootloader();
    }

    ui_theme_init();

    platform_input_init();
    platform_temperature_init();

    surface = display_acquire_surface();
    uint32_t capabilities =
        APP_CAP_DISPLAY | APP_CAP_INPUT | APP_CAP_TEMPERATURE;
    const SshServiceApi *ssh_api = NULL;
#if defined(CYW43_WL_GPIO_LED_PIN)
    capabilities |= APP_CAP_WIFI;
#endif
#if APP_ENABLE_SSH
    ssh_api = ssh_service_api();
#endif

    if (!app_manager_init(
            &manager,
            surface,
            &launcher_application,
            application_registry,
            application_registry_count,
            capabilities,
            platform_temperature_read_c,
            network_service_api(),
            ssh_api,
            weather_service_api()))
    {
        platform_rgb_led_set(32, 0, 0);
        LOG_ERROR("main", "application manager initialization failed");
        return enter_usb_bootloader();
    }

    if (!network_service_start())
    {
        platform_rgb_led_set(32, 0, 0);
        LOG_ERROR("main", "network service task creation failed");
        return enter_usb_bootloader();
    }

#if APP_ENABLE_SSH
    if (!ssh_service_start())
    {
        platform_rgb_led_set(32, 0, 0);
        LOG_ERROR("main", "SSH service task creation failed");
        return enter_usb_bootloader();
    }
#endif

    TaskHandle_t ui = xTaskCreateStatic(
            ui_task,
            "ui",
            UI_TASK_STACK_DEPTH,
            NULL,
            UI_TASK_PRIORITY,
            ui_task_stack,
            &ui_task_storage);
    if (!ui || !render_service_start())
    {
        platform_rgb_led_set(32, 0, 0);
        LOG_ERROR("main", "UI task creation failed");
        return enter_usb_bootloader();
    }

#if APP_ENABLE_SMP
    vTaskCoreAffinitySet(ui, 1u);
#endif
    platform_rgb_led_set(0, 0, 0);
    LOG_INFO("main", "application firmware initialized; starting FreeRTOS");
    vTaskStartScheduler();
    return enter_usb_bootloader();
}
