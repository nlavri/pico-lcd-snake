# Mini Bombers adaptation plan

## Reference and boundaries

The gameplay reference is *Mine Bombers* by Skitso Productions. This is a
clean-room Pico adaptation: its engine, user interface, maps, and placeholder
graphics are original. The firmware does not embed the DOS executable or game
data. A later optional host-side converter may import assets from a user's own
copy without committing those assets to this repository.

The target is Pico 2 W with the 480 x 320 EP-0172 display. The same app must
continue to compile for the RP2040 presets. Mini Bombers and SSH share the
transient application-state slot, so their large working sets never occupy
SRAM at the same time. Wi-Fi services remain available for future multiplayer.

## Milestone 1: exploration core

Implemented in the first playable adaptation:

- a scrolling 96 x 64 destructible mine with 12-pixel EP-0172 tiles;
- compact bit-packed fog of war that opens around the player;
- a randomized buried exit in the distant part of the level;
- optional treasure that increases cash rather than gating victory;
- roaming monsters, three lives, respawning, bombs, blast blocking, and chain
  reactions;
- a help screen, pause/restart flow, touch bomb control, and launcher return;
- an active-flame list instead of a full timer grid, keeping game state below
  8 KiB.

Victory requires uncovering and entering the exit. Killing every monster or
collecting every treasure is deliberately not required.

## Milestone 2: Mine Bombers equipment loop

- Add a pre-level and between-level shop. (Initial version implemented.)
- Upgrade blast range, fuse time, and simultaneous-bomb capacity with cash.
  (Implemented.)
- Render the miner as a directional, two-frame top-down walking character.
  (Implemented.)
- Track a small inventory with multiple bomb and weapon types.
- Give additional items distinct blast shapes, costs, and tactical uses.
- Add several generated levels with increasing monster density and terrain
  variation while retaining cash and inventory between levels. (Implemented
  as an open-ended campaign with a shop between mines.)
- Replace placeholder art with a purpose-built 8-bit visual set, or add the
  optional private asset conversion pipeline.

## Milestone 3: multiplayer foundation

- Separate deterministic simulation ticks from rendering and physical input.
- Define compact input, snapshot, round-start, and checksum packets.
- Keep Wi-Fi active while Mini Bombers owns the shared transient app state.
- The first playable test uses a temporary WPA2 access point and a random
  PIN. The Pico 2 W EP-0172 debug preset uses one digit for bench testing.
  Other presets use four digits. Host and guest use 192.168.4.1 and 192.168.4.2 on UDP
  port 41772. The network task owns the radio and copies the latest packets
  between the socket and the app. No game credentials are saved.
- The guest begins scanning when the keypad opens. Association waits for
  a single tap in quick mode or confirmation of all four digits in normal
  mode. Zero is valid in either mode. If discovery missed the
  host, scan again after submission. Join by SSID using the SDK's asynchronous
  helper. Back cancels the scan and restores normal Wi-Fi.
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
  The host orders inputs and repeats sixteen turns in a 112-byte payload. It
  pauses before overwriting an unacknowledged turn. Short outages recover
  through replay. Rejoining from a fresh game requires a new session.
- The host clock runs independently of packet arrivals. It reuses the last
  stick position for up to 100 ms, then treats the guest stick as centered.
  A slow frame can run up to four simulation ticks. The guest applies new
  turns as soon as the UI sees them, without another 33 ms wait.
- The host echoes the last guest sequence applied in a turn in bytes 12–15.
  The guest discards steering samples through that sequence and replays
  at most 66 ms of newer input on the render worker's snapshot. Every
  preview starts from confirmed state. It stops at walls, unrevealed ground,
  digging, pickups, hazards and exits. Bombs and damage stay authoritative.
  The guest reuses the host history allocation for 16 local samples.
  A respawn or 100 ms without a new turn clears the preview, including
  when the host still sends packets but cannot advance.
- Before each mine, the shop reuses the turn history space for the team
  balance and equipment. The guest repeats one purchase until the host
  acknowledges it. Both players confirm readiness before the host sends
  the final loadout and waits for the guest to exit the shop.
- Shared lives, cash, fog, monsters and chain reactions use the solo engine.
  Either miner can finish the level. The host advances or restarts the team.
- Implement the original-style competitive loop: corner spawns, timed treasure
  collection, player elimination, cash scoring, and a shop between rounds.

Touch remains optional for gameplay. Joystick and physical buttons are the
canonical controls so both single-player and multiplayer behave consistently.

## Validation gates

Each milestone must keep the pure game engine host-testable, build all three
EP-0172 presets, remain within flash/SRAM budgets, and pass an extended run on
Pico 2 W before it is merged.

## USB diagnostics

Run one capture per board, using its current serial port and a distinct log file.
For example, use `python3 scripts/capture_pico_serial.py --mini-bombers --port /dev/cu.usbmodem1201 --log build/host.log`.
The capture requests one report per second with the character `t`. USB output
also includes normal firmware logs. The MB report excludes passwords and PINs.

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
Guest `joinMs` and `firstPacketMs` measure the time from PIN submission to
opening the UDP socket and to the first valid datagram respectively.
The host measures from room creation, which includes the other player's
typing time. Zero indicates the milestone has not been reached yet.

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

## Two-board hardware self-test

The `apps-coop-selftest` preset is for two Pico 2 W boards with EP-0172
displays. It adds USB controls for the ISO app, including PIN transfer,
simulated stick input and temporary packet suppression. These controls
are absent from the normal firmware. Use the same binary on both boards.

```sh
cmake --preset apps-coop-selftest
cmake --build --preset apps-coop-selftest
```

Flash `build/apps-coop-selftest/firmware/apps/pico-apps.uf2` on both
boards. Start at both launchers, close other serial readers and use the
two current USB serial paths. The first is the initial host.

```sh
python3 scripts/coop_selftest.py /dev/cu.usbmodem1201 /dev/cu.usbmodem1401 --swap --seconds 6
```

The script uses the built-in Python serial helpers. It opens a new room,
enters the digit through the keypad, buys a shared upgrade, plants two
bombs and checks the explosion and shared life count. It drives blue,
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

The default log is `build/coop-selftest.log`. Pairing digits are omitted.
The script returns both games to their launchers. With `--swap` it repeats
the test with roles reversed. Reflash the normal
`apps-pico2w-ep0172-debug` build after testing.
