# Pico Bombers adaptation plan

## Reference and boundaries

The gameplay reference is *Mine Bombers* by Skitso Productions. This is a
clean-room Pico adaptation: its engine, user interface, maps, and placeholder
graphics are original. The firmware does not embed the DOS executable or game
data. A later optional host-side converter may import assets from a user's own
copy without committing those assets to this repository.

The primary targets are Pico 2 W with the 480 × 320 EP-0172 display and
Pico W with the 240 × 135 Waveshare display. Pico Bombers and SSH share
the transient application-state slot. The network service stays active
for direct Wi-Fi co-op.

## Milestone 1: exploration core

Implemented in the first playable adaptation:

- a scrolling 96 x 64 destructible mine with 12-pixel top-down tiles on the
  Pico 2 W EP-0172 and Waveshare 1.14. The Waveshare shows 20 by 9 tiles
  below the HUD and uses a 16-pixel miner;
- compact bit-packed fog of war that opens around the player;
- zero to four rivers with two crossings each. The miner's footprint
  and guest preview both stop at deep water. Puddles and bridges are walkable.
  The map marks crossings only after discovery. Reedy mud slows movement by
  40% in both the authoritative simulation and the guest preview.
  Where a river meets the perimeter, the game and map draw water over the
  solid boundary. The simulation still blocks every creature at that edge.
- one to three sealed 5×3 chambers per mine. Digging or blasting the orange timber
  gate beside a waterfall removes its split boards. Each chest grants $300
  and one TNT charge to its finder. Both views use the waterfall pools and
  local miner position to draw solid rock over unoccupied rooms, including
  rooms occupied only by the other player. At the threshold and inside,
  ISO blends the roof ridges and front walls into the framebuffer, leaving
  the sill solid. The 64-byte roof mask is temporary. The shared collision
  grid, explored map and chest state persist when the miner steps outside.
  The map draws an arch only for a revealed entrance tile. Opening the gate
  and collecting the chest leave its marker unchanged.
- connected earth and rock formations, glowing fungus, cave beetles and
  ripples in world coordinates. Both views use the same collision grid.
  ISO rock height follows adjacent rock cells. Two-pixel strips connect
  the skyline to the base, with loose stones along exposed edges. These
  details do not change navigation or the network simulation. Both views
  derive old retaining walls from permanent landmarks and exposed rock
  faces, shading the courses with the same mineral palette as the ridge.
  Wall lamps require a dry mounting point on the masonry. The ISO
  track joins adjacent tiles at their shared elevation and uses rounded
  spans to avoid directional marks. No extra level storage or network data
  is required.
- a randomized buried exit in the distant part of the level;
- optional treasure that increases cash rather than gating victory;
- roaming monsters, three lives, respawning, bombs, blast blocking, and chain
  reactions;
- a help screen, pause/restart flow, touch bomb control, and launcher return;
- an active-flame list instead of a full timer grid, keeping game state below
  8 KiB.

