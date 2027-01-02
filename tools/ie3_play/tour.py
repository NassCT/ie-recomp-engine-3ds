#!/usr/bin/env python3
"""tour.py <cartridge> [--to STEP]: plays the story on from where the session is, step by step, until it is stuck.

Needs IE3_PLAY_SESSION (README.md) and the player's own cartridge, in the version being played: the places and the
people of each step are read from its scripts (`story.py`, the map files), plus GOALS below for the steps that the
scripts do not tell. For each step it puts Mark next to the person (`warp`), talks, pages, and plays the matches with
`match.py --game2 --stylus`: in the second half the score is put one goal ahead when needed.

What it shows and what it does not: the scenes, the screens, the matches and the order of the story are the game's;
the walks between two places are not made, and a match won this way says nothing about its difficulty. It stops on the
screens where the game wants given players (formation, team): docs of the route in ie-recomp-projet, ie3-histoire.md.

Prints one line for each step done, MATCH for each match, then STUCK (and why), ENDROLL, TITLE (lost) or END."""
import argparse
import struct
import subprocess
import sys
import time
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE), str(HERE.parent)]
import ie3_data as data  # noqa: E402
import story  # noqa: E402

# The exits of the map shown: how many, then 0x78 bytes each: middle x, y, z and size (20.12), the id of the map it
# leads to at +0x22, 0xFF at +0x43, the place of arrival x, y, z at +0x44. What follows them is the map's own name.
EXIT_COUNT, EXITS, EXIT_SIZE = 0x08B383A4, 0x08B3BF80, 0x78
GOALS = {  # step: [(map, [(x, z), ...])], seen in play on 2026-12-31 (Bomb and Spark, in French)
    # the prologue: wild dogs at the end of a path in Bomb (seen on 2027-01-01), the town in Spark
    10070: [("mr88b03", [(0.0, -7.1)]),
            ("mr24b01", [(-11.7, -11.9), (12.2, -12.4), (7.0, -13.0), (5.7, -13.0)])],
    10500: [("mr07b03", [(-5.3, -6.7), (6.4, -6.0), (-5.3, -0.9), (-9.3, -0.9), (9.3, 4.1), (-4.0, 6.9), (8.4, 13.1),
                         (4.5, -0.5), (-8.0, 4.0), (0.0, 20.0), (9.3, 4.1)])],
    20150: [("mr19i03", [(3.5, 2.5)])],  # Mark stands past the line that starts the scene: back first
    20550: [("mr20i06", [(-4.0, -5.0)])],
    20900: [("mr02b03", [(-3.5, 9.8)])],
    21000: [("mr02b03", [(-2.6, 9.8)])],
    21500: [("mr19i05", [(-3.3, 6.5)])],
    21600: [("mr19i05", [(-3.6, 5.6)])],  # beside the bolt on the wall: the exercise, for Mark
    30400: [("mr02b09", [(13.0, -4.0)])],  # Builder waits for his lunch
    30500: [("mr02b12", [(3.0, 13.5)])],  # the old man south of the field
    30700: [("mr20b03", [(-11.9, 1.6)])],  # once Direm is chosen on the relations machine
    30750: [("mr19i03", [(-2.0, 3.0)])],  # Camellia, under the stairs
    30800: [("mr07b03", [(0.5, 4.0)])],  # Silvia, in the centre circle
    30900: [("mr19b01", [(-15.0, 17.6)])],  # Xavier and Jordan, on the car park
    31100: [("mr20i03", [(-15.5, -5.3)])],  # Percival, before the match against Qatar
    31200: [("mr20i04", [(-4.5, -7.4)])],  # Silvia, by the bench
    41000: [("mr02i05", [(-3.0, 1.5)])],  # Hillman, at the counter
    41500: [("mr20b04", [(0.0, -13.0)])],  # the doors of the stadium
    50800: [("mr21i03", [(0.0, 10.3)])],  # the man on the way to the pitch
    50750: [("mr99i03", [(2.3, 2.9)])],
    51200: [("mr23i02", [(-4.0, -0.5)]), ("mr23b02", [(-21.0, -0.5)]), ("mr23b01", [(-9.5, -2.5), (-7.6, -0.5)])],
    60600: [("mr25i01", [(-4.4, -2.8)])],
    60800: [("mr25i01", [(-4.4, -2.8)])],
    90600: [("mr88b01", [(0.0, -34.0)])],
    101100: [("mr32b14", [(5.0, 0.9)])],
    101600: [("mr21i03", [(-2.0, -8.7)])],
    110200: [("mr21b04", [(12.3, 2.1)])],
    110300: [("mr33b12", [(5.5, 9.5)])],
    # Mount Magnitude, once the key of legends is found: the angels, the demons (both matches), then the dark angels
    110400: [("mr88i10", [(1.6, 0.0)])],
    110500: [("mr88i10", [(1.6, 0.0)]), ("mr88i11", [(1.6, 0.0)])],
    110600: [("mr34i01", [(1.6, 0.5)])],
}
TAPS = dict.fromkeys((21850, 41500), [(230, 195), (230, 195), (95, 108), (95, 108)])  # a map the story opens: where the coach must go


