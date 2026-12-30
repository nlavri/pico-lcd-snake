# Firmware Architecture

This document describes the architecture for evolving the Snake prototype into
a small application platform for Raspberry Pi Pico and Pico W. The repository
already uses the application, platform, firmware-product, and third-party
boundaries below. The callback application manager, registry, launcher, and
standalone DOOM target are implemented. The application firmware now runs its
UI and Pico W networking under FreeRTOS. Input sampling and blocking display
submission remain owned by the UI task until separate services provide a
measured benefit.

## Goals

- Run a launcher and several foreground applications from one firmware image.
- Use the official RP2040 FreeRTOS port for genuinely concurrent services.
- Keep application and game logic independent of FreeRTOS and RP2040 headers.
- Support both the original Pico and Pico W from the same application sources.
- Keep DOOM as a separate firmware product with its own memory and build rules.
- Make hardware-specific code replaceable without restructuring applications.
- Prefer fixed, measurable memory usage over hidden dynamic allocation.

FreeRTOS is not used as an application loader. It schedules the UI and network
services. The active foreground application is a callback-driven component
executed by a single UI task.

## Firmware Products

The repository produces two independent firmware products. The application
firmware has separate board variants.

| Preset | Board | Purpose | Output directory |
| --- | --- | --- | --- |
| `apps-pico-debug` | Pico | Launcher and local applications | `build/apps-pico/` |
| `apps-picow-debug` | Pico W | Launcher, local applications, and Wi-Fi services | `build/apps-picow/` |
| `apps-picow-spotpear-debug` | Pico W + SpotPear 1.54 | Platformer and Wi-Fi, SSH excluded | `build/apps-picow-spotpear/` |
| `apps-pico2w-ep0172-debug` | Pico 2 W + EP-0172 | Native 480 × 320 display, touch, dual-core rendering and Wi-Fi | `build/apps-pico2w-ep0172/` |
| `doom-pico-release` | Pico | Specialized standalone DOOM firmware | `build/doom-pico/` |

The DOOM target uses a release-oriented configuration because its code size,
flash placement, clock settings, and memory layout differ from the application
firmware. It is not linked into the FreeRTOS image initially.

## Target Repository Layout

```text
pico-lcd-snake/
├── CMakeLists.txt
├── CMakePresets.json
├── README.md
│
├── common/
│   ├── logger.c
│   └── include/common/logger.h
│
├── cmake/
│   ├── pico_sdk_import.cmake
│   └── FreeRTOS_Kernel_import.cmake
│
├── firmware/
│   ├── apps/
│   │   ├── CMakeLists.txt
│   │   ├── main.c
│   │   ├── FreeRTOSConfig.h
│   │   └── system/
│   │       ├── app.h
│   │       ├── app_manager.c
│   │       ├── app_manager.h
│   │       ├── app_registry.c
│   │       ├── app_registry.h
│   │       └── services/
│   │           ├── input_service.c
│   │           ├── input_service.h
│   │           ├── display_service.c
│   │           ├── display_service.h
│   │           ├── network_service.c
│   │           ├── network_service.h
│   │           ├── ssh_service.c
│   │           └── ssh_service.h
│   │
│   └── doom/
│       ├── CMakeLists.txt
│       ├── main.c
│       ├── doom_board_config.h
│       └── README.md
│
├── apps/
│   ├── calculator/
│   │   ├── calculator_app.c
│   │   ├── calculator_app.h
│   │   ├── calculator_engine.c
│   │   └── calculator_engine.h
│   ├── launcher/
│   │   ├── launcher_app.c
│   │   └── launcher_app.h
│   ├── snake/
│   │   ├── snake_app.c
│   │   ├── snake_app.h
│   │   ├── snake_game.c
│   │   └── snake_game.h
│   ├── settings/
│   │   ├── settings_app.c
│   │   └── settings_app.h
│   ├── ssh/
│   │   ├── ssh_app.c
│   │   └── ssh_app.h
│   ├── temperature/
│   │   ├── temperature_app.c
│   │   └── temperature_app.h
│   └── weather/
│       ├── weather_app.c
│       └── weather_app.h
│
├── ui/
│   ├── ui.c
│   └── ui.h
│
├── platform/
│   ├── include/platform/
│   │   ├── board.h
│   │   ├── display.h
│   │   ├── input.h
│   │   ├── network.h
│   │   ├── ssh.h
│   │   ├── temperature.h
│   │   ├── weather.h
│   │   └── time.h
│   ├── rp2040/
│   │   ├── log.c
│   │   ├── platform_init.c
│   │   ├── temperature_rp2040.c
│   │   └── time_rp2040.c
│   └── boards/
│       ├── waveshare_pico_lcd_1_14/
│       │   ├── display.c
│       │   └── input.c
│       └── spotpear_rpi_lcd_1_54/
│           ├── display.c
│           └── input.c
│
├── drivers/
│   ├── st7789/
│   │   ├── st7789.c
│   │   └── st7789.h
│   └── cyw43/
│       ├── network_cyw43.c
│       └── network_cyw43.h
│
├── third_party/
│   ├── FreeRTOS-Kernel/
│   ├── libssh2/
│   ├── waveshare/
│   └── rp2040-doom-PicoLCD/
│
└── tests/
    ├── app_manager_tests.c
    ├── input_tests.c
    └── snake_game_tests.c
```

