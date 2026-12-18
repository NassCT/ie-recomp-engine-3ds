#!/usr/bin/env python3
"""Autonomous driver for session4: Continue -> Practice Match -> step 11400 -> Save -> River Bank -> Riverbank Pitch."""
import os
import shutil
import struct
import sys
import time
import zlib
from pathlib import Path

SESS = Path("/home/antigravity/.cache/ie3-play/session4")
CTL = SESS / "ctl"
CMD_FILE = CTL / "cmd"
PID_FILE = SESS / "pid"
SAVE_FILE = SESS / "data/saves/ie3ogre/save/ina3O_save.dat"
MILESTONES = Path("/home/antigravity/.cache/ie3-play/milestones")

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
}


def get_base(pid: int) -> int:
    maps = Path(f"/proc/{pid}/maps").read_text().splitlines()
    for i in range(len(maps) - 2):
        rng1, p1 = maps[i].split()[:2]
        rng2, p2 = maps[i + 1].split()[:2]
        a1, b1 = [int(x, 16) for x in rng1.split("-")]
        a2, b2 = [int(x, 16) for x in rng2.split("-")]
        if p1 == "---p" and b1 - a1 == 0x100000 and a2 == b1 and p2 == "rw-p":
            return a1
    raise RuntimeError("recomp_mem base not found")


PID = int(PID_FILE.read_text().strip())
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
        try:
            os.kill(PID, 0)
        except Exception:
            raise RuntimeError("clockwork exited!")
        now = time.monotonic()
        if now - t0 > timeout:
            raise TimeoutError(f"timeout waiting for {cmds} (done={done}/{target}, f={frame}, g={gf})")
        if now - last_move > 90.0:
            raise TimeoutError(f"STALLED gframe={gf} for 90s!")
        time.sleep(0.25)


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
            "mgr_vt": mgr_vt,
            "vt2c": VTS.get(vt2c, hex(vt2c)),
            "vt30": VTS.get(vt30, hex(vt30)),
            "vt2c_raw": vt2c,
            "vt30_raw": vt30,
            "ch": u8(0x08B40F66),
            "step": u32(0x08B2E018),
            "map": cstr(0x08B37EC8, 24),
            "loc": cstr(0x08B37F08, 48),
            "task": cstr(0x08B37F4A, 80),
            "home": u8(0x08B40AE8),
            "away": u8(0x08B40AE9),
            "lt_timer": u32(0x08B3D6C4),
            "lt_home": u8(0x08B3D6DD),
            "lt_away": u8(0x08B3D6DE),
        }


def log_state(tag, st=None):
    if st is None:
        st = get_state()
    _, _, f, g = read_status()
    print(
        f"[{tag}] f={f} g={g} mgr={st['mgr']} vt2c={st['vt2c']} vt30={st['vt30']} "
        f"ch={st['ch']} step={st['step']} map={st['map']} score={st['home']}-{st['away']} "
        f"(lt={st['lt_home']}-{st['lt_away']} t=0x{st['lt_timer']:04x}) task={st['task']!r}",
        flush=True,
    )
    return st


def verify_and_copy_save(dst_name: str, expected_min_cnt: int):
    d = SAVE_FILE.read_bytes()
    c_hdr = zlib.crc32(d[0x04:0x40]) & 0xFFFFFFFF
    c_sum = zlib.crc32(d[0x44:0xC8]) & 0xFFFFFFFF
    c_main = zlib.crc32(d[0xC8:0x5A68]) & 0xFFFFFFFF
    c_ext = zlib.crc32(d[0x5A68:0xFC70]) & 0xFFFFFFFF
    ok = (
        struct.unpack_from("<I", d, 0x00)[0] == c_hdr
        and struct.unpack_from("<I", d, 0x40)[0] == c_sum
        and struct.unpack_from("<I", d, 0x44)[0] == c_main
        and struct.unpack_from("<I", d, 0x94)[0] == c_ext
    )
    cnt = struct.unpack_from("<I", d, 0x14)[0]
    step = struct.unpack_from("<I", d, 0x54B4)[0]
    print(f"[SAVE CHECK] cnt={cnt} step={step} crc4={ok}", flush=True)
    if ok and cnt >= expected_min_cnt:
        shutil.copy2(SAVE_FILE, MILESTONES / dst_name)
        print(f"[SAVED MILESTONE] {MILESTONES / dst_name}", flush=True)
        return True
    return False


def save_game(dst_name: str):
    cur_cnt = struct.unpack_from("<I", SAVE_FILE.read_bytes(), 0x14)[0]
    send([
        "hold x 2g", "wait 15g",
        "hold up 2g", "wait 6g",
        "hold a 2g", "wait 22g",
        "hold a 2g", "wait 14g",
        "hold left 2g", "wait 6g",
        "hold a 2g", "wait 60g",
        "hold a 2g", "wait 12g",
        "hold b 2g", "wait 12g",
        f"shot saved_{dst_name.replace('.dat', '')}",
    ])
    return verify_and_copy_save(dst_name, cur_cnt + 1)


def flee_if_battle():
    st = get_state()
    if st["mgr"] != "Play":
        return False
    log_state("FLEE_BATTLE", st)
    for _ in range(15):
        send(["wait 15g", "tap 50 220 4g", "wait 15g", "hold a 2g", "wait 25g", "hold a 2g", "wait 10g"])
        st = get_state()
        if st["mgr"] == "Adventure":
            log_state("FLED_OK", st)
            return True
    log_state("FLEE_STILL_PLAY", st)
    return True


