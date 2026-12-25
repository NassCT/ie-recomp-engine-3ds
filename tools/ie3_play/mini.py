"""mini.py STRIKER [seconds] [--reach UNITS] [--log]: plays a match of four, giving the ball to one striker.

The striker (first letters of his English name, e.g. Axel) runs up and shoots once near enough for the game to take his
kick for a shot; the others pass to him, or to who has the most room. Techniques first in duels and for the keeper.
Nothing is forced: a match can be lost (four a side lasts 15 minutes of the scoreboard, about 100 s here), so load a
savestate and try again. Usage (with IE3_PLAY_SESSION set): mini.py Axel. walkxy.py plays the random battles this way,
instead of fleeing them, when IE3_PLAY_STRIKER holds a name."""
import argparse
import math
import struct
import time

import ie3lib as m

MATCH_PTR = 0x08B1E0C0
GOAL = (212.0, 299.0, 25.0, "up")  # the rival's: left post, right post, line, the way to it; here on a small pitch
CLOSE = 45  # a rival nearer than this is about to start a duel
PITCH = 0x08B44340  # docs/BUTTON-PLAY.md: +0xC8 the shooting range, +0xEC the goals
# A duel or a shot at our keeper: the lightning shows the techniques, two buttons (the right one costs more). Without
# a technique, or without the TP, the same places are the plain commands, after a second touch of the lightning.
COMMANDS = ["wait 8g", "tap 160 220 3g", "wait 12g", "tap 245 220 3g", "wait 8g", "tap 75 220 3g", "wait 8g"]
OK = ["tap 280 218 3g", "wait 8g"]  # a player too tired for a technique chooses the strength of his shot, then OK
NOTHING = {"players": {}, "holder": -1, "last": -1, "ball": (0.0, 0.0, 0.0)}


def kicker(players, ball):
    """Our player who stands at the ball before a restart: nobody holds it yet."""
    ours = {i: p for i, p in players.items() if i < 16}
    return min(ours, key=lambda i: math.hypot(ours[i]["x"] - ball[0], ours[i]["z"] - ball[1]), default=-1)


def shooting_range():
    """The game takes a kick for a shot under this distance (128 on a small pitch, 0.8 of it for some players)."""
    return int.from_bytes(m.read_bytes(PITCH + 0xC8, 2), "little") or 128


def live():
    """The match now (ie3lib.read_match), with the goal we attack, read in memory."""
    match = m.read_match()
    if match is None:
        return NOTHING
    keepers = {i < 16: p["z"] for i, p in match["players"].items() if p["place"] == 1}
    top = keepers.get(True, 999.0) > keepers.get(False, 0.0)
    x0, z0, x1, z1 = (v / 4096 for v in struct.unpack("<4i", m.read_bytes(PITCH + (0xEC if top else 0xFC), 16)))
    return {**match, "goal": (x0, x1, z1 if top else z0, "up" if top else "down")}


def shot_distance(x, z, goal=GOAL):
    """From the ball to the rival's goal mouth."""
    return math.hypot(x - min(max(x, goal[0]), goal[1]), z - goal[2])


def run_up(x, z, reach, goal=GOAL):
    """Along his side while the goal is far: the rivals wait in the middle. Then towards the goal."""
    left, right, line, way = goal
    if abs(z - line) > 0.9 * reach or left <= x <= right:
        return way
    return way + ("+right" if x < left else "+left")


def room(match, i):
    """How far the nearest rival of the field is from player i."""
    ps = match["players"]
    return min((math.hypot(p["x"] - ps[i]["x"], p["z"] - ps[i]["z"]) for j, p in ps.items()
                if j >= 16 and p["place"] != 1), default=999.0)


