#!/usr/bin/env python3
"""Shared helpers to drive a headless IE3 session: send control commands, read game state from RAM.

The session folder (env IE3_PLAY_SESSION) holds: pid, ctl/ (control dir passed as YW2_CONTROL), data/ (--data-dir)."""
import math
import os
import struct
import sys
import time
import zlib
from pathlib import Path

SESS = Path(os.environ.get("IE3_PLAY_SESSION", "ie3-session")).resolve()
CTL = SESS / "ctl"
CMD_FILE = CTL / "cmd"
# each version, and each EN/ES/IT cartridge, has a folder of its own (ie3bomb/save/ina3B_save.dat...)
SAVE_PATH = next((SESS / "data/saves").glob("ie3*/save/ina3?_save.dat"), SESS / "data/saves/ie3ogre/save/ina3O_save.dat")

# Match screens: the scene manager's vtable, then the match's two sub-scenes (play + 0x2C, + 0x30)
VTS = {
    0x00F3E8A8: "Adventure",
    0x00F3CCA4: "Play",
    0x00F3D444: "Title",
    0x00F3CBD4: "Logo",
    0x00F3DAB8: "Endroll",
    0x00F3DEF8: "MainPlayAction",
    0x00F3E58C: "MainPlayEvent3D",
    0x00F3F250: "MainPlayFormation",
    0x00F3F8D4: "MainPlayEventDummy",
    0x00F3F4F0: "SubPlayActionMini",
    0x00F3D9C8: "SubPlayAction11v11",
    0x00F3E21C: "SubPlayEncount",
    0x00F3E298: "SubPlayTactics",     # the list of special tactics (a tap near the ball's edge or a button opens it)
    0x00F3D24C: "SubPlayShootGK",
    0x00F3F04C: "HalfTimeFormation",  # formation screen at half-time; the game may ask for given players
    0x00F4066C: "HalfTimeResults",    # half-time / full-time results screen
    0x00F4014C: "PlayDialogue",       # a dialogue during the match (touch to go on)
    0x00F3EDD8: "TechniquePrompt",    # block / shoot: pick the technique offered
    0x00F3D6D4: "MainPlayShot",       # seen while a shot from the kick-off spot flew to the keeper (docs/IE3-MATCH.md)
}

# The live score of the match or 4v4 battle being played (bytes). The pair the frontend once read,
# 0x08B3D6DD/DE, belongs to the match's logic object and lags: it misses goals, so a 6-5 shows 6-4.
VA_HOME = 0x08B40AE8
VA_AWAY = 0x08B40AE9


# The match's memory (docs/IE3-MATCH.md, runtime/src/frontend/ie3_match_memory.h): the roster (players by id,
# 0-15 ours, 16-31 the rival), each player's match record (FP, TP, team, formation place: 1 the keeper) and
# position (20.12 fixed point), the ball and its holder's id (-1: nobody).
VA_ROSTER_PTR = 0x08B1E390
VA_BALL = 0x08B442E0
VA_PLAY_FRAMES = 0x08B40A60  # the clock: 30 for a second of the scoreboard's


def wait_pid_and_base():
    for _ in range(100):
        if (SESS / "pid").exists() and (CTL / "status").exists():
            pid = int((SESS / "pid").read_text().strip())
            maps = Path(f"/proc/{pid}/maps").read_text().splitlines()
            for i in range(len(maps) - 2):
                r1, p1 = maps[i].split()[:2]
                r2, p2 = maps[i + 1].split()[:2]
                a1, b1 = [int(x, 16) for x in r1.split("-")]
                a2, b2 = [int(x, 16) for x in r2.split("-")]
                if p1 == "---p" and b1 - a1 == 0x100000 and a2 == b1 and p2 in ("rw-p", "r--p"):  # r--p: rewind tracks writes
                    return pid, a1
        time.sleep(0.3)
    raise RuntimeError("session6 did not start")


_proc = None


def proc():
    """(pid, base of guest memory in it), found on first use."""
    global _proc
    if _proc is None:
        _proc = wait_pid_and_base()
    return _proc


def __getattr__(name):  # m.PID, m.BASE, as before: looked up when first read
    if name == "PID":
        return proc()[0]
    if name == "BASE":
        return proc()[1]
    raise AttributeError(name)


def read_status():
    try:
        parts = (CTL / "status").read_text().split()
        return int(parts[1]), int(parts[3]), int(parts[5]), int(parts[7])
    except Exception:
        return -1, -1, -1, -1