## Runtime Model

```text
                    FreeRTOS on RP2040 core 0

 GPIO input sampling ───────────────▶ UI task
                              ┌───────────┴───────────┐
                              │ Application manager  │
                              │ One active app       │
                              └───────────┬───────────┘
                                          │ framebuffer
                                          ▼
                                      ST7789 LCD

 Settings ── Wi-Fi commands ──▶ Network task ──▶ CYW43 driver task ─SPI─▶ CYW43439
     ▲                              │                    │
     └──── network snapshot ────────┤                    ▼
 Weather ── refresh request ────────┤              lwIP TCP/IP task
     ▲                              │
     └──── weather snapshot ────────┘

 SSH app ── bounded commands ──▶ SSH task ────────────┘
    ▲                              │
    └── terminal/status snapshot ──┘
```

The diagram above is the single-core RP2040 path. Pico 2 W with EP-0172
defaults to FreeRTOS SMP. Set `APP_ENABLE_SMP=OFF` for the same single-core
path on RP2350. The standalone Doom target has its own scheduler.

| Owner | Work |
| --- | --- |
| Core 0 UI task | Input, app lifetime, simulation, snapshots, inline drawing, LCD submission |
| Core 0 service tasks | CYW43, lwIP, UDP, SSH and timers |
| Core 1 render task | Draw one immutable snapshot, then sleep |
| SPI DMA | Read the completed surface while both CPUs can do other work |

The UI, network and SSH tasks are pinned before scheduler startup. CYW43
initializes from the network task and the SDK pins its asynchronous context
to that core. The lwIP thread pins itself at entry. Idle tasks keep their
kernel-managed affinities. Multiple priority levels can run concurrently.
Only single-core builds set `PICO_FLASH_ASSUME_CORE1_SAFE`. The SMP image
uses the SDK FreeRTOS lockout in `flash_safe_execute` for preferences and
Wi-Fi credentials.

## Application Model

Foreground applications are not permanent FreeRTOS tasks. They are passive
components invoked by the UI task through a common interface.

```c
typedef enum AppResult
{
    APP_RESULT_CONTINUE,
    APP_RESULT_REDRAW,
    APP_RESULT_HOME
} AppResult;

typedef struct Application
{
    const char *name;
    uint32_t required_capabilities;
    size_t state_size;
    AppStatePolicy state_policy;

    bool (*start)(void *state, AppContext *context);
    void (*pause)(void *state);
    void (*resume)(void *state);
    void (*stop)(void *state);

    AppResult (*handle_event)(
        void *state,
        const InputEvent *event);

    AppResult (*update)(
        void *state,
        uint32_t elapsed_ms);

    void (*render)(
        const void *state,
        DisplaySurface *surface);
    bool (*capture_render)(const void *state, void *snapshot, size_t capacity);
    void (*render_complete)(void *state, uint32_t duration_us);
} Application;
```

FreeRTOS types such as `TaskHandle_t`, `QueueHandle_t`, and `TickType_t` do not
appear in this interface. This keeps application code host-testable and makes a
future non-FreeRTOS runtime possible without changing application logic.

### Registry and Capabilities

Applications are compiled into a static registry:

```c
const Application *const application_registry[] = {
    &snake_application,
    &temperature_application,
    &weather_application,
    &settings_application,
};
```

