"""walk.py 'dir:frames' ... shot — walks step by step (20g chunks), fleeing random encounters."""
import sys, time, ie3lib as m
moves = sys.argv[1:-1]; shot = sys.argv[-1]
def flee():
    t0 = time.monotonic()
    while m.get_state()["mgr"] != "Adventure" and time.monotonic() - t0 < 100:
        m.send(["hold b 3g", "wait 15g", "tap 50 220 4g", "wait 30g"])
    m.send(["wait 30g"])
for mv in moves:
    d, n = mv.split(":"); n = int(n)
    while n > 0:
        k = min(20, n); m.send([f"hold {d} {k}g"]); n -= k
        if m.get_state()["mgr"] == "Play": m.log_state("ENCOUNTER"); flee()
m.send(["wait 20g", f"shot {shot}"]); m.log_state("W")
