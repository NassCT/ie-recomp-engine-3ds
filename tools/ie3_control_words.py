#!/usr/bin/env python3
"""Finds the pictures of Inazuma Eleven 3 that show the console's controls, and writes the table the
runtime knows them by (runtime/src/game/control_words_pictures.inc, docs/CONTROL-WORDS.md).

    python3 tools/ie3_control_words.py --dump dump/ie3.3ds dump/ie3-esit.3ds            # writes the table
    python3 tools/ie3_control_words.py --dump dump/ie3.3ds dump/ie3-esit.3ds --check    # is it up to date?

The table holds numbers only: a hash of each texture (the runtime's hash_bytes, over the bytes the game
gives the console), and where a control is in it. The round A, B, X, Y are found by their ring, one
colour and as wide as high, and told apart by a hash of the shape inside; the L and R of the tabs by a
hash of their shape. No picture and no shape of the game is in this file or in the table.

Needs numpy, and a dump of each edition of Team Ogre Attacks!: EN/FR/DE and EN/ES/IT.
"""
from __future__ import annotations

import argparse
import struct
import sys
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "runtime" / "src" / "game" / "control_words_pictures.inc"
TREE = "inazuma3_ogre"
FOLDERS = ("a_menu/", "a_game/", "a_event/", "a_common/", "a_title/", "a_data_replace/help_b/data/", "a_data_replace/demobg/data/")

# the round buttons: (width, height, crc32 of the shape's bits) -> the button
RINGS: dict[tuple[int, int, int], str] = {
    (18, 19, 0x745FBD1D): "A", (18, 19, 0x5E8DF616): "B", (18, 19, 0xB62CF80C): "Y", (18, 19, 0x2E7DE6A7): "X",
    (16, 17, 0xB3BC4DE8): "B", (18, 19, 0x6D407109): "X", (18, 19, 0xFDE46F6F): "A", (15, 15, 0x44FE39F3): "Y",
    (15, 15, 0x961ECB3D): "B", (18, 19, 0x444FCB79): "A", (16, 17, 0x36177BF2): "A", (18, 18, 0x404F71F5): "A",
    (15, 15, 0xF13AD757): "X", (18, 19, 0xDDD7249D): "Y", (17, 16, 0xE6A8A6FC): "X", (17, 17, 0xD5109D33): "X",
    (18, 19, 0xD99C168C): "Y", (15, 15, 0x3C923CC0): "X",
}
# the letters of the tabs
TABS: dict[tuple[int, int, int], str] = {
    (7, 9, 0xE6817739): "L", (7, 9, 0x0682FE42): "R", (7, 11, 0xAF211085): "L", (7, 11, 0x8A9CEE87): "R",
    (8, 11, 0x9AA7AB5D): "L", (6, 9, 0xDD675DAE): "L", (6, 9, 0x17D36D3B): "R", (6, 9, 0x1B7F550E): "R",
    (6, 9, 0x01331216): "L", (3, 7, 0xB75725EF): "L", (4, 7, 0x7AA49C1F): "R", (4, 6, 0xDDB8782F): "L",
    (4, 6, 0x002622C5): "R", (7, 11, 0xF57DB376): "L", (8, 11, 0xE48D95C6): "R",
}
RING_SIZES = sorted({(w, h) for w, h, _ in RINGS})
# the colours these letters are drawn in: on, chosen, off
TAB_INKS = ((16, 33, 74, 255), (24, 57, 115, 255), (8, 57, 132, 255), (255, 255, 255, 255))