Each application declares its required platform capabilities. The launcher
hides or disables applications whose requirements are unavailable. Examples
include:

```c
APP_CAP_DISPLAY
APP_CAP_INPUT
APP_CAP_TEMPERATURE
APP_CAP_WIFI
```

Settings is included in both builds. It requires only display and input, so a
regular Pico shows the app but renders its Wi-Fi item disabled. Weather and SSH
require `APP_CAP_WIFI`, so the launcher omits them from a regular Pico.

### Application State

The manager owns one fixed, correctly aligned state pool. Persistent
applications receive stable slices sized from their `state_size`; transient
applications share one reusable slice sized for the largest transient app:

```c
#define APP_STATE_POOL_SIZE 12288

static max_align_t app_state_pool[
    APP_STATE_POOL_SIZE / sizeof(max_align_t)
];
```

Persistent applications are paused when they lose focus and resumed with their
state intact. Restart explicitly calls `stop()`, clears that application's
slice, and calls `start()` again. Transient applications are stopped and
cleared whenever they lose focus, allowing Settings, SSH, Platformer, and games
to reuse the same SRAM instead of reserving their maximum sizes simultaneously.
Startup rejects a registry whose persistent slices plus the largest transient
slice do not fit in the pool.

### Switching Lifecycle

An application switch is coordinated by the UI task:

```text
Receive switch request
        ↓
Pause persistent app or stop transient app
        ↓
Select its persistent slice or the shared transient slice
        ↓
Call start() once, or resume() when already initialized
        ↓
Increment generation and request the first frame
```

The application manager never switches applications from an interrupt or from
inside a service task.

## Service Responsibilities

### Logging

`common/logger` provides project-wide levelled logging without depending on
the Pico SDK, USB, UART, or FreeRTOS. Callers use `LOG_DEBUG`, `LOG_INFO`,
`LOG_WARNING`, and `LOG_ERROR` with a component name. The logger formats into a
fixed-size stack buffer and synchronously sends the result to an installed
`LogSink`; it performs no dynamic allocation.

The RP2040 firmware installs the current USB/UART `stdio` sink through
`platform_log_init()`. A different firmware product or a host test can replace
that sink with a UART writer, an RTOS queue, a ring buffer, a file capture, or
`NULL` for silent logging without changing callers. A future concurrent sink
is responsible for serializing output from multiple tasks.

### UI Task and Application Manager

- Own the active application and persistent state pool.
- Dispatch input events to the active application.
- Call `update()` using elapsed milliseconds rather than RTOS tick types.
- Poll the render service and submit completed frames without waiting for the worker.
- Process launcher requests and the global return-to-launcher action.
- Ensure only one foreground application is running at a time.
- Never access GPIO, SPI, CYW43, or the ADC directly.

### Input Ownership

- The UI task is currently the only task that reads joystick and button GPIOs.
- Sample and debounce up, down, left, right, joystick click, A, and B.
- Generate pressed and released events, plus delayed repeat events for the four
  joystick directions while they remain held.
- Detect the system-level A+B hold gesture.
- A separate input task and bounded queue may be added if later measurement
  shows input latency during display submission.

The application manager intercepts the system gesture before dispatching input
to the active application. Joystick click remains available to applications.

### Display Ownership

The service has one 8 KiB aligned snapshot slot and a 12 KiB worker stack on
SMP builds. The live app stays on Core 0. While drawing or DMA is busy, the
manager coalesces redraw requests into a single dirty flag. The UI captures
the latest state when the worker and the required rows become available.

1. Leave `capture_render` unset for inline rendering. To opt in, check
   capacity, copy everything the draw callback reads, and remove references
   to mutable services and live state. Return false for screens that need
   those dependencies. Both paths use the same `render` callback.
2. A task notification hands the snapshot and framebuffer to the worker.
   Drawing must not mutate live state, submit DMA, call services or depend on
   current input. Use `render_complete` for optional timing feedback on Core 0.
3. A binary semaphore returns ownership. The UI discards completions from a
   different activation generation, including restarts of the same app.
   Switching can reuse the transient state immediately. By default a frame
   already in DMA finishes before the next renderer can write.
4. Mini Bombers opts in for the shop and mine in both projections. Help and
   pairing stay inline. Platformer opts in for all frames. Other applications
   retain the default inline policy.
