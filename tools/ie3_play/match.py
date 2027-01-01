#!/usr/bin/env python3
"""Plays the match being played with the bot until it is over (back in Adventure, or the title screen after a
lost story match).

Usage: match.py [seconds] [--swap X,Y:MOVES] [--game2] [--hold] [--second-half]

  --swap X,Y:MOVES  at the half-time formation screen, where the game may ask for given players on the pitch:
                    the field player at X,Y (touch, then A picks him up), carried with the d-pad MOVES onto the
                    player to bring on, A swaps them (ie3lib.formation_swap). Once; then B and A until the match
                    goes on. Chapter 2, Australia: 120,58:right,right (Hobbes back on for Froste).
  --game2           second game of a story match (project match rule): in the second half, while Raimon is level
                    or behind, the score is put one goal ahead (ie3lib.force_home_plus1), only once the match clock
                    runs again after half-time. Never in game 1.
  --feed NAME       passes to that player, who shoots (matches where the story waits for his shot, as
                    The Empire's at 61800); needs the option « button_play », so not --stylus
  --watch           draws the match (without it the pictures are not drawn until the end)
  --stylus          plays with the stylus alone, as this bot did at first
  --hold            stops on the half-time formation screen, to change players by hand; then B and --second-half
  --second-half     the match is already in its second half (a session that resumes after half-time)
"""
import argparse
import struct
import time

import ie3lib as m


PLAY_CLOCK = 0x08B40A60  # docs/IE3-MATCH.md
SHOT_Z = 185  # the rival's goal line is near z 40; farther than that a kick at the goal is only a pass


def has_ball(name):
    return m.feed_command(m.read_match() or {"players": {}, "holder": -1}, name) == ""


