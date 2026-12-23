#!/usr/bin/env python3
# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
"""Makes the table of what an Inazuma Eleven 3 save holds from runtime/src/game/layout/ie3.tsv.

  python3 tools/ie3_layout.py gen      # writes runtime/src/game/layout_tables.h
  python3 tools/ie3_layout.py check    # fails when it does not match its source (CI)
  python3 tools/ie3_layout.py share    # how much of a save is understood

Reads only the committed table, never a save. The same design as tools/game_layout.py of the DS engine.
"""
from __future__ import annotations

import argparse
import sys
from pathlib import Path
from typing import NamedTuple

ROOT = Path(__file__).resolve().parent.parent
SOURCE = ROOT / "runtime" / "src" / "game" / "layout" / "ie3.tsv"
TABLES = ROOT / "runtime" / "src" / "game" / "layout_tables.h"
SIZE = 0x10000
DATA_END = 0x5A68  # header, summary and data; then the optional extra block
SCALARS = {"u8": 1, "i8": 1, "u16": 2, "i16": 2, "u32": 4, "i32": 4}
LISTS = ("flags", "counts", "words")  # these skip what another field already covers
CHECKSUMS = (0x00, 0x40, 0x44, 0x94)


class LayoutError(Exception):
    pass


class Block(NamedTuple):
    name: str
    at: int
    size: int


class Field(NamedTuple):
    path: str
    at: int
    type: str
    count: int
    confirmed: bool

    def size(self, records: dict[str, "Record"]) -> int:
        if self.type in records:
            return records[self.type].size * self.count
        if self.type == "flags":
            return self.count // 8
        return self.count * {"text": 1, "counts": 1, "words": 4}.get(self.type, SCALARS.get(self.type, 0))


class Record(NamedTuple):
    name: str
    size: int
    fields: list[Field]


class Layout(NamedTuple):
    blocks: list[Block]
    records: dict[str, Record]
    fields: list[Field]


def read_layout(path: Path = SOURCE) -> Layout:
    out = Layout([], {}, [])
    for n, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        if not line.strip() or line.startswith("#"):
            continue
        row = line.split("\t")
        try:
            if row[0] == "block":
                out.blocks.append(Block(row[1], int(row[2], 16), int(row[3], 16)))
            elif row[0] == "record":
                out.records[row[1]] = Record(row[1], int(row[3], 16), [])
            elif row[0] == "field":
                if row[5] not in ("confirmed", "guessed"):
                    raise ValueError(f"status {row[5]!r}")
                owner = out.records.get(row[1].split(".")[0]) if "." in row[1] else None
                (owner.fields if owner else out.fields).append(
                    Field(row[1].split(".", 1)[1] if owner else row[1], int(row[2], 16), row[3], int(row[4]),
                          row[5] == "confirmed"))
            else:
                raise ValueError(f"unknown row {row[0]!r}")
        except (ValueError, IndexError) as e:
            raise LayoutError(f"{path.name}:{n}: {e}") from None
    validate(out)
    return out


def validate(layout: Layout) -> None:
    """Every field has a known type and stays inside; two fields never cover the same byte, but the
    lists that skip what is already covered; the blocks follow each other over the whole save."""
    def check(fields: list[Field], size: int, where: str) -> None:
        taken: dict[int, str] = {}
        for f in fields:
            length = f.size(layout.records)
            if not length:
                raise LayoutError(f"{where}{f.path}: unknown type {f.type}")
            if f.at + length > size:
                raise LayoutError(f"{where}{f.path} goes past the end")
            for k in range(f.at, f.at + length):
                if k in taken and f.type not in LISTS:
                    raise LayoutError(f"{where}{f.path} covers {k:#x}, already in {taken[k]}")
                taken.setdefault(k, f.path)
        if len({f.path for f in fields}) != len(fields):
            raise LayoutError(f"{where} two fields have the same name")

    for r in layout.records.values():
        check(r.fields, r.size, r.name + ".")
    check(layout.fields, DATA_END, "")
    if any(k in range(f.at, f.at + f.size(layout.records)) for f in layout.fields for c in CHECKSUMS for k in range(c, c + 4)):
        raise LayoutError("a field covers a checksum")
    at = 0
    for b in layout.blocks:
        if b.at != at:
            raise LayoutError(f"block {b.name} starts at {b.at:#x}, the one before ends at {at:#x}")
        at = b.at + b.size
    if at != SIZE:
        raise LayoutError(f"the blocks end at {at:#x}")


def _cpp_fields(name: str, fields: list[Field], layout: Layout) -> str:
    kinds = {"u8": "U8", "u16": "U16", "u32": "U32", "i8": "I8", "i16": "I16", "i32": "I32", "flags": "Flags",
             "text": "Text", "counts": "Counts", "words": "Words"}
    lines = [f"inline constexpr Field {name}[] = {{"]
    for f in fields:
        record = f"&kRecord_{f.type}" if f.type in layout.records else "nullptr"
        lines.append(f'    {{"{f.path}", {f.at:#06x}, Type::{kinds.get(f.type, "Record")}, {f.count}, {record}}},')
    return "\n".join(lines + ["};"])


def tables() -> str:
    layout = read_layout()
    out = ["// Generated by tools/ie3_layout.py from layout/ie3.tsv: do not edit.\n#pragma once\n",
           '#include "layout.h"\n', "#include <iterator>\n", "namespace game {\n"]
    for r in layout.records.values():
        out.append(_cpp_fields(f"kFields_{r.name}", r.fields, layout))
        out.append(f'inline constexpr Record kRecord_{r.name} = {{"{r.name}", {r.size:#x}, kFields_{r.name}, '
                   f"std::size(kFields_{r.name})}};\n")
    out.append(_cpp_fields("kFields", layout.fields, layout) + "\n")
    out.append("inline constexpr Block kBlocks[] = {")
    out += [f'    {{"{b.name}", {b.at:#06x}, {b.size:#x}}},' for b in layout.blocks]
    return "\n".join(out + ["};", "", "} // namespace game"]) + "\n"


def share(layout: Layout) -> dict[str, int]:
    """Bytes of the header, the summary and the data by how well they are known."""
    level = bytearray(DATA_END)

    def mark(fields: list[Field], base: int) -> None:
        for f in fields:
            if f.type in layout.records:
                r = layout.records[f.type]
                for i in range(f.count):
                    mark(r.fields, base + f.at + i * r.size)
            else:
                for k in range(base + f.at, base + f.at + f.size(layout.records)):
                    level[k] = max(level[k], 2 if f.confirmed else 1)
    mark(layout.fields, 0)
    for at in CHECKSUMS:
        level[at:at + 4] = b"\2" * 4
    return {"total": DATA_END, "confirmed": level.count(2), "guessed": level.count(1), "no name": level.count(0)}


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("command", choices=("gen", "check", "share"))
    command = ap.parse_args(argv).command
    try:
        if command == "share":
            s = share(read_layout())
            print("ie3: " + ", ".join(f"{k} {v} ({v / s['total']:.0%})" for k, v in s.items()))
        elif command == "gen":
            TABLES.write_text(tables(), encoding="utf-8", newline="\n")
        elif not TABLES.exists() or TABLES.read_text(encoding="utf-8") != tables():
            print(f"error: {TABLES.relative_to(ROOT)} is not up to date: run tools/ie3_layout.py gen")
            return 1
        return 0
    except LayoutError as e:
        print(f"error: {e}")
        return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
