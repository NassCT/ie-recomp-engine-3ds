"""talk_all.py [max_npcs]: walks to each person shown on the minimap (blue dots) and talks to them, facing the four
directions in turn, until the task text or the story step changes. For story steps like "Let's investigate the camp!",
where one person among many moves the story on and the walkthrough does not say who.

People are the small blue dots of the minimap (shop and save icons are larger blue shapes and are skipped). They move,
so a person can be missed: run it again. Prints TALK_DONE (the task or the step changed) or TALK_NONE.
Usage (with IE3_PLAY_SESSION set): talk_all.py [12]"""
import subprocess
import sys
from pathlib import Path

from PIL import Image

import ie3lib as m

DOT_COLOURS = ((57, 123, 255), (33, 107, 255))
HERE = Path(__file__).resolve().parent
VA_TASK = 0x08B37F4A


def task_text():
    return m.read_bytes(VA_TASK, 80).split(b"\x00", 1)[0].decode("cp932", errors="replace")


def dots(png):
    im = Image.open(png).convert("RGB")
    px = im.load()
    seen, found = set(), []
    for y in range(22, 215):
        for x in range(72, 328):
            if (x, y) in seen or px[x, y] not in DOT_COLOURS:
                continue
            stack, cluster = [(x, y)], []
            seen.add((x, y))
            while stack:
                cx, cy = stack.pop()
                cluster.append((cx, cy))
                for nx, ny in ((cx + 1, cy), (cx - 1, cy), (cx, cy + 1), (cx, cy - 1)):
                    if 72 <= nx < 328 and 22 <= ny < 215 and (nx, ny) not in seen and px[nx, ny] in DOT_COLOURS:
                        seen.add((nx, ny))
                        stack.append((nx, ny))
            if 2 <= len(cluster) <= 12:  # a person; shop icons are bigger
                found.append((sum(p[0] for p in cluster) / len(cluster), sum(p[1] for p in cluster) / len(cluster)))
    return found


def changed(task0, step0):
    st = m.get_state()
    return st["step"] != step0 or task_text() != task0


def main():
    limit = int(sys.argv[1]) if len(sys.argv) > 1 else 12
    task0, step0, map0 = task_text(), m.get_state()["step"], m.get_state()["map"]
    m.send(["shot talk_map"])
    people = dots(m.CTL / "talk_map.png")[:limit]
    print("task", repr(task0), "people", [(round(x), round(y)) for x, y in people], flush=True)
    for x, y in people:
        subprocess.run([sys.executable, str(HERE / "goto.py"), f"abs:{x:.0f},{y:.0f}", "25"], check=False,
                       stdout=subprocess.DEVNULL)
        if m.get_state()["map"] != map0:
            print("MAP_CHANGED")
            break
        for d in ("up", "left", "right", "down"):
            m.send([f"hold {d} 2g", "wait 4g", "hold a 2g", "wait 40g"])
            for _ in range(12):  # page through what they say
                if changed(task0, step0):
                    break
                m.send(["hold a 2g", "wait 20g"])
            if changed(task0, step0):
                print("TALK_DONE near", round(x), round(y), repr(task_text()))
                m.log_state("TALK_DONE")
                return
            m.send(["hold b 2g", "wait 10g", "hold b 2g", "wait 10g"])
    print("TALK_NONE")
    m.log_state("TALK_NONE")


if __name__ == "__main__":
    main()
