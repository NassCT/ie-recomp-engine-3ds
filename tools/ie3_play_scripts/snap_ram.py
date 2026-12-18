#!/usr/bin/env python3
import sys, struct
from pathlib import Path

def get_base(pid):
    maps = Path(f"/proc/{pid}/maps").read_text().splitlines()
    for i in range(len(maps)-2):
        rng1, p1 = maps[i].split()[:2]
        rng2, p2 = maps[i+1].split()[:2]
        a1, b1 = [int(x, 16) for x in rng1.split("-")]
        a2, b2 = [int(x, 16) for x in rng2.split("-")]
        if p1 == "---p" and b1 - a1 == 0x100000 and a2 == b1 and p2 == "rw-p":
            return a1
    raise RuntimeError("recomp_mem base not found")

if __name__ == "__main__":
    sess = Path(sys.argv[1])
    tag = sys.argv[2]
    pid = int((sess / "pid").read_text().strip())
    base = get_base(pid)
    with open(f"/proc/{pid}/mem", "rb") as f:
        f.seek(base + 0x08b1e000)
        buf = f.read(0x41000)
    out = Path(f"/home/antigravity/.cache/ie3-play/ram_{tag}.bin")
    out.write_bytes(buf)
    # Print key known addresses
    def u32(va): return struct.unpack_from("<I", buf, va - 0x08b1e000)[0]
    def u8(va): return buf[va - 0x08b1e000]
    print(f"Saved {out.name} ({len(buf)} bytes) | ch@08b41c88={u8(0x08b41c88)} lv={u8(0x08b41c89)} party={u8(0x08b41c8a)} time={u32(0x08b41c84)} time2={u32(0x08b41d14)} ptr@08b41cfc=0x{u32(0x08b41cfc):08x}")
