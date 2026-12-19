"""Presses A until the story step changes; stops at a new free-roam state for a look, or on a 4v4 battle (its
pre-match screen moves players on a touch and refuses Start: leave it to match.py)."""
import time, ie3lib as m
t0 = time.monotonic(); st0 = m.get_state(); k = 0
while time.monotonic() - t0 < 900:
    st = m.get_state()
    if st["step"] != st0["step"] and k > 30:
        break
    if m.is_4v4(st):
        m.log_state("ADV_4V4")
        break
    m.send(["hold a 2g", "wait 12g"] if st["mgr"] != "Play" else ["tap 272 224 4g", "wait 8g", "tap 160 162 3g", "hold a 2g", "wait 8g"])
    k += 1
m.send(["wait 40g", "shot adv_end"])
m.log_state("ADV_END")
