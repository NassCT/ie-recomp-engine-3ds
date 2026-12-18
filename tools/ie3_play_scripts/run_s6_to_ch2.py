#!/usr/bin/env python3
"""Fast 16:9 x1 driver on session6: Boot -> Continue -> 11v11 Selection Match (Attempt 2) -> Chapter 2."""
import os
import struct
import sys
import time
import zlib
from pathlib import Path

SESS = Path("/home/antigravity/.cache/ie3-play/session6")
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
    """ONLY called in Pass 3 after BOTH Attempt 1 and Attempt 2 legitimate play failed (AGENTS.md § 6)."""
    with open(f"/proc/{PID}/mem", "r+b") as f:
        f.seek(BASE + 0x08B3D6DE)
        away = f.read(1)[0]
        target = away + 1
        for va in (0x08B3D6DD, 0x08B40AE8):
            f.seek(BASE + va)
            f.write(bytes([target]))
        f.flush()
    print(f"!!! PASS 3 SMALL-MARGIN SCORE OVERRIDE: home={target}, away={away} (+1 margin) !!!", flush=True)


def main():
    mode = sys.argv[1] if len(sys.argv) > 1 else "attempt2"
    t0 = time.monotonic()
    st = log_state(f"S6_START_{mode}")

    # Phase 1: Exact proven boot sequence -> Title -> Continue -> Raimon Gate!
    if st["mgr"] not in ("Adventure", "Play"):
        print("Booting to Title -> Continue (proven sequence)...", flush=True)
        send([
            "wait 240g",
            "hold a 4g", "wait 40g",
            "hold a 4g", "wait 55g",
            "hold a 4g", "wait 85g",
            "hold a 4g", "wait 45g",
        ])
        for k in range(40):
            st = get_state()
            if st["mgr"] == "Adventure":
                break
            send(["hold a 3g", "wait 20g"])
        st = log_state("BOOT_DONE")

    # Phase 2: In Adventure at step 11700, talk to Silvia & advance into Play!
    if st["mgr"] == "Adventure" and st["step"] == 11700:
        send(["wait 6g", "hold a 3g", "wait 10g"])
        for k in range(260):
            if time.monotonic() - t0 > 480.0:
                print("=== BUDGET IN PRE ===", flush=True)
                return
            if k % 20 == 12:
                send(["hold start 2g", "wait 4g", "hold a 2g", "wait 4g"])
            else:
                send(["hold a 2g", "wait 4g"])
            st = get_state()
            if k % 25 == 0 or st["mgr"] == "Play":
                log_state(f"PRE_{k}", st)
            if st["mgr"] == "Play":
                break

    # Phase 3: Play 11v11 Selection Match!
    if st["mgr"] == "Play":
        last_score = (st["home"], st["away"])
        last_timer = st["lt_timer"]
        stall_ticks = 0
        lane = 0
        forced_done = False
        halftime_seen = False

        for idx in range(500):
            if time.monotonic() - t0 > 500.0:
                print("=== BUDGET 500s REACHED; PAUSING CLEANLY ===", flush=True)
                log_state("S6_PAUSE")
                return
            st = get_state()
            if st["mgr"] != "Play":
                log_state(f"MATCH_END_{idx}", st)
                send(["wait 8g", "shot s6_17_11v11_post"])
                break

            if (st["home"], st["away"]) != last_score:
                last_score = (st["home"], st["away"])
                log_state(f"GOAL_{idx}", st)
                send(["wait 10g", f"shot s6_goal_{st['home']}_{st['away']}"])

            if st["lt_timer"] != last_timer:
                last_timer = st["lt_timer"]
                stall_ticks = 0
            else:
                stall_ticks += 1

            # In Pass 3 ONLY, once in 2nd half (t >= 0x0040) if home <= away, apply +1 small margin!
            if mode == "pass3" and not forced_done and st["lt_timer"] >= 0x0040 and st["lt_home"] <= st["lt_away"]:
                force_home_plus1()
                forced_done = True

            if idx % 6 == 0:
                log_state(f"M_{idx}", st)

            vt2c, vt30 = st["vt2c"], st["vt30"]

            if vt2c == "MainPlayFormation":
                if st["lt_timer"] >= 0x0010 and not halftime_seen:
                    halftime_seen = True
                    send(["wait 6g", "shot s6_halftime"])
                send(["tap 95 215 4g", "wait 12g", "hold a 2g", "wait 8g"])

            elif vt2c == "0xf4014c":
                send(["tap 272 224 4g", "wait 12g", "hold a 2g", "wait 8g"])

            elif vt2c == "MainPlayEventDummy":
                send(["tap 272 224 4g", "wait 5g", "tap 160 120 4g", "wait 5g", "hold a 2g", "wait 6g"])

            elif vt30 == "SubPlayEncount":
                # Fast normal Feint/Tackle: conserves TP for Shots/GK & skips slow 3D midfield cutscenes!
                send(["tap 75 220 3g", "wait 6g", "tap 245 220 3g", "wait 6g"])

            elif vt30 == "SubPlayShootGK":
                # Spend TP on Special Move for Shots & GK Saves!
                send([
                    "tap 160 220 3g", "wait 6g",
                    "tap 160 145 3g", "wait 5g",
                    "tap 160 180 3g", "wait 5g",
                    "tap 275 215 3g", "wait 5g",
                    "tap 75 220 3g", "wait 10g",
                ])

            elif vt2c == "MainPlayEvent3D":
                # Tap (160, 162) = 'Return to the match' (NEVER (160, 88) = 'Watch again'!)
                send(["tap 160 162 3g", "hold a 2g", "wait 12g"])

            else:
                if stall_ticks >= 6:
                    send([
                        "shot s6_unstall",
                        "tap 160 162 4g", "wait 8g",
                        "hold a 3g", "wait 6g",
                        "tap 160 162 4g", "wait 8g",
                    ])
                    stall_ticks = 0
                else:
                    x_mid = (95, 225)[lane % 2]
                    lane += 1
                    # Tap (160, 162) first to instantly dismiss 'Return to the match', avoid (160, 88) 'Watch again' center!
                    send([
                        "tap 160 162 2g",
                        f"tap {x_mid} 88 2g",
                        f"tap {(x_mid + 160)//2} 36 2g",
                        "tap 160 12 3g",
                        "wait 10g",
                        "tap 160 12 3g",
                        "hold a 2g",
                        "wait 6g",
                    ])

    # Phase 4: Post-match Victory -> Cutscenes -> Chapter 2 Title Card -> Chapter 2 Overworld!
    st = log_state("POST_MATCH_START")
    ch2_title_snapped = 0
    for k in range(300):
        if time.monotonic() - t0 > 500.0:
            print("=== BUDGET IN POST_MATCH ===", flush=True)
            log_state("S6_POST_PAUSE")
            return
        st = get_state()
        if st["ch"] >= 2 and ch2_title_snapped < 4:
            send([f"shot s6_ch2_trans_{ch2_title_snapped}", "wait 12g"])
            ch2_title_snapped += 1
        if k % 20 == 0 or st["ch"] >= 2:
            log_state(f"POST_{k}", st)
            if k % 20 == 0:
                send([f"shot s6_post_{k}"])
        if st["mgr"] == "Play":
            print("=== RE-ENTERED PLAY (RETRY?) ===", flush=True)
            break
        send(["hold a 2g", "wait 6g"])
        # If chapter 2 is active and we've advanced past title card, test if overworld menu opens
        if st["ch"] >= 2 and ch2_title_snapped >= 4 and k > 20 and k % 15 == 0:
            send(["shot s6_ch2_check"])

    log_state("S6_END")


if __name__ == "__main__":
    main()
