#!/usr/bin/env python3
# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
"""Our own save files (.iesave, docs/SAVE-FILES.md): convert, read, change on purpose.

  python3 tools/ie_save.py import ina3O_save.dat my.iesave   # the console's file -> ours
  python3 tools/ie_save.py export my.iesave ina3O_save.dat   # ours -> the console's, byte for byte the same
  python3 tools/ie_save.py check my.iesave                   # is it whole, and unchanged since the game wrote it
  python3 tools/ie_save.py seal edited.iesave out.iesave     # after a change by hand: checksums made again

The engine does the first two by itself; a file changed by hand is not used (and not lost) until it is
sealed. This is a second writing of runtime/src/game/save_file.cpp from the same table
(runtime/src/game/layout/ie3.tsv): the tests compare the two on the same saves.

A save is its player's own: keep it, and what this prints, to yourself.
"""

from __future__ import annotations

import argparse
import json
import re
import struct
import sys
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import ie3_layout  # noqa: E402
import ie3_save  # noqa: E402

SIZE = 0x10000
VERSION = 1
MAGIC = b"INAZUMA_ELEVEN3\0"
FORMATS = {"u8": "<B", "i8": "<b", "u16": "<H", "i16": "<h", "u32": "<I", "i32": "<i"}
LETTERS = {c: chr(c) for c in range(0x20, 0x7F)}
LETTERS.update({c: ie3_save.decode_text(bytes([c])) for c in [*range(0x21, 0x7F), *range(0xA1, 0xE0)]})
LETTERS = {c: letter for c, letter in LETTERS.items() if len(letter) == 1 and letter != "\ufffd"}
CODE_OF = {letter: code for code, letter in LETTERS.items()}


class SaveError(Exception):
    pass


def checksums(extra: bool) -> list[tuple[str, int, int, int]]:
    """(name, where it is, start, end), in the order they are computed."""
    out = [("data", 0x44, 0xC8, 0x5A68), ("summary", 0x40, 0x44, 0xC8), ("header", 0x00, 0x04, 0x40)]
    return [("extra", 0x94, 0x5A68, 0xFC70)] + out if extra else out


def has_layout(image: bytes) -> bool:
    return (len(image) == SIZE and image[0x24] != 0 and image[4:0x14] == MAGIC
            and struct.unpack_from("<I", image, 0x4C)[0] == ie3_layout.DATA_END - 0x40)


# --- image -> document ----------------------------------------------------------------------------