def map_places(recs, strings):
    """({area id: (x, z)}, [(map it leads to, arrival x, z)]) of a `.mbld` file's records."""
    areas, ways, at = {}, [], None
    for i, op, a in recs:
        op &= 0xFFFF
        if op == 0x4027:
            ways.append((strings[i][0][:7], a[15] / 4096, a[17] / 4096))
        elif op == 0x4020:
            at = (a[3] / 4096, a[5] / 4096)
        elif op == 0x4021 and at:
            if a[1] == 1:
                areas[a[2]] = at
            elif a[3:4] == [6] and i in strings:
                ways.append((strings[i][0][:7], a[10] / 4096, a[12] / 4096))
    return areas, ways


def goals_of(found, areas):
    """{step: [(map, [(x, z, "talk" or "area")])]} of a chapter's triggers (story.triggers)."""
    here = {(c["map"], c["step"], who): at for c, _, people in found for who, at in people.items()}
    out = {}
    for c, events, _ in found:
        if not events or c["step"] is None or not c["map"] or all(e % 10000 >= 5500 or e < 32000000 for e in events):
            continue
        known = areas.get(c["map"], {})
        at = [(*here[key], "talk") for who in c["people"] if (key := (c["map"], c["step"], who)) in here]
        at += [(*known[who], "area") for who in c["people"] if who >= 256 and who in known]
        out.setdefault(c["step"], []).append((c["map"], at))
    return out


