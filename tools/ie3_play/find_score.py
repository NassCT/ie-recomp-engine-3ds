#!/usr/bin/env python3
"""Finds where a match keeps its live score, from the game's memory while the bot plays it.

Used to find the score of the 4v4 battles (the 11v11 match keeps it at 0x08B40AE8/E9, ie3lib.VA_HOME). Start it
on the field of an area with random battles: it walks until a battle starts (or starts on the one being played),
then, while the bot plays it (the same moves as match.py), keeps every byte of the game's heap that is 0 at
kick-off and only ever counts up by one, never above 15. At the end it lists the bytes that ended at a given
number of goals: pass --home/--away (read on the result screen, `shot` in the control folder) to filter them,
or read the listed candidates.

Usage: find_score.py [--seconds 600] [--range 0x08000000:0x09000000] [--home N --away N] [--watch]

With --watch it only reads the memory, from kick-off to the end, while match.py plays the battle in the same
session (start both; match.py knows the duels and the other screens of a battle).
"""
import argparse
import time

import numpy as np

import ie3lib as m


def read_region(lo, hi):
    pid, base = m.proc()
    with open(f"/proc/{pid}/mem", "rb") as f:
        f.seek(base + lo)
        return np.frombuffer(f.read(hi - lo), dtype=np.uint8).astype(np.int16)


def walk_to_battle(limit=200):
    for k in range(limit):
        if m.get_state()["mgr"] == "Play":
            return True
        m.send([f"hold {'left' if (k // 3) % 2 == 0 else 'right'} 20g"])
    return False


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--seconds", type=float, default=600)
    ap.add_argument("--range", default="0x08000000:0x09000000")
    ap.add_argument("--home", type=int)
    ap.add_argument("--away", type=int)
    ap.add_argument("--watch", action="store_true",
                    help="only watch the memory while another script (match.py) plays the battle")
    args = ap.parse_args()
    lo, hi = (int(x, 16) for x in args.range.split(":"))

    if args.watch:
        while m.get_state()["vt2c"] != "MainPlayAction":
            time.sleep(0.5)
    elif not walk_to_battle():
        raise SystemExit("no battle started")
    m.log_state("BATTLE")
    # the screen before kick-off: Start, the middle button of a random battle (Run away, Start, Menu)
    if not args.watch:
        m.send(["wait 60g", "shot fs_before"])
    for _ in range(0 if args.watch else 30):
        if m.get_state()["vt2c"] == "MainPlayAction":
            break
        m.send(["tap 160 220 4g", "wait 60g"])
    m.log_state("KICKOFF")
    last = read_region(lo, hi)
    alive = last == 0
    changed_at = np.full(last.shape, -1, dtype=np.int32)  # the sample where each byte first left 0
    t0 = time.monotonic()
    lane = 0
    samples = 0
    while time.monotonic() - t0 < args.seconds:
        st = m.get_state()
        if st["mgr"] != "Play":
            break
        if args.watch:
            time.sleep(0.5)
        else:  # run up a lane with A held (pass, shoot), switching lanes now and then
            m.send([f"hold {'up' if lane % 2 == 0 else 'up+right'}+a 30g", "hold a 4g", "wait 6g"])
        lane += 1
        now = read_region(lo, hi)
        if m.get_state()["mgr"] != "Play":
            break  # over: the battle's own objects may be cleared already
        samples += 1
        alive &= (now >= last) & (now <= last + 1) & (now <= 15)
        changed_at[(changed_at < 0) & (now > 0)] = samples
        last = now
        if lane % 10 == 0 and not args.watch:
            m.send(["shot fs_play"])
    if not args.watch:
        m.send(["wait 20g", "shot fs_after"])
    m.log_state("END")
    found = np.nonzero(alive & (last > 0))[0]
    print(f"{samples} samples, {len(found)} bytes counted up")
    # A goal is scored shortly before the battle ends ("Score the first goal!"): the bytes that
    # left 0 last come first, with their neighbours (a score is a pair: home, away).
    order = sorted(found, key=lambda i: -changed_at[i])
    shown = 0
    for i in order:
        v = int(last[i])
        if args.home is not None and v not in (args.home, args.away):
            continue
        nb = " ".join(f"{int(last[j])}" for j in range(max(0, i - 2), min(len(last), i + 3)))
        print(f"0x{lo + int(i):08X} = {v} (from sample {changed_at[i]}; around: {nb})")
        shown += 1
        if shown >= 60:
            break


if __name__ == "__main__":
    main()