class Reader:
    def __init__(self, image: bytes, layout: ie3_layout.Layout):
        self.image, self.layout = image, layout
        self.covered = bytearray(SIZE)

    def cover(self, at: int, size: int) -> None:
        self.covered[at:at + size] = b"\1" * size

    def field(self, f: ie3_layout.Field, at: int):
        records = self.layout.records
        if f.type in records:
            r = records[f.type]
            if f.count == 1:
                return self.record(r, at)[0]
            found = [(k, *self.record(r, at + k * r.size)) for k in range(f.count)]
            return [{"slot": k, **value} for k, value, used in found if used]
        if f.type in ("counts", "words"):
            size = 1 if f.type == "counts" else 4
            out = {}
            for k in range(f.count):
                p = at + k * size
                if any(self.covered[p:p + size]):
                    continue
                self.cover(p, size)
                value = int.from_bytes(self.image[p:p + size], "little")
                if value:
                    out[str(k)] = value
            return out
        size = f.size(records)
        raw = self.image[at:at + size]
        if f.type == "text":  # what follows the 0 is left to "unread"
            letters = raw.split(b"\0")[0]
            self.cover(at, min(size, len(letters) + 1))
            text = "".join(LETTERS.get(c, "?") for c in letters)
            if all(c in LETTERS for c in letters):
                return text
            return {"text": ie3_save.decode_text(letters), "bytes": letters.hex()}
        self.cover(at, size)
        if f.type == "flags":
            return [k for k in range(f.count) if raw[k // 8] >> (k & 7) & 1]
        step = struct.calcsize(FORMATS[f.type])
        values = [struct.unpack_from(FORMATS[f.type], raw, k * step)[0] for k in range(f.count)]
        return values[0] if f.count == 1 else values

    def record(self, r: ie3_layout.Record, at: int):
        value = {f.path: self.field(f, at + f.at) for f in r.fields}
        return value, any(any(self.image[at + f.at:at + f.at + f.size(self.layout.records)]) for f in r.fields)

    def unread(self) -> list[dict]:
        return unread(self.image, self.covered, self.layout.blocks)


def unread(image: bytes, covered: bytes, blocks) -> list[dict]:
    out, k = [], 0
    def entry(at: int) -> dict:
        name = next((b.name for b in blocks if b.at <= at < b.at + b.size), None)
        return {"at": f"0x{at:04X}", **({"in": name} if name else {})}
    while k < SIZE:
        if covered[k] or not image[k]:
            k += 1
            continue
        same = k
        while same < SIZE and not covered[same] and image[same] == image[k]:
            same += 1
        if same - k >= 32:
            out.append({**entry(k), "fill": image[k], "count": same - k})
            k = same
            continue
        end, zeros, j = k, 0, k
        while j < SIZE and not covered[j] and j - k < 48 and zeros < 8:
            zeros = 0 if image[j] else zeros + 1
            end = j + 1 if image[j] else end
            j += 1
        out.append({**entry(k), "bytes": image[k:end].hex()})
        k = end
    return out


def encode(image: bytes, info: dict | None = None) -> dict:
    named = has_layout(image)
    root: dict = {"format": "ie-recomp-save", "version": VERSION, "layout": "ie3" if named else "none"}
    root.update(info or {})
    root["checksum"] = f"0x{zlib.crc32(image):08X}"
    if not named:
        root["unread"] = unread(image, bytes(SIZE), ())
        return root
    layout = ie3_layout.read_layout()
    reader = Reader(image, layout)
    wrong = {}
    for name, at, start, end in checksums(bool(image[0x25])):
        stored = struct.unpack_from("<I", image, at)[0]
        if stored != zlib.crc32(image[start:end]):
            wrong[name] = f"0x{stored:08X}"
        reader.cover(at, 4)
    if wrong:
        root["wrong_checksums"] = wrong
    state: dict = {}
    for f in layout.fields:
        value = reader.field(f, f.at)
        if f.type in ("counts", "words") and not value:
            continue
        group, _, name = f.path.rpartition(".")
        (state.setdefault(group, {}) if group else state)[name] = value
    root["state"] = state
    root["unread"] = reader.unread()
    return root


# --- document -> image ----------------------------------------------------------------------------

def put_field(image: bytearray, layout: ie3_layout.Layout, f: ie3_layout.Field, at: int, value) -> None:
    records = layout.records
    try:
        if f.type in records:
            r = records[f.type]
            entries = [(0, value)] if f.count == 1 else [(e["slot"], {k: v for k, v in e.items() if k != "slot"}) for e in value]
            for slot, entry in entries:
                if not 0 <= slot < f.count:
                    raise ValueError(slot)
                fields = {g.path: g for g in r.fields}
                for name, v in entry.items():
                    put_field(image, layout, fields[name], at + slot * r.size + fields[name].at, v)
        elif f.type in ("counts", "words"):
            size = 1 if f.type == "counts" else 4
            for k, v in value.items():
                if not 0 <= int(k) < f.count:
                    raise ValueError(k)
                image[at + int(k) * size:at + (int(k) + 1) * size] = v.to_bytes(size, "little")
        elif f.type == "flags":
            for k in value:
                if not 0 <= k < f.count:
                    raise ValueError(k)
                image[at + k // 8] |= 1 << (k & 7)
        elif f.type == "text":
            raw = bytes.fromhex(value["bytes"]) if isinstance(value, dict) else bytes(CODE_OF[c] for c in value)
            if len(raw) > f.count:
                raise ValueError("too long")
            raw += b"\0" if len(raw) < f.count else b""
            image[at:at + len(raw)] = raw
        else:
            values = [value] if f.count == 1 else value
            if len(values) != f.count:
                raise ValueError("wrong number of values")
            struct.pack_into("<" + FORMATS[f.type][1] * f.count, image, at, *values)
    except (KeyError, TypeError, ValueError, AttributeError, OverflowError, struct.error) as e:
        raise SaveError(f"wrong value for {f.path}: {e}") from None


def compose(root: dict, keep_wrong: bool = True) -> bytes:
    if not isinstance(root, dict) or root.get("format") != "ie-recomp-save":
        raise SaveError("not a save of IE Recomp")
    if root.get("version") != VERSION:
        raise SaveError(f"version {root.get('version')}: this tool knows {VERSION}")
    image = bytearray(SIZE)
    for e in root.get("unread", []):
        at = int(e["at"], 16)
        raw = bytes.fromhex(e["bytes"]) if "bytes" in e else bytes([e["fill"]]) * e["count"]
        if at + len(raw) > SIZE:
            raise SaveError(f"unread bytes past the end at {e['at']}")
        image[at:at + len(raw)] = raw
    if root["layout"] == "none":
        return bytes(image)
    if root["layout"] != "ie3":
        raise SaveError(f"unknown layout {root['layout']}")
    layout = ie3_layout.read_layout()
    fields = {f.path: f for f in layout.fields}
    for name, value in root["state"].items():
        for path, v in [(name, value)] if name in fields else [(f"{name}.{k}", v) for k, v in value.items()]:
            if path not in fields:
                raise SaveError(f"unknown field {path}")
            put_field(image, layout, fields[path], fields[path].at, v)
    wrong = root.get("wrong_checksums", {}) if keep_wrong else {}
    for name, at, start, end in checksums(bool(image[0x25])):
        struct.pack_into("<I", image, at, int(wrong[name], 16) if name in wrong else zlib.crc32(image[start:end]))
    return bytes(image)


def decode(root: dict) -> bytes:
    image = compose(root)
    if root.get("checksum") != f"0x{zlib.crc32(image):08X}":
        raise SaveError("the content does not match its checksum: changed outside the game (see seal)")
    return image


def dump(root: dict) -> str:
    """JSON where short things stay on one line."""
    def write(value, indent: int) -> str:
        line = json.dumps(value, ensure_ascii=False)
        if indent and indent + len(line) <= 110:
            return line
        pad = " " * (indent + 2)
        if isinstance(value, dict):
            return "{\n" + ",\n".join(f"{pad}{json.dumps(k)}: {write(v, indent + 2)}" for k, v in value.items()) + f"\n{pad[2:]}}}"
        if isinstance(value, list):
            if any(isinstance(v, (dict, list)) for v in value):
                return "[\n" + ",\n".join(pad + write(v, indent + 2) for v in value) + f"\n{pad[2:]}]"
            return "[\n" + re.sub(r"(.{1,%d})(?:, |$)" % (108 - indent), pad + r"\1,\n", line[1:-1])[:-2] + f"\n{pad[2:]}]"
        return line
    return write(root, 0) + "\n"


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("command", choices=("import", "export", "check", "seal"))
    ap.add_argument("source", type=Path)
    ap.add_argument("target", type=Path, nargs="?")
    args = ap.parse_args(argv)
    if args.command != "check" and (args.target is None or args.target.exists()):
        ap.error("give a target file that does not exist yet")
    try:
        if args.command == "import":
            image = args.source.read_bytes()[:SIZE]
            if len(image) != SIZE:
                raise SaveError(f"{len(image)} bytes: an Inazuma Eleven 3 save is {SIZE}")
            args.target.write_text(dump(encode(image, {"saved_by": "import"})), encoding="utf-8")
            return 0
        root = json.loads(args.source.read_text(encoding="utf-8"))
        if args.command == "seal":
            keep = {k: root[k] for k in ("saved_at", "saved_by", "engine") if k in root}
            args.target.write_text(dump(encode(compose(root, keep_wrong=False), keep)), encoding="utf-8")
            return 0
        image = decode(root)
        if args.command == "export":
            args.target.write_bytes(image)
        else:
            print(f"{args.source}: whole, saved {root.get('saved_at', 'at an unknown time')}")
        return 0
    except (SaveError, OSError, ValueError, KeyError, TypeError) as e:
        print(f"error: {e}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
