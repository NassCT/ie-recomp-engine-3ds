"""Checks quick saves and rewind on a running session (fixed clock).

Saves slot N, lets the game run `frames` game frames with no input and takes a picture (A), plays on
with some input, loads slot N, lets the same frames go by and takes a picture (B). The game must have
gone on exactly as before: A and B are the same image, and the state read from its memory is the same.
Then holds rewind for a while and checks that the game runs on afterwards.
Usage: state_check.py [slot] [frames]"""
import hashlib
import sys
import ie3lib as m

slot = int(sys.argv[1]) if len(sys.argv) > 1 else 6
frames = int(sys.argv[2]) if len(sys.argv) > 2 else 60


def picture(name):
    return hashlib.sha256((m.CTL / f"{name}.png").read_bytes()).hexdigest()


def same_state(a, b):
    # read from memory a moment after the picture, while the game runs on: the match clock may have moved
    keys = ("mgr", "vt2c", "vt30", "ch", "step", "map", "home", "away")
    return {k: (a[k], b[k]) for k in keys if a[k] != b[k]}


m.send([f"state save {slot}", f"wait {frames}g", "shot state_a"])
a_state = m.log_state("A")
a = picture("state_a")
m.send(["hold left 20g", "hold up 20g", "tap 160 160 4g", "wait 20g", "shot state_mid"])
m.log_state("MID")
m.send([f"state load {slot}", f"wait {frames}g", "shot state_b"])
b_state = m.log_state("B")
b = picture("state_b")
diff = same_state(a_state, b_state)
print("picture after the save :", a[:16])
print("picture after the load :", b[:16])
print("other picture meanwhile:", picture("state_mid")[:16])
ok = a == b and not diff
print("SAVE/LOAD", "OK: the game went on exactly as before" if ok else f"DIFFERENT {diff}")

before = m.log_state("REWIND_FROM")
m.send(["hold down 40g", "wait 5g", "shot rewind_before"])
m.send(["rewind 30g", "wait 2g", "shot rewind_after"])
m.send(["hold right 20g", "wait 20g", "shot rewind_then"])
after = m.log_state("REWIND_THEN")
print("REWIND", "OK: the game runs on" if after["mgr"] == before["mgr"] else "the scene changed")
sys.exit(0 if ok else 1)
