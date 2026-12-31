# GeeekPi/52Pi EP-0172

The EP-0172 Pico breadboard kit combines a 3.5-inch 480 x 320 SPI TFT, an
analog PSP-style joystick, two buttons, a WS2812-compatible RGB LED, touch,
and several peripherals. This firmware currently supports the display,
joystick, BTN1, BTN2, RGB LED, and GT911 touch panel. The buzzer and two
discrete LEDs are deliberately left unused.

The manufacturer warns that the LCD controller can vary by production batch.
The current driver targets the documented ST7796S/ST7796SU1 controller and
uses the standard ST7796S unlock and initialization sequence. If a later kit
has a different controller, add a separate initialization variant rather than
changing the shared application renderer.

## Pin map

| Function | Pico pin | Firmware use |
| --- | ---: | --- |
| LCD SCK | GP2 | SPI0 SCK |
| LCD MOSI | GP3 | SPI0 TX |
| LCD CS | GP5 | Active-low chip select |
| LCD DC | GP6 | Command/data select |
| LCD reset | GP7 | Active-low reset |
| Touch SDA | GP8 | I2C0 SDA |
| Touch SCL | GP9 | I2C0 SCL |
| Touch reset | GP10 | Active-low reset |
| Touch interrupt | GP11 | Address selection and interrupt input |
| RGB data | GP12 | PIO-driven status LED |
| Buzzer | GP13 | Unused |
| BTN2 | GP14 | B/Back, active low |
| BTN1 | GP15 | Select/Click, active low |
| LED1 | GP16 | Unused |
| LED2 | GP17 | Unused |
| Joystick X | GP26 / ADC0 | Left/right |
| Joystick Y | GP27 / ADC1 | Up/down |

BTN1+BTN2 held for 750 ms is the global Home gesture because this kit exposes
neither a dedicated A button nor a joystick-click switch.

## LCD readback and backlight tests

On the tested Pico 2 W kit, the controller accepted manual brightness
commands but the white test field looked the same at 5% and 100%. The
test disabled adaptive brightness with `55 00`, tried both `53 24` and
`53 2C`, and alternated `51 0D` with `51 FF`. A separate readback test
returned `24` from `54` and both programmed values (`E5` and `19`) from
`52`. A working register does not establish a connection to the physical
backlight. No dedicated backlight or TE pin appears in the vendor pinout.

The same kit returned live scanlines with `45` (GSCAN). With DMA idle,
send the command MSB first, release GP3 after the last rising edge, then
sample while SCK is low before each next rising edge. Hold CS low through
the read. Both GP3 and GP4 returned identical data with one weak pull-down
and the other input floating. Keep GP4 input-only. Check `0B` and `0C`
against MADCTL `28` and COLMOD `55` before trusting the scan counter.
For this software-clocked test, the 24 sampled bits gave the line number
after a right shift of seven. Other SPI sampling schemes may align differently.

With the Doom frame-rate setting `B1 40 10` applied to the running display,
the counter wrapped about every 26.55 ms (37.7 Hz) and reached 483.
Individual samples occasionally jumped. Reject implausible jumps and
bound any wait for wrap. The landscape window swaps the panel axes, so a
wrap alone does not guarantee a tear-free horizontal transfer. The
[Pico 2 Doom driver](../../firmware/doom/README.md#pico-2-w-scan-synchronization)
uses this readback and writes in native scan order. Apps remain independent.

## Display and memory design

A native 480 x 320 RGB565 framebuffer consumes 307,200 bytes, more than the
RP2040's 264 KiB SRAM before the OS and apps are considered. RP2040 builds
therefore keep the project's 240 x 160, 76,800-byte logical framebuffer. The
EP-0172 driver expands each logical pixel and row by two while streaming to the
physical panel. Pico 2 W builds use its larger SRAM for a native 480 x 320
framebuffer, giving apps the full panel resolution.

Settings brightness scales outgoing RGB565 colors with a square-root
approximation to preserve shadow detail. Each frame uses one level throughout.
This leaves the original framebuffer intact and the LED backlight at fixed
power. Low levels reduce the number of distinct shades. At 100% the Pico 2 W
sends the entire original framebuffer in a single DMA transfer.

Dimmed native frames and all scaled RP2040 frames alternate two 960-byte
scanline buffers. SPI0 sends one row while the DMA interrupt prepares the
next. RP2040 sends each expanded row twice. The panel runs in 480 x 320
landscape mode at 62.5 MHz SPI on RP2040 and 75 MHz on RP2350.

In the USB self-test launcher, `+` and `-` preview brightness without saving.
Send `I` for the fully explored isometric replay or `F` for top-down. Lowercase
uses partial exploration. The 36-frame timings include the last LCD transfer
and periodic DMA checksum sampling. At reduced brightness the checksum pass
also converts the reference image, adding overhead absent in normal builds.

The GT911 runs on I2C0 at 400 kHz. Its portrait-oriented coordinates are
rotated into landscape coordinates by the board driver. Touch is exposed as a
pointer event and supplements rather than replaces the physical controls.

The RGB LED is initialized through the Pico SDK status-LED driver, which uses
a small PIO program for the WS2812 protocol. It shows dim blue during boot,
then switches off on success or turns red after a fatal startup error.
During Pico Bombers play, the hottest visible flame sets the LED color for
each submitted frame, peaking at RGB (40, 24, 4). The UI task applies the color after the display accepts
the frame. Menus and other apps return it to off. A 400 ms timeout clears
the LED if frame submission stops.

## Sources

- [EP-0172 vendor wiki](https://wiki.52pi.com/index.php?title=EP-0172)
- [GeeekPi reference firmware](https://github.com/geeekpi/pico_breadboard_kit)
- [ST7796S datasheet, serial reads and commands 35h through 55h](https://files.waveshare.com/wiki/common/ST7796S_Datasheet.pdf)
- [Adafruit ST7796S initialization reference](https://github.com/adafruit/Adafruit-ST7735-Library/blob/master/Adafruit_ST7796S.cpp)
