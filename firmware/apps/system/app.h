#ifndef PICO_LCD_SYSTEM_APP_H
#define PICO_LCD_SYSTEM_APP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "platform/display.h"
#include "platform/network.h"
#include "platform/ssh.h"
#include "platform/weather.h"

typedef enum AppCapability
{
    APP_CAP_DISPLAY = 1u << 0,
    APP_CAP_INPUT = 1u << 1,
    APP_CAP_TEMPERATURE = 1u << 2,
    APP_CAP_WIFI = 1u << 3,
} AppCapability;

typedef enum InputButton
{
    INPUT_UP,
    INPUT_DOWN,
    INPUT_LEFT,
    INPUT_RIGHT,
    INPUT_CLICK,
    INPUT_A,
    INPUT_B,
    INPUT_HOME,
    INPUT_TOUCH,
} InputButton;

typedef enum InputAction
{
    INPUT_PRESSED,
    INPUT_RELEASED,
    INPUT_REPEAT,
    INPUT_MOVED,
} InputAction;

typedef struct InputEvent
{
    InputButton button;
    InputAction action;
    uint32_t timestamp_ms;
    uint16_t x;
    uint16_t y;
} InputEvent;

typedef enum AppResult
{
    APP_RESULT_CONTINUE,
    APP_RESULT_REDRAW,
    APP_RESULT_HOME,
} AppResult;

typedef enum AppStatePolicy
{
    APP_STATE_PERSISTENT,
    APP_STATE_TRANSIENT,
} AppStatePolicy;

typedef struct Application Application;
typedef void (*WaitForRows)(unsigned end_row);

typedef struct AppContext
{
    const Application *const *applications;
    size_t application_count;
    uint32_t available_capabilities;
    uint16_t display_width;
    uint16_t display_height;
    int16_t stick_x, stick_y;
    bool analog_stick;

    float (*read_temperature_c)(void);
    const NetworkServiceApi *network;
    const SshServiceApi *ssh;
    const WeatherServiceApi *weather;
    void (*request_launch)(void *manager, size_t application_index);
    void (*request_restart)(void *manager, size_t application_index);
    void *manager;
} AppContext;

struct Application
{
    const char *name;
    uint32_t required_capabilities;
    size_t state_size;
    AppStatePolicy state_policy;

    bool (*start)(void *state, AppContext *context);
    void (*pause)(void *state);
    void (*resume)(void *state);
    void (*stop)(void *state);
    AppResult (*handle_event)(void *state, const InputEvent *event);
    AppResult (*update)(void *state, uint32_t elapsed_ms);
    void (*render)(const void *state, DisplaySurface *surface);

    // Optional Core 1 policy. Capture into independent, aligned storage on
    // Core 0. Return false to render the current screen synchronously.
    bool (*capture_render)(const void *state, void *snapshot, size_t capacity);
    // Optional ordered renderer. When wait_rows is provided, call it before
    // touching unreleased rows. Return this frame's LED color (0xRRGGBB).
    uint32_t (*render_rows)(const void *snapshot, DisplaySurface *surface, WaitForRows wait_rows);
    // Runs on Core 0 only for frames belonging to the current activation.
    void (*render_complete)(void *state, uint32_t duration_us);
};

// Both render paths produce frame metadata without accessing hardware.
static inline uint32_t app_render_frame(const Application *app, const void *state,
    DisplaySurface *surface, WaitForRows wait_rows)
{
    if (app->render_rows) return app->render_rows(state,surface,wait_rows);
    app->render(state,surface);
    return 0;
}

static inline bool app_is_available(
    const Application *application,
    uint32_t available_capabilities)
{
    return (application->required_capabilities & ~available_capabilities) == 0;
}

#endif
