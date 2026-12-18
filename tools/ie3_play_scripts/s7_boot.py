#!/usr/bin/env python3
"""Session 7: boot -> Continue -> walk into the 11v11 Selection Match (stop at kickoff)."""
import sys, time
sys.path.insert(0, "/home/antigravity/.cache/ie3-play")
from s7lib import *

st = log_state("BOOT0")
if st["mgr"] not in ("Adventure", "Play"):
    send(["wait 240g", "hold a 4g", "wait 40g", "hold a 4g", "wait 55g", "hold a 4g", "wait 85g", "hold a 4g", "wait 45g"])
    for k in range(60):
        st = get_state()
        if st["mgr"] == "Adventure":
            break
        send(["hold a 3g", "wait 20g"])
    st = log_state("BOOT_DONE")
    send(["wait 30g", "shot s7_boot_adventure"])
if st["mgr"] == "Adventure":
    send(["wait 6g", "hold a 3g", "wait 10g"])
    for k in range(400):
        if k % 20 == 12:
            send(["hold start 2g", "wait 4g", "hold a 2g", "wait 4g"])
        else:
            send(["hold a 2g", "wait 4g"])
        st = get_state()
        if k % 25 == 0 or st["mgr"] == "Play":
            log_state(f"PRE_{k}", st)
        if st["mgr"] == "Play":
            break
log_state("BOOT_END")
send(["wait 10g", "shot s7_play_start"])