The [campaign](../../README.md#campaign) has five regions of three mines.
The mission table in `campaign.inc` specifies terrain, river orientation,
cave count, shared objective and quota. A local generator consumes one
simulation RNG draw and uses fog bits for the connectivity pass. Solo uses
the Pico SDK's `get_rand_32()` to draw fresh seeds after a reboot.
Co-op derives its seed from the shared room and round. The generator places
both miners together and reserves an exit at least 52 cardinal steps away.
Only the initial mine has no prerequisite. Either miner can confirm departure
when the goal is complete and both are standing. Every third mine checks
guardian HP even after the exit has been uncovered. Regional objects share
one terrain ID. Attack warnings, hazards and rescue timers use simulation
time, with no second terrain layer.

The miner runs at six cells per second on dry ground and 3.6 in mud.
Enemy steps shorten from 440 to 300 ms over 15 mines. Guardians occupy the
first enemy slot and have two to four health points plus one in co-op.
After a hit, a 700 ms stun prevents chained blasts and overlapping sprite
cells from counting twice. Enemy count grows by one per region and one in
co-op, capped at ten. The shop leaves at least 250 ms of reaction time
before a straight escape on dry ground from the centre of a tile.

Both projections share one solo and one team checkpoint. The host restores
the loadout before publishing the first shop. After the winning turn, the host
waits for the guest's turn acknowledgement before sending the next round.
Each board saves locally when it processes the win. An acknowledgement
confirms simulation. Each board reports any flash error locally.

Each PMB2 record holds both profiles, a format tag, generation and checksum.
Each profile stores two eight-byte kits, local miner first. PMB1 records
remain readable and acquire empty kits on the next successful save.
Writes alternate between two sectors at 0x1fc000 on 2 MiB boards or
0x3be000 on 4 MiB boards, below preferences, credentials and Doom saves.
The previous sector survives an interrupted write. The firmware overlap
guard disables saves if the application grows into this area. The legacy
settings byte still unlocks region selection. Lab builds skip profile reads
and writes so automated games cannot replace personal progress.

## Milestone 2: Mine Bombers equipment loop

- Add a pre-level and between-level shop. (Initial version implemented.)
- Upgrade blast range, fuse time, and simultaneous-bomb capacity with cash.
  (Implemented.)
- Render the miner as a directional, two-frame top-down walking character.
  (Implemented.)
- Store remote, proximity, cluster, Mega TNT, armor, boots, lantern and
  spare TNT counts per miner. See [equipment](../../README.md#equipment).
- The EP-0172 HUD reads the local miner's kit. Only confirmed movement
  records pickups. The five most recent finds live outside the shared
  simulation, so they add no bytes to packets or checkpoints. Starting a
  mine clears the list.
- Add several generated levels with increasing monster density and terrain
  variation while retaining cash and inventory between levels. (Implemented
  as a 15-mine campaign with a shop between mines.)
- Replace placeholder art with a purpose-built 8-bit visual set, or add the
  optional private asset conversion pipeline.

## Milestone 3: multiplayer foundation

- Separate deterministic simulation ticks from rendering and physical input.
- Define compact input, snapshot, round-start, and checksum packets.
- Keep Wi-Fi active while Pico Bombers owns the shared transient app state.
- **Host Co-op** opens host options when progress exists. Hosting starts a temporary
  WPA2 access point. **Join Co-op** scans for a compatible
  room and connects immediately, retrying discovery once if needed.
  The room identifier seeds the mine and filters other sessions. Its public
  passphrase offers no player authentication. Back cancels the link.
  Host and guest use 192.168.4.1 and 192.168.4.2 on UDP port 41772.
  The network task owns the radio. No game credentials are saved.
- The normal send interval is 30 ms. Guest starts, stops and sharp changes
  of stick direction or speed can shorten one interval to 15 ms on each
  leg, first for the input and then for the host's confirmed turn. Newer
  samples replace the queued payload without clearing its priority. This
  shortcut is disabled after 100 ms of silence. After 150 ms without a valid
  datagram it grows to 60 ms, then to 125 ms after 500 ms of silence.
  Each side keeps probing with its newest snapshot. A valid packet restores
  normal pacing. Measure the interval from send completion to avoid an
  immediate retry when the Wi-Fi chip takes a long time to accept a packet.
- Co-op uses the room and round numbers to seed identical mines. Each board
  runs 33 ms simulation ticks in host-first order and follows its local miner.
  The guest sends stick axes, projection, bomb counter and applied tick.
  In the mine, guest bytes 16 and 17 repeat a tool request number and
  tool code (1–8 for directional TNT, 9–13 for the four specials and trigger) until the turn arrives. The host deduplicates requests
  and records the direction in the existing action byte. Each miner has two
  charges per level. Preview and detonation use the same bounded trace.
  The host and guest can aim in different screen projections.
  The host orders inputs and repeats sixteen turns in a 112-byte payload. It
  pauses before overwriting an unacknowledged turn. Short outages recover
  through replay.
- Every 16 ticks the guest returns a tick and state digest in bytes 18–25.
  Both peers hash in host order, including the simulation RNG and excluding
  process-local pointers. Two saved digests cover the replay window. A
  mismatch or a fresh guest request pauses play for an authoritative copy.
  Each packet holds 88 bytes of the frozen game and 24 bytes of metadata.
  The guest acknowledges the next expected chunk. It stages the data in
  the existing game allocation with drawing, input and checkpointing disabled.
  A failed checksum restarts the transfer. After verification the guest
  restores local RNG pointers, swaps miners, and awaits host confirmation.
  Both ARM targets use the same structure layout. Bump the protocol when
  that layout changes. Host power loss still requires the last saved shop.
- The host clock runs independently of packet arrivals. It reuses the last
  stick position for up to 100 ms, then treats the guest stick as centered.
  A slow frame can run up to four simulation ticks. The guest applies new
  turns as soon as the UI sees them, without another 33 ms wait.
- The host echoes the last guest sequence applied in a turn in bytes 12–15.
  The guest discards steering samples through that sequence and replays
  at most 66 ms of newer input on the render worker's snapshot. Every
  preview starts from confirmed state. It stops at walls, deep water, unrevealed ground,
  digging, pickups, hazards and exits. Bombs and damage stay authoritative.
  The guest reuses the host history allocation for 16 local samples.
  A respawn or 100 ms without a new turn clears the preview, including
  when the host still sends packets but cannot advance.
- Pairing opens the team shop automatically. Only the shop requires both
  players to confirm. Before each mine, it reuses the turn history space for the team
  balance and equipment. The guest repeats one purchase until the host
  acknowledges it. Once both players finish shopping, the host sends
  the final loadout and waits for the guest to exit the shop.
- Shared lives, cash, fog, monsters and chain reactions use the solo engine.
  Either miner can finish the level. The host advances or restarts the team.
- The BTN2 map is local to each board and draws from the existing snapshot
  after the previous LCD transfer finishes. Co-op exchanges neutral input
  while the map is open and refreshes the map every six ticks. The menu
  closes on a round transition. Solo play suspends simulation in the menu.
- Implement the original-style competitive loop: corner spawns, timed treasure
  collection, player elimination, cash scoring, and a shop between rounds.

Touch remains optional for gameplay. Joystick and physical buttons are the
canonical controls so both single-player and multiplayer behave consistently.

## Validation gates

The host-side route test floods from spawn using the miner's collision rules.
It checks access to all walkable and diggable cells, the exit and each bridge
without adding a route buffer to the firmware. Both boards need the same
simulation rules. Peer version 11 and the `MB11-` SSID prefix exclude older
firmware. Run `scripts/test_pico_bombers.sh` from the repository root.
Set `SANITIZE=1` to check memory access and undefined behavior.

The low five bits of each map byte hold terrain. The upper three hold
scorch strength on burned ground, roads, cleared marsh and charred logs.
Both peers decay it on the simulation clock every 900 ms. Only active
scorches need an aging pass. The underlying terrain persists after the
last fade step, and the render snapshot still fits in 8 KiB.

Each milestone must keep the pure game engine host-testable, build all three
EP-0172 presets, remain within flash/SRAM budgets, and pass an extended run on
Pico 2 W before it is merged.

With the two-board lab build, add --rejoin --seconds 20 --swap to
the USB self-test to discard a live guest, restore it, check matching
simulation checkpoints and repeat with the roles reversed.

## USB diagnostics

Run one capture per board, using its current serial port and a distinct log file.
For example, use `python3 scripts/capture_pico_serial.py --pico-bombers --port /dev/cu.usbmodem1201 --log build/host.log`.
The capture requests one report per second with the character `t`. USB output
also includes normal firmware logs. The MB report excludes passwords.

Each MB line gives the role and phase, sample duration in ms, submitted frames,
maximum UI loop duration in ms, simulation tick, total received packets, maximum
age of fresh peer input in ms, largest turn backlog, stall count and current
stall state. `stickMs` estimates time outside the joystick dead zone and
`renderMax` measures the longest drawing pass in ms, excluding DMA transfer.
`core1Frames` counts submitted frames drawn by the render worker.
SYNCING indicates a delayed turn or input. NO PACKETS indicates that no
valid peer datagram arrived for 1.5 seconds. A backlog of 16 stops the host until the guest acknowledges more
turns. Compare both reports over the same interval to distinguish slow UI
updates from missing peer updates.

The network task reports successful local UDP sends (`tx`), socket errors
(`txErr`, `rxErr`), maximum poll interval in ms (`pollMax`), longest
completed UDP send call in ms (`sendMax`), time since
a valid datagram in ms (`rxAge`), guest CYW43 link state (`sta`, -99 on
the host), and guest reconnect attempts (`rejoins`). A successful send
does not confirm delivery. Compare both boards' counters before attributing
a stall to the radio or to a slow simulation.

The host starts on channel 11 after boot. Between rooms, send `c` over USB
to the next host to cycle through 11, 1, 6 and 3 (the SDK default). The
selection lasts until reboot. Active rooms reject changes. In the `t` report,
`channel` is the requested channel on the host and the scanned channel on
the guest. Guest `scanRssi` is signal strength in dBm at discovery only.
Zero means unavailable. Compare runs with the same board roles, positions
and game settings. Record gaps, send timeouts and stalls independently of FPS.
Guest `joinMs` and `firstPacketMs` measure the time from choosing Join to
opening the UDP socket and to the first valid datagram respectively.
The host measures from room creation, which includes the wait for the guest. Zero indicates the milestone has not been reached yet.

The network task reads the CYW43 interference mode when the socket opens
and requests mode 3 on both boards. The USB report gives the original
value in `initialMode` and the readback in `mode`. A value of -1 indicates
an unavailable setting. If the original is unavailable, skip the write.
Send `3` or `4` to both boards while linked to compare modes in one room.
Roaming stays unchanged unless the guest receives `n` to disable it.
Send `o` to restore the initial guest roaming setting. Check `roam` in
the next report. The service restores changed settings on room exit.

Guest `rssi` is sampled at most once per second after socket service, only
when packets are arriving. Zero means unavailable. `rssiAge` in milliseconds
distinguishes an old sample during an outage. `rssiErr` counts failed reads.
Keep the same board positions, roles and channel. Compare a minute of
guest movement, host movement and simultaneous movement in each mode.
Track send durations, packet gaps and stalls separately from frame rate.

## Pico W display benchmark

With the Waveshare 1.14 running `apps-picow-coop-selftest`, send one USB
character at a time from the launcher. Use `i` for ISO or `f` for top-down.
Uppercase `I` and `F` reveal the whole mine. Wait for the `BENCH` line
before sending another command. Use `[` to disable overlap and `]` to
restore it. Normal builds omit these commands and the test scene buffer.

Each run moves the camera over the same seeded mine for 36 frames. Compute
FPS as `frames * 1000000 / elapsedUs`. Timing includes the UI delay and the
last SPI transfer. Draw time includes any waits for rows. This measures
display throughput without network traffic or simulation work. Check that
`checked` grows and `damaged` stays zero.

## Two-board hardware self-test

Use `apps-coop-selftest` for Pico 2 W with EP-0172 and
`apps-picow-coop-selftest` for Pico W with Waveshare 1.14. Both presets
add USB commands for automatic joining, simulated stick input and temporary
packet suppression. The Waveshare test drives digital presses and releases
through the game input handler. Normal firmware omits the test commands.

```sh
cmake --preset apps-coop-selftest
cmake --build --preset apps-coop-selftest
cmake --preset apps-picow-coop-selftest
cmake --build --preset apps-picow-coop-selftest
```

Flash each board with the UF2 under its own preset's build directory. Start at both launchers, close other serial readers and use the
two current USB serial paths. The first is the initial host.

```sh
python3 scripts/coop_selftest.py /dev/cu.usbmodem1201 /dev/cu.usbmodem1401 --swap --seconds 6
```

The default view is ISO. Pass `--top-down` to run the flat view, or
`--serial-display` to disable overlapping rendering and DMA in either view.
The EP-0172 build also checks the RGB LED and core 1 rendering.
Both boards use the DMA sniffer on every eighth frame to compare the
CRC of the completed framebuffer with the CRC of the bytes
transferred to the SPI FIFO. This detects buffer races. Inspect the panel
separately for electrical corruption, fringing or tearing.

The script uses the built-in Python serial helpers. It opens a new room,
chooses Join and waits for both shops to open
automatically. The guest buys a shared upgrade and finishes shopping first.
The test checks that the mine waits for the host, then plants two bombs
and checks the explosion and shared life count. It opens each miner's map
in turn and verifies that the simulation advances without moving the miner
under simulated stick input. It then drives blue,
then red, then both for the specified number of seconds per phase.
Each board counts turns in which the corresponding miner actually moved.
The test checks these counts separately from the joystick readings.
Every ten turns, both simulations fingerprint the same host-first game
state and random generator state before the camera swaps players. The
script compares matching ticks independent of display timing. It suppresses
guest game datagrams for 2.1 seconds during simultaneous movement and
releases both sticks during the outage. It checks that both sides pause,
resume with matching state and stop moving. This tests the game's loss
recovery while the Wi-Fi association stays up. It cannot simulate the
radio effects of moving a board or covering its antenna.

The default log is `build/coop-selftest.log`.
The script returns both games to their launchers. With `--swap` it repeats
the test with roles reversed. Reflash the normal
`apps-pico2w-ep0172-debug` build after testing.
