"""Lists where the current map leads: its exits and the doors of its buildings.

While a map is loaded, its list of exits and doors sits in guest memory near 0x08B3BFA2 (entries of
0x78 bytes, each naming the destination map id, e.g. mr02i05 = Rai Rai Noodles). The bytes after a
name look like the arrival point in the destination map, not where the door is.
Usage (with IE3_PLAY_SESSION set): doors.py"""
import re

import ie3lib as m

SCAN_VA = 0x08B3B000
SCAN_LEN = 0x3000
MAP_ID = re.compile(rb"mr[0-9]{2}[bi][0-9]{2}")


def main():
    pid, base = m.proc()
    with open(f"/proc/{pid}/mem", "rb") as f:
        f.seek(base + SCAN_VA)
        block = f.read(SCAN_LEN)
    print("map", m.get_state()["map"])
    for hit in MAP_ID.finditer(block):
        o = hit.start()
        print(hex(SCAN_VA + o), hit.group().decode(), block[o + 25:o + 60].hex())


if __name__ == "__main__":
    main()
