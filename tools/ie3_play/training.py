"""training.py [seconds]: plays a course of a training centre (rooms with a chest or a match, doors that open once
the room is done), from any of its rooms, until the course is over. Prints each room.
Usage (with IE3_PLAY_SESSION set, inside the course): training.py 90"""
import subprocess
import sys
import time
from pathlib import Path

from PIL import Image

import ie3lib as m
from walkxy import position, walk

HERE = Path(__file__).resolve().parent
DOORS = {"up": (0, -1), "left": (-1, 0), "right": (1, 0), "down": (0, 1)}
BACK = {"up": "down", "down": "up", "left": "right", "right": "left"}


def picture():
    m.send(["wait 2g", "shot training"])
    for _ in range(30):
        try:
            im = Image.open(m.CTL / "training.png").convert("RGB")
            im.load()
            return im
        except (OSError, SyntaxError):
            time.sleep(0.1)
    raise RuntimeError("no picture")


def text_open(im):
    return all(sum(abs(p - q) for p, q in zip(im.getpixel((x, 440)), (51, 136, 234))) < 40 for x in (46, 353))


def room(im):
    """The room (middle of the bright square of the plan) and the doors the plan shows, or None."""
    at = [(x, y) for y in range(40, 236) for x in range(20, 380) if im.getpixel((x, y))[2] > 200
          and im.getpixel((x, y))[0] < 60]
    if len(at) < 20:
        return None
    x = (min(p[0] for p in at) + max(p[0] for p in at)) // 2
    y = (min(p[1] for p in at) + max(p[1] for p in at)) // 2
    doors = [d for d, (dx, dy) in DOORS.items() if min(im.getpixel((x + 13 * dx, y + 13 * dy + k))[1] for k in (0, 1, 2)) > 72]
    return (x, y), doors


def in_course():
    return m.get_state()["map"] == ""


def page(n=30):
    for _ in range(n):
        if m.get_state()["mgr"] == "Play":
            print("match", flush=True)
            subprocess.run([sys.executable, str(HERE / "match.py"), "900"], check=False)
            m.send(["wait 60g"])
        im = picture()
        if not text_open(im) and not text_open(picture()):
            return im
        m.send(["hold a 2g", "wait 14g"])
    return picture()


def from_the_side():
    """Out from behind a goal, to the pitch."""
    x, z = position()
    if abs(x) > 4:
        s = 1 if x > 0 else -1
        near = 3 if z > -3 else -4.5
        walk(7.5 * s, z, 0.4, 10)
        walk(7.5 * s, near, 0.4, 30)
        walk(2.6 * s, near, 0.4, 30)


def open_middle():
    """Chest or player in the middle of the room: from below, facing up. Says whether something answered."""
    from_the_side()
    x, z = position()
    if z < 1:
        side = 2.6 if x >= 0 else -2.6
        walk(side, z, 0.4, 20)
        walk(side, 3, 0.4, 30)
    walk(0, 3, 0.3, 30)
    m.send(["hold up 14g", "wait 4g", "hold a 3g", "wait 40g"])
    found = text_open(picture()) or m.get_state()["mgr"] == "Play" or not in_course()
    page()
    return found


def leave(d, plan):
    from_the_side()
    x, z = position()
    if abs(x) < 1.5 and abs(z) < 3 or d in ("up", "down"):
        side = 2.6 if x >= 0 else -2.6
        walk(side, z, 0.4, 20)
        walk(side, -4.5 if d == "up" else 3, 0.4, 40)
    if d in ("up", "down"):
        walk(0, position()[1], 0.3, 20)
    else:  # behind the goal, then the door in the middle of the wall
        s = -1 if d == "left" else 1
        walk(2.6 * s, 3, 0.4, 40)
        walk(7.5 * s, 3, 0.4, 40)
        walk(7.5 * s, 0, 0.3, 20)
    for k in range(8):
        m.send([f"hold {d} 20g", "wait 6g", "hold a 2g", "wait 30g"])
        now = room(picture())
        if not now or now[0] != plan:
            m.send(["wait 20g"])
            return True
    return False


def main():
    t0, limit = time.monotonic(), float(sys.argv[1]) if len(sys.argv) > 1 else 90
    memory = m.SESS / "training.txt"  # rooms done and doors tried, kept from one run to the next
    done = [eval(line) for line in memory.read_text().splitlines()] if memory.exists() else []  # noqa: S307

    def note(what):
        done.append(what)
        with open(memory, "a", encoding="utf-8") as f:
            f.write(repr(what) + "\n")

    while time.monotonic() - t0 < limit:
        if m.get_state()["mgr"] == "Play":  # a random battle on the way
            page()
            continue
        if not in_course():
            memory.unlink(missing_ok=True)
            print("COURSE_OVER")
            break
        here = room(page())
        if not here:
            m.send(["hold a 2g", "wait 20g"])
            continue
        at = here[0]
        if ("open", at) not in done:
            if not open_middle() and not open_middle():
                print("NOTHING_THERE", at, position())
            note(("open", at))
            if not in_course():
                continue
            here = room(picture()) or here
        doors = [d for d in here[1] if (at, d) not in done]
        back = [d for w, a, d in (t for t in done if t[0] == "back") if a == at]
        doors = [d for d in doors if d not in back] or doors
        print("room", at, here[1], "->", doors[:1], flush=True)
        if not doors:
            print("NOWHERE")
            break
        d = doors[0]
        if leave(d, at):
            note((at, d))
            now = room(page())
            if now and ("open", now[0]) not in done:
                note(("back", now[0], BACK[d]))
        else:
            print("SHUT", d, position(), flush=True)
    m.log_state("TRAINING")


if __name__ == "__main__":
    main()
