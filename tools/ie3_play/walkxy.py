"""walkxy.py X Z [tolerance]: walks Mark to the world point (X, Z) of the loaded map, fleeing random battles.

The point the field camera looks at is Mark's place (20.12 fixed point, at 0x4C of the object 0x08B1E100 points to):
right also where the camera stops at the walls of a room. Right = +X and down = +Z with the default camera; where the
map turns the camera (Zoolan's mansion), the buttons are turned with it. Prints
ARRIVED, STUCK (blocked: go round with a waypoint first), MAP_CHANGED or OUT. Usage (with IE3_PLAY_SESSION set): walkxy.py -14.5 -4
`walkxy.py` with no arguments prints Mark's position.

Known points (world X, Z):
- Shopping Arcade (mr02b09): Rai Rai Noodles door box at (-14.5, -7.5): walkxy.py -14.5 -4, then up 20 frames
  until the "!" shows, then A. Game Shop door (5.25, -7.5), Kool Kit doors (15.5, -2.1) and (15.5, 3.0).
- Raimon Gate (mr07b03): exits to the Raimon Gym area at (20, 6) (purple arrow) and (20, -13)."""
import math
import os
import struct
import subprocess
import sys
from pathlib import Path

import ie3lib as m

VA_VIEW_PTR = 0x08B1E100
SPEED = 0.16  # world units per frame, walking


def position():
    v = struct.unpack("<3i", m.read_bytes(m.read_u32(VA_VIEW_PTR) + 0x4C, 12))
    return v[0] / 4096, v[2] / 4096


def camera_turn():
    """How far the camera is turned around the vertical, in radians: from the point it looks at to the eye (0x40)."""
    v = struct.unpack("<6i", m.read_bytes(m.read_u32(VA_VIEW_PTR) + 0x40, 24))
    return math.atan2(v[0] - v[3], v[2] - v[5])


def step_command(dx, dz, tol, turn=0.0):
    """The hold command toward (dx, dz) away, or None when within tol on both axes. `turn`: see camera_turn()."""
    if abs(turn) > 0.1:
        if abs(dx) < tol and abs(dz) < tol:
            return None
        right, down = dx * math.cos(turn) - dz * math.sin(turn), dx * math.sin(turn) + dz * math.cos(turn)
        away = math.hypot(dx, dz)
        keys = [k for k, v in (("down", down), ("up", -down), ("right", right), ("left", -right)) if v > 0.38 * away]
        return f"hold {'+'.join(keys)} {max(3, min(20, int(away / SPEED)))}g"
    h = ("right" if dx > 0 else "left") if abs(dx) >= tol else ""
    v = ("down" if dz > 0 else "up") if abs(dz) >= tol else ""
    if not (h or v):
        return None
    frames = max(3, min(20, int(max(abs(dx), abs(dz)) / SPEED)))
    return f"hold {'+'.join(k for k in (v, h) if k)} {frames}g"


def walk(tx, tz, tol=0.6, steps=80, flee=True):
    map0 = m.get_state()["map"]
    stuck, last = 0, None
    for _ in range(steps):
        st = m.get_state()
        if st["map"] != map0:
            return "MAP_CHANGED " + st["map"]
        if st["mgr"] != "Adventure":
            if not flee:
                return "MATCH"
            striker = os.environ.get("IE3_PLAY_STRIKER")  # win the random battles with him instead of fleeing
            how = ["mini.py", striker] if striker else ["flee.py"]
            subprocess.run([sys.executable, str(Path(__file__).with_name(how[0])), *how[1:]], check=False)
            m.send(["hold a 2g", "wait 20g"])
            last = None
            continue
        x, z = position()
        cmd = step_command(tx - x, tz - z, tol, camera_turn())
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
