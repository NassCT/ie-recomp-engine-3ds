"""visit.py X Z [seconds]: walks to the person at the world point (X, Z), talks to them and pages through the scene,
until the story step, the map or the screen changes, or Mark can walk again. X and Z come from `story.py`.
Usage (with IE3_PLAY_SESSION set): visit.py 23.5 7.0. `visit.py - - 60` only pages through the scene on screen."""
import sys
import time

import ie3lib as m
from PIL import Image
from walkxy import position, walk

SIDES = (("up", 0, 1.4), ("left", 1.4, 0), ("right", -1.4, 0), ("down", 0, -1.4))


def free():
    """Whether the field has its "Objective" label and no text box is open."""
    m.send(["shot visit"])
    for _ in range(20):
        try:
            im = Image.open(m.CTL / "visit.png").convert("RGB")
            r, g, b = im.getpixel((22, 207))
            blue = all(sum(abs(p - q) for p, q in zip(im.getpixel((x, 440)), (51, 136, 234))) < 40 for x in (46, 353))
            return r > 120 and g < 90 and b < 90 and not blue
        except (OSError, SyntaxError):  # still being written
            time.sleep(0.1)
    return False


def key():
    s = m.get_state()
    return s["mgr"], s["step"], s["map"]


def page(seconds):
    """Pages through the scene; says why it stopped."""
    k0, t0, n = key(), time.monotonic(), 0
    while time.monotonic() - t0 < seconds:
        m.send(["hold a 2g", "wait 10g"] * 3)
        k = key()
        if k != k0:
            return f"CHANGED {k0} -> {k}"
        n += 1
        if n % 4 == 0 and free():
            return "FREE"
    return "STILL"


def way(x, z, tries=8):
    """walk(), going round what is in the way: a longer step aside each time, one side then the other."""
    said = ""
    for k in range(tries):
        said = walk(x, z, 0.5, 60)
        px, pz = position()
        if not said.startswith("STUCK") or abs(x - px) + abs(z - pz) < 1.5:
            break
        side = (2.5 + 1.5 * (k // 2)) * (1 if k % 2 else -1)
        if abs(x - px) > abs(z - pz):
            walk(px, pz + side, 0.5, 12)
            walk(position()[0] + (3 if x > px else -3), position()[1], 0.5, 8)
        else:
            walk(px + side, pz, 0.5, 12)
            walk(position()[0], position()[1] + (3 if z > pz else -3), 0.5, 8)
    return said


def visit(x, z, seconds):
    k0 = key()
    for d, dx, dz in SIDES:
        said = way(x + dx, z + dz)
        if key() != k0:
            return f"CHANGED {k0} -> {key()} ({said})"
        px, pz = position()
        ddx, ddz = x - px, z - pz
        if abs(ddx) + abs(ddz) > 4:
            print("far", d, said, flush=True)
            continue
        look = ("right" if ddx > 0 else "left") if abs(ddx) > abs(ddz) else ("down" if ddz > 0 else "up")
        m.send([f"hold {look} 3g", "wait 5g", "hold a 2g", "wait 25g"])
        if key() != k0 or not free() or not free():
            return "TALK " + page(seconds)
    return "NOBODY"


if __name__ == "__main__":
    limit = float(sys.argv[3]) if len(sys.argv) > 3 else 90
    print(page(limit) if sys.argv[1] == "-" else visit(float(sys.argv[1]), float(sys.argv[2]), limit))
    m.send(["shot visit"])
    m.log_state("VISIT")