def send(cmds, timeout=240.0):
    if isinstance(cmds, str):
        cmds = [cmds]
    existing = len(CMD_FILE.read_text().splitlines()) if CMD_FILE.exists() else 0
    target = existing + len(cmds)
    with open(CMD_FILE, "a", encoding="utf-8") as f:
        for c in cmds:
            f.write(c + "\n")
        f.flush()
    t0 = time.monotonic()
    last_gf = -1
    last_move = t0
    while True:
        done, total, frame, gf = read_status()
        if gf != last_gf:
            last_gf = gf
            last_move = time.monotonic()
        if done >= target and total >= target:
            return frame, gf
        os.kill(proc()[0], 0)
        now = time.monotonic()
        if now - t0 > timeout:
            raise TimeoutError(f"timeout {cmds}")
        if now - last_move > 90.0:
            raise TimeoutError(f"STALLED at g={gf}")
        time.sleep(0.02)  # a match does not wait


def get_state():
    pid, base = proc()
    with open(f"/proc/{pid}/mem", "rb") as f:
        def rd(va, n):
            f.seek(base + va)
            return f.read(n)
        def u32(va):
            return struct.unpack("<I", rd(va, 4))[0]
        def u8(va):
            return rd(va, 1)[0]
        def cstr(va, n=48):
            return rd(va, n).split(b"\x00", 1)[0].decode("cp932", errors="replace")

        mgr = u32(0x08B48980)
        mgr_vt = u32(mgr) if mgr >= 0x08000000 else 0
        play = u32(0x08B1E4D8)
        vt2c = vt30 = 0
        if play >= 0x08000000:
            p2c = u32(play + 0x2C)
            p30 = u32(play + 0x30)
            if p2c >= 0x08000000:
                vt2c = u32(p2c)
            if p30 >= 0x08000000:
                vt30 = u32(p30)
        return {
            "mgr": VTS.get(mgr_vt, hex(mgr_vt)),
            "vt2c": VTS.get(vt2c, hex(vt2c)),
            "vt30": VTS.get(vt30, hex(vt30)),
            "ch": u8(0x08B40F66),
            "step": u32(0x08B2E018),
            "map": cstr(0x08B37EC8, 24),
            "team": cstr(0x08B3D6E4, 24),
            "home": u8(VA_HOME),
            "away": u8(VA_AWAY),
            "lt_timer": u32(0x08B3D6C4),
            "lt_home": u8(0x08B3D6DD),
            "lt_away": u8(0x08B3D6DE),
            "wins": u32(0x08B40B20),
            "mwins": u32(0x08B40FAC),
            "card_mwins": u32(0x08B40F40),
        }


def log_state(tag, st=None):
    if st is None:
        st = get_state()
    _, _, f, g = read_status()
    print(
        f"[{tag}] f={f} g={g} mgr={st['mgr']} vt2c={st['vt2c']} vt30={st['vt30']} "
        f"ch={st['ch']} step={st['step']} sc={st['home']}-{st['away']} "
        f"(lt={st['lt_home']}-{st['lt_away']} t=0x{st['lt_timer']:04x}) "
        f"wins={st['wins']}/{st['mwins']}/{st['card_mwins']} map={st['map']} team={st['team']!r}",
        flush=True,
    )
    return st


def ball_holder():
    """Who has the ball in a match: 0-15 ours, 16-31 theirs, -1 nobody (docs/IE3-MATCH.md)."""
    return struct.unpack("<i", read_bytes(0x08B442E0 + 0x48, 4))[0]


def feed_command(match, name):
    """The d-pad direction from our ball holder towards the player whose name starts with `name`: "" when he has the
    ball himself, None when the ball is not ours or he is not on the pitch. Up (smaller z) is the rival's goal."""
    players, holder = match["players"], match["holder"]
    target = next((i for i, p in players.items() if i < 16 and p["place"] <= 11 and p["name"].startswith(name)), None)
    if target is None or not 0 <= holder < 16 or holder not in players:
        return None
    if holder == target:
        return ""
    dx, dz = (players[target][k] - players[holder][k] for k in ("x", "z"))
    ways = [w for w, on in (("up", dz < 0), ("down", dz > 0)) if on and abs(dz) * 2.4 > abs(dx)]
    ways += [w for w, on in (("left", dx < 0), ("right", dx > 0)) if on and abs(dx) * 2.4 > abs(dz)]
    return "+".join(ways)


RIVAL_GOAL = (307.5, 44.0)  # the field's x, z between its posts


def set_score(home, away):
    """Writes the live score (both sides). For tests of the port, and for force_home_plus1."""
    pid, base = proc()
    with open(f"/proc/{pid}/mem", "r+b") as f:
        f.seek(base + VA_HOME)
        f.write(bytes([home, away]))
        f.flush()


# Team points (u32), shown in the pause menu: Prestige, then Friendship (spent to recruit players on the Connection
# Map). In the save file they are at 0x4E8 and 0x4EC.
VA_PRESTIGE = 0x08B40F30
VA_FRIENDSHIP = 0x08B40F34


