# DOOM Firmware

This is the integration guide for the standalone DOOM firmware product. Its
source is vendored at `third_party/rp2040-doom-PicoLCD`; `pico-extras` is also
vendored so the build does not depend on either upstream repository remaining
available.

DOOM is intentionally separate from the normal application firmware because it
requires its own optimized runtime, linker and flash layout, build type, and
potentially different SDK/toolchain constraints.

The default target is `doom_tiny_ST7789_240_135`, adapted for Pico SDK 2.3.1.
Audio is disabled. Separate targets support the Waveshare Pico LCD 1.14-inch,
SpotPear 1.54-inch HAT, and GeeekPi/52Pi EP-0172.

## Build

In VS Code, run `Doom: Build` from **Terminal > Run Build Task**. The task
configures the independent project and produces:

- `build/doom-pico/src/doom_tiny_ST7789_240_135.elf`
- `build/doom-pico/src/doom_tiny_ST7789_240_135.uf2`

The compressed shareware game data is
`third_party/rp2040-doom-PicoLCD/doom1.whx`. It is deliberately separate from
the firmware and must be written to flash address `0x10041000`.

For EP-0172, build `doom_tiny_ST7796_480_320_EP0172` or use the
`Doom EP-0172: Build` task. Reinstall the WHX image when switching from
apps firmware, which overlaps the game data. Subsequent Doom-only updates
can keep the WHX image. The VS Code Pico 2 W task fills the 480×320
panel with a native 480×272 view and a 480×48 status bar. Both axes of
the original 320×32 status art scale by 1.5×. The bundled shareware episode contains
eight regular maps (E1M1–E1M8) and the secret Military Base (E1M9).
The VS Code task uses the dedicated `build/doom-pico2w-ep0172` directory so it
cannot accidentally reuse an RP2040 configuration.

### Pico 2 W picture settings

The EP-0172 build keeps the indexed renderer and converts its palette to
RGB565 using all six green bits. Gamma correction runs when the palette
or setting changes, including damage, pickup and radiation tints.

Open **Options** from the main menu. During play, press BTN1 and BTN2
together and release them first. Select a row with the joystick and
use left/right or BTN1 to change its value. BTN2 goes back.

On the native and streaming Pico 2 W builds, an idle menu switches to
dim moving stars after 30 seconds. This covers the HUD and menu to reduce
static image retention. The backlight stays on. Move the joystick or press
either button to wake, then release all controls before navigating. The
screensaver never starts during gameplay with the menu closed.

- **Gamma** starts at **1**. Choose **Off** for the original palette
  brightness or **2–4** to lift shadows further. Black stays black.
- **Textures** defaults to **Filtered**. Four cached sets of 32×32 and
  16×16 floor and ceiling textures reduce shimmer at a distance. Opaque
  wall patches can blend adjacent texels within a palette shade ramp.
  This mode also refines light transitions. **Classic** restores the
  original sampling and lighting. Neither mode changes the WHX image.
- **Scaling** appears on scaled builds. **Smooth** blends scene rows
  vertically. **Sharp** uses the nearest pixel throughout. The native
  preset remembers this preference for other builds and hides the row.

Leaving Options saves changes automatically. Gamma 1, Smooth and Filtered
are the defaults when there is no valid record. Two sectors at flash offsets
0x3c0000–0x3c1fff hold alternating pages outside the five save slots.
Each write is verified. The last good copy survives an interrupted erase.
The firmware skips writing if the settings match the latest record.

### Pico 2 W scan synchronization

The ST7796S scans along the long axis in landscape. The default Pico 2
backend transposes the completed scanlines into a 200,000-byte RGB565
buffer in the upper SRAM, alongside the 8 KiB display core stack. The
game's compact pointers and zone allocator stay in the lower 256 KiB.
DMA sends one complete frame in native panel order while the CPUs work
on the next scene. The display core drains DMA before reusing the buffer.

