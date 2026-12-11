#!/usr/bin/env python3
# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
"""Checks a run's frame hashes against a game's checkpoints (regression habit, roadmap 7.1).

  YW2_HEADLESS=1 YW2_FRAME_HASHES=hashes.txt:300 build/ie3_eur --play dump/ie3.3ds
  python3 tools/check_hashes.py config/ie3_eur/checkpoints.json hashes.txt

The runtime writes one line per screen every N frames: "<top|bottom> <frame> <hash>", a 64-bit
FNV-1a of the screen's pixels. The game's threads run against the clock, so loading takes a few
frames more or less from one run to the next: a checkpoint is a pair of screen hashes (a still
screen, such as the title screen) that must show up by a given frame, not at an exact one.
Checkpoints hold only hashes, never pictures of the game.
"""
import json
import sys


def read_hashes(lines):
    """{frame: {screen: hash}} from the runtime's lines."""
    frames = {}
    for line in lines:
        parts = line.split()
        if len(parts) != 3 or parts[0] not in ("top", "bottom"):
            continue
        frames.setdefault(int(parts[1]), {})[parts[0]] = parts[2].lower()
    return frames


def check(checkpoints, frames):
    """The checkpoints not reached: (name, reason)."""
    missing = []
    last = max(frames, default=-1)
    for cp in checkpoints:
        want = {s: cp[s].lower() for s in ("top", "bottom") if s in cp}
        hit = next((f for f in sorted(frames) if f <= cp["by_frame"]
                    and all(frames[f].get(s) == h for s, h in want.items())), None)
        if hit is None:
            why = "run too short" if last < cp["by_frame"] else f"not seen by frame {cp['by_frame']}"
            missing.append((cp["name"], why))
    return missing


def main(argv):
    if len(argv) != 2:
        print(__doc__.strip())
        return 2
    with open(argv[0], encoding="utf-8") as f:
        checkpoints = json.load(f)["checkpoints"]
    with open(argv[1], encoding="utf-8") as f:
        frames = read_hashes(f)
    missing = check(checkpoints, frames)
    for name, why in missing:
        print(f"FAIL {name}: {why}")
    for cp in checkpoints:
        if cp["name"] not in {m[0] for m in missing}:
            print(f"ok   {cp['name']}")
    return 1 if missing else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
