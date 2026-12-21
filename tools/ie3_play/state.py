#!/usr/bin/env python3
"""Read live IE3 3DS ina_main3ogre static RAM state from a running clockwork session."""
import os
import struct
import sys
from pathlib import Path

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
    0x00F3F4F0: "SubPlayActionMini(4v4)",
    0x00F3D9C8: "SubPlayAction(11v11)",
    0x00F3E21C: "SubPlayEncount(Duel)",
}


def get_base(pid: int) -> int:
    maps = Path(f"/proc/{pid}/maps").read_text().splitlines()
    for i in range(len(maps) - 2):
        rng1, p1 = maps[i].split()[:2]
        rng2, p2 = maps[i + 1].split()[:2]
        a1, b1 = [int(x, 16) for x in rng1.split("-")]
        a2, b2 = [int(x, 16) for x in rng2.split("-")]
        if p1 == "---p" and b1 - a1 == 0x100000 and a2 == b1 and p2 in ("rw-p", "r--p"):  # r--p: rewind tracks writes
            return a1
    raise RuntimeError("recomp_mem base not found")


def read_mem(f, base: int, va: int, size: int) -> bytes:
    f.seek(base + va)
    return f.read(size)


def u32(f, base: int, va: int) -> int:
    return struct.unpack("<I", read_mem(f, base, va, 4))[0]


def u8(f, base: int, va: int) -> int:
    return read_mem(f, base, va, 1)[0]


def cstr(f, base: int, va: int, maxlen: int = 64) -> str:
    b = read_mem(f, base, va, maxlen).split(b"\x00", 1)[0]
    try:
        return b.decode("cp932", errors="replace")
    except Exception:
        return repr(b)


def inspect(sess_dir: str):
    sess = Path(sess_dir)
    pid = int((sess / "pid").read_text().strip())
    base = get_base(pid)
    status = (sess / "ctl" / "status").read_text().strip() if (sess / "ctl" / "status").exists() else "?"
    with open(f"/proc/{pid}/mem", "rb") as f:
        mgr = u32(f, base, 0x08B48980)
        mgr_vt = u32(f, base, mgr) if mgr >= 0x08000000 else 0
        adv = u32(f, base, 0x08B1E4CC)
        play = u32(f, base, 0x08B1E4D8)
        vt2c = vt30 = 0
        if play >= 0x08000000:
            p2c = u32(f, base, play + 0x2C)
            p30 = u32(f, base, play + 0x30)
            if p2c >= 0x08000000:
                vt2c = u32(f, base, p2c)
            if p30 >= 0x08000000:
                vt30 = u32(f, base, p30)
        ch = u8(f, base, 0x08B40F66)
        step = u32(f, base, 0x08B2E018)
        map_id = cstr(f, base, 0x08B37EC8, 24)
        loc = cstr(f, base, 0x08B37F08, 48)
        task = cstr(f, base, 0x08B37F4A, 80)
        home = u8(f, base, 0x08B40AE8)
        away = u8(f, base, 0x08B40AE9)
        lt_timer = u32(f, base, 0x08B3D6C4)
        lt_home = u8(f, base, 0x08B3D6DD)
        lt_away = u8(f, base, 0x08B3D6DE)
        prestige = u32(f, base, 0x08B40F30)
        party = u8(f, base, 0x08B40FC2)
        wins = u32(f, base, 0x08B40B20)
        mwins = u32(f, base, 0x08B40FAC)
        team = cstr(f, base, 0x08B41CE8, 32)  # summary card team name
        print(f"status: {status}")
        print(
            f"mgr=0x{mgr:08x}({VTS.get(mgr_vt, hex(mgr_vt))}) adv=0x{adv:08x} play=0x{play:08x} "
            f"vt2c={VTS.get(vt2c, hex(vt2c))} vt30={VTS.get(vt30, hex(vt30))}"
        )
        print(
            f"ch={ch} step={step} map={map_id!r} loc={loc!r} party={party} prestige={prestige} "
            f"wins={wins}/{mwins} team={team!r}"
        )
        print(f"task={task!r}")
        print(f"score={home}-{away} | CLogicThink timer=0x{lt_timer:04x} score={lt_home}-{lt_away} (lags)")


if __name__ == "__main__":
    inspect(sys.argv[1] if len(sys.argv) > 1 else os.environ.get("IE3_PLAY_SESSION", "ie3-session"))
