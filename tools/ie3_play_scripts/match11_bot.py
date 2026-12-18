#!/usr/bin/env python3
"""Attempt 1: Legitimate autonomous 11v11 Inazuma Japan Selection Match bot for IE3 3DS."""
import struct
import sys
import time
from pathlib import Path

sys.path.insert(0, "/home/antigravity/.cache/ie3-play")
import phase_to_riverbank as p

WORK = Path("/home/antigravity/.cache/ie3-play")


def dump_ram(tag: str):
    with open(f"/proc/{p.PID}/mem", "rb") as f:
        f.seek(p.BASE + 0x08B1E000)
        buf = f.read(0x41000)
    out = WORK / f"ram_{tag}.bin"
    out.write_bytes(buf)
    print(f"[RAM DUMP] {out.name} ({len(buf)} bytes)", flush=True)


def main():
    t0 = time.monotonic()
    st = p.log_state("M11_START")
    # Dismiss "Get your stylus ready!" by tapping touchscreen until vt2c != MainPlayEventDummy
    for k in range(30):
        if st["vt2c"] not in ("MainPlayEventDummy", "0x0"):
            break
        p.send(["tap 160 120 4g", "wait 8g", "hold a 2g", "wait 8g"])
        st = p.log_state(f"M11_STYLUS_{k}")

    seen_vt30 = set()
    shot_3d = 0
    shot_duel = 0
    shot_pitch = 0
    dumped_kickoff = False
    dumped_scored = False
    last_score = (st["home"], st["away"])
    lane = 0

    for step_idx in range(250):
        if time.monotonic() - t0 > 480.0:
            print("=== BUDGET 480s REACHED; PAUSING CLEANLY ===", flush=True)
            break
        st = p.get_state()
        if st["vt30"] not in seen_vt30:
            seen_vt30.add(st["vt30"])
            p.log_state(f"NEW_VT30_{step_idx}", st)
        if (st["home"], st["away"]) != last_score:
            last_score = (st["home"], st["away"])
            p.log_state(f"GOAL_{step_idx}", st)
            p.send([f"shot s4_11v11_goal_{st['home']}_{st['away']}"])
            if not dumped_scored:
                dump_ram("11v11_real_scored")
                dumped_scored = True

        if st["mgr"] != "Play":
            p.log_state(f"MATCH_OVER_{step_idx}", st)
            p.send(["wait 10g", "shot s4_11v11_result"])
            break

        if step_idx % 5 == 0:
            p.log_state(f"M11_{step_idx}", st)

        vt2c, vt30 = st["vt2c"], st["vt30"]

        if vt2c == "MainPlayFormation":
            if not dumped_kickoff:
                p.send(["shot s4_11v11_formation"])
                dump_ram("11v11_kickoff_live")
                dumped_kickoff = True
            # Tap Start button (95, 215) to kick off / resume 2nd half!
            p.send(["tap 95 215 4g", "wait 12g", "hold a 2g", "wait 12g"])

        elif vt2c == "MainPlayEventDummy":
            # Mid-match / half-time / full-time story event or stylus prompt
            p.send(["tap 160 120 3g", "wait 6g", "hold a 2g", "wait 10g"])

        elif vt30 == "SubPlayEncount":
            # Command Duel / Shot / Keeper Save: try Special Move (bolt @ 160,220), fallback to Left (75,220)!
            if shot_duel < 3:
                p.send([f"shot s4_11v11_duel_{shot_duel}"])
                shot_duel += 1
            p.send([
                "tap 160 220 4g", "wait 10g",
                "tap 160 140 4g", "wait 6g",
                "tap 160 175 4g", "wait 6g",
                "tap 275 215 4g", "wait 8g",
                "tap 75 220 4g", "wait 18g",
            ])

        elif vt2c == "MainPlayEvent3D":
            if shot_3d < 4:
                p.send([f"shot s4_11v11_3d_{shot_3d}"])
                shot_3d += 1
            p.send(["hold a 2g", "wait 22g"])

        else:
            # MainPlayAction: Attack upfield via continuous drag + shoot toward goal (160, 14)!
            if shot_pitch < 2:
                p.send([f"shot s4_11v11_pitch_{shot_pitch}"])
                shot_pitch += 1
            x_mid = (120, 160, 200)[lane % 3]
            lane += 1
            p.send([
                # Continuous drag from center ball carrier upward toward goal
                "tap 160 125 2g",
                f"tap {x_mid} 85 2g",
                f"tap {(x_mid + 160)//2} 42 2g",
                "tap 160 16 3g",
                "wait 10g",
                # Tap goal / shoot area in case player is in shooting range, then confirm shot/hissatsu
                "tap 160 14 4g",
                "wait 8g",
                "tap 160 155 4g",
                "wait 6g",
                "tap 275 215 4g",
                "wait 12g",
                "hold a 2g",
                "wait 6g",
            ])

    p.log_state("M11_EXIT")


if __name__ == "__main__":
    main()