5. On the SMP EP-0172 target, both Mini Bombers views provide an optional
   `render_rows` callback. DMA sends one native frame in increasing row order.
   At full brightness the worker checks the remaining DMA transfer count.
   At lower brightness the driver publishes completed rows from the DMA
   interrupt because the transfer count resets on every scanline. The
   worker waits for all rows it will write to be released, including the furthest
   reach of decorations and moving sprites. The worker can draw on earlier
   rows while later rows are still in flight. It waits for the whole frame
   before overlays. Core 0 waits for both SPI idle and worker completion
   before starting another transfer. The ordinary render path and probe
   retain exclusive access to the framebuffer.

On Pico W with Waveshare 1.14, Mini Bombers uses the same ordered row
contract on the UI task. The SPI DMA channel releases complete 480-byte
rows from the single 240 × 135 framebuffer. The next frame can start
drawing while the previous transfer drains. The task yields for one tick
if it catches up with DMA and checks SPI idle before reusing chip select.
Other apps wait for the full transfer. This path needs no worker stack,
snapshot or second framebuffer.

#### EP-0172 memory options

The adapter reserves one native 480 × 320 RGB565 surface (300 KiB) on RP2350
for the whole firmware. All applications reuse it. Calculator does not need
a full frame intrinsically, but making it draw less does not release a static
buffer. On RP2040 the adapter scales a 240 × 160 surface (75 KiB).

On Pico 2 W the SMP ISO renderer uses about 6.5 KiB for cached terrain
elevations and texture offsets and runs about 14 KiB of frequently used
drawing code from SRAM. The cache holds no game pointers. Each frame rebuilds
visible light locations from the captured mine, so discovery, digging and
flicker are live. The RP2040 builds omit both SRAM optimizations.

The LCD retains previously written pixels. A future strip backend can set
an address window and stream 480 × 80 bands (75 KiB each), or alternate two
480 × 16 buffers (30 KiB total) to overlap drawing and DMA. Keep one snapshot
for all bands of a frame. Add a clip rectangle and origin to the drawing API,
adapt the global Paint font routines, and handle the ISO wall blend across
band boundaries. Cull drawing outside each band to avoid repeating the whole
scene. Compare the output against full-frame rendering. A full update still
transfers 307,200 bytes. Static screens can instead send changed rectangles.
Saving SRAM across apps requires replacing or sharing the full-frame storage.

### Network Service Task

The network API exists in both builds. The regular Pico implementation reports
`Unavailable`; the Pico W implementation adds an application-owned network
task plus two SDK-owned tasks.

Runtime documentation consistently calls every FreeRTOS execution context a
task. The relevant Pico W tasks are:

- UI task: input, application callbacks, rendering, and LCD submission.
- Network task: scan/connect/forget policy, connection snapshot, and saved
  credentials.
- SSH task: libssh2 session ownership, password authentication, and terminal
  channel I/O.
- CYW43 driver task: SDK `async_context_task` that services the host-side
  wireless driver and moves frames to/from the CYW43439 over SPI.
- lwIP TCP/IP task: host-side IP, DHCP, DNS, TCP, UDP, and protocol timers.

lwIP itself uses the identifier `tcpip_thread` and `*_THREAD_*` configuration
names; those upstream names remain unchanged in code. Despite that upstream
name, `sys_thread_new()` creates it with FreeRTOS `xTaskCreate()`.

The CYW43439 chip runs its own wireless firmware and handles radio and 802.11
link-layer work. It does not run this project's lwIP stack; IP processing and
all four tasks above execute on the RP2040.

- Own CYW43 and lwIP operations.
- Establish and monitor the Wi-Fi connection.
- Handle DNS, NTP, HTTP, and socket operations.
- Accept bounded requests from applications.
- Return completion, error, and cancellation events asynchronously.
- Keep network delays and reconnect attempts out of the UI task.

Applications do not call CYW43 or lwIP directly. Network configuration and
credentials are system concerns, not application state.

The Settings app sends bounded scan/connect/forget commands and polls an
immutable snapshot. Credentials are written only after a successful connection
and occupy the final 4 KiB flash sector. The storage record has a version and
checksum but is intentionally not encrypted.

