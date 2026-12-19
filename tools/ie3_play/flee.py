"""Flees a random encounter: B out of menus, tap 'Run away', until back in Adventure."""
import time, ie3lib as m
t0 = time.monotonic()
while time.monotonic() - t0 < 100:
    if m.get_state()["mgr"] == "Adventure": break
    m.send(["hold b 3g", "wait 15g", "tap 50 220 4g", "wait 30g"])
m.send(["wait 30g"]); m.log_state("FLED")
