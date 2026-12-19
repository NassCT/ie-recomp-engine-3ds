"""Plays any match legitimately with the bot logic of ie3lib (no score forcing) until back in Adventure.
Usage: mini.py [budget_s]"""
import sys, time, ie3lib as m
budget = float(sys.argv[1]) if len(sys.argv) > 1 else 900
t0 = time.monotonic(); lane = 0; k = 0; last = None; stall = 0
while time.monotonic() - t0 < budget:
    st = m.get_state()
    if st["mgr"] == "Adventure": break
    vt2c, vt30 = st["vt2c"], st["vt30"]
    sig = (st["f"] if "f" in st else None)
    if st["mgr"] != "Play":
        m.send(["hold a 2g", "wait 10g"])
    elif vt2c == "0xf4066c":  # half-time / full-time results screen
        m.send(["hold a 3g", "wait 10g", "tap 160 212 3g", "wait 20g"])
    elif vt2c == "MainPlayFormation":
        m.send(["tap 95 215 4g", "wait 12g", "hold a 2g", "wait 8g"])
    elif vt2c == "0xf4014c":
        m.send(["tap 272 224 4g", "wait 12g", "hold a 2g", "wait 8g"])
    elif vt2c == "MainPlayEventDummy":
        m.send(["tap 272 224 4g", "wait 5g", "tap 160 120 4g", "wait 5g", "hold a 2g", "wait 6g"])
    elif vt30 == "SubPlayEncount":
        m.send(["tap 75 220 3g", "wait 6g", "tap 245 220 3g", "wait 6g"])
    elif vt30 == "SubPlayShootGK":
        m.send(["tap 160 220 3g", "wait 6g", "tap 160 145 3g", "wait 5g", "tap 160 180 3g", "wait 5g",
                "tap 275 215 3g", "wait 5g", "tap 75 220 3g", "wait 10g"])
    elif vt30 == "0xf3edd8":  # technique prompt (block / shoot): pick the offered technique
        m.send(["tap 60 218 3g", "wait 10g"])
    elif vt2c == "MainPlayEvent3D":
        m.send(["tap 160 162 3g", "hold a 2g", "wait 12g"])
    else:
        x = (95, 225)[lane % 2]; lane += 1
        m.send(["tap 160 160 4g", "wait 4g", f"tap {x} 112 2g", f"tap {(x + 160)//2} 36 2g", "tap 160 12 3g", "wait 10g",
                "tap 160 12 3g", "hold a 2g", "wait 6g"])
    k += 1
    if k % 40 == 0: m.log_state("MATCH")
m.send(["wait 20g", "shot match_end"]); m.log_state("MATCH_END"); print("secs", int(time.monotonic() - t0))