# The tutorial cards (the part shown is 320 x 240, from the top left): file -> (card, page, pages)
CARDS = {
    "ie03o_tt10": ("Move", 1, 4), "ie03o_tt20": ("Pass", 2, 4), "ie03o_tt21": ("PassAndGo", 3, 4),
    "ie03o_tt22": ("Plan", 3, 3), "ie03o_tt23": ("Shoot", 2, 3), "ie03o_tt27": ("Force", 1, 4),
    "ie03o_tt28": ("Sprint", 2, 4), "ie03o_tt30": ("Special", 1, 6), "ie03o_tt31": ("TimeOut", 5, 5),
    "ie03o_tt39": ("RunSetting", 5, 5), "ie03o_tt54": ("Names", 4, 4), "ie03o_tt56": ("Names", 4, 4),
    "ie03o_tt80": ("Walk", 1, 5), "ie03o_tt81": ("Run", 2, 5), "ie03o_tt82": ("Talk", 3, 5),
    "ie03o_tt88": ("LongShot", 0, 0), "ie03o_tt91": ("Burst", 1, 2), "ie03o_mpd_m01": ("Announce", 0, 0),
}
# Messages, and one button, by the name of their texture: (what, x, y, w, h)
MESSAGES = {
    "ie03_command_msg_b01": [("CancelPass", 0, 80, 176, 16), ("Kick", 0, 112, 176, 16), ("Kick", 0, 128, 176, 16)],
    "ie03_slot_window_win_msg_slot01": [("Loading", 256, 0, 256, 64), ("Saving", 256, 64, 256, 64)],
    "ie03_menu_system_window_b03": [("RunButton", 68, 4, 184, 15)],
    # the ring of this one touches the edge of its button: rings() cannot tell it from the edge
    "ie03_menu_ranking_button_b01": [("A", 144, 7, 18, 19)],
}


def hash_bytes(b: bytes) -> int:
    """The runtime's hash_bytes (runtime/src/video/internal.h)."""
    mask = (1 << 64) - 1
    h, n = 0xCBF29CE484222325, len(b) // 8 * 8
    for (word,) in struct.iter_unpack("<Q", b[:n]):
        h = ((h ^ word) * 0x100000001B3) & mask
        h ^= h >> 29
    for c in b[n:]:
        h = ((h ^ c) * 0x100000001B3) & mask
    return h


def shape_key(rows) -> tuple[int, int, int]:
    """(width, height, crc32) of a shape given as rows of booleans."""
    bits = "".join("1" if p else "0" for row in rows for p in row)
    return len(rows[0]), len(rows), zlib.crc32(bits.encode())