Settings also owns the system appearance preferences. The shared UI component
uses the accent for header dividers, selection rails, keyboard focus, and other
interaction cues. Menu labels use a lighter tint derived from the accent, while
neutral high-contrast text, secondary text, and chrome are exposed as shared
design tokens. Application data colors remain
semantic and independent; for example, weather temperatures keep their own
temperature scale while the wind-direction arrow follows the system accent.
Success, activity, and error feedback use shared softened semantic colors
instead of full-intensity RGB primaries. These status tokens are independent
of the selectable accent.
Brightness is expressed as a platform-neutral percentage and previewed through
`display_set_brightness()`. The board adapter maps it to backlight PWM on
Waveshare or outgoing pixel scaling on EP-0172. Appearance changes are written to
the second-to-last 4 KiB flash sector only when applied. The record is versioned
and checksummed, supports migration from the accent-only record, and is kept
separate from Wi-Fi credentials in the final sector.

The Weather app sends a bounded refresh command to the same network task and
polls a separate immutable weather snapshot. The network task performs DNS and
HTTP, then incrementally parses the `wttr.in` response without retaining the
roughly 40 KiB document. Omitting a location lets the provider infer an
approximate location from the board's public IP; applications never perform a
separate geolocation lookup. The weather snapshot contains current conditions
and three daily summaries, including representative noon conditions used by
the app's two-day forecast page.

### SSH Service Task

The Pico W SSH app talks only to the platform-neutral `SshServiceApi`. It sends
bounded connect, host-verification, line-input, and disconnect commands and
polls an immutable status/terminal snapshot. A dedicated FreeRTOS task owns the
TCP socket, libssh2 session, and channel so DNS, handshake, authentication, and
remote reads never block the UI task.

libssh2 1.11.1 is pinned and vendored locally. Its Pico adapter maps sockets to
lwIP, randomness and cryptography to the Pico SDK's Mbed TLS integration, and
temporary allocation to the FreeRTOS heap. The compiled profile keeps password
authentication, ECDH/RSA/ECDSA host negotiation, AES-CTR, and ChaCha20-Poly1305,
while disabling compression, legacy ciphers and hashes, file transfer, agent,
and known-host modules. The app displays the SHA-256 host-key fingerprint and
requires explicit acceptance on every new connection; persistent known-host
storage is intentionally deferred. Passwords are cleared after the connection
attempt and are never written to flash or logs.

## Input Events

The platform-independent input model represents both the control and its
transition:

```c
typedef enum InputButton
{
    INPUT_UP,
    INPUT_DOWN,
    INPUT_LEFT,
    INPUT_RIGHT,
    INPUT_CLICK,
    INPUT_A,
    INPUT_B,
    INPUT_HOME
} InputButton;

typedef enum InputAction
{
    INPUT_PRESSED,
    INPUT_RELEASED,
    INPUT_REPEAT
} InputAction;
```

Launcher controls are:

- Up/down: change selection.
- Right or joystick click: start or resume the selected application.
- A: show launcher help.
- B: clear and restart the selected application.
- Hold A+B: return to the launcher from any foreground application.
- B in Weather, Temperature, and Settings: go back one level, or return home
  from the app's top-level screen. B remains speed-down in Snake and acts as
  delete in Calculator and the password editor (where an empty field lets B
  leave the editor).

System-menu controls follow the same spatial convention: up/down changes the
selection, right or joystick click enters/confirms, and left or B goes back.
A and B may retain explicit screen-specific actions where needed.
Text editors are the deliberate exception: left/right changes the character
selection within a two-dimensional virtual keyboard and up/down changes rows.
Joystick click activates the selected character or keyboard action, B deletes,
and A submits the value as the keyboard's Enter action. The reusable keyboard
provides digits, QWERTY letters, one-shot Shift, double-click Shift lock,
symbols, and space.

## Display and Board Boundaries

The Waveshare Pico LCD 1.14-inch product contains a 135 x 240 LCD panel driven
by an ST7789 controller. The application uses it in a 240 x 135 landscape
orientation.

```text
Application renderer
        ↓
platform/display.h
        ↓
Display service
        ↓
Waveshare board adapter
        ↓
ST7789 controller driver
        ↓
RP2040 SPI peripheral
```

The ST7789 driver is responsible for controller commands, address windows,
pixel format, and pixel transfer. The Waveshare board adapter is responsible
for GPIO assignments, panel dimensions and offsets, rotation, backlight,
joystick, and buttons.