def read_bytes(va, n):
    pid, base = proc()
    with open(f"/proc/{pid}/mem", "rb") as f:
        f.seek(base + va)
        return f.read(n)


def read_u32(va):
    pid, base = proc()
    with open(f"/proc/{pid}/mem", "rb") as f:
        f.seek(base + va)
        return struct.unpack("<I", f.read(4))[0]


def write_u32(va, value):
    pid, base = proc()
    with open(f"/proc/{pid}/mem", "r+b") as f:
        f.seek(base + va)
        f.write(struct.pack("<I", value))
        f.flush()


def set_friendship(value):
    """Sets the Friendship Points (owner decision: a recruit's cost the bot cannot earn, like a score correction).
    Prints the value before, for the project log."""
    before = read_u32(VA_FRIENDSHIP)
    write_u32(VA_FRIENDSHIP, value)
    print(f"!!! FRIENDSHIP SET: {before} -> {value} !!!", flush=True)
    return before


def placement_strokes():
    """The stylus strokes that let a placement screen go on (kick-off, free kick), where a tap can move a player and
    the game then refuses to continue. Our kick: our nearest player back on the ball. Theirs: ours who stand too near
    the ball are carried away from it."""
    live = read_match()
    on = [p for p in (live or {"players": {}})["players"].values() if p["x"] or p["z"]]
    if not on:
        return []
    bx, bz = live["ball"][:2]
    left, top = struct.unpack("<ii", read_bytes(VA_VIEW, 8))

    def touch(x, z):
        return round((x - left) * 1.25), round((z - 8 - top) * 1.25)

    def free(a, b):  # not on the buttons of the screen: Continue and Menu below, the icons at the sides
        return 30 <= a <= 285 and 24 <= b <= 188

    def stroke(p, x, z):
        at = [touch(p["x"] + (x - p["x"]) * k / 4, p["z"] + (z - p["z"]) * k / 4) for k in range(5)]
        if not (free(*at[0]) and free(*at[4])):
            return []
        return [f"tap {a} {b} {6 if k == 0 else 4}g" for k, (a, b) in enumerate(at)] + ["wait 20g"]

    def far(p):
        return ((p["x"] - bx) ** 2 + (p["z"] - bz) ** 2) ** 0.5

    near = min(on, key=far)
    if near["team"] == 0 or far(near) > 20:
        ours = min((p for p in on if p["team"] == 0), key=far)
        return stroke(ours, bx, bz)
    out = []
    for p in sorted((p for p in on if p["team"] == 0 and p["place"] != 1 and far(p) < 100), key=far, reverse=True):
        start = math.atan2(p["z"] - bz, p["x"] - bx)
        for turn in range(12):  # straight away from the ball, else the nearest way that stays clear of the buttons
            way = start + (turn + 1) // 2 * math.pi / 6 * (-1) ** turn
            if go := stroke(p, bx + 110 * math.cos(way), bz + 110 * math.sin(way)):
                out += go
                break
    # who stands too near is under the buttons or off the screen: bring the ball to its middle first
    return out or [f"hold {'down' if touch(bx, bz)[1] > 110 else 'up'} 8g", "wait 10g"]


def force_home_plus1():
    """Puts the home side one goal ahead of the real score. Only for the second game of a story match, when the bot
    is still level or behind in the second half (project match rule: at most 2 games per match)."""
    st = get_state()
    target = st["away"] + 1
    set_score(target, st["away"])
    print(f"!!! SCORE CORRECTED: home={target}, away={st['away']} (+1 margin) !!!", flush=True)
    return target


def parse_swap(spec):
    """'X,Y:right,right' -> ((X, Y), ['right', 'right']): the field player to pick up by touch, then the d-pad moves
    that carry him onto the player to swap with (a bench player, to bring him on)."""
    where, _, moves = spec.partition(":")
    x, y = (int(v) for v in where.split(","))
    steps = [d.strip() for d in moves.split(",") if d.strip()]
    for d in steps:
        if d not in ("up", "down", "left", "right"):
            raise ValueError(f"not a d-pad direction: {d}")
    if not (0 <= x < 320 and 0 <= y < 240):
        raise ValueError(f"not on the touch screen: {x},{y}")
    return (x, y), steps


def swap_commands(spec):
    """Commands for one swap on a formation screen in its Choose mode (buttons A Choose, Y Commands, B Finish): the
    touch puts the cursor on the player, A picks him up (buttons Confirm / Back, Y dimmed), the d-pad carries him,
    A swaps him with the player under the cursor (Choose mode again)."""
    (x, y), steps = parse_swap(spec)
    cmds = [f"tap {x} {y} 3g", "wait 15g", "hold a 2g", "wait 15g"]
    for d in steps:
        cmds += [f"hold {d} 2g", "wait 12g"]
    return cmds + ["hold a 2g", "wait 20g"]


