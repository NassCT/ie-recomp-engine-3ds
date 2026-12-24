#!/usr/bin/env python3
"""Prints the match being played: the ball, who holds it, and every player (id, team, place, FP, TP, position),
read from the game's memory (docs/IE3-MATCH.md). Only reads.

Usage: match_state.py [seconds] [interval]   (no argument: once)
"""
import sys
import time

import ie3lib as m


def show():
    st = m.read_match()
    if st is None:
        print("no match")
        return
    bx, bz, bh = st["ball"]
    holder = st["players"].get(st["holder"], {}).get("name", "-")
    print(f"clock {st['seconds'] // 60}:{st['seconds'] % 60:02d}  ball {bx:.1f},{bz:.1f} h{bh:.1f}  holder {st['holder']} ({holder})  "
          f"last touch {st['last']}", flush=True)
    for pid, p in sorted(st["players"].items()):
        print(f"  {pid:2d} {'us ' if p['team'] == 0 else 'rv '} place {p['place']:2d}  FP {p['fp']:3d} TP {p['tp']:3d}  "
              f"{p['x']:6.1f},{p['z']:6.1f}  {p['name']}")


def main():
    if len(sys.argv) < 2:
        show()
        return
    seconds = float(sys.argv[1])
    interval = float(sys.argv[2]) if len(sys.argv) > 2 else 1.0
    t0 = time.monotonic()
    while time.monotonic() - t0 < seconds:
        show()
        time.sleep(interval)


if __name__ == "__main__":
    main()
