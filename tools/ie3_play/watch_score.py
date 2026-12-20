#!/usr/bin/env python3
"""Watches the live score pair (ie3lib.VA_HOME/VA_AWAY) and the match scene every few milliseconds while another
script (match.py) plays, and prints each change with the control folder's frame counters. Only reads memory.

Usage: watch_score.py [seconds]    (stops when the match or battle is over)
"""
import struct
import sys
import time

import ie3lib as m


def main():
    limit = float(sys.argv[1]) if len(sys.argv) > 1 else 1500
    pid, base = m.proc()
    last = None
    seen = False
    t0 = time.monotonic()
    with open(f"/proc/{pid}/mem", "rb", buffering=0) as f:
        def rd(va, n):
            f.seek(base + va)
            return f.read(n)

        def u32(va):
            return struct.unpack("<I", rd(va, 4))[0]

        while time.monotonic() - t0 < limit:
            score = rd(m.VA_HOME, 2)
            mgr = u32(0x08B48980)
            mgr_name = m.VTS.get(u32(mgr) if mgr >= 0x08000000 else 0, "other")
            play = u32(0x08B1E4D8)
            p2c = u32(play + 0x2C) if play >= 0x08000000 else 0
            scene = m.VTS.get(u32(p2c) if p2c >= 0x08000000 else 0, "other")
            if mgr_name == "Play":
                seen = True
            elif seen:
                print("over:", mgr_name, flush=True)
                break
            key = (score[0], score[1], scene, mgr_name)
            if key != last:
                _, _, frame, game = m.read_status()
                print(f"{time.monotonic() - t0:8.3f} f={frame} g={game} score={score[0]}-{score[1]} {scene} {mgr_name}",
                      flush=True)
                last = key
            time.sleep(0.003)


if __name__ == "__main__":
    main()
