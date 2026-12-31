#!/usr/bin/env python3
"""Exercise Pico Bombers USB test builds on Pico W or Pico 2 W."""

import argparse
import os
import re
import select
import time
from contextlib import ExitStack
from pathlib import Path

from capture_pico_serial import open_serial


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def fields(line):
    return {key: int(value) for key, value in re.findall(r"\b([a-zA-Z]\w*)=(-?\d+)\b", line)}


class Pair:
    def __init__(self, ports, log):
        self.ports = ports
        self.log = log
        self.buffers = [b"", b""]
        self.checked = set()
        self.sums = [{}, {}]

    def send(self, command, side=None):
        for i, fd in enumerate(self.ports):
            if side is None or i == side:
                os.write(fd, command.encode("ascii"))

    def read(self, seconds):
        deadline = time.monotonic() + seconds
        result = [[], []]
        while time.monotonic() < deadline:
            ready, _, _ = select.select(self.ports, [], [], max(0, deadline - time.monotonic()))
            for fd in ready:
                side = self.ports.index(fd)
                chunk = os.read(fd, 4096)
                require(chunk, f"USB disconnected on board {side}")
                self.buffers[side] += chunk
                while b"\n" in self.buffers[side]:
                    line, self.buffers[side] = self.buffers[side].split(b"\n", 1)
                    line = line.decode(errors="replace").strip()
                    if not line.startswith(("SELFTEST ", "CHECK ", "MB ")):
                        continue
                    print(side, line, file=self.log, flush=True)
                    result[side].append(line)
        return result

    def query(self, command, prefix, timeout=0.25):
        self.send(command)
        replies = self.read(timeout)
        lines = [next((s for s in group if s.startswith(prefix)), "") for group in replies]
        require(all(lines), f"Missing {prefix} reply from board {lines.index('') if '' in lines else '?'}")
        return lines

    def status(self):
        return self.query("t", "MB ")

    def wait_phase(self, phase, seconds=8):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            lines = self.status()
            if all(f" {phase} " in line and fields(line).get("rx", 0) > 0 for line in lines):
                return [fields(line) for line in lines]
        raise RuntimeError(f"Timed out entering {phase}: {lines}")

    def check(self):
        lines = self.query("k", "CHECK ")
        for i, line in enumerate(lines):
            for tick, digest in re.findall(r" (\d+)=([0-9a-f]{8})", line):
                if tick == "0":
                    continue
                self.sums[i][tick] = digest
                if tick in self.sums[1-i]:
                    require(digest == self.sums[1-i][tick], f"Game state diverged at tick {tick}")
                    self.checked.add(int(tick))
        return [fields(line) for line in lines]

    def play(self, seconds):
        samples = []
        self.status()
        for _ in range(seconds):
            self.read(0.5)
            self.check()
            reports = [fields(line) for line in self.status()]
            for i, report in enumerate(reports):
                require(report["stalls"] == report["stalled"] == 0, "Unexpected stall")
                require(report["txErr"] == report["rxErr"] == report["rejoins"] == 0, "Network error")
                require(report["frames"] > 0 and (self.digital[i] or report["core1Frames"] > 0),
                        "No rendered frames")
            samples.append(reports)
        return samples

    def run(self, seconds, top_down, serial, rejoin):
        self.read(0.2)
        replies = self.query("?", "SELFTEST ")
        require(all(s.startswith("SELFTEST v1 launcher=1") for s in replies), "Start both boards in the test launcher")
        self.digital = [bool(fields(s).get("digital")) for s in replies]
        try:
            replies = self.query("[" if serial else "]", "SELFTEST overlap=")
            require(all(fields(line)["overlap"] == int(not serial) for line in replies),
                    "Display scheduling command failed")
            initial = [fields(line) for line in self.query("w", "SELFTEST checked=")]
            require(all(r["rgb"] == 0 for r in initial), "Launcher LED should be off")
            self.send("h" if top_down else "H", 0)
            self.read(1.1)
            self.send("j" if top_down else "J", 1)
            room = self.wait_phase("shop", 22)
            require(all(r["mode"] == 3 for r in room), "Mode 3 readback failed")
            print("Paired in", room[1]["firstPacketMs"], "ms", flush=True)
            self.send("y", 1)  # guest buys blast upgrade
            self.read(0.35)
            self.send("z", 1)
            self.read(0.35)
            host, guest = self.status()
            require(" shop " in host and " ready " in guest, "Shop did not wait for host")
            self.send("z", 0)
            self.wait_phase("mine")
            self.read(0.4)
            before = self.check()
            require(all(s["lives"] == 6 and s["cash"] == 300 for s in before), "Shop disagreement")
            self.send("y")  # two adjacent spawn bombs
            self.read(2.2)
            after = self.check()
            require(all(s["bombs"] == 2 and s["flames"] > 0 and s["lives"] == 4 for s in after),
                    f"Bomb or damage check failed: {after}")
            print("Shared purchase, both bombs, explosion and damage passed", flush=True)
            # BTN2 must be local. Even a deflected stick should send neutral
            # movement while browsing the map, with both simulations running.
            for side, color in enumerate(("red", "blue")):
                self.send("z", side)
                self.read(0.25)
                opened = self.status()
                require(" map " in opened[side] and " mine " in opened[1-side], "Map did not open locally")
                start = self.check()
                self.send("v", side)
                self.read(0.8)
                during = self.status()
                self.send("x", side)
                end = self.check()
                require(fields(during[side])["stickMs"] > 200, "Missing stick input on map")
                require(all(fields(b)["tick"] > fields(a)["tick"] and not fields(b)["stalled"]
                            for a,b in zip(opened,during)), "Map blocked simulation")
                require(all(a[color] == b[color] for a,b in zip(start,end)), "Map moved a miner")
                self.send("z", side)
                self.wait_phase("mine")
            print("Host and guest maps, neutral input and resume passed", flush=True)
            samples = []
            for side in (1, 0, None):
                start = self.check()
                previous = len(self.checked)
                self.send("v", side)
                group = self.play(seconds)
                end = self.check()
                require(len(self.checked) > previous, "No new matching movement checkpoint")
                for i in ([0, 1] if side is None else [side]):
                    color = ("red", "blue")[i]
                    require(any(row[i]["stickMs"] > 200 for row in group), "Stick test did not run")
                    require(all(b[color] > a[color] for a, b in zip(start, end)),
                            f"{color} miner did not move on both boards")
                samples.extend(group)
                if side is not None:
                    self.send("x")
            print("Blue, red and simultaneous movement passed on both boards", flush=True)
            last = max(self.checked)
            # Interrupt live movement, then release the sticks while disconnected.
            self.send("d", 1)
            self.read(0.8)
            self.send("x")
            self.read(0.9)
            held = [fields(line) for line in self.status()]
            require(all(r["stalled"] and r["gapMax"] >= 1500 for r in held), "Blackout was not observed")
            self.read(1.5)
            resumed = [fields(line) for line in self.status()]
            require(all(not r["stalled"] and r["tick"] > h["tick"] and r["rx"] > h["rx"]
                        for h, r in zip(held, resumed)), "Game did not resume")
            stopped = self.check()
            require(max(self.checked) > last and max(self.checked) > held[0]["tick"],
                    "No matching checkpoint after recovery")
            self.read(0.5)
            final = self.check()
            require(all(a[c] == b[c] for a, b in zip(stopped, final) for c in ("red", "blue")),
                    "Miner still moving after sticks released during outage")
            print("2.1 s blackout recovered,", len(self.checked), "matching checkpoints", flush=True)
            checks = [fields(line) for line in self.query("w", "SELFTEST checked=")]
            for digital, start, finish in zip(self.digital, initial, checks):
                require(finish["checked"] > start["checked"] and finish["damaged"] == 0,
                        f"DMA frame check failed: {finish}")
                if digital:
                    continue  # The 1.14-inch board has no RGB LED.
                require(finish["flashes"] > start["flashes"] and finish["rgb"] == 0,
                        f"Explosion LED did not flash and return to off: {finish}")
            print("DMA checks passed, frames verified",
                  sum(b["checked"]-a["checked"] for a,b in zip(initial,checks)))
            if not all(self.digital):
                print("EP-0172 explosion LED checks passed")
            for i, name in enumerate(("host", "guest")):
                data = [row[i] for row in samples if row[i]["stickMs"] > 200]
                fps = 1000 * sum(r["frames"] for r in data) / sum(r["ms"] for r in data)
                print(f"{name} moving {fps:.1f} FPS, worst gap {max(r['gapMax'] for r in data)} ms")
            if rejoin:
                # The guest discards its entire arena. The host must preserve
                # the active mine, including the RNG and inventory.
                before_rejoin = max(self.checked)
                self.send("q", 1)
                self.read(2)
                self.send("j" if top_down else "J", 1)
                self.wait_phase("restore", 24)
                self.wait_phase("mine", 30)
                self.read(1)
                restored = self.check()
                require(max(self.checked) > before_rejoin and
                        all(s["lives"] == final[0]["lives"] for s in restored),
                        "No matching checkpoint after guest rejoin")
                print("Fresh guest rejoined the active mine", flush=True)
        finally:
            self.send("q")
            self.read(1)
        require(all("launcher=1" in s for s in self.query("?", "SELFTEST ")), "Launcher return failed")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("host")
    parser.add_argument("guest")
    parser.add_argument("--seconds", type=int, default=5, choices=range(1, 56), metavar="1..55")
    parser.add_argument("--top-down", action="store_true", help="Run the top-down game instead of ISO")
    parser.add_argument("--serial-display", action="store_true", help="Wait for DMA before drawing each frame")
    parser.add_argument("--rejoin", action="store_true", help="Discard and rejoin the guest session")
    parser.add_argument("--swap", action="store_true", help="Repeat with reversed host and guest")
    parser.add_argument("--log", type=Path, default=Path("build/coop-selftest.log"))
    args = parser.parse_args()
    require(not os.path.samefile(args.host, args.guest), "Choose two different boards")
    args.log.parent.mkdir(parents=True, exist_ok=True)
    with ExitStack() as stack:
        ports = []
        for port in (args.host, args.guest):
            fd = open_serial(port, 115200, True)
            stack.callback(os.close, fd)
            ports.append(fd)
        log = stack.enter_context(args.log.open("a", encoding="utf-8"))
        for order in ([ports, ports[::-1]] if args.swap else [ports]):
            print("Host", args.host if order == ports else args.guest, flush=True)
            print("RUN", time.time(), "top-down" if args.top_down else "iso",
                  "swapped", order != ports, "serial", args.serial_display, file=log)
            Pair(order, log).run(args.seconds, args.top_down, args.serial_display, args.rejoin)
    print("PASS")


if __name__ == "__main__":
    main()
