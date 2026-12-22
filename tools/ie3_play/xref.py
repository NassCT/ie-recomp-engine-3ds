#!/usr/bin/env python3
"""Finds the code of ina_main3ogre that uses a global of the game: the literal pool words that point into a range
of guest memory, and the instructions that load them (from the recompiled C, whose comments hold the ARM code).

Usage: xref.py <lo> [<hi>] [--gen <generated dir>] [--context N]

  lo, hi      guest addresses (hex); hi defaults to lo + 4. Globals of the module live in its data and bss
              (0x08B1E000 and up, the session log's `ldr:ro: loaded ina_main3ogre at ... (data ..., bss ...)`).
  --gen       the folder of the recompiled C (`recomp emit` output), default build/generated-ie3_eur, for the
              instructions; without it only the pool words are listed
  --context   lines of ARM code to print after each load (default 0)

Needs a running session (IE3_PLAY_SESSION): the pool words are read after the module is loaded and relocated.
The module's load address is read from its header in guest memory ("CRO0" at +0x80).
"""
import argparse
import re
import struct
from pathlib import Path

import ie3lib as m

CRO_SCAN = (0x00C00000, 0x01000000)


def read(va, n):
    pid, base = m.proc()
    with open(f"/proc/{pid}/mem", "rb") as f:
        f.seek(base + va)
        return f.read(n)


def find_cro():
    """(base, size) of ina_main3ogre: the CRO header ("CRO0" at +0x80) whose name is ina_main3ogre."""
    for va in range(CRO_SCAN[0], CRO_SCAN[1], 0x1000):
        try:
            head = read(va, 0x100)
        except OSError:
            continue
        if head[0x80:0x84] != b"CRO0":
            continue
        name_off, size = struct.unpack_from("<I", head, 0x84)[0], struct.unpack_from("<I", head, 0x90)[0]
        try:
            name = read(va + name_off, 32).split(b"\0")[0] if name_off < size else read(name_off, 32).split(b"\0")[0]
        except OSError:
            name = b""
        if b"ina_main3ogre" in name:
            return va, size
    raise SystemExit("ina_main3ogre not found (is the game past its title screen?) - pass --base")


def load_index(gen):
    """{pool offset: [instruction offset, ...]} and {instruction offset: text} from the recompiled C."""
    pat = re.compile(r"/\* ([0-9a-f]{8}): (.*?) \*/")
    lines = {}
    pools = {}
    for path in sorted(Path(gen).glob("cro_ina_main3ogre_*.c")):
        for mt in pat.finditer(path.read_text(errors="replace")):
            off = int(mt.group(1), 16)
            text = mt.group(2)
            lines[off] = text
            p = re.search(r"\[0x([0-9a-f]+)\]", text)
            if p:
                pools.setdefault(int(p.group(1), 16), []).append(off)
    return pools, lines


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("lo")
    ap.add_argument("hi", nargs="?")
    ap.add_argument("--gen", default="build/generated-ie3_eur")
    ap.add_argument("--context", type=int, default=0)
    ap.add_argument("--base", help="module base (hex), when the header scan fails")
    ap.add_argument("--size", default="0x36c000")
    args = ap.parse_args()
    lo = int(args.lo, 16)
    hi = int(args.hi, 16) if args.hi else lo + 4
    if args.base:
        base, size = int(args.base, 16), int(args.size, 16)
    else:
        base, size = find_cro()
    blob = read(base, size)
    hits = []
    for off in range(0, len(blob) - 3, 4):
        w = struct.unpack_from("<I", blob, off)[0]
        if lo <= w < hi:
            hits.append((off, w))
    pools = lines = None
    if Path(args.gen).is_dir():
        pools, lines = load_index(args.gen)
    print(f"ina_main3ogre at {base:08x}: {len(hits)} pool words in [{lo:08x}, {hi:08x})")
    for off, w in hits:
        users = pools.get(off, []) if pools else []
        print(f"  pool +{off:06x} -> {w:08x}" + ("" if users else "  (no load found)"))
        for u in users:
            print(f"    {u:06x}: {lines[u]}")
            for k in range(1, args.context + 1):
                t = lines.get(u + 4 * k)
                if t:
                    print(f"    {u + 4 * k:06x}: {t}")


if __name__ == "__main__":
    main()
