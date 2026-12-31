# Pico LCD applications

Small FreeRTOS application firmware for Raspberry Pi Pico and Pico W with a
launcher, Calculator, Snake game, a scrolling Platformer Demo,
onboard-temperature display, Weather, SSH, and Settings apps.

The application firmware supports the Waveshare Pico LCD 1.14, the SpotPear
1.54-inch Game LCD HAT used through the project's Pico wiring adapter, and the
GeeekPi/52Pi EP-0172 3.5-inch Pico breadboard kit.

The planned multi-application FreeRTOS and standalone DOOM structure is
documented in [docs/architecture/README.md](docs/architecture/README.md).

The saved Spotpear 1.54-inch HAT connector map is available in
[docs/hardware/spotpear-pico-wiring.html](docs/hardware/spotpear-pico-wiring.html).

## Build

This project uses Raspberry Pi Pico SDK 2.3.1. The application firmware can be
built for the original RP2040-based Pico or Pico W.

```sh
cmake --preset apps-pico-debug
cmake --build --preset apps-pico-debug
```

For Pico W, use the `apps-picow-debug` preset instead. The UF2 outputs are
`build/apps-pico/firmware/apps/pico-apps.uf2` and
`build/apps-picow/firmware/apps/pico-apps.uf2`. Hold BOOTSEL while connecting
the board for the first flash, then copy the matching UF2 to `RPI-RP2`.

Both Waveshare 1.14 presets use 62.5 MHz SPI with DMA at the stock CPU
clock. To test a slower display link, configure with
`cmake --preset apps-picow-debug -DAPP_DISPLAY_SPI_BAUDRATE=31250000`
and rebuild. Rerunning the unmodified configure preset restores 62.5 MHz.

For a Pico W wired to the SpotPear display, choose one memory-focused preset:

- `apps-picow-spotpear-debug` includes Platformer Demo and omits SSH. Its UF2
  is `build/apps-picow-spotpear/firmware/apps/pico-apps.uf2`.
- `apps-picow-spotpear-ssh-debug` selects SSH and omits Platformer Demo.
  This preset currently exceeds RP2040 RAM by 6,936 bytes with Pico SDK
  2.3.1. Use the Platformer preset for the 1.54-inch HAT until it fits.

The underlying `APP_ENABLE_PLATFORMER` and `APP_ENABLE_SSH` CMake options can
also be set independently for custom builds. The normal Pico and Pico W
presets keep both enabled. Set `-DAPP_ENABLE_PICO_BOMBERS=OFF` to omit both
Pico Bombers views from a custom build.

For the EP-0172 kit, use `apps-pico-ep0172-debug`,
`apps-picow-ep0172-debug`, or `apps-pico2w-ep0172-debug`. Their UF2 files are
under the matching `build/apps-*-ep0172/firmware/apps/` directory. The RP2040
presets use a 240 x 160 logical framebuffer scaled to 480 x 320 and omit SSH;
the Pico 2 W preset uses a native 480 x 320 framebuffer and includes both SSH
and Platformer Demo. See
[docs/hardware/geeekpi-ep0172.md](docs/hardware/geeekpi-ep0172.md) for the pin
map and implementation notes.