The driver checks MADCTL and COLMOD, then polls GSCAN for two advancing
samples with the second in lines 160–320. Each wait is capped at 30 ms.
Missing readback or three consecutive timeouts disable the wait. The
panel setting `B1 40 10` measured about 26.55 ms per refresh on our kit.
This is software synchronization without a dedicated TE wire. It cannot
guarantee tear-free output on every panel revision.

The SDK normally switches the peripheral clock to 48 MHz when setting
the system clock. Keeping it on the existing 300 MHz system PLL brought
SPI from 24 to 75 MHz. On the test board, the measured interval between
DMA launch and drain fell from 79.2 to 25.3 ms. Steady frame starts
averaged 39.8 ms apart (about 25 FPS) in the initial scene.

For edge-to-edge output, set `-DDOOM_EP0172_FULLSCREEN=ON` with scan
sync enabled. With high resolution disabled the engine renders 320x200. Scaling to 480x320 makes
the image 6.7% taller relative to the balanced view. The staging buffer
stores 320 columns of 320 pixels (204,800 bytes). A second DMA channel
feeds 480 column addresses and a null terminator to the SPI channel,
repeating alternate columns without storing a 307,200-byte image.
Only the null trigger signals completion, so the buffer stays protected
between columns. This mode uses `B1 60 02` and starts in lines 52–94.
On the test board, DMA drained in 38.9 ms and frame starts averaged
45.4 ms apart (about 22 FPS). Timing uses the
[ST7796S scan counter and frame control registers](https://files.waveshare.com/wiki/common/ST7796S_Datasheet.pdf#page=196).

### High-resolution Pico 2 W builds

Enable scan sync, fullscreen and `DOOM_EP0172_HIRES` for all of these
builds. Python generates fixed projection tables at configure time.

| Indexed canvas | DOOM_EP0172_WIDTH | DOOM_EP0172_STREAM | DOOM_EP0172_NATIVE |
| --- | --- | --- | --- |
| 480×320 (VS Code preset) | 480 | ON | ON |
| 480×300 | 480 | ON | OFF |
| 416×260 | 416 | ON | OFF |
| 384×240 | 384 | ON or OFF | OFF |
| 352×220 | 352 | OFF | OFF |

Streaming keeps a stable indexed snapshot and palette while the renderer
starts the next scene. Core 1 expands 12 landscape columns at a time into
two alternating 7.5 KiB RGB565 DMA buffers. It waits for the last strip
before reusing the snapshot or pausing for flash writes. At 75 MHz SPI the
native build measured about 38.9 ms per transfer and 45–46 ms between
frame starts during an E1M1 walk and turn. Timing can vary by scene.

The native build holds 4,384 column records. Dense views can need more.
When the list fills, the renderer rebuilds visibility in smaller horizontal
ranges using the same camera and game state. Both cores finish each range
before reusing its workspace. The display sees only the completed frame.

With streaming disabled, 384×240 renders a 384×208 scene plus 32 HUD rows. Both cores finish
the indexed canvas before core 1 converts it to the 245,760-byte DMA
surface. Three scene rows expand directly to four panel rows in one
pass. HUD and overlay rows use the scanline path. Map transitions slide
the old panel columns down in place while revealing the new canvas.
The linker reserves 41 KiB below the short-pointer boundary for this
layout. The measured opening scene remains around 22 FPS at 75 MHz SPI.

Choose `-DDOOM_EP0172_WIDTH=352` for the previous 352×220 renderer.
The 3D view is 352×188 plus 32 HUD rows. The DMA
staging buffer occupies 225,280 bytes. The column workspace shares the
high bank and extends 21 KiB below the 256 KiB boundary. The linker sets
the end of the game zone accordingly. On the test Pico 2 W, frame starts
in the opening scene averaged 45.4 ms apart (about 22 FPS).

Configure with `-DDOOM_EP0172_SYNC_STATS=ON` for USB timing logs and
picotool reboot support. The first 64-frame average includes startup.
The test watchdog returns to BOOTSEL after seven seconds without a frame.
For bench testing only, `-DDOOM_EP0172_USB_TEST=ON` with stats enabled
accepts USB menu keys `u`, `d`, `a` and `b` for up, down, select and back.
In this test build, + and - simulate pressing and releasing BTN2.
The f and r keys press and release BTN1. Use w to walk, t to turn and
s to stop both. Keys 1–9 start the corresponding episode 1 map at medium
difficulty. A question mark reports the picture settings. GEOM reports
the peak record count, range splits, uncovered pixels and longest black
run on the centre row. Dark artwork can produce black pixels even with
zero holes. Keep USB test input off for normal play. Run
`sh scripts/test_doom_display.sh` from the repository root for host tests.

### Weapon rendering regression test

Flash the native 480×320 Pico 2 W build with both `DOOM_EP0172_SYNC_STATS`
and `DOOM_EP0172_USB_TEST` enabled. Leave the boot menu open. Run
`python3 scripts/test_doom_weapons.py --port /dev/cu.usbmodem1401`
from the repository root, substituting the board's USB serial port.
The script sends uppercase `W` and checks the results for each weapon.

The test draws raised, lowered, bobbing, firing and reload poses, including
muzzle flashes alone and over the weapon. It compares each indexed frame
with a scalar decoder before menu and HUD compositing, checking transparent
gaps and the HUD boundary too. It leaves inventory and saves untouched.
The shareware image covers 620 frames across six weapons. Plasma, BFG and
super shotgun run only when their sprites are present. The comparison
doesn't cover LCD timing or color conversion. Disable `DOOM_EP0172_USB_TEST`
when rebuilding for play.

Disable native, streaming and high resolution before setting
`-DDOOM_EP0172_SCAN_SYNC=OFF` for the previous landscape streaming
path. This also disables timing diagnostics. RP2040 keeps streaming.

## Install and debug

With the second Pico configured as a CMSIS-DAP debug probe and connected over
SWD, run the `Doom: Flash all with probe` task. It writes both the ELF and WHX,
verifies them, and starts the target. This is the normal button-free install
path.

The Run and Debug panel also contains `Doom: Debug with probe`. Its preparation
task rebuilds DOOM and ensures the WHX data is present before starting GDB and
loading the ELF.

For a first BOOTSEL install without a probe, copy the generated UF2 and then
load the game data before starting the program:

```sh
picotool load -F -v build/doom-pico/src/doom_tiny_ST7789_240_135.uf2
picotool load -v -x -t bin third_party/rp2040-doom-PicoLCD/doom1.whx -o 0x10041000
```

For builds without USB reset support, use BOOTSEL or an SWD probe for
later updates.

## Controls

| Control | Game | Menu |
| --- | --- | --- |
| Joystick directions | Move/turn | Navigate |
| Joystick click | Enter | Select |
| A | Fire | — |
| B | Use/open | — |
| A+B | Open menu | Close/back |

Inputs are active-low and debounced in the DOOM platform input adapter.
EP-0172 uses its analog joystick for directions, BTN1 for Fire/Menu Select,
and BTN1+BTN2 for Menu. In menus, BTN2 goes back immediately.
On Pico 2 W, tap BTN2 to cycle to the next owned weapon on release.
Hold BTN2 for 400 ms to open a door or activate a switch once. Release
before using it again. On the original Pico, BTN2 activates Use directly.

### Pico 2 W saves on EP-0172

The game boots to the main menu over E1M1. BTN2 closes it. During play,
press both buttons together and release them to open the menu. Choose
**Save Game** and select one of five slots with BTN1. Empty slots save
immediately. For an occupied slot, BTN1 confirms and BTN2 cancels.
The label includes the map and elapsed level time. After a reboot, select
**Load Game** and the saved slot. **Quit Game** restarts the board.

The five 48 KiB slots occupy flash offsets `0x3c2000` through `0x3fdfff`
on the 4 MiB Pico 2 W. The final two sectors remain reserved for apps
preferences and Wi-Fi credentials. Wait for the save to finish before
disconnecting power. A full flash erase removes the saves.
