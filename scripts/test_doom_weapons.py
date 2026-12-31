#!/usr/bin/env python3
"""Check the native EP-0172 USB bench renderer from the boot menu."""
import argparse
import os
import re
import select
import termios
import time

from capture_pico_serial import open_serial

# Each raise/lower state has 17 positions, other states have eight, and
# each muzzle flash has eight more positions over its firing sprite.
REQUIRED = {"fist": 82, "pistol": 90, "shotgun": 146, "chaingun": 98,
            "rocket": 130, "chainsaw": 74}
OPTIONAL = {"plasma": 90, "bfg": 106, "super_shotgun": 170}


def check(port, timeout):
    fd = open_serial(port, 115200, telemetry=True)
    tested = set()
    absent = set()
    started = False
    failed = False
    end = time.monotonic() + timeout
    try:
        termios.tcflush(fd, termios.TCIFLUSH)
        os.write(fd, b"W")
        pending = b""
        while time.monotonic() < end:
            if not select.select([fd], [], [], 1)[0]:
                continue
            chunk = os.read(fd, 4096)
            if not chunk:
                raise SystemExit("Pico disconnected during weapon test")
            pending += chunk
            while b"\n" in pending:
                line, pending = pending.split(b"\n", 1)
                line = line.decode(errors="replace").strip()
                if not line.startswith("WEAPON "):
                    continue
                print(line, flush=True)
                if line == "WEAPON busy":
                    raise SystemExit("Start the test from the boot menu")
                if line == "WEAPON begin 480x320":
                    if started:
                        raise SystemExit("Weapon test restarted unexpectedly")
                    started = True
                    continue
                if not started:
                    raise SystemExit("Missing native 480x320 test start")
                skipped = re.fullmatch(r"WEAPON (\w+) absent", line)
                if skipped:
                    name = skipped[1]
                    failed |= name not in OPTIONAL or name in absent or name in tested
                    absent.add(name)
                    continue
                result = re.fullmatch(r"WEAPON (\w+) frames=(\d+) pixels=(\d+) errors=(\d+)", line)
                if result:
                    name, frames, pixels, errors = result.groups()
                    expected = REQUIRED.get(name, OPTIONAL.get(name))
                    if int(frames) != expected:
                        print(f"Unexpected frame count for {name}, expected {expected}")
                        failed = True
                    failed |= name in tested or name in absent or int(pixels) <= 0 or int(errors) != 0
                    tested.add(name)
                    continue
                done = re.fullmatch(r"WEAPON done tested=(\d+) failures=(\d+)", line)
                if done:
                    missing = (REQUIRED.keys() - tested) | (OPTIONAL.keys() - tested - absent)
                    if missing:
                        print("Missing weapons", sorted(missing))
                    return int(failed or bool(missing) or int(done[1]) != len(tested) or int(done[2]) != 0)
                failed = True  # A mismatch, a missing state or an unknown diagnostic.
    finally:
        os.close(fd)
    raise SystemExit("Timed out waiting for the native USB test firmware")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True, help="Pico 2 W USB serial device")
    parser.add_argument("--timeout", type=float, default=90)
    args = parser.parse_args()
    raise SystemExit(check(args.port, args.timeout))
