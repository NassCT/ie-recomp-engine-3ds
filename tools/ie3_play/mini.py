"""mini.py STRIKER [seconds] [--shot-z 150] [--log]: plays a match of four, giving the ball to one striker.

The striker (first letters of his English name, e.g. Axel) runs up to `--shot-z`, then shoots; the others pass to him.
match.py shoots from anywhere with anyone, which seldom scores in "first goal wins" (Minion, step 90600).
Nothing is forced. Won once in five tries against Minion: load a savestate and try again. Usage (with IE3_PLAY_SESSION set): mini.py Axel 150. walkxy.py plays the random battles this way,
instead of fleeing them, when IE3_PLAY_STRIKER holds a name."""
import argparse
import time

import ie3lib as m

KICK_OFF = (255.0, 223.5)  # where the ball waits before a kick-off of ours
NOTHING = {"players": {}, "holder": -1, "ball": (0.0, 0.0, 0.0)}


def kicker(players):
    """Our player who stands at the ball before the kick-off: nobody holds it yet."""
    ours = {i: p for i, p in players.items() if i < 16}
    return min(ours, key=lambda i: abs(ours[i]["x"] - KICK_OFF[0]) + abs(ours[i]["z"] - KICK_OFF[1]), default=-1)


def open_play(match, striker, shot_z):
    """What to press when the ball is in play."""
    players, holder, z = match["players"], match["holder"], match["ball"][1]
    if not (0 <= holder < 16 and holder in players):
        return ["hold a 2g", "wait 6g"]  # tackle
    way = m.feed_command(match, striker)
    if way and z >= shot_z - 20:
        return [f"hold {way}+a 3g", "wait 12g"]
    if not way and z > shot_z:
        return ["hold up 8g"]
    return ["hold b 2g", "wait 6g"]


def kick_off(match, striker):
    way = m.feed_command({**match, "holder": kicker(match["players"])}, striker)
    return [f"hold {way}+a 3g", "wait 12g"] if way else ["hold b 2g", "wait 10g"]


def play(striker, seconds, shot_z, log=False):
    t0, started, waiting, last = time.monotonic(), False, False, None
    while time.monotonic() - t0 < seconds:
        st = m.get_state()
        if st["mgr"] != "Play":
            if started:
                break
            m.send(["hold a 2g", "wait 10g"])  # dialogue before the match
            continue
        started = True
        match, scene, sub = m.read_match() or NOTHING, st["vt2c"], st["vt30"]
        score = (st["home"], st["away"])
        if log and (scene, sub, match["holder"], score) != last:
            print(f"{time.monotonic() - t0:.1f}", scene, sub, match["holder"], score, flush=True)
        last = (scene, sub, match["holder"], score)
        if scene == "MainPlayFormation":
            m.send(["tap 80 220 4g", "wait 70g"])  # Start
            waiting = True
        elif sub == "SubPlayShootGK":
            m.send(["tap 75 220 3g", "wait 10g", "tap 160 145 3g", "wait 5g", "tap 275 215 3g", "wait 8g"])
        elif sub == "TechniquePrompt":
            m.send(["tap 60 218 3g", "wait 10g"])
        elif sub == "SubPlayEncount":
            m.send(["tap 75 220 3g", "wait 6g", "tap 245 220 3g", "wait 6g"])
        elif scene == "MainPlayEvent3D":
            m.send(["tap 160 162 3g", "hold a 2g", "wait 12g"])
        elif scene == "MainPlayAction" and waiting:
            m.send(kick_off(match, striker))
            ball = match["ball"]
            waiting = not st["lt_timer"] and abs(ball[0] - KICK_OFF[0]) <= 4 and abs(ball[1] - KICK_OFF[1]) <= 4
        else:
            m.send(open_play(match, striker, shot_z))
    return last[3] if last else None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("striker")
    ap.add_argument("seconds", nargs="?", type=float, default=150)
    ap.add_argument("--shot-z", type=float, default=150)
    ap.add_argument("--log", action="store_true")
    args = ap.parse_args()
    print("RESULT", play(args.striker, args.seconds, args.shot_z, args.log))


if __name__ == "__main__":
    main()
