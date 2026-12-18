#!/usr/bin/env python3
"""Wait (pressing nothing) until vt2c leaves the given state or timeout seconds; then shot."""
import sys, time
sys.path.insert(0, "/home/antigravity/.cache/ie3-play")
from s7lib import *
state = sys.argv[1]; tmo = float(sys.argv[2]); name = sys.argv[3]
press = sys.argv[4:]  # optional commands each loop
t0 = time.monotonic()
while time.monotonic() - t0 < tmo:
    st = get_state()
    if st["vt2c"] != state:
        break
    send(press + ["wait 10g"] if press else ["wait 10g"])
send([f"shot {name}"])
log_state("now")