def open_play(match, striker, reach):
    """What to press when the ball is in play."""
    players, holder, (x, z) = match["players"], match["holder"], match["ball"][:2]
    goal = match.get("goal", GOAL)
    if holder < 0 and 0 <= match["last"] < 16:  # our pass on its way: a second A would be a pass of who gets it
        return ["wait 2g"]
    if not (0 <= holder < 16 and holder in players):
        return ["hold a 2g", "wait 6g"]  # tackle
    way = m.feed_command(match, striker)
    if shot_distance(x, z, goal) <= reach and players[holder]["place"] != 1:  # whoever he is
        return ["hold b 2g", "wait 6g"]
    if way == "" and shot_distance(x, z, goal) <= 2 * reach:  # he plays his duels: a pass seldom arrives so near the goal
        return [f"hold {run_up(x, z, reach, goal)} 5g"]
    if room(match, holder) < CLOSE:  # before the duel: the team-mate with the most room, the striker first
        mates = [i for i, p in players.items() if i < 16 and i != holder and p["place"] != 1]
        best = max(mates, key=lambda i: room(match, i) + 30 * players[i]["name"].startswith(striker), default=None)
        if best is not None and room(match, best) > CLOSE:
            return [f"hold {m.feed_command(match, players[best]['name'])}+a 3g", "wait 3g"]
    if way:
        i = next(i for i, p in players.items() if i < 16 and p["name"].startswith(striker))
        if room(match, i) > CLOSE:
            return [f"hold {way}+a 3g", "wait 3g"]
    return [f"hold {run_up(x, z, reach, goal)} 5g"]


def our_restart():
    """A kick-off, a throw-in or another restart waits for our kick (docs/IE3-MATCH.md: +0x1A8, +0x1A9)."""
    match = m.read_u32(MATCH_PTR)
    kind, team = m.read_bytes(match + 0x1A8, 2) if match >= 0x08000000 else (0, 0)
    return kind != 0 and team == 0


def restart(match, striker):
    """To the striker; when he kicks it himself, to the team-mate with the most room."""
    players, i = match["players"], kicker(match["players"], match["ball"])
    way = m.feed_command({**match, "holder": i}, striker)
    if not way:
        mates = [j for j, p in players.items() if j < 16 and j != i and p["place"] != 1]
        best = max(mates, key=lambda j: room(match, j), default=None)
        way = best is not None and m.feed_command({**match, "holder": i}, players[best]["name"])
    return [f"hold {way}+a 3g", "wait 4g"] if way else ["hold a 3g", "wait 4g"]


def play(striker, seconds, reach=0, log=False):
    reach = reach or 0.93 * shooting_range()
    t0, started, last = time.monotonic(), False, None
    while time.monotonic() - t0 < seconds:
        st = m.get_state()
        if st["mgr"] != "Play":
            if started:
                break
            m.send(["hold a 2g", "wait 10g"])  # dialogue before the match
            continue
        started = True
        match, scene, sub = live(), st["vt2c"], st["vt30"]
        score = (st["home"], st["away"])
        if log and (scene, sub, match["holder"], score) != last:
            print(f"{time.monotonic() - t0:.1f}", scene, sub, match["holder"], score, flush=True)
        last = (scene, sub, match["holder"], score)
        if scene == "MainPlayFormation":  # random battle: Run away / Start / Menu; story: Start / Menu
            m.send(["draw 1", "wait 14g", "shot match_mini"])
            x, y = m.mini_start_touch(m.CTL / "match_mini.png")
            m.send([f"tap {x} {y} 4g", "wait 12g", "draw 0"])
        elif sub in ("SubPlayShootGK", "SubPlayEncount"):
            m.send(COMMANDS + OK if sub == "SubPlayShootGK" else COMMANDS)
        elif sub == "TechniquePrompt":
            m.send(["tap 60 218 3g", "wait 10g"])
        elif scene == "MainPlayEvent3D":
            m.send(["tap 160 162 3g", "hold a 2g", "wait 12g"])
        elif scene == "MainPlayAction" and our_restart():
            m.send(restart(match, striker))
        else:
            m.send(open_play(match, striker, reach))
    m.send(["draw 1"])
    return last[3] if last else None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("striker")
    ap.add_argument("seconds", nargs="?", type=float, default=150)
    ap.add_argument("--reach", type=float, default=0, help="default: just inside the game's shooting range")
    ap.add_argument("--log", action="store_true")
    args = ap.parse_args()
    print("RESULT", play(args.striker, args.seconds, args.reach, args.log))


if __name__ == "__main__":
    main()
