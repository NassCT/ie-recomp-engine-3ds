"""Saves the game from the field (pause menu > Save) and copies the save file. Usage: save_now.py [copy_path]"""
import struct, sys, time, shutil
import ie3lib as m
f = m.SAVE_PATH
before = struct.unpack_from("<I", f.read_bytes(), 0x14)[0]
m.send(["hold x 2g", "wait 15g", "hold up 2g", "wait 6g", "hold a 2g", "wait 22g", "hold a 2g", "wait 14g",
        "hold left 2g", "wait 6g", "hold a 2g", "wait 60g", "hold a 2g", "wait 12g", "hold b 2g", "wait 12g"])
time.sleep(2)
after = struct.unpack_from("<I", f.read_bytes(), 0x14)[0]
print("save_count", before, "->", after)
if after == before + 1:
    shutil.copy(f, sys.argv[1] if len(sys.argv) > 1 else "save_copy.dat")
    print("copied")
m.log_state("SAVED")