The Pico 2 W EP-0172 preset uses FreeRTOS SMP. Both Pico Bombers views
and Platformer can draw on Core 1 while input, networking and simulation
continue on Core 0. Send `r` over USB serial for the current core assignments.
The co-op `t` report includes `core1Frames` for the sampling interval.
On the idle launcher, send `b` to time one fully explored isometric scene
on Core 1. The USB result reports drawing time in microseconds, excluding
LCD transfer. The benchmark frame is never sent to the panel.
See [rendering and memory](docs/architecture/README.md#display-ownership).

For a separate single-core comparison build, run

```sh
cmake --preset apps-pico2w-ep0172-debug -B build/apps-pico2w-single -DAPP_ENABLE_SMP=OFF
cmake --build build/apps-pico2w-single
```

After the first flash, VS Code's Run and Debug panel provides two workflows:

- `Pico: Upload via USB (no debug)` builds, uploads with `picotool`, and runs.
- `Pico W: Upload via USB (no debug)` does the same using the Pico W build.
- `Pico W SpotPear: Upload via USB (no debug)` builds and uploads the 240 x 240
  SpotPear variant.
- `Pico: Debug with probe` builds, uploads over SWD, and starts GDB.

The standalone no-audio DOOM firmware has its own `Doom: Build`,
`Doom: Flash all with probe`, and `Doom: Debug with probe` workflows. See
[firmware/doom/README.md](firmware/doom/README.md) for its separate firmware and
game-data flash layout.

## Controls

The firmware starts in the application launcher. Use up/down to select an app,
then joystick-right or joystick-click to start or resume it. A shows launcher
help. Persistent application state is retained while the launcher is visible;
larger transient apps release their state on exit. Holding A+B for 750 ms
inside an application is the global return-to-launcher gesture; all joystick
controls remain available to apps.
Weather, Temperature, and Settings also use B as contextual Back: it returns
home from their top-level screen and goes back one level in nested screens.
Controls that need B, such as Snake speed adjustment and password deletion,
keep their app-specific behavior.

On EP-0172, the analog joystick provides directions, BTN1 is Select/Click, and
BTN2 is B/Back. Hold BTN1+BTN2 for 750 ms to return to the launcher; this
replaces the A+B gesture because the kit has no separate A button or joystick
switch. The onboard RGB LED is dim blue during boot and red if startup fails.
After boot it stays off except for visible Pico Bombers explosions, which
flash warm yellow and fade to red. The touch panel can select launcher
entries, menu controls, calculator keys, and virtual-keyboard keys.

Platformer Demo exercises the game rendering path with a scrolling tile world,
parallax scenery, and animated indexed-color sprites. Left/right chooses the
scroll direction, up/down changes speed, click pauses, A switches between four
and eight sprites, and B resets the camera. The HUD reports CPU render time;
the LCD transfer continues asynchronously through DMA. The 240 x 240 SpotPear
variant exposes more vertical scenery while preserving the same world layout.

Pico Bombers is an original adaptation inspired by Skitso Productions' DOS
gameplay, using new code and artwork. Explore a scrolling 96 x 64 mine under
fog of war, dig through earth, collect treasure for cash, avoid or
blast roaming monsters, and uncover the hidden exit. A pre-mission shop spends
cash on blast range, fuse speed, and simultaneous-bomb capacity. The animated
top-down miner faces and walks in the joystick direction. The joystick moves,
BTN1 places a bomb, BTN2 opens the map, and holding BTN1+BTN2 returns home. Tap
**BOMB** or **KIT** in the EP-0172 HUD for direct access. Its
transient state is released when returning to the launcher.

Choose **Pico Bombers ISO** for a lantern-lit dungeon with a cloaked miner,
raised stone walls and textured earth. Both views have clusters of solid rock
and a single winding mine track. Look for old retaining walls at the entrance,
along the track and beside waterfalls. In ISO, broken brickwork and timber
braces mark the old workings. Iron lamps hang on dry sections of masonry.
The blocks match the local stone. Directional TNT and Mega TNT can break solid rock. Monsters can follow the track too.

Mines have zero to four winding rivers. Each has two permanent wooden
bridges with dirt tracks on both banks. At the edges, the water fades into an impassable chasm.
Rivers, lakes and waterfall pools block miners, spiders and beetles.
Shallow puddles are safe. Reedy marshes slow you to 60% speed.
Look for an orange timber gate beside a waterfall. Dig or blast through the
split boards to reach a chest with $300, one extra TNT charge and a special explosive. Each mine
has one to three of these 5×3 chambers. Step into the doorway to see inside.
In ISO, the roof and front walls turn translucent. Step out and the roof
looks solid again. The open frame stays visible for your return. In co-op,
each miner sees the cutaway independently.
Water, wall lamps and blast flames
animate during play and freeze on pause. All gem shapes and colors pay $100.
Animated log fires in dry clearings are safe to cross. Monsters start in
separate groups at least 16 grid steps from the starting tile. Spiders and bats
occasionally pause or change direction.
Red spiders chase within six tiles, violet bats fly over earth and water,
and green slimes hop every other turn and favor deep water. Golden beetles
patrol glowing mushroom beds and give chase within three tiles. All four
avoid flames and solid rock. Contact costs one life and a blast kill earns $250.
Both views steer relative to the screen. On EP-0172, tilt gently to walk or
fully to run. The miner slides along solid rock and digs when crossing earth.
Bombs cover a circular area measured in map tiles. Rock blocks the blast,
and the first layer of earth absorbs it.
Bombs and directional TNT burn away mushrooms, grass and reeds wherever
the flames reach. Campfires go dark and leave charred logs. Scorch marks
fade over about six seconds, while the cleared vegetation and extinguished
fires stay that way for the rest of the mine. Marshes still slow movement
and bridges remain usable.
Both launcher entries share the simulation, shop, campaign and controls.
Only one game state is resident at a time.

### Campaign

Each solo start draws a new seed from the Pico SDK's hardware-backed random
generator. In co-op both boards use the same room and round seed. The mine
layout, spawn, exit and treasure placements can change on each playthrough.
The shop shows the current goal. The 15 markers on the large screen group
the mines by region, with a diamond for each guardian.

| Region | First mine | Second mine | Guardian |
| --- | --- | --- | --- |
| Abandoned Mines | Find the exit | Gather 6 gems | Web Queen |
| Flooded Depths | Gather 8 gems | Open 1 cave chest | Mire King |
| Crystal Caverns | Gather 10 gems | Defeat 3 foes | Shardwing |
| Forgotten Kingdom | Open 2 cave chests | Defeat 4 foes | Iron Guard |
| Infernal Depths | Gather 12 gems | Defeat 5 foes | Ash Queen |

Look for two faint wooden rungs showing through the dirt on explored ground.
They do not appear on the map. Dig or blast to uncover a green
ladder in ISO or a green square with a bright stripe in top-down. Once the
goal is complete, stand on the exit and press **BTN1** or **A** to leave.
You can explore after finding it.

![Buried dirt and the uncovered exit in both views](docs/pico-bombers-exit.png)

Gems give a direction at 25%, a search area on the map at 50%, a smaller
area and a visible exit on explored ground at 75%, and the exact location
at 100%. Blasted gems count toward the goal and survey but pay no cash.
Completing a gem, combat or chest goal immediately marks the exact exit.
The large pink square on a guardian map tracks the boss. On mines **3, 6, 9,
12 and 15**, a grate and padlock cover the exit until the guardian dies.
Even a complete gem survey leaves that lock in place. Step out of the gold
warning diamonds before they turn red. Hitting a guardian cancels its attack.
At one HP the guardian attacks more often and gives less warning.

| Region | Terrain | Guardian attack |
| --- | --- | --- |
| Abandoned Mines | Walk over old carts for $75 | Webs briefly stop movement |
| Flooded Depths | Shallow runoff slows movement | A central splash and an outer ring |
| Crystal Caverns | Purple crystals add a short burst to a blast | Diagonal shards |
| Forgotten Kingdom | Spikes turn amber before rising | A hammer blow in four directions |
| Infernal Depths | Vents glow before erupting | A circular patch of cinders |

Cash, equipment and lives carry over between mines. Each new region restores
one life in solo or two in co-op, up to three or six respectively. Defeat
restarts the current region with fresh equipment and a starting allowance.
The shop limits the shortest fuse for each blast range and lengthens it
automatically when needed. Leave more room to escape in mud.

### New Game and Continue

Use **Up/Down** to select a row and **BTN1** or **A** to confirm. The
EP-0172 also accepts taps. **Continue** appears after your first cleared mine
and opens the next shop with your cash, remaining lives, blast range, fuse
and bomb capacity. Both miners keep personal equipment and unspent special
charges. Each miner gets two fresh directional TNT charges per mine. Older
checkpoints start with empty personal kits.

**New Game** starts at mine 1. **Region Select** starts with fresh gear at
any unlocked region. Either choice keeps your existing checkpoint until you
clear another mine. Mine 15 completes the campaign and keeps all regions
available for replay. Region unlocks from earlier firmware remain available.

Solo and co-op have separate saves shared by ISO and top-down. Each board
saves when it processes a successful departure. Either board can host the
next session. The host chooses which co-op run to use. If power goes out
mid-mine, Continue generates a fresh layout for the last saved shop.
Purchases and exploration since that checkpoint are lost. If power fails
during a write, the last intact checkpoint remains available.

### Equipment

Move up/down through the shop or use left/right to page. Cash, blast radius,
fuse and simultaneous bomb capacity belong to the team. Other purchases
belong to the buyer. **Armor** absorbs one hit per layer. **Boots** raise
mud and runoff speed from 60% to 90%. The **Lantern** reveals more ground
as you walk. A **TNT pack** adds two charges. Extra TNT gets used first.

Open **Kit** to see how many charges you have and select a tool. On the
EP-0172, the HUD shows remaining armor layers, boots and lamp status.
Green means equipped, and **--** means absent. **TNT x2** under **Kit**
means two directional charges. **Detonate** counts your planted remotes. The Waveshare stick click still goes straight to
aiming when you have only TNT.

- **Remote** stays planted until you select **Detonate**. This fires all
  your remotes. A nearby blast can set them off earlier.
- **Proximity** arms in one second and fires when a monster is on its tile
  or one step away. Press the bomb button on your own trap to pick it up.
- **Cluster** sends four bursts along open passages after 1.5 seconds.
- **Mega TNT** breaks nearby rock after 1.5 seconds. The map rim, sealed
  chambers, deep water and waterfall supports survive.

### Directional TNT

Each miner starts each mine with two charges. The miner who opens a chest
keeps the extra charge. Cash is shared. TNT uses a bomb slot and a fixed
1.5-second fuse. The blast hits the starting tile and cuts up to four tiles
ahead, or three diagonally with room to walk through the corners. Step aside
after planting. Deep water, waterfall supports, sealed chambers and the outer
rim stop the blast. Bridges survive. Regular bombs and TNT trigger each other.

- On EP-0172, tap **KIT** in the HUD or press **BTN2**, select **Kit** and
  press **BTN1**. Select **TNT** and point the stick in any of eight screen directions. Release
  it to keep your aim. Press **BTN1** to plant or **BTN2** to cancel.
- On the 1.14-inch Waveshare, click the stick to open **Kit**. With TNT
  selected, tap left/right to rotate the preview. Press **A** to plant or **B**
  to cancel. In normal play **B** opens the map.
- Gold markers show the planned path on explored ground. Red markers warn
  both miners after planting. Planting returns you to regular bombs.
  Aiming pauses solo play. Co-op keeps running while you aim.

### Mine map and menu

Press **BTN2** in the mine to see explored terrain in the same orientation
as the game. The white crosshair marks your miner. In co-op, the other
coloured square tracks your teammate. Three orange planks mark each discovered
bridge. An orange arch appears when you discover a cave entrance and stays
the same after you open the gate or take the chest. The map also shows gems,
monsters and uncovered exits. The grid in the fog marks unexplored ground.

On the EP-0172, collecting a gem, cart or chest briefly shows its icon and
what you received. Choose **Loot** on the map for your five latest finds
in this mine. In co-op the cash is shared and the gear goes to the finder.
The history stays on this board and resets with the next mine.

Tap a menu button or move the joystick and press
**BTN1**. **BTN2** backs out of a submenu or resumes play from the map.
Leaving requires confirmation and returns to the launcher. Solo play pauses.
In co-op your miner stops moving while the team keeps playing. Bomb fuses
and monsters remain active, so find a safe place before checking the map.

### Two-player co-op

Open either Pico Bombers view on each Wi-Fi board. A Pico W with the
Waveshare 1.14 can host or join a Pico 2 W with the EP-0172. Flash the
matching build for each board from the same revision.

Move **Up/Down** and confirm with **A** or **BTN1**, or tap a row on the
EP-0172. The 1.14-inch menu scrolls when saved games add more choices.

On the Waveshare, choose **How to Play** and press **Up** or **Down** to
page through the guide.
The same guide is available from **B** → **Help** in the mine. **A** and
**B** on this display correspond to **BTN1** and **BTN2** below.

1. Select **Host Co-op** on one board. If you have co-op progress, choose
   **Continue**, **New Game** or an unlocked region.
2. Select **Join Co-op** on the other board. No PIN is needed.
3. The team shop opens automatically when the boards connect.
   Tap an upgrade or select it with up/down and press
   **BTN1**. Check the footer for **Team** or **Personal** before buying.
   Press **BTN2** or tap the footer when finished. Both players must be ready.
4. Move the red host and blue guest with the joysticks. The two views can
   be different. **BTN2** cancels joining or opens the map during play.

The host creates a temporary Wi-Fi access point. No router is needed.
The guest joins the first compatible room it finds, so start one host at a time.
Anyone nearby with compatible software can join. The WPA2 passphrase is
derived from the public room identifier. Normal Wi-Fi is interrupted
during play and the firmware attempts to reconnect on exit.

Dig with the joystick and press **BTN1** to plant a timed bomb. The team
starts with two shared bomb slots and can upgrade to four in the shop.
Blasts can trigger nearby bombs and hurt either miner. You share six lives, cash,
explored terrain and treasure. Reach a downed teammate within four seconds
by standing on their tile or one step away. This restores the spent life.
Otherwise they respawn at camp. If both go down, both return immediately.
Running out of lives ends the attempt.

The optional [two-board hardware self-test](docs/architecture/pico-bombers-plan.md#two-board-hardware-self-test)
drives both Picos over USB, compares shared game state and tests recovery
from a simulated packet outage.

When your teammate leaves the screen, follow the arrow along the edge of
the mine. It points toward the other miner in your current view and matches
their color, red for the host or blue for the guest.

Either miner can press **BTN1** on the exit once the team has met its goal. The host presses
**BTN1** to open the next shop or retry after defeat. Cash, remaining lives
and equipment carry over after a win. Defeat restarts the region. If the guest leaves or reboots, keep the host in the mine and choose **Join Co-op**
on the guest. The host pauses while **Restoring mine** copies the current game.
If the host shuts down, start from the last completed mine with **Continue**.

The Temperature app samples the RP2040 internal sensor twice per second. Its
large reading moves through a violet, blue, cyan, green, yellow, orange, and red
color spectrum as the measured temperature rises.

The Calculator app supports decimal numbers, unary signs, parentheses, and the
usual `+`, `-`, `*`, and `/` precedence. Move over its keypad with the joystick
and click to press a key. A evaluates from anywhere, B deletes one character,
and B on an empty expression returns to the launcher.

The Weather app is available on Pico W after Wi-Fi is connected. It makes one
asynchronous request to `wttr.in`, which chooses the approximate location from
the Pico's public IP address. Its three cyclic pages show current conditions
(temperature, humidity, wind, and visibility) followed by one page for each of
the next two forecast days (condition, min/max temperature, wind, and rain
chance). Move the
joystick left or right to switch pages and press A to refresh; no API key or
location setting is required.
Weather remains available when the Pico W is offline: it reports the Wi-Fi or
internet state and automatically requests data after Wi-Fi connects.

The SSH app is available only on Pico W. It provides a compact password-based
terminal over Wi-Fi: enter a host name or IPv4 address, user, and password,
then inspect and explicitly accept the server's SHA-256 host-key fingerprint.
The Host row is initially prefilled with `192.168.100.7` for local testing and
remains editable through the virtual keyboard.
Click in the terminal to open the shared virtual keyboard and submit one line
at a time. Passwords are kept only for the current connection attempt and are
not saved to flash or written to logs. Host fingerprints are not persisted in
this first version, so every new connection must be accepted explicitly.

The SSH transport uses a pinned local copy of libssh2 1.11.1 with a small
Pico-specific lwIP/Mbed TLS adapter. The firmware build disables legacy
ciphers, compression, file-transfer features, and unused libssh2 modules; the
vendored sources and BSD license remain in `third_party/libssh2` so the build
does not depend on the upstream repository remaining available.

## Wi-Fi settings

Settings is available on both boards. On a regular Pico its Wi-Fi row is
disabled and marked `Requires Pico W`. On Pico W, open Settings, choose Wi-Fi,
and press A on Networks to scan.

In the network list, up/down selects a network, joystick-right or click opens
it, left goes back, and A rescans. A secured network opens a compact virtual
keyboard with a permanent number row, QWERTY letters, one-shot Shift, and a
symbols page. Move with the joystick, click to activate the highlighted key,
use B to delete (or go back when empty), and A to connect. Click Shift twice
to lock uppercase; click it again to unlock. A successful connection is saved
and restored on the next boot. A on the Wi-Fi status screen forgets the saved
network.

Credentials are stored as plain data in the final 4 KiB flash sector. They are
never printed to the log, but the storage is not encrypted and should not be
treated as protection against physical access to the device.

The UI uses one shared compact header, footer, and menu style across the
launcher and system apps. Settings -> Accent color offers Violet, Blue, Sky,
Mint, Terminal Green, Amber, Orange, Orange Red, and Dark Red. Moving through
the palette previews the choice, click saves it, and left cancels the preview.
The saved accent occupies the
second-to-last 4 KiB flash sector and survives firmware updates. It colors UI
chrome and interaction cues; app-specific semantic colors, such as temperature
and weather-condition colors, remain independent.

Settings -> Brightness adjusts the image from 10% to 100% in 10% steps.
Up/down previews the level. Click (BTN1 on EP-0172) saves it, and left or
Back cancels. Tapping a level on the EP-0172 saves it immediately. Brightness
is stored with the accent preference and defaults to 50%. Waveshare 1.14 uses
backlight PWM. EP-0172 dims the outgoing pixels across all apps and games,
keeping backlight power unchanged. At 100% the Pico 2 W sends the original
frame directly by DMA. The SpotPear HAT retains the setting without applying it.

For a locally preconfigured network, copy
`firmware/apps/network_defaults.local.example.h` to
`firmware/apps/network_defaults.local.h` and fill in the values. The local file
is ignored by Git. Saved credentials take priority; when none exist, the
firmware tries the local default and stores it after a successful connection.

For local SSH test defaults, copy
`apps/ssh/ssh_defaults.local.example.h` to
`apps/ssh/ssh_defaults.local.h` and fill in the host, username, and password.
The local file is ignored by Git and the password stays masked in the UI. These
values are compiled into the local firmware image, so use only disposable test
credentials and do not distribute that build artifact.

On Pico W, FreeRTOS runs the UI task, the application-owned network and SSH
tasks, the SDK-owned CYW43 driver task (`async_context_task`), and the SDK-owned
lwIP TCP/IP task on RP2040 core 0. The last is named `tcpip_thread` by lwIP, but
is created as a FreeRTOS task. The CYW43439 chip handles radio and 802.11 work;
lwIP and application networking run on RP2040.
