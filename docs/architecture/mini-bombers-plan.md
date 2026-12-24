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
  four-digit PIN. Host and guest use 192.168.4.1 and 192.168.4.2 on UDP
  port 41772. The network task owns the radio and copies the latest packets
  between the socket and the app. No game credentials are saved.
- The open arena runs at approximately 30 Hz. The guest sends world-space
  movement and the host sends both positions. Full snapshots recover from
  packet loss. Guest movement stops after 150 ms without fresh input, and
  1.5 seconds of radio silence returns the session to waiting.
- Implement the original-style competitive loop: corner spawns, timed treasure
  collection, player elimination, cash scoring, and a shop between rounds.

Touch remains optional for gameplay. Joystick and physical buttons are the
canonical controls so both single-player and multiplayer behave consistently.

## Validation gates

Each milestone must keep the pure game engine host-testable, build all three
EP-0172 presets, remain within flash/SRAM budgets, and pass an extended run on
Pico 2 W before it is merged.