def main():
    st = log_state("START")
    # 1. Dismiss "Loading complete." if still on Title
    if st["mgr"] == "Title":
        send(["hold a 3g", "wait 45g"])
        for _ in range(10):
            st = log_state("WAIT_ADV")
            if st["mgr"] == "Adventure":
                break
            send(["hold a 3g", "wait 20g"])

    # 2. Talk to Silvia at step 11200 to start Practice Match
    if st["step"] == 11200 and st["mgr"] == "Adventure":
        print("=== PHASE 1: Trigger Practice Match with Silvia ===", flush=True)
        for i in range(45):
            send(["hold a 2g", "wait 7g"])
            st = get_state()
            if i % 5 == 0 or st["mgr"] == "Play":
                log_state(f"TALK_SILVIA_{i}", st)
            if st["mgr"] == "Play":
                break

    # 3. Play through Practice Match until mgr == Adventure
    if st["mgr"] == "Play" and st["step"] == 11200:
        print("=== PHASE 2: Practice Match ===", flush=True)
        send(["wait 15g", "shot s4_prac_start"])
        seen_vt30 = set()
        for i in range(120):
            st = get_state()
            if st["vt30"] not in seen_vt30:
                seen_vt30.add(st["vt30"])
                log_state(f"PRAC_NEW_VT30_{i}", st)
            elif i % 4 == 0:
                log_state(f"PRAC_{i}", st)
            if st["mgr"] == "Adventure":
                break
            if st["vt2c"] in ("MainPlayFormation", "MainPlayEventDummy"):
                send(["tap 95 215 4g", "wait 10g", "hold a 2g", "wait 12g"])
            elif st["vt30"] == "SubPlayEncount":
                send(["tap 75 215 3g", "wait 20g"])
            elif st["vt2c"] == "MainPlayEvent3D":
                send(["wait 20g"])
            else:
                # Let clock advance smoothly while keeping menus dismissed
                send(["tap 75 215 3g", "wait 6g", "hold a 2g", "wait 25g"])
        log_state("PRAC_DONE")

    # 4. Advance post-practice dialogue -> talk to Silvia at step 11300 -> call it a day -> step 11400
    st = log_state("POST_PRAC_CHECK")
    if st["step"] in (11200, 11300):
        print("=== PHASE 3: Post-practice -> step 11400 ===", flush=True)
        # First finish any post-match dialogue until step becomes 11300 and settled
        for i in range(25):
            send(["hold a 2g", "wait 8g"])
            st = get_state()
            if i % 4 == 0 or st["step"] >= 11300:
                log_state(f"POST_PRAC_DLG_{i}", st)
            if st["step"] >= 11300 and i >= 6:
                break
        # Face up toward Silvia and talk ("Are you done training? Yes")
        send(["hold up 4g", "wait 6g", "hold a 2g", "wait 15g", "shot s4_silvia_11300"])
        for i in range(65):
            send(["hold a 2g", "wait 7g"])
            st = get_state()
            if i % 6 == 0 or st["step"] >= 11400:
                log_state(f"EVENING_{i}", st)
            if st["step"] >= 11400 and i >= 18:
                # Extra few A presses to finish any final lines after step flips to 11400
                send(["hold a 2g", "wait 7g", "hold a 2g", "wait 7g", "hold a 2g", "wait 7g", "hold a 2g", "wait 7g", "wait 15g"])
                break

    # 5. Save milestone ch1_before_riverbank.dat!
    st = log_state("BEFORE_SAVE_11400")
    if st["step"] == 11400 and st["map"] == "mr07b03_mn":
        print("=== PHASE 4: Saving ch1_before_riverbank.dat ===", flush=True)
        ok = save_game("ch1_before_riverbank.dat")
        if not ok:
            # Maybe dialogue wasn't completely done — press A a few more times and retry save once
            send(["hold a 2g", "wait 6g", "hold a 2g", "wait 6g", "hold a 2g", "wait 6g", "hold a 2g", "wait 6g", "hold b 2g", "wait 10g"])
            save_game("ch1_before_riverbank.dat")

    # 6. Exit Raimon Gate -> Tokyo Map -> River Bank
    st = log_state("EXIT_RAIMON_START")
    if st["map"] == "mr07b03_mn":
        print("=== PHASE 5: Walk out of Raimon Gate to Tokyo Map ===", flush=True)
        # From pitch center, go south-east around benches or south-west down to the gate exit!
        walk_seq = [
            ["hold b+right 32g", "hold b+down 55g", "hold b+left 45g", "hold b+down 45g", "wait 15g"],
            ["hold b+down 40g", "hold b+left 25g", "hold b+down 40g", "wait 15g"],
            ["hold b+right 25g", "hold b+down 45g", "hold b+left 35g", "hold b+down 45g", "wait 15g"],
            ["hold b+up 20g", "hold b+left 25g", "hold b+down 45g", "wait 15g"],
        ]
        for idx, seq in enumerate(walk_seq):
            send(seq + [f"shot s4_gate_{idx}"])
            flee_if_battle()
            # Check if we triggered the Tokyo Map by tapping River Bank?
            # Wait: when exiting Raimon Gate, does map_id stay mr07b03_mn until we pick destination?
            # Let's check with a screenshot and see if A enters Tokyo Map or if we're already on Tokyo Map!
            # Actually in session3, stepping into gate triggered a prompt "Leave Raimon?" or directly Tokyo Map!
            # Wait: in session3 line 5297: `hold a 2g; wait 35g; shot map_river`!
            # Let's NOT blindly press A if we might talk to an NPC — break once we test Tokyo Map at end of walk!
        # Try tapping River Bank ONLY if map screen opened, or stop and inspect!
        send(["shot s4_after_gate_walk"])
        log_state("AFTER_GATE_WALK")

    print("=== DRIVER CHECKPOINT REACHED ===", flush=True)


if __name__ == "__main__":
    main()