Applications and shared UI code control display brightness only through a
percentage-based function in `platform/display.h`. The Waveshare adapter maps
that percentage to PWM on GPIO 13. A future board may map the same API to a
different PWM channel, a display-controller command, discrete levels, or a
no-op without changing Settings.

The existing Waveshare `LCD_1in14` implementation combines these concerns. It
will first be wrapped behind the platform API and then split only where doing
so benefits testing, DMA support, or reuse.

## Memory and Concurrency Rules

- Use the official RP2040 FreeRTOS port.
- Prefer static allocation for tasks, queues, timers, and application state.
- Record a stack high-water mark for every service task during development.
- Avoid application-owned global hardware state.
- Do not call a blocking network operation from the UI task.
- Do not suspend or delete a task while it may own a resource.
- Do not access the framebuffer without acquiring it from the display service.
- Do not access the physical input GPIOs outside the input service.
- Treat queue capacity and overflow behavior as part of each service contract.
- Remove the current full-screen temporary stack allocation before starting
  the RTOS scheduler.

## Snake Boundaries

Snake is divided into a pure engine and an application adapter:

```text
snake_app.c
├── Application callbacks
├── Input-event translation
└── Display rendering

snake_game.c
├── Snake movement and growth
├── Direction validation
├── Fruit placement
├── Collision rules
└── Score and game state
```

`snake_game.c` must not include FreeRTOS, Pico SDK, Waveshare, or ST7789
headers. Its behavior should be testable as a normal host executable.

## Calculator Boundary

Calculator follows the same engine/adapter split. `calculator_engine.c` owns
number parsing, unary signs, parentheses, and operator precedence without any
display, Pico SDK, or FreeRTOS dependency. `calculator_app.c` owns the
responsive keypad, input mapping, persistent expression state, and rendering.
The pure engine is covered by a normal host-side test executable.

## DOOM Boundary

DOOM is a separate firmware image based on the vendored
`akeeh/rp2040-doom-PicoLCD` port for the Waveshare Pico LCD 1.14-inch board.

- It has its own `main()` and build configuration.
- It may use a custom linker script and fixed flash addresses.
- It may use a different SDK/toolchain version while the port is modernized.
- It does not use the application state pool or normal display service.
- The WAD or generated WHX asset is supplied separately and is not treated as
  a normal application resource.

An eventual launcher-to-DOOM transition would be a controlled reboot or
multi-image boot operation, not an in-process callback switch. That mechanism
is outside the initial application-platform scope.

## Migration from the Prototype

| Current source | Target responsibility |
| --- | --- |
| `game.c`, `game.h` | `apps/snake/snake_game.c`, `snake_game.h` |
| Snake drawing in `output_hal.c` | `apps/snake/snake_app.c` |
| LCD ownership in `output_hal.c` | Display service and board adapter |
| `input_hal.c`, `input_hal.h` | Waveshare input driver and input service |
| `runtime.c`, `runtime.h` | RP2040 time/platform implementation |
| `main.c` | Replaced by the selected firmware entry point |
| `lib/` vendor sources | `third_party/waveshare/` |

The migration should remain buildable after each phase:

1. Remove large temporary stack allocations and make framebuffer ownership
   explicit.
2. Introduce platform display, input, time, and temperature interfaces.
3. Split Snake into a pure engine and callback application adapter.
4. Add the launcher, registry, state pool, and bare application lifecycle.
   **Complete.**
5. Add the official RP2040 FreeRTOS port, UI task, and network task.
   **Complete.** Dedicated input/display tasks remain optional optimizations.
6. Add the Pico W network service, Settings app, credential persistence,
   capability-aware disabled controls, and IP-located Weather app.
   **Complete.**
7. Add the independent DOOM build using the board-specific upstream port.
   **Complete.**

## Architectural Decision Summary

- **Services are tasks** because they own concurrent hardware or blocking work.
- **Foreground applications are callbacks** because they share one screen and
  input focus, need uniform lifecycle control, and do not require independent
  scheduling.
- **Game engines are plain C modules** so rules remain portable and testable.
- **Hardware ownership is exclusive** to prevent races and hidden coupling.
- **Pico and Pico W share applications** through capability-based registration.
- **DOOM is a separate product** because its optimized runtime has fundamentally
  different memory, flash, and performance requirements.
