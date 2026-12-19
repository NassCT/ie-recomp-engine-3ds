#!/usr/bin/env python3
"""Shared helpers to drive a headless IE3 session: send control commands, read game state from RAM.

The session folder (env IE3_PLAY_SESSION) holds: pid, ctl/ (control dir passed as YW2_CONTROL), data/ (--data-dir)."""
import os
import struct
import sys
import time
import zlib
from pathlib import Path

SESS = Path(os.environ.get("IE3_PLAY_SESSION", "ie3-session")).resolve()
CTL = SESS / "ctl"
CMD_FILE = CTL / "cmd"
SAVE_PATH = SESS / "data/saves/ie3ogre/save/ina3O_save.dat"

VTS = {
    0x00F3E8A8: "Adventure",
    0x00F3CCA4: "Play",
    0x00F3D444: "Title",
    0x00F3CBD4: "Logo",
    0x00F3DAB8: "Endroll",
    0x00F3DEF8: "MainPlayAction",
    0x00F3E58C: "MainPlayEvent3D",
    0x00F3F250: "MainPlayFormation",
    0x00F3F8D4: "MainPlayEventDummy",
    0x00F3F4F0: "SubPlayActionMini",
    0x00F3D9C8: "SubPlayAction11v11",
    0x00F3E21C: "SubPlayEncount",
    0x00F3D24C: "SubPlayShootGK",
}


def wait_pid_and_base():
    for _ in range(100):
        if (SESS / "pid").exists() and (CTL / "status").exists():
            pid = int((SESS / "pid").read_text().strip())
            maps = Path(f"/proc/{pid}/maps").read_text().splitlines()
            for i in range(len(maps) - 2):
                r1, p1 = maps[i].split()[:2]
                r2, p2 = maps[i + 1].split()[:2]
                a1, b1 = [int(x, 16) for x in r1.split("-")]
                a2, b2 = [int(x, 16) for x in r2.split("-")]
                if p1 == "---p" and b1 - a1 == 0x100000 and a2 == b1 and p2 == "rw-p":
                    return pid, a1
        time.sleep(0.3)
    raise RuntimeError("session6 did not start")


PID, BASE = wait_pid_and_base()


def read_status():
    try:
        parts = (CTL / "status").read_text().split()
        return int(parts[1]), int(parts[3]), int(parts[5]), int(parts[7])
    except Exception:
        return -1, -1, -1, -1


def send(cmds, timeout=240.0):
    if isinstance(cmds, str):
        cmds = [cmds]
    existing = len(CMD_FILE.read_text().splitlines()) if CMD_FILE.exists() else 0
    target = existing + len(cmds)
    with open(CMD_FILE, "a", encoding="utf-8") as f:
        for c in cmds:
            f.write(c + "\n")
        f.flush()
    t0 = time.monotonic()
    last_gf = -1
    last_move = t0
    while True:
        done, total, frame, gf = read_status()
        if gf != last_gf:
            last_gf = gf
            last_move = time.monotonic()
        if done >= target and total >= target:
            return frame, gf
        os.kill(PID, 0)
        now = time.monotonic()
        if now - t0 > timeout:
            raise TimeoutError(f"timeout {cmds}")
        if now - last_move > 90.0:
            raise TimeoutError(f"STALLED at g={gf}")
        time.sleep(0.15)


def get_state():
    with open(f"/proc/{PID}/mem", "rb") as f:
        def rd(va, n):
            f.seek(BASE + va)
            return f.read(n)
        def u32(va):
            return struct.unpack("<I", rd(va, 4))[0]
        def u8(va):
            return rd(va, 1)[0]
        def cstr(va, n=48):
            return rd(va, n).split(b"\x00", 1)[0].decode("cp932", errors="replace")

        mgr = u32(0x08B48980)
        mgr_vt = u32(mgr) if mgr >= 0x08000000 else 0
        play = u32(0x08B1E4D8)
        vt2c = vt30 = 0
        if play >= 0x08000000:
            p2c = u32(play + 0x2C)
            p30 = u32(play + 0x30)
            if p2c >= 0x08000000:
                vt2c = u32(p2c)
            if p30 >= 0x08000000:
                vt30 = u32(p30)
        return {
            "mgr": VTS.get(mgr_vt, hex(mgr_vt)),
            "vt2c": VTS.get(vt2c, hex(vt2c)),
            "vt30": VTS.get(vt30, hex(vt30)),
            "ch": u8(0x08B40F66),
            "step": u32(0x08B2E018),
            "map": cstr(0x08B37EC8, 24),
            "team": cstr(0x08B3D6E4, 24),
            "home": u8(0x08B40AE8),
            "away": u8(0x08B40AE9),
            "lt_timer": u32(0x08B3D6C4),
            "lt_home": u8(0x08B3D6DD),
            "lt_away": u8(0x08B3D6DE),
            "wins": u32(0x08B40B20),
            "mwins": u32(0x08B40FAC),
            "card_mwins": u32(0x08B40F40),
        }


def log_state(tag, st=None):
    if st is None:
        st = get_state()
    _, _, f, g = read_status()
    print(
        f"[{tag}] f={f} g={g} mgr={st['mgr']} vt2c={st['vt2c']} vt30={st['vt30']} "
        f"ch={st['ch']} step={st['step']} sc={st['home']}-{st['away']} "
        f"(lt={st['lt_home']}-{st['lt_away']} t=0x{st['lt_timer']:04x}) "
        f"wins={st['wins']}/{st['mwins']}/{st['card_mwins']} map={st['map']} team={st['team']!r}",
        flush=True,
    )
    return st


def force_home_plus1():
    """Puts the home side one goal ahead. Only for the second game of a story match, when the bot is still
    level or behind in the second half (project match rule: at most 2 games per match)."""
    with open(f"/proc/{PID}/mem", "r+b") as f:
        f.seek(BASE + 0x08B3D6DE)
        away = f.read(1)[0]
        target = away + 1
        for va in (0x08B3D6DD, 0x08B40AE8):
            f.seek(BASE + va)
            f.write(bytes([target]))
        f.flush()
    print(f"!!! SCORE CORRECTED: home={target}, away={away} (+1 margin) !!!", flush=True)