def rings(p):
    """The round buttons of a picture (numpy, one number a pixel, 0 where it is transparent)."""
    import numpy as np

    high, wide = p.shape
    for w, h in RING_SIZES:
        if w > wide or h > high:
            continue
        def at(x, y):
            return p[y : high - h + 1 + y, x : wide - w + 1 + x]
        c = at(w // 2, 0)
        ok = (c != 0) & (at(w // 2, h - 1) == c) & (at(w // 2 - 1, 0) == c)
        for y in (h // 2, h // 2 - 1):
            ok &= (at(0, y) == c) & (at(w - 1, y) == c)
        for x, y in ((0, 0), (w - 1, 0), (0, h - 1), (w - 1, h - 1)):
            ok &= at(x, y) != c
        for y, x in np.argwhere(ok):
            letter = RINGS.get(shape_key((p[y : y + h, x : x + w] == c[y, x]).tolist()))
            if letter:
                yield letter, int(x), int(y), w, h


def shapes(on):
    """The connected shapes of a grid of booleans: (x, y, rows)."""
    high, wide = len(on), len(on[0]) if on else 0
    seen = set()
    for y0 in range(high):
        for x0 in range(wide):
            if not on[y0][x0] or (x0, y0) in seen:
                continue
            todo, points = [(x0, y0)], []
            seen.add((x0, y0))
            while todo:
                x, y = todo.pop()
                points.append((x, y))
                for i in range(max(0, x - 1), min(wide, x + 2)):
                    for j in range(max(0, y - 1), min(high, y + 2)):
                        if on[j][i] and (i, j) not in seen:
                            seen.add((i, j))
                            todo.append((i, j))
            left, top = min(x for x, _ in points), min(y for _, y in points)
            w, h = max(x for x, _ in points) - left + 1, max(y for _, y in points) - top + 1
            if w <= 12 and h <= 16:
                rows = [[False] * w for _ in range(h)]
                for x, y in points:
                    rows[y - top][x - left] = True
                yield left, top, rows


def tabs(p):
    for r, g, b, a in TAB_INKS:
        ink = p == (r << 24 | g << 16 | b << 8 | a)
        if ink.any():
            for x, y, rows in shapes(ink.tolist()):
                letter = TABS.get(shape_key(rows))
                if letter:
                    yield letter, x, y, len(rows[0]), len(rows)


def spots_of(name: str, stem: str, texture, pixels) -> list[tuple]:
    """What a texture shows: [(what, x, y, w, h, page, pages)]."""
    if stem in CARDS:
        what, page, pages = CARDS[stem]
        return [(what, 0, 0, 320, 240, page, pages)] if texture.width == 512 else []
    out = [(what, *place, 0, 0) for what, *place in MESSAGES.get(name, [])]
    if pixels is not None:
        out += sorted((*s, 0, 0) for s in set(rings(pixels)) | set(tabs(pixels)))
    return out


def find(dump: str) -> dict[int, list[tuple]]:
    import numpy as np

    import ie3_data as d
    import ie3_images as images

    _file, arc = d._open(dump)
    found: dict[int, list[tuple]] = {}
    seen: set[int] = set()
    for lang in d.languages(arc, TREE):
        for path in sorted(arc.files):
            base = f"{lang}/{TREE}/data_iz/"
            if not (path.startswith(base) and path.endswith(".arc") and path[len(base):].startswith(FOLDERS)):
                continue
            stem = Path(path).stem
            if path.find("/a_data_replace/") > 0 and stem not in CARDS:
                continue
            raw = arc.read(path)
            for t in images.ctpk_textures(raw):
                if t.width < 16 or t.fmt not in images.BPP:
                    continue
                data = raw[t.offset : t.offset + t.width * t.height * images.BPP[t.fmt]]
                h = hash_bytes(data)
                if h in seen:
                    continue
                seen.add(h)
                pixels = None
                if stem not in CARDS:
                    px = np.array(images.decode_texture(raw, t).px, dtype=np.uint32).reshape(t.height, t.width, 4)
                    pixels = np.where(px[..., 3] == 0, 0, px[..., 0] << 24 | px[..., 1] << 16 | px[..., 2] << 8 | px[..., 3])
                spots = spots_of(t.name.rsplit(".", 1)[0], stem, t, pixels)
                if spots:
                    found[h] = spots
    return found


def table(found: dict[int, list[tuple]]) -> str:
    """The table: the lists of places (each once), then the textures in the order of their hash."""
    places: list[tuple] = []
    first: dict[tuple, int] = {}
    rows = []
    for h in sorted(found):
        spots = tuple(found[h])
        if spots not in first:
            first[spots] = len(places)
            places += spots
        rows.append(f"    {{0x{h:016X}ull, {first[spots]}, {len(spots)}}},")
    lines = ["// Made by tools/ie3_control_words.py from a dump of the cartridge: where the pictures of the game show",
             "// a control. Numbers only (docs/CONTROL-WORDS.md).", "constexpr Spot kSpots[] = {"]
    lines += [f"    {{What::{w}, {x}, {y}, {ww}, {hh}, {page}, {pages}}}," for w, x, y, ww, hh, page, pages in places]
    lines += ["};", "constexpr Picture kPictures[] = {", *rows, "};", ""]
    return "\n".join(lines)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n", 1)[0])
    ap.add_argument("--dump", required=True, nargs="+", help="one dump of each edition: EN/FR/DE and EN/ES/IT")
    ap.add_argument("--check", action="store_true")
    args = ap.parse_args()
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    text = table({h: spots for dump in args.dump for h, spots in find(dump).items()})
    if args.check:
        same = OUT.read_text(encoding="utf-8") == text
        print("the table is up to date" if same else "the table differs from this dump")
        return 0 if same else 1
    OUT.write_text(text, encoding="utf-8", newline="\n")
    print(f"{OUT.name}: {text.count('ull,')} pictures, {text.count('What::')} places")
    return 0


if __name__ == "__main__":
    sys.exit(main())