def y_label_dimmed(png):
    """True when the formation screen's Y (Commands) label is dimmed: a player is picked up, or the screen has just
    opened (A then gives the Choose mode; B there would leave the screen)."""
    from PIL import Image  # only the formation screen needs pictures
    im = Image.open(png).convert("RGB")
    px = [im.getpixel((40 + x, 240 + y)) for x in range(190, 250, 2) for y in range(215, 235, 2)]
    return sum(sum(p) for p in px) / (3 * len(px)) < 90  # about 76 dimmed, 148 lit


def formation_swap(spec, tries=3):
    """Does one swap on the formation screen shown now (see swap_commands), first leaving its opening mode."""
    for _ in range(tries):
        send(["wait 10g", "shot formation_probe"])
        if not y_label_dimmed(CTL / "formation_probe.png"):
            break
        send(["hold a 2g", "wait 15g"])
    send(swap_commands(spec))


def is_4v4(st):
    """True on a 4v4 battle (story or random), from its pre-match screen on: adv.py must leave it to match.py."""
    return st["mgr"] == "Play" and "SubPlayActionMini" in (st["vt2c"], st["vt30"])


def _blue_share(im, x0, x1, y0, y1):
    px = [im.getpixel((x, y)) for x in range(x0, x1, 2) for y in range(y0, y1, 2)]
    return sum(1 for r, g, b in px if b > 90 and b > r + 40) / len(px)


def mini_start_touch(png):
    """Where to touch Start on a 4v4 pre-match screen. A random battle shows Run away, Start, Menu (Start in the
    middle, 160,220); a story battle only Start (90,220) and Menu. Looks for the blue button in the middle."""
    from PIL import Image
    im = Image.open(png).convert("RGB")
    if im.width != 400 and im.width * 480 == im.height * 400:  # a shot has the size of the window
        im = im.resize((400, 480))
    # bottom screen in a shot: x + 40, y + 240; the button row is about touch y 210-230
    return (160, 220) if _blue_share(im, 40 + 135, 40 + 185, 240 + 210, 240 + 232) > 0.4 else (90, 220)


def should_force(game2, second_half, home, away):
    """Match rule, second game only: in the second half, Raimon level or behind gets one goal ahead."""
    return bool(game2 and second_half and home <= away)


def is_half_time(vt2c, clock):
    """True on the screens of the interval. The same formation screen also comes before some kick-offs (Team D,
    step 61700): the match clock is then still at 0."""
    return vt2c == "HalfTimeResults" or (vt2c == "HalfTimeFormation" and clock > 0)


VA_VIEW = 0x08B1E3E4  # field = touch screen / 1.25 + view (docs/BUTTON-PLAY.md)


def read_match():
    """The match's players and ball: {"ball": (x, z, height), "holder": id, "last": id, "seconds": n,
    "players": {id: {"name", "team", "place", "fp", "tp", "x", "z"}}}; None outside a match."""
    pid, base = proc()
    with open(f"/proc/{pid}/mem", "rb") as f:
        def rd(va, n):
            f.seek(base + va)
            return f.read(n)

        def u32(va):
            return struct.unpack("<I", rd(va, 4))[0]

        roster = u32(VA_ROSTER_PTR)
        if not 0x08000000 <= roster < 0x20000000:
            return None
        array = u32(roster + 0x08)
        count = struct.unpack("<H", rd(roster + 0x18, 2))[0]
        if not 0 < count <= 32:
            return None
        players = {}
        for pid_ in range(count):
            p = u32(array + 4 * pid_)
            if not p:
                continue
            rec, pos = u32(p + 0x68), u32(p + 0x84)
            fp, tp = struct.unpack("<HH", rd(rec + 0x34, 4))
            team, place = struct.unpack("<bB", rd(rec + 0x56, 2))
            x, z = struct.unpack("<ii", rd(pos, 8))
            players[pid_] = {"name": rd(p, 16).split(b"\0", 1)[0].decode("ascii", "replace"), "team": team,
                             "place": place, "fp": fp, "tp": tp, "x": x / 4096, "z": z / 4096}
        bx, bz, bh = struct.unpack("<iii", rd(VA_BALL, 12))
        holder, last = struct.unpack("<ii", rd(VA_BALL + 0x48, 8))
        return {"ball": (bx / 4096, bz / 4096, bh / 4096), "holder": holder, "last": last,
                "seconds": u32(VA_PLAY_FRAMES) // 30, "players": players}
