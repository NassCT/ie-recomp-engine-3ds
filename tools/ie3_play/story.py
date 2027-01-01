"""story.py <cartridge> <chapter> [from step] [--lang en] [--all]: where the story goes on, read from the player's own
cartridge: story step, map, who to talk to (world X, Z, for `visit.py`) or the place to walk to, the event, its first
words. `--all` also lists the people who only chat (events 32cc58xx and above). Needs no running game.

How it works: event `31cc0000` of `script/eve.pkb` is the chapter's master script (LZ10, then `SSD`: records of
u16 index, u16 size, u32 opcode, u32 arguments, then the strings by record index). A trigger is a condition (map,
story step, person talked to) followed by the block of what it does (put people on the map, or start an event)."""
from __future__ import annotations

import re
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import ie3_data as data  # noqa: E402

BEGIN, END, TRIGGER, MAP, EQUAL, PLACE = 0x26001, 0x26002, 0x23001, 0x27011, 0x27003, 0x5305A
EVENTS = (0x12016, 0x12018, 0x12010, 0x1200E)  # the last two: chapter 1
STEP, TALKED = 65541, 20  # the condition's variable: the story step; the kind "person talked to"


def lz10(d: bytes) -> bytes:
    if not d or d[0] != 0x10:
        return d
    size, out, i = int.from_bytes(d[1:4], "little"), bytearray(), 4
    while len(out) < size:
        flags, i = d[i], i + 1
        for bit in range(8):
            if len(out) >= size:
                break
            if flags & 0x80 >> bit:
                x, i = d[i] << 8 | d[i + 1], i + 2
                for _ in range((x >> 12) + 3):
                    out.append(out[-(x & 0xFFF) - 1])
            else:
                out.append(d[i])
                i += 1
    return bytes(out)


def pack(index: bytes, blob: bytes) -> dict[int, bytes]:
    """A `Pack Num` file: id, offset, size from byte 48 on."""
    out = {}
    for at in range(48, len(index) - 11, 12):
        n, off, size = struct.unpack_from("<3I", index, at)
        out[n] = blob[off:off + size]
    return out


def signed(v: int) -> int:
    return v if v < 1 << 31 else v - (1 << 32)


def records(ssd: bytes):
    """[(index, opcode, arguments)], {index: [strings]}"""
    if ssd[:4] != b"SSD\0":
        raise ValueError("not an SSD script")
    code = struct.unpack_from("<I", ssd, 16)[0]
    out, at, end = [], 32, min(32 + code, len(ssd))
    while at + 8 <= end:
        i, size, op = struct.unpack_from("<HHI", ssd, at)
        if size < 8 or size & 3:
            break
        out.append((i, op & 0xFFFFF, [signed(v) for v in struct.unpack_from(f"<{(size - 8) // 4}I", ssd, at + 8)]))
        at += size
    strings: dict[int, list[str]] = {}
    at = 32 + code
    while at + 4 <= len(ssd):
        i, _, size = struct.unpack_from("<HBB", ssd, at)
        if size < 4:
            break
        strings.setdefault(i, []).append(ssd[at + 4:at + size].split(b"\0")[0].decode("cp932", "replace"))
        at += size
    return out, strings


def triggers(recs, strings):
    """[(condition, events, {person: (x, z)})] in the script's order."""
    out, cond, i = [], None, 0
    while i < len(recs):
        _, op, args = recs[i]
        if op != BEGIN:
            if op == TRIGGER:
                cond = {"map": None, "step": None, "people": []}
            elif cond is not None and op == MAP:
                cond["map"] = strings.get(recs[i][0], [None])[0]
            elif cond is not None and op == EQUAL and len(args) == 3:
                if STEP in args[1:]:
                    cond["step"] = args[1] if args[2] == STEP else args[2]
                elif args[0] == TALKED:
                    cond["people"].append(args[2])
            i += 1
            continue
        events, people = [], {}
        i += 1
        while i < len(recs) and recs[i][1] != END:
            _, op, args = recs[i]
            if op in EVENTS and len(args) == 2:
                events.append(args[1])
            elif op == PLACE:
                people[args[1]] = (args[3] / 4096, args[5] / 4096)
            i += 1
        if cond:
            out.append((cond, events, people))
        cond = None
        i += 1
    return out


def first_words(raw: bytes) -> str:
    for part in raw.split(b"\0"):
        if len(part) > 6:
            text = re.sub(r"^.*?(?=[A-ZÀ-Ý“¡¿(.])", "", part.decode("cp932", "replace"), count=1)
            return text.replace("\\n", " ")[:90]
    return ""


def route(ssd: bytes, texts: dict[int, bytes], every: bool = False) -> list[tuple]:
    """[(step, map, [(x, z)...], event, first words)], by step."""
    found = triggers(*records(ssd))
    places = {(c["map"], c["step"], who): at for c, _, people in found for who, at in people.items()}
    out = []
    for c, events, _ in found:
        for e in events:
            if c["step"] is None or not c["map"] or (not every and e % 10000 >= 5500):
                continue
            at = [places[key] for who in c["people"] if (key := (c["map"], c["step"], who)) in places]
            out.append((c["step"], c["map"], at, e, first_words(texts.get(e, b""))))
    return sorted(out, key=lambda t: (t[0], t[1], t[3]))


def main() -> int:
    args = [a for a in sys.argv[1:] if a != "--all"]
    lang = "en"
    if "--lang" in args:
        k = args.index("--lang")
        lang = args[k + 1]
        del args[k:k + 2]
    if len(args) < 2:
        print(__doc__)
        return 2
    f, arc = data._open(args[0])
    with f:
        base = f"{lang}/{data.TREES[0]}/data_iz/script/"
        if base + "eve.pkb" not in arc.files:
            base = base.replace(data.TREES[0], data.TREES[1])
        scripts = pack(arc.read(base + "eve.pkh"), arc.read(base + "eve.pkb"))
        texts = pack(arc.read(base + "evet.pkh"), arc.read(base + "evet.pkb"))
    chapter, start = int(args[1]), int(args[2]) if len(args) > 2 else 0
    for step, where, at, event, words in route(lz10(scripts[31000000 + chapter * 10000]), texts, "--all" in sys.argv):
        if step >= start:
            people = " or ".join(f"({x:.1f}, {z:.1f})" for x, z in at) or "a place or the way in"
            print(f"{step}  {where}  {people}  event {event}  {words}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
