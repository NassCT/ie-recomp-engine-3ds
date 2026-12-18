#!/usr/bin/env python3
"""Continue Attempt 1 (legitimate play) through Half-Time and Full-Time of 11v11 Selection Match."""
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
    st = p.log_state("M11_CONT_START")
    last_score = (st["home"], st["away"])
    dumped_scored = (WORK / "ram_11v11_real_scored.bin").exists()
    seen_vt = set()
    lane = 0
    shot_cnt = 0

    for step_idx in range(300):
        if time.monotonic() - t0 > 500.0:
            print("=== BUDGET 500s REACHED; PAUSING CLEANLY ===", flush=True)
            break
        st = p.get_state()
        key = (st["vt2c"], st["vt30"])
        if key not in seen_vt:
            seen_vt.add(key)
            p.log_state(f"NEW_VT_{step_idx}", st)

        if (st["home"], st["away"]) != last_score:
            last_score = (st["home"], st["away"])
            p.log_state(f"GOAL_{step_idx}", st)
            p.send([f"shot s4_11v11_goal_{st['home']}_{st['away']}"])
            if not dumped_scored:
                dump_ram("11v11_real_scored")
                dumped_scored = True

        if st["mgr"] != "Play":
            p.log_state(f"MATCH_OVER_{step_idx}", st)
            p.send(["wait 12g", "shot s4_11v11_result"])
            break

        if step_idx % 5 == 0:
            p.log_state(f"M11C_{step_idx}", st)

        vt2c, vt30 = st["vt2c"], st["vt30"]

        if vt2c == "MainPlayFormation":
            p.send(["tap 95 215 4g", "wait 12g", "hold a 2g", "wait 12g"])

        elif vt2c in ("MainPlayEventDummy", "0xf4014c"):
            p.send(["tap 160 120 3g", "wait 6g", "hold a 2g", "wait 10g"])

        elif vt30 == "SubPlayEncount":
            # Command Duel / Keeper Save: try Special Move (160, 220) -> top move -> confirm, fallback Left (75, 220)
            p.send([
                "tap 160 220 4g", "wait 8g",
                "tap 160 140 4g", "wait 6g",
                "tap 160 175 4g", "wait 6g",
                "tap 275 215 4g", "wait 8g",
                "tap 75 220 4g", "wait 18g",
            ])

        elif vt30 == "0xf3d24c" or vt2c == "0xf3d6d4":
            # Shoot / Special Move selection or transition screen!
            if shot_cnt < 2:
                p.send([f"shot s4_11v11_shootui_{shot_cnt}"])
                shot_cnt += 1
            p.send(["tap 160 220 4g", "wait 8g", "tap 160 150 4g", "wait 6g", "tap 275 215 4g", "wait 10g", "hold a 2g", "wait 10g"])

        elif vt2c == "MainPlayEvent3D":
            p.send(["hold a 2g", "wait 26g"])

        else:
            # MainPlayAction: smooth continuous drag upfield toward opponent goal + tap goal to shoot!
            x_mid = (110, 160, 210)[lane % 3]
            lane += 1
            p.send([
                "tap 160 130 2g",
                f"tap {x_mid} 85 2g",
                f"tap {(x_mid + 160)//2} 40 2g",
                "tap 160 14 4g",
                "wait 18g",
                "tap 160 14 4g",
                "wait 16g",
            ])

    p.log_state("M11_CONT_EXIT")


if __name__ == "__main__":
    main()
