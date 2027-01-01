"""training.py [seconds] [match.py options]: plays a course of a training centre (rooms with a chest or a match,
doors that open once the room is done), from any of its rooms, until the course is over. Prints each room.
Usage (with IE3_PLAY_SESSION set, inside the course): training.py 90"""
import os
import random
import subprocess
import sys
import time
from pathlib import Path

from PIL import Image

import ie3lib as m
import walkxy
from walkxy import position

HERE = Path(__file__).resolve().parent
DOORS = {"up": (0, -1), "left": (-1, 0), "right": (1, 0), "down": (0, 1)}
BACK = {"up": "down", "down": "up", "left": "right", "right": "left"}


def walk(x, z, tol, steps):
    """walkxy.walk(), but a match of the course is played, not run away from."""
    said = walkxy.walk(x, z, tol, steps, flee=False)
    if said == "MATCH":
        page()
    return said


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


def room(im, last=None):
    """The room (middle of the bright square of the plan, or `last` when the plan shows none) and its doors."""
    at = [(x, y) for y in range(40, 236) for x in range(20, 380) if im.getpixel((x, y))[2] > 200
          and im.getpixel((x, y))[0] < 60]
    if len(at) >= 20:
        x = (min(p[0] for p in at) + max(p[0] for p in at)) // 2
        y = (min(p[1] for p in at) + max(p[1] for p in at)) // 2
    elif last:
        x, y = last
    else:
        return None
    doors = [d for d, (dx, dy) in DOORS.items()
             if min(im.getpixel((x + 13 * dx, y + 13 * dy + k))[1] for k in (0, 1, 2)) > 72]
    return (x, y), doors


again = sys.argv[2:]  # match.py's options after a lost match: the project's rule for a story match's second game
saved = []  # the places a savestate was made in front of (slot 5 holds the last one)


def keep():
    """A lost match throws out of the course: main() comes back here."""
    m.send(["wait 4g", "state save 5", "wait 8g"])
    saved.append(True)


def in_course():
    return m.get_state()["map"] == ""


def page(n=30):
    for _ in range(n):
        if m.get_state()["mgr"] == "Play":
            print("match", flush=True)
            m.send(["draw 0"])  # many times faster without a graphics card
            m.send(["wait 60g"])  # the kind of match is not known on its first frames
            small = m.is_4v4(m.get_state())
            striker = small and os.environ.get("IE3_PLAY_STRIKER")  # as walkxy.py: mini.py at the buttons
            how = ["mini.py", striker, "400"] if striker else ["match.py", "900", *again]
            subprocess.run([sys.executable, str(HERE / how[0]), *how[1:]], check=False)
            m.send(["draw 1", "wait 60g"])
        im = picture()
        if im.getpixel((20, 60))[0] > 90 or im.getpixel((20, 60))[1] < 40:  # a flash, a black screen: not the plan
            m.send(["wait 20g"])
            if in_course():
                continue
        if not text_open(im) and not text_open(im := picture()):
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
    before = m.get_state()
    from_the_side()
    x, z = position()
    if z < 1:
        side = 2.6 if x >= 0 else -2.6
        walk(side, z, 0.4, 20)
        walk(side, 3, 0.4, 30)
    walk(0, 3, 0.3, 30)
    if not in_course() or m.get_state()["mwins"] != before["mwins"]:
        return True
    m.send(["hold up 14g", "wait 4g", "hold a 3g", "wait 40g"])
    found = text_open(picture()) or m.get_state()["mgr"] == "Play" or not in_course()
    page()
    return found


def leave(d):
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
    keep()
    for k in range(8):
        x, z = position()
        m.send([f"hold {d} 20g", "wait 6g", "hold a 2g", "wait 40g"])
        nx, nz = position()
        if abs(nx - x) + abs(nz - z) > 6 or m.get_state()["mgr"] == "Play":  # at the other side: the next room
            m.send(["wait 20g"])
            return True
    return False


def main():
    t0, limit = time.monotonic(), float(sys.argv[1]) if len(sys.argv) > 1 else 90
    m.send(["draw 1", "wait 10g"])
    memory = m.SESS / "training.txt"  # rooms done and doors tried, kept from one run to the next
    done = [eval(line) for line in memory.read_text().splitlines()] if memory.exists() else []  # noqa: S307

    def note(what):
        done.append(what)
        with open(memory, "a", encoding="utf-8") as f:
            f.write(repr(what) + "\n")

    last = next((t[1] for t in reversed(done) if t[0] == "back"), None)
    nowhere = 0
    wins, kept, kept_last = m.get_state()["wins"], [], last
    while time.monotonic() - t0 < limit:
        if m.get_state()["mgr"] == "Play":  # a random battle on the way
            page()
            continue
        if not in_course():
            if saved and m.get_state()["wins"] == wins:  # a match lost: once more, from the last door
                print("LOST, back to before it", flush=True)
                again[:] = ["--game2"]  # says FORCED when it does
                m.send(["state load 5", "wait 30g"])
                done[:] = kept
                memory.write_text("".join(repr(t) + "\n" for t in done), encoding="utf-8")
                last = kept_last
                m.send([f"wait {random.randint(5, 90)}g"])
                if in_course():
                    continue
            memory.unlink(missing_ok=True)
            print("COURSE_OVER")
            break
        wins = m.get_state()["wins"]
        here = room(page(), last)
        if not here:  # the square blinks: another moment of it
            m.send([f"wait {random.randint(3, 17)}g"])
            continue
        at = last = here[0]
        if ("open", at) not in done:
            kept, kept_last = list(done), at
            keep()
            if not open_middle() and not open_middle():
                print("NOTHING_THERE", at, position())
            note(("open", at))
            if not in_course():
                continue
            here = room(page(), at)
        doors = [d for d in here[1] if (at, d) not in done]
        back = [d for w, a, d in (t for t in done if t[0] == "back") if a == at]
        doors = [d for d in doors if d not in back] or doors
        print("room", at, here[1], "->", doors[:1], flush=True)
        if not doors:
            if nowhere < 6:  # just after a lost match, the plan is gone and the hall not there yet
                nowhere += 1
                m.send(["wait 90g"])
                continue
            print("NOWHERE")
            break
        nowhere = 0
        d = doors[0]
        kept, kept_last = list(done), at
        if leave(d):
            note((at, d))
            last = at[0] + 32 * DOORS[d][0], at[1] + 32 * DOORS[d][1]
            now = room(page(), last)
            if now and ("open", now[0]) not in done:
                note(("back", now[0], BACK[d]))
        else:
            print("SHUT", d, position(), flush=True)
            if ("open", at) in done and ("shut", at, d) not in done:  # once a door: the room is not done after all: its chest or player once more
                done.remove(("open", at))
                done.append(("shut", at, d))
                memory.write_text("".join(repr(t) + "\n" for t in done), encoding="utf-8")
    m.log_state("TRAINING")


if __name__ == "__main__":
    main()
