"""goto.py [rgb_hex] [max_steps]: walks Mark toward a minimap marker (default: purple exit arrow 7b00bd)
by reading his red marker (ff425a) on the minimap screenshots; flees random battles; stops on map change,
when close, or out of steps."""
import sys, random, time, ie3lib as m
from PIL import Image
CTL = m.SESS / "ctl"
ARG = sys.argv[1] if len(sys.argv) > 1 else "7b00bd"
ABS = tuple(map(float, ARG[4:].split(","))) if ARG.startswith("abs:") else None
target_rgb = (0, 0, 0) if ABS else tuple(int(ARG[i:i+2], 16) for i in (0, 2, 4))
steps = int(sys.argv[2]) if len(sys.argv) > 2 else 60
# optional waypoints as offsets from the target marker: "dx,dy;dx,dy;..."
wps = [tuple(map(float, w.split(","))) for w in sys.argv[3].split(";")] if len(sys.argv) > 3 else []
wps.append((0.0, 0.0))
def find():
    m.send(["shot nav_t"])
    im = Image.open(CTL / "nav_t.png").convert("RGB"); px = im.load()
    mk, tg = [], []
    for y in range(22, 215):
        for x in range(72, 328):
            p = px[x, y]
            if p[0] > 235 and 40 < p[1] < 100 and 60 < p[2] < 120: mk.append((x, y))
            elif all(abs(p[k] - target_rgb[k]) < 30 for k in range(3)): tg.append((x, y))
    c = lambda l: (sum(a for a, _ in l) / len(l), sum(b for _, b in l) / len(l)) if len(l) > 3 else None
    return c(mk), (ABS if ABS else c(tg))
def flee():
    t0 = time.monotonic()
    while m.get_state()["mgr"] != "Adventure" and time.monotonic() - t0 < 100:
        m.send(["hold b 3g", "wait 15g", "tap 50 220 4g", "wait 30g"])
    m.send(["wait 30g"])
map0 = m.get_state()["map"]; blocked = set(); last = None
for i in range(steps):
    st = m.get_state()
    if st["mgr"] == "Play": flee(); continue
    if st["map"] != map0: print("MAP_CHANGED", st["map"]); break
    mk, tg = find()
    if not mk or not tg:
        m.send(["wait 30g"]); lost = locals().get("lost", 0) + 1
        if lost > 5: print("lost", mk, tg); break
        continue
    lost = 0
    goal = (tg[0] + wps[0][0], tg[1] + wps[0][1])
    dx, dy = goal[0] - mk[0], goal[1] - mk[1]
    if abs(dx) < 4 and abs(dy) < 4:
        print("WAYPOINT", wps.pop(0), flush=True)
        if not wps: print("ARRIVED"); break
        continue
    if last and abs(mk[0]-last[0]) + abs(mk[1]-last[1]) < 1.5: blocked.add(prev)
    else: blocked.clear()
    prefs = sorted([("right" if dx > 0 else "left", abs(dx)), ("down" if dy > 0 else "up", abs(dy))], key=lambda t: -t[1])
    order = [d for d, mag in prefs if mag >= 3] + random.sample(["up", "down", "left", "right"], 4)
    d = next((d for d in order if d not in blocked), random.choice(["up", "down", "left", "right"]))
    n = 30 if d not in [p[0] for p in prefs] else 18
    m.send([f"hold {d} {n}g"]); prev = d; last = mk
m.log_state("GOTO_END")
