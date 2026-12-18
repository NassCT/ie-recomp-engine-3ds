#!/usr/bin/env python3
"""Phase B: Exit Raimon Gate -> Tokyo Map -> River Bank -> Riverbank Pitch (spy on Jude's team)."""
import sys
sys.path.insert(0, "/home/antigravity/.cache/ie3-play")
import phase_to_riverbank as p


def flee_if_battle():
    st = p.get_state()
    if st["mgr"] != "Play":
        return False
    p.log_state("FLEE_START", st)
    for _ in range(12):
        p.send(["wait 15g", "tap 50 220 4g", "wait 15g", "hold a 2g", "wait 28g", "hold a 2g", "wait 8g"])
        st = p.get_state()
        if st["mgr"] == "Adventure":
            p.log_state("FLEE_OK", st)
            return True
    p.log_state("FLEE_FAIL", st)
    return True


def main():
    st = p.log_state("B_START")
    # 1. Make sure save menu is fully closed (press B once)
    p.send(["hold b 2g", "wait 12g", "shot s4_b_start"])

    # 2. Exit Raimon Gate south to Tokyo Map
    if st["map"] == "mr07b03_mn":
        # Walk right around pitch, down, left to gate center, then down through purple arrow
        legs = [
            ["hold b+right 35g", "hold b+down 58g", "hold b+left 45g", "hold b+down 40g", "wait 12g"],
            ["hold b+down 45g", "wait 12g"],
            ["hold b+left 22g", "hold b+down 40g", "wait 12g"],
            ["hold b+right 22g", "hold b+down 40g", "wait 12g"],
        ]
        for idx, leg in enumerate(legs):
            p.send(leg + [f"shot s4_b_gate_{idx}"])
            flee_if_battle()
            # Test if we opened Tokyo Map or Leave prompt: wait 8g, tap River Bank only after inspecting if needed!
            # Actually let's check if A triggers Tokyo Map (only once we're at gate)
            if idx >= 1:
                # Check if tapping River Bank icon (32, 222) + A moves us to mr02b04_mn
                p.send(["hold a 2g", "wait 25g", "tap 32 222 6g", "wait 15g", "hold a 2g", "wait 45g", f"shot s4_b_maptry_{idx}"])
                flee_if_battle()
                st = p.log_state(f"AFTER_MAPTRY_{idx}")
                if st["map"] == "mr02b04_mn":
                    break
                # Dismiss map if still on Raimon Gate
                p.send(["hold b 2g", "wait 12g", "hold b 2g", "wait 12g"])

    st = p.log_state("AT_RIVERBANK_CHECK")
    if st["map"] != "mr02b04_mn":
        print("Did not reach mr02b04_mn yet; check s4_b_gate_*.png!", flush=True)
        return

    # 3. On River Bank (mr02b04_mn), follow the grey paved road east to Riverbank Pitch!
    p.send(["shot s4_b_rb_arr"])
    rb_legs = [
        ["hold b+right 35g", "hold b+right+down 30g", "wait 8g"],
        ["hold b+right 45g", "wait 8g"],
        ["hold b+right 45g", "wait 8g"],
        ["hold b+right 45g", "wait 8g"],
        ["hold b+down 10g", "hold b+right 45g", "wait 8g"],
        ["hold b+right 45g", "wait 8g"],
    ]
    for idx, leg in enumerate(rb_legs):
        p.send(leg + [f"shot s4_b_rb_{idx}"])
        if flee_if_battle():
            # Re-check state after fleeing
            pass
        st = p.log_state(f"RB_{idx}")
        if st["map"] != "mr02b04_mn" or st["step"] > 11400:
            print("=== REACHED RIVERBANK PITCH / CUTSCENE! ===", flush=True)
            p.send(["wait 20g", "shot s4_b_rb_pitch"])
            break

    p.log_state("B_END")


if __name__ == "__main__":
    main()
