#!/usr/bin/env python3
"""Phase A: Finish Practice Match -> step 11400 -> Save milestones/ch1_before_riverbank.dat."""
import os
import shutil
import struct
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
            "vt2c": VTS.get(vt2c, hex(vt2c)),
            "vt30": VTS.get(vt30, hex(vt30)),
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


def main():
    st = log_state("RESUME")
    # 1. Finish Practice Match cleanly (NO stray menu taps!)
    i = 0
    while st["mgr"] == "Play":
        if st["vt2c"] in ("MainPlayFormation", "MainPlayEventDummy"):
            send(["tap 95 215 3g", "wait 8g", "hold a 2g", "wait 10g"])
        elif st["vt30"] == "SubPlayEncount":
            # Pick basic left option (no 3D hissatsu animation!) to keep match fast
            send(["tap 75 215 3g", "wait 25g"])
        elif st["vt2c"] == "MainPlayEvent3D":
            send(["hold a 2g", "wait 25g"])
        else:
            # MainPlayAction: wait smoothly without triggering menus, press A if end-of-match banner
            send(["hold a 2g", "wait 40g"])
        i += 1
        st = log_state(f"PRAC_{i}")
        if i >= 80:
            break

    if st["mgr"] != "Adventure":
        print("Still in Play after 80 loops; exiting to re-check.", flush=True)
        return

    # 2. Post-practice -> step 11300 -> talk to Silvia -> step 11400
    print("=== POST PRACTICE -> STEP 11400 ===", flush=True)
    for k in range(25):
        send(["hold a 2g", "wait 7g"])
        st = get_state()
        if k % 4 == 0 or st["step"] >= 11300:
            log_state(f"POST_{k}", st)
        if st["step"] >= 11300 and k >= 4:
            break

    # Wait a moment, face Silvia, talk ("call it a day? Yes")
    send(["wait 8g", "hold up 4g", "wait 6g", "hold a 2g", "wait 15g"])
    for k in range(75):
        send(["hold a 2g", "wait 6g"])
        st = get_state()
        if k % 6 == 0 or st["step"] >= 11400:
            log_state(f"SILV_{k}", st)
        if st["step"] >= 11400:
            # Flush remaining dialogue lines after step flips to 11400
            for m in range(18):
                send(["hold a 2g", "wait 6g"])
            send(["wait 15g", "shot s4_step11400_free"])
            break

    st = log_state("READY_TO_SAVE_11400")
    if st["step"] >= 11400:
        if not save_game("ch1_before_riverbank.dat"):
            # Maybe still had a few dialogue lines; mash A more and retry
            for _ in range(15):
                send(["hold a 2g", "wait 6g"])
            send(["hold b 2g", "wait 10g"])
            save_game("ch1_before_riverbank.dat")
    print("=== PHASE A COMPLETE ===", flush=True)


if __name__ == "__main__":
    main()
