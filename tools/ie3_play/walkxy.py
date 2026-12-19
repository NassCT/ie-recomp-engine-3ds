"""walkxy.py X Z [tolerance]: walks Mark to the world point (X, Z) of the loaded map, fleeing random battles.

The field camera's matrix sits at 0x1400F26C (3x4, row-major): its translation is Mark's position plus a fixed
offset (0, ~17.7, ~22.4) while the camera has not been turned with L/R (loading a quick save resets it). With the
default camera, right = +X and down = +Z. Prints ARRIVED, STUCK (blocked: go round with a waypoint first),
MAP_CHANGED or OUT. Usage (with IE3_PLAY_SESSION set): walkxy.py -14.5 -4
`walkxy.py` with no arguments prints Mark's position.

Known points (world X, Z):
- Shopping Arcade (mr02b09): Rai Rai Noodles door box at (-14.5, -7.5): walkxy.py -14.5 -4, then up 20 frames
  until the "!" shows, then A. Game Shop door (5.25, -7.5), Kool Kit doors (15.5, -2.1) and (15.5, 3.0).
- Raimon Gate (mr07b03): exits to the Raimon Gym area at (20, 6) (purple arrow) and (20, -13)."""
import struct
import subprocess
import sys
from pathlib import Path

import ie3lib as m

VA_CAMERA = 0x1400F26C
CAMERA_DZ = 22.4
SPEED = 0.16  # world units per frame, walking


def position():
    pid, base = m.proc()
    with open(f"/proc/{pid}/mem", "rb") as f:
        f.seek(base + VA_CAMERA)
        mat = struct.unpack("<12f", f.read(48))
    return mat[3], mat[11] - CAMERA_DZ


def step_command(dx, dz, tol):
    """The hold command toward (dx, dz) away, or None when within tol on both axes."""
    h = ("right" if dx > 0 else "left") if abs(dx) >= tol else ""
    v = ("down" if dz > 0 else "up") if abs(dz) >= tol else ""
    if not (h or v):
        return None
    frames = max(3, min(20, int(max(abs(dx), abs(dz)) / SPEED)))
    return f"hold {'+'.join(k for k in (v, h) if k)} {frames}g"


def walk(tx, tz, tol=0.6, steps=80):
    map0 = m.get_state()["map"]
    stuck, last = 0, None
    for _ in range(steps):
        st = m.get_state()
        if st["map"] != map0:
            return "MAP_CHANGED " + st["map"]
        if st["mgr"] != "Adventure":
            subprocess.run([sys.executable, str(Path(__file__).with_name("flee.py"))], check=False)
            m.send(["hold a 2g", "wait 20g"])
            last = None
            continue
        x, z = position()
        cmd = step_command(tx - x, tz - z, tol)
        if cmd is None:
            return f"ARRIVED {x:.2f} {z:.2f}"
        stuck = stuck + 1 if last and abs(x - last[0]) + abs(z - last[1]) < 0.05 else 0
        if stuck > 3:
            return f"STUCK {x:.2f} {z:.2f}"
        last = (x, z)
        m.send([cmd, "wait 4g"])
    x, z = position()
    return f"OUT {x:.2f} {z:.2f}"


def main():
    if len(sys.argv) < 3:
        x, z = position()
        print(f"{x:.2f} {z:.2f}")
        return
    tol = float(sys.argv[3]) if len(sys.argv) > 3 else 0.6
    print(walk(float(sys.argv[1]), float(sys.argv[2]), tol))


if __name__ == "__main__":
    main()
