#!/usr/bin/env python3
"""Attempt 2 (improved legitimate bot) on HD 16:9 x2 session5: 11v11 Selection Match."""
import os
import struct
import time
from pathlib import Path

SESS = Path("/home/antigravity/.cache/ie3-play/session5")
CTL = SESS / "ctl"
CMD_FILE = CTL / "cmd"
PID = int((SESS / "pid").read_text().strip())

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


def get_base(pid: int) -> int:
    maps = Path(f"/proc/{pid}/maps").read_text().splitlines()
    for i in range(len(maps) - 2):
        r1, p1 = maps[i].split()[:2]
        r2, p2 = maps[i + 1].split()[:2]
        a1, b1 = [int(x, 16) for x in r1.split("-")]
        a2, b2 = [int(x, 16) for x in r2.split("-")]
        if p1 == "---p" and b1 - a1 == 0x100000 and a2 == b1 and p2 == "rw-p":
            return a1
    raise RuntimeError("base not found")


BASE = get_base(PID)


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
        time.sleep(0.2)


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
        f"(lt={st['lt_home']}-{st['lt_away']} t=0x{st['lt_timer']:04x}) wins={st['wins']}/{st['mwins']}/{st['card_mwins']}",
        flush=True,
    )
    return st


def main():
    t0 = time.monotonic()
    st = log_state("A2_RESUME")

    # 1. If still in pre-match cutscene, advance directly into Play!
    if st["mgr"] == "Adventure":
        for k in range(250):
            if time.monotonic() - t0 > 480.0:
                print("=== BUDGET REACHED IN PRE ===", flush=True)
                log_state("A2_EXIT")
                return
            if k % 20 == 12:
                send(["hold start 2g", "wait 5g", "hold a 2g", "wait 5g"])
            else:
                send(["hold a 2g", "wait 5g"])
            st = get_state()
            if k % 15 == 0 or st["mgr"] == "Play":
                log_state(f"PRE_{k}", st)
            if st["mgr"] == "Play":
                break

    # 2. Play 11v11 Selection Match legitimately (Attempt 2 — improved strategy + stall recovery!)
    shot_kick = (CTL / "hd_14_11v11_kickoff.png").exists()
    shot_pitch = sum(1 for i in range(4) if (CTL / f"hd_15_11v11_pitch_{i}.png").exists())
    shot_3d = sum(1 for i in range(6) if (CTL / f"hd_16_11v11_hissatsu_{i}.png").exists())
    shot_duel = sum(1 for i in range(3) if (CTL / f"hd_11v11_duel_{i}.png").exists())
    shot_vs = (CTL / "hd_14_11v11_vs.png").exists()
    last_score = (st["home"], st["away"])
    last_timer = st["lt_timer"]
    stall_ticks = 0
    lane = 0

    for idx in range(300):
        if time.monotonic() - t0 > 500.0:
            print("=== BUDGET 500s REACHED; PAUSING CLEANLY ===", flush=True)
            break
        st = get_state()
        if st["mgr"] != "Play":
            log_state(f"A2_MATCH_END_{idx}", st)
            send(["wait 10g", "shot hd_11v11_post"])
            break

        if (st["home"], st["away"]) != last_score:
            last_score = (st["home"], st["away"])
            log_state(f"A2_GOAL_{idx}", st)
            send(["wait 12g", f"shot hd_11v11_goal_{st['home']}_{st['away']}"])

        if st["lt_timer"] != last_timer:
            last_timer = st["lt_timer"]
            stall_ticks = 0
        else:
            stall_ticks += 1

        if idx % 3 == 0:
            log_state(f"A2_{idx}", st)

        vt2c, vt30 = st["vt2c"], st["vt30"]

        if vt2c == "MainPlayFormation":
            if not shot_kick:
                send(["wait 10g", "shot hd_14_11v11_kickoff"])
                shot_kick = True
            else:
                send(["wait 8g", "shot hd_11v11_halftime"])
            # Tap Kick-Off / Start button (bottom-left 95,215) + confirm
            send(["tap 95 215 4g", "wait 12g", "hold a 2g", "wait 10g"])

        elif vt2c == "0xf4014c":
            if not shot_vs:
                send(["wait 8g", "shot hd_14_11v11_lineup"])
                shot_vs = True
            # Tap 'Next' button at bottom-right (272, 224), plus fallback A
            send(["tap 272 224 4g", "wait 12g", "hold a 2g", "wait 8g"])

        elif vt2c == "MainPlayEventDummy":
            send(["tap 272 224 4g", "wait 6g", "tap 160 120 4g", "wait 6g", "hold a 2g", "wait 8g"])

        elif vt30 in ("SubPlayEncount", "SubPlayShootGK"):
            if shot_duel < 3:
                send(["wait 4g", f"shot hd_11v11_duel_{shot_duel}"])
                shot_duel += 1
            # Special Move (bolt @ 160,220) -> top move (160,145) -> 2nd move (160,180) -> OK (275,215) -> fallback Left (75,220)
            send([
                "tap 160 220 4g", "wait 8g",
                "tap 160 145 4g", "wait 6g",
                "tap 160 180 4g", "wait 6g",
                "tap 275 215 4g", "wait 6g",
                "tap 75 220 4g", "wait 14g",
            ])

        elif vt2c == "MainPlayEvent3D":
            if shot_3d < 6:
                send(["wait 16g", f"shot hd_16_11v11_hissatsu_{shot_3d}"])
                shot_3d += 1
            send(["hold a 2g", "wait 22g"])

        else:
            # Live 11v11 / 4v4 Pitch Action (vt2c == MainPlayAction or 0xf3d6d4)!
            if shot_pitch < 5 and st["lt_timer"] > 0x0002:
                send(["wait 2g", f"shot hd_15_11v11_action_{shot_pitch}"])
                shot_pitch += 1
            if stall_ticks >= 12:
                send([
                    "shot hd_11v11_unstall2",
                    "hold a 3g", "wait 8g",
                    "tap 160 120 3g", "wait 8g",
                    "tap 160 60 3g", "wait 8g",
                ])
                stall_ticks = 0
            else:
                # Attempt 2 offensive strategy: pass forward through wings & center, then shoot at top goal!
                x_mid = (100, 160, 220)[lane % 3]
                lane += 1
                send([
                    "tap 160 140 2g",
                    f"tap {x_mid} 88 2g",
                    f"tap {(x_mid + 160)//2} 38 2g",
                    "tap 160 12 4g",
                    "wait 14g",
                    "tap 160 12 4g",
                    "wait 10g",
                ])

    log_state("A2_EXIT")


if __name__ == "__main__":
    main()