def feed(args):
    """One pass to the player of --feed, or his run and his shot. False when the ball is not ours."""
    live = m.read_match() or {"players": {}, "holder": -1}
    way = m.feed_command(live, args.feed)
    if way is None:
        return False
    if way:
        m.send([f"hold {way}+a 3g", "wait 8g"])
    elif live["ball"][1] > SHOT_Z:
        m.send(["hold up 10g"])  # he runs first: from afar, a kick is only a pass
    else:
        seen = None
        for _ in range(6):  # the view may still be moving
            view = struct.unpack("<ii", m.read_bytes(m.VA_VIEW, 8))
            if view == seen:
                break
            seen = view
            m.send(["wait 1g"])
        x, z = view
        x, z = round((m.RIVAL_GOAL[0] - x) * 1.25), round((m.RIVAL_GOAL[1] - 8 - z) * 1.25)
        # the run has brought the view up to the goal: a tap between its posts is a shot too
        m.send([f"tap {x} {z} 3g", "wait 8g"] if 8 <= z <= 190 and 10 <= x <= 285 else ["hold up 6g"])
    return True


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("seconds", nargs="?", type=float, default=900)
    ap.add_argument("--swap")
    ap.add_argument("--game2", action="store_true")
    ap.add_argument("--feed")
    ap.add_argument("--watch", action="store_true")
    ap.add_argument("--stylus", action="store_true")
    ap.add_argument("--hold", action="store_true")
    ap.add_argument("--second-half", action="store_true")
    args = ap.parse_args()
    if args.feed and args.stylus:
        ap.error("--feed plays with the buttons")
    if args.swap:
        m.parse_swap(args.swap)  # checked before the match

    fast = [] if args.watch else ["draw 0"]  # many times faster without a graphics card
    m.send(fast)
    t0 = time.monotonic()
    lane = k = forced = half_tries = 0
    moved = t0
    second_half = args.second_half
    # The score is only corrected once the second half has kicked off: the match clock must move in open play
    # after half-time (the screens between the halves already report MainPlayAction).
    kicked_off = args.second_half
    resume_timer = None
    last_score = last_timer = None
    started = False
    while time.monotonic() - t0 < args.seconds:
        st = m.get_state()
        if st["mgr"] == "Play":
            started = True
        elif started:
            break  # Adventure after the match, or Title/Logo when a lost story match restarts the game
        else:
            m.send(["hold a 2g", "wait 10g"])  # dialogue before kick-off
            continue
        score = (st["home"], st["away"])
        if score != last_score:
            last_score = score
            m.log_state("SCORE", st)
        clock, now = m.read_u32(PLAY_CLOCK), time.monotonic()
        if clock != last_timer:
            last_timer, moved = clock, now
        stall = int((now - moved) / 0.5)  # half seconds the match clock has stood still
        vt2c, vt30 = st["vt2c"], st["vt30"]
        if second_half and not kicked_off and vt2c == "MainPlayAction":
            if resume_timer is None:
                resume_timer = st["lt_timer"]
            elif st["lt_timer"] != resume_timer:
                kicked_off = True
                m.log_state("SECOND_HALF_KICKOFF", st)
        if (m.should_force(args.game2, kicked_off, *score) and vt2c == "MainPlayAction"
                and vt30 == "SubPlayAction11v11"):
            m.force_home_plus1()
            forced += 1
            m.log_state("FORCED")
            m.send(["wait 10g", "shot match_forced"])
        elif vt2c == "HalfTimeFormation" and not m.is_half_time(vt2c, st["lt_timer"]):  # before kick-off
            m.send(["hold b 3g", "wait 40g", "hold a 2g", "wait 20g", "hold a 2g", "wait 20g"])
        elif vt2c == "HalfTimeFormation":
            if not second_half:
                second_half = True
                m.log_state("HALFTIME_FORMATION", st)
            resume_timer = None
            half_tries += 1
            if half_tries == 1:
                m.send(["wait 30g", "shot match_half0"])
                if args.hold:
                    break
                if args.swap:  # it looks at the screen
                    m.send(["draw 1", "wait 10g"])
                    m.formation_swap(args.swap)
                m.send(["shot match_half1"] + fast)
            elif half_tries > 6:
                m.send(["shot match_half_stuck"])
                m.log_state("HALFTIME_STUCK")
                break
            m.send(["hold b 3g", "wait 40g", "hold a 2g", "wait 20g", "hold a 2g", "wait 20g"])
        elif vt2c == "HalfTimeResults":
            if not second_half:
                second_half = True
                m.log_state("HALFTIME", st)
            resume_timer = None
            m.send(["hold a 3g", "wait 10g", "tap 160 212 3g", "wait 20g"])
        elif vt2c == "MainPlayFormation" and vt30 == "SubPlayActionMini":  # 4v4 before kick-off
            m.send(["draw 1", "wait 14g", "shot match_mini"])  # random: Run away / Start / Menu; story: Start / Menu
            x, y = m.mini_start_touch(m.CTL / "match_mini.png")
            m.send([f"tap {x} {y} 4g", "wait 12g"] + fast)
            if stall >= 6 and stall % 3 == 0:  # as below: the kick-off after a goal is placed too
                m.send(m.placement_strokes() + ["tap 95 215 4g", "wait 12g"])
        elif vt2c == "MainPlayFormation":
            m.send(["tap 95 215 4g", "wait 12g", "hold a 2g", "wait 8g"])
            if stall >= 6 and stall % 3 == 0:  # a tap of ours moved a player: too far from the ball, or too near
                m.send(m.placement_strokes())
        elif vt2c == "PlayDialogue":
            m.send(["tap 272 224 4g", "wait 12g", "hold a 2g", "wait 8g"])
        elif vt2c == "MainPlayEventDummy":
            m.send(["tap 272 224 4g", "wait 5g", "tap 160 120 4g", "wait 5g", "hold a 2g", "wait 6g"])
        elif vt30 == "SubPlayEncount":
            m.send(["tap 75 220 3g", "wait 6g", "tap 245 220 3g", "wait 6g"])
        elif vt30 == "SubPlayTactics":  # the clock stands still until the list is closed: Cancel
            m.send(["tap 295 223 4g", "wait 14g"])
        elif args.feed and vt30 == "SubPlayShootGK" and vt2c == "MainPlayAction" and stall < 4 and has_ball(args.feed):
            feed(args)  # the keeper's save is over and the story has given him the ball
        elif vt30 == "SubPlayShootGK":
            m.send(["tap 160 220 3g", "wait 6g", "tap 160 145 3g", "wait 5g", "tap 160 180 3g", "wait 5g",
                    "tap 275 215 3g", "wait 5g", "tap 75 220 3g", "wait 10g"])
        elif vt30 == "TechniquePrompt":
            m.send(["tap 60 218 3g", "wait 10g"])
        elif vt2c == "MainPlayEvent3D":
            m.send(["tap 160 162 3g", "hold a 2g", "wait 12g"])
        elif stall >= 12:  # the clock stands still in open play: a window the bot doesn't know
            # first a third of the goal: a free kick or a penalty, « the area to protect » when it is the rival's
            m.send(["shot match_unstall", "tap 100 29 4g", "wait 8g", "tap 104 207 4g", "wait 8g",
                    "tap 160 160 4g", "wait 8g", "hold a 3g", "wait 6g", "tap 160 160 4g", "wait 8g",
                    "hold left 4g", "wait 8g", "hold a 3g", "wait 8g"])  # left, A: a penalty of ours
            m.log_state("UNSTALL", st)
            moved = time.monotonic()
        elif args.feed and feed(args):
            pass
        elif not args.stylus:  # the buttons do better (docs/BUTTON-PLAY.md): run up and shoot, or tackle
            if 0 <= m.ball_holder() < 16:
                m.send(["hold up 18g", "hold b 2g", "wait 2g"])
            else:
                m.send(["hold a 2g", "wait 8g"])
        else:  # open play: pass along one wing, then shoot
            x = (95, 225)[lane % 2]
            lane += 1
            m.send(["tap 160 160 4g", "wait 4g", f"tap {x} 112 2g", f"tap {(x + 160) // 2} 36 2g", "tap 160 12 3g",
                    "wait 10g", "tap 160 12 3g", "hold a 2g", "wait 6g"])
        k += 1
        if k % 40 == 0:
            m.log_state("MATCH")
    m.send(["draw 1", "wait 20g", "shot match_end"])
    m.log_state("MATCH_END")
    print("secs", int(time.monotonic() - t0), "forced", forced, "second_half", second_half, flush=True)


if __name__ == "__main__":
    main()
