"""Saves the game from the field (pause menu > Save) and copies the save file. Usage: save_now.py [copy_path]

The pause menu can take longer to open right after a scene: the whole sequence is tried up to 3 times, with
longer waits each time, until the save counter of the file goes up."""
import struct, sys, time, shutil
import ie3lib as m
f = m.SAVE_PATH


def count():
    return struct.unpack_from("<I", f.read_bytes(), 0x14)[0]


before = after = count()
for k in range(3):
    w = 15 + 20 * k
    m.send(["hold x 2g", f"wait {w}g", "hold up 2g", "wait 6g", "hold a 2g", f"wait {22 + w}g", "hold a 2g",
            f"wait {14 + w}g", "hold left 2g", "wait 6g", "hold a 2g", "wait 90g", "hold a 2g", "wait 12g",
            "hold b 2g", "wait 12g", "hold b 2g", "wait 12g"])
    time.sleep(2)
    after = count()
    if after == before + 1:
        break
print("save_count", before, "->", after)
if after == before + 1:
    shutil.copy(f, sys.argv[1] if len(sys.argv) > 1 else "save_copy.dat")
    print("copied")
m.log_state("SAVED")
