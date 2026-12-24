"""Lists where the current map leads: its exits and the doors of its buildings.

While a map is loaded, its list of exits and doors sits in guest memory near 0x08B3BFA2 (entries of
0x78 bytes, each naming the destination map id, e.g. mr02i05 = Rai Rai Noodles). An entry starts with the
world point of the door on the current map; the arrival point in the destination map follows the name.
Usage (with IE3_PLAY_SESSION set): doors.py"""
import re
import struct

import ie3lib as m

SCAN_VA = 0x08B3B000
SCAN_LEN = 0x3000
MAP_ID = re.compile(rb"mr[0-9]{2}[bi][0-9]{2}")


# The entry starts this far before the map name, with X, Y and Z (12-bit fraction).
NAME_AT = 0x22


def doors():
    """[(destination map id, X, Z)] of the loaded map. The list ends with the name of the map itself.
    X and Z are 0 for a door that opens with A in front of it (the airport): its point is not in the list."""
    here = m.get_state()["map"][:7]
    pid, base = m.proc()
    with open(f"/proc/{pid}/mem", "rb") as f:
        f.seek(base + SCAN_VA)
        block = f.read(SCAN_LEN)
    found = []
    for hit in MAP_ID.finditer(block):
        o, name = hit.start(), hit.group().decode()
        if name == here:
            break
        if o < NAME_AT:
            continue
        x, _, z = struct.unpack_from("<3i", block, o - NAME_AT)
        found.append((name, x / 4096, z / 4096))
    return found


def main():
    print("map", m.get_state()["map"])
    for name, x, z in doors():
        print(f"{name}  ({x:.1f}, {z:.1f})" if x or z else f"{name}  (point unknown)")


if __name__ == "__main__":
    main()