def plan(rom):
    """The goals of every step, and where one arrives on each map, from the cartridge."""
    f, arc = data._open(rom)
    goals, areas, arrive = {}, {}, {}
    with f:
        tree = data.default_tree(arc.rom.product)
        index, blob = (arc.read(f"{data.TREES[1]}/data_iz/script/mr_sb.{x}") for x in ("pkh", "pkb"))  # all editions
        files = {n: (off, size) for n, off, size, _ in struct.iter_unpack("<4I", index[:len(index) // 16 * 16])}
        for name in (f"mr{a:02d}{kind}{b:02d}" for a in range(100) for kind in "bi" for b in range(100)):
            if (key := zlib.crc32(f"{name}.mbld".encode())) not in files:
                continue
            off, size = files[key]
            raw = story.lz10(blob[off:off + size])
            if raw[:4] == b"SSD\0":
                areas[name], ways = map_places(*story.records(raw))
                for to, x, z in ways:
                    arrive.setdefault(to, set()).add((x, z))
        base = f"en/{tree}/data_iz/script/eve."
        events = story.pack(arc.read(base + "pkh"), arc.read(base + "pkb"))
    for chapter in range(1, 12):
        found = story.triggers(*story.records(story.lz10(events[31000000 + chapter * 10000])))
        for step, where in goals_of(found, areas).items():
            goals.setdefault(step, []).extend(where)
    for step, where in GOALS.items():
        goals[step] = [(m, [(*p, "talk") for p in at]) for m, at in where] + goals.get(step, [])
    return goals, arrive


def exit_to(name, here, there):
    """The bytes of an exit around `here` (x, z) that leads to `there` on map `name`."""
    def fixed(*v):
        return b"".join(struct.pack("<i", int(k * 4096)) for k in v)
    e = bytearray(EXIT_SIZE)
    e[:0x18] = fixed(here[0], 0, here[1], 3, 40, 3)
    e[0x22:0x22 + len(name)] = name.encode()
    e[0x43] = 0xFF
    e[0x44:0x50] = fixed(there[0], 0, there[1])
    return bytes(e)


class Player:
    def __init__(self, goals, arrive):
        import ie3lib  # needs a session
        import visit
        import walkxy
        self.m, self.v, self.w = ie3lib, visit, walkxy
        self.goals, self.arrive, self.played = goals, arrive, []

    def step(self):
        return self.m.get_state()["step"]

    def write(self, va, raw):
        pid, base = self.m.proc()
        with open(f"/proc/{pid}/mem", "r+b") as f:
            f.seek(base + va)
            f.write(raw)

    def warp(self, name, x, z):
        """Puts an exit to (x, z) of map `name` in Mark's way. False: nothing happened, the exits are put back.
        The count is raised when the map has none: an exit written past the count would be the map's name."""
        before = self.m.get_state()
        if before["mgr"] != "Adventure":
            return False
        old, count = self.m.read_bytes(EXITS, EXIT_SIZE), self.m.read_bytes(EXIT_COUNT, 1)
        for way, dx, dz in (("up", 0, -1), ("left", -1, 0), ("right", 1, 0), ("down", 0, 1)):
            px, pz = self.w.position()
            new = exit_to(name, (px + 2.6 * dx, pz + 2.6 * dz), (x, z))
            self.write(EXITS, new)
            self.write(EXIT_COUNT, bytes([max(1, count[0])]))
            self.m.send([f"hold {way} 26g", "wait 50g"])
            now = self.m.get_state()
            if now["mgr"] == "Adventure" and (now["map"] != before["map"] or self.m.read_bytes(EXITS, 0x50) != new[:0x50]):
                self.m.send(["wait 60g"])
                return self.m.get_state()["map"][:7] == name
            if now["mgr"] != "Adventure":
                break
        self.write(EXITS, old)
        self.write(EXIT_COUNT, count)
        return False

    def match(self, step):
        # the same step again without the title screen: a scene cut the match in two, this is the second half
        again = ["--second-half"] if self.played[-1:] == [step] else []
        r = subprocess.run([sys.executable, str(HERE / "match.py"), "1400", "--game2", "--stylus", *again],
                           capture_output=True, text=True)
        self.played.append(step)
        print("  MATCH", step, " / ".join(r.stdout.strip().splitlines()[-2:]), flush=True)
        if self.played.count(step) >= 4 and self.step() == step:
            raise RuntimeError("the match was lost 4 times")

    def settle(self, limit=900):
        """Pages and plays until Mark can walk."""
        end, still = time.monotonic() + limit, 0
        while time.monotonic() < end:
            st = self.m.get_state()
            if st["mgr"] in ("Title", "Logo", "Endroll"):
                return st["mgr"]
            if st["mgr"] == "Play":
                self.match(st["step"])
                still = 0
            elif self.v.free() and self.v.free():
                return "FREE"
            elif self.page(still) == "STILL":
                still += 1
                if still == 2 and st["step"] in TAPS:
                    for x, y in TAPS[st["step"]]:
                        self.m.send([f"tap {x} {y} 4g", "wait 60g"])
                if still >= 6:
                    raise RuntimeError("a screen that A and B do not leave")
        raise RuntimeError("no end to the scene")

    def page(self, still, seconds=25):
        key, end, k = self.v.key(), time.monotonic() + seconds, 0
        while time.monotonic() < end:
            # A also talks again to the person in front of Mark: every other try pages with B, which only closes
            by_b = k % 6 == 0 if still % 2 == 0 else k % 6 != 0
            self.m.send(["hold b 2g", "wait 14g"] if still and by_b else ["hold a 2g", "wait 12g"])
            k += 1
            if self.v.key() != key:
                return "CHANGED"
            if k % 3 == 0 and self.v.free():
                return "FREE"
        return "STILL"

    def go(self, step):
        """One try at each goal of the step; why it did not move, or None."""
        if step not in self.goals:
            return "no goal known: play it by hand, or add it to GOALS"
        for name, at in self.goals[step]:
            for x, z, how in at or [(*p, "area") for p in sorted(self.arrive.get(name, []))[:6]]:
                for dx, dz in ((0, 0),) if how == "area" else ((0, 2.4), (0, -2.4), (2.4, 0), (-2.4, 0)):
                    if not self.warp(name, x + dx, z + dz):
                        continue
                    end = self.settle()
                    said = None
                    if self.step() == step and end == "FREE":
                        said = self.v.visit(x, z, 60) if how == "talk" else self.w.walk(x, z, 0.4, 20)
                        end = self.settle()
                    if self.step() != step or end != "FREE":
                        return None
                    if said != "NOBODY":
                        break
        return "every goal tried"


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cartridge")
    ap.add_argument("--to", type=int, default=10**9, metavar="STEP")
    args = ap.parse_args()
    p, tries, why = Player(*plan(args.cartridge)), 0, None
    while tries < 2:
        t0 = time.monotonic()
        try:
            end = p.settle()
            step = p.step()
            if end == "FREE" and step < args.to:
                why = p.go(step)
        except RuntimeError as e:
            print("STUCK", p.step(), e)
            return 1
        st = p.m.get_state()
        if st["mgr"] in ("Title", "Logo", "Endroll"):
            print("ENDROLL" if st["mgr"] == "Endroll" else "TITLE", step)
            return 0 if st["mgr"] == "Endroll" else 1
        if st["step"] >= args.to:
            print("END", st["step"])
            return 0
        if st["step"] == step:
            tries += 1
        else:
            print(f"{step} -> {st['step']} chapter {st['ch']} {st['map'][:7]} {time.monotonic() - t0:.0f} s", flush=True)
            tries = 0
    print("STUCK", p.step(), why)
    return 1


if __name__ == "__main__":
    sys.exit(main())
