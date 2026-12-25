#!/usr/bin/env python3
# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
"""ie3_technique.py: the look of a special technique as pictures, and the pictures back as a mod.

    ie3_technique.py list   <rom>                                  # every technique: number, name, pictures
    ie3_technique.py export <rom> "The Dawn" <folder>              # its pictures, to change in any image editor
    ie3_technique.py colour <folder> <picture> <dark> <light>      # paints one picture with two colours (RRGGBB)
    ie3_technique.py build  <rom> <folder> <mod>                   # the mod, for <data>/mods/

`export` writes `effects/<n>/<picture>.png` (flames, trails, background: the textures of the technique's film),
`title.png` (the name shown during the film) and `technique.json`. Change "name" there to rename the technique:
its menu pictures and, unless `title.png` was drawn by hand, its film title are made again with the game's own
letters. `build` into a mod folder that already holds techniques adds this one to it: the effects of every
technique are in one file of the game, so two mods that change techniques cannot be used together.

Runs with Python alone. The mod holds data of the player's own cartridge: it is not for sharing (share the
folder's own drawings). Formats: docs/IE3-TECHNIQUES.md.
"""

from __future__ import annotations

import argparse
import json
import re
import struct
import sys
import tempfile
from collections import Counter
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import ie3_data
import ie3_images
from ie3_images import Image, Texture

EFFECTS = "data_iz/effect3d/eff"
TITLE = "data_iz/a_data_replace/3ddemo_technique/data/{tag}_3ddemo_tec_tc{n:03d}.arc"
OUTLINE = 2  # pixels of black around a film title's letters
LETTER_GAP, WORD_GAP = 2, 7


# ---------------------------------------------------------------------------
# LZ10 (the DS BIOS format, kept by the 3DS game for its packs)
# ---------------------------------------------------------------------------


def lz10_decompress(d: bytes) -> bytes:
    if len(d) < 4 or d[0] != 0x10:
        raise ValueError("not LZ10")
    size, out, at = int.from_bytes(d[1:4], "little"), bytearray(), 4
    try:
        while len(out) < size:
            flags = d[at]
            at += 1
            for bit in range(7, -1, -1):
                if len(out) >= size:
                    break
                if not flags >> bit & 1:
                    out.append(d[at])
                    at += 1
                    continue
                run, back = (d[at] >> 4) + 3, ((d[at] & 15) << 8 | d[at + 1]) + 1
                at += 2
                if back > len(out):
                    raise ValueError("LZ10: copy before the start")
                for _ in range(run):
                    out.append(out[-back])
    except IndexError:
        raise ValueError("LZ10: truncated") from None
    return bytes(out[:size])


def lz10_compress(d: bytes) -> bytes:
    """Greedy, never at distance 1 (as the game's own files)."""
    out, seen, at = bytearray(struct.pack("<I", 0x10 | len(d) << 8)), {}, 0
    while at < len(d):
        flags, group = 0, bytearray()
        for bit in range(7, -1, -1):
            if at >= len(d):
                break
            best, far = 0, 0
            for p in reversed(seen.get(d[at : at + 3], ())):
                if at - p > 0x1000:
                    break
                if at - p < 2:
                    continue
                n, cap = 3, min(18, len(d) - at)
                while n < cap and d[p + n] == d[at + n]:
                    n += 1
                if n > best:
                    best, far = n, at - p
                    if n == cap:
                        break
            if best:
                flags |= 1 << bit
                group += ((best - 3) << 12 | far - 1).to_bytes(2, "big")
            else:
                best = 1
                group.append(d[at])
            for k in range(at, min(at + best, len(d) - 2)):
                places = seen.setdefault(d[k : k + 3], [])
                places.append(k)
                if len(places) > 64:
                    del places[:32]
            at += best
        out.append(flags)
        out += group
    return bytes(out) + bytes(-len(out) % 4)


# ---------------------------------------------------------------------------
# Packs (`.pkh` index, `.pkb` body) and the textures of an effect
# ---------------------------------------------------------------------------


def read_pack(pkh: bytes, pkb: bytes) -> list[tuple[int, bytes]]:
    if pkh[:7] != b"PackNum":
        raise ValueError("not a PackNum index")
    return [(key, pkb[at : at + size]) for key, at, size in
            (struct.unpack_from("<III", pkh, p) for p in range(0x30, len(pkh) - 11, 12))]


def write_pack(pkh: bytes, entries: list[tuple[int, bytes]]) -> tuple[bytes, bytes]:
    index, body = bytearray(pkh), bytearray()
    largest = ie3_data._u32(pkh, 0x1C)
    for k, (key, data) in enumerate(entries):
        struct.pack_into("<III", index, 0x30 + 12 * k, key, len(body), len(data))
        body += data + bytes(-len(data) % 16)
        largest = max(largest, len(data) + -len(data) % 16)
    struct.pack_into("<I", index, 0x1C, largest)
    return bytes(index), bytes(body)


def effect_textures(d: bytes) -> list[Texture]:
    """The textures of the 3D model (CGFX) of an effect: image textures (`TXOB` 0x20000011) of one level."""
    out, at = [], 0
    while (at := d.find(b"TXOB", at)) >= 0:
        o, at = at, at + 4
        if o < 4 or o + 0x90 > len(d) or ie3_data._u32(d, o - 4) != 0x20000011:
            continue
        name = o + 8 + ie3_data._u32(d, o + 8)
        height, width, fmt = ie3_data._u32(d, o + 0x14), ie3_data._u32(d, o + 0x18), ie3_data._u32(d, o + 0x30)
        bpp = ie3_images.BPP.get(fmt)
        if bpp is None or name >= len(d) or not 8 <= width <= 1024 or not 8 <= height <= 1024 or width % 8 or height % 8:
            continue
        # the pixel block: height, width, size, where the pixels are (from that word)
        for p in range(o + 0x38, o + 0x84, 4):
            h, w, size, to = struct.unpack_from("<4I", d, p)
            if (h, w) == (height, width) and size >= w * h * bpp and p + 12 + to + size <= len(d):
                text = d[name : d.index(b"\0", name)].decode("ascii", "replace")
                out.append(Texture(text, fmt, w, h, p + 12 + to, size))
                break
    return out


def picture_name(t: Texture) -> str:
    """`eff104140_02` is the picture `02` of its film."""
    return re.sub(r"[^A-Za-z0-9_-]", "_", re.sub(r"^eff\d+_", "", t.name))


# ---------------------------------------------------------------------------
# The film title, with the letters of the game's own titles
# ---------------------------------------------------------------------------


def _ink(im: Image) -> set[tuple[int, int]]:
    return {(k % im.width, k // im.width) for k, p in enumerate(im.px) if p[3] > 128 and p[0] > 190}


def _letters(ink: set[tuple[int, int]]) -> list[set[tuple[int, int]]]:
    """The letters from left to right: the pixels that touch, with what stands above or below them (the dot of an i)."""
    left, parts = set(ink), []
    while left:
        part, todo = set(), [left.pop()]
        while todo:
            x, y = todo.pop()
            part.add((x, y))
            near = {(x + a, y + b) for a in (-1, 0, 1) for b in (-1, 0, 1)} & left
            left -= near
            todo += near
        parts.append(part)
    out: list[set[tuple[int, int]]] = []
    for part in sorted(parts, key=lambda p: (min(x for x, _ in p), -len(p))):
        a, b = min(x for x, _ in part), max(x for x, _ in part)
        if out and (min(b, max(x for x, _ in out[-1])) - max(a, min(x for x, _ in out[-1])) + 1) * 2 > min(
                b - a + 1, max(x for x, _ in out[-1]) - min(x for x, _ in out[-1]) + 1):
            out[-1] |= part
        else:
            out.append(part)
    return out


def title_letters(titles: list[tuple[str, Image]], wanted: str) -> dict[str, set[tuple[int, int]]]:
    """The letters of `wanted` (columns from 0) from titles whose letters all stand apart: the drawing seen most often
    of each, as long names are squeezed and a few titles are not written as in the tables."""
    seen: dict[str, Counter] = {}
    for name, im in titles:
        letters = name.replace(" ", "")
        if not set(letters) & set(wanted):
            continue
        parts = _letters(_ink(im))
        if len(parts) != len(letters):
            continue
        for c, part in zip(letters, parts):
            if c in wanted:
                a = min(x for x, _ in part)
                seen.setdefault(c, Counter())[frozenset((x - a, y) for x, y in part)] += 1
    return {c: set(drawings.most_common(1)[0][0]) for c, drawings in seen.items()}


def draw_title(text: str, letters: dict[str, set[tuple[int, int]]], width: int, height: int) -> Image | None:
    """White letters in a black outline; None when a letter is not known or the name is too long."""
    x, ink = OUTLINE + 6, set()
    for c in text:
        if c == " ":
            x += WORD_GAP
            continue
        if c not in letters:
            return None
        ink |= {(x + a, y) for a, y in letters[c]}
        x += 1 + max(a for a, _ in letters[c]) + LETTER_GAP
    if x + OUTLINE > width:
        return None
    im = Image(width, height)
    near = [(a, b) for a in range(-OUTLINE, OUTLINE + 1) for b in range(-OUTLINE, OUTLINE + 1) if a * a + b * b <= 5]
    for a, y in ink:
        for dx, dy in near:
            if 0 <= y + dy < height:
                im.put(a + dx, y + dy, (0, 0, 0, 255))
    for a, y in ink:
        im.put(a, y, (255, 255, 255, 255))
    return im


# ---------------------------------------------------------------------------
# One cartridge
# ---------------------------------------------------------------------------


class Source:
    def __init__(self, arc: ie3_data.B123):
        self.arc, self.tree = arc, ie3_data.default_tree(arc.rom.product)
        self.langs = ie3_data.languages(arc, self.tree)
        if not self.langs:
            raise SystemExit(f"no {self.tree} tables in this cartridge")
        self.tables = ie3_data.Tables.load(arc, "en" if "en" in self.langs else self.langs[0], self.tree)
        self.techniques = self.tables.export()["techniques"]

    def scene(self, technique: int) -> int:
        """The number of its film (`command.dat` 0x1C)."""
        return ie3_data._u32(self.tables.command, technique * 36 + 0x1C)

    def find(self, what: str) -> dict:
        found = [t for t in self.techniques if what == str(t["id"]) or what.casefold() == t["name"].casefold()]
        if not found:
            raise SystemExit(f"no technique is called {what!r}: see `list`")
        if len(found) > 1:
            raise SystemExit(f"several techniques are called {what!r}: give a number of {[t['id'] for t in found]}")
        return found[0]

    def title_path(self, lang: str, n: int) -> str:
        return f"{lang}/{self.tree}/" + TITLE.format(tag=ie3_images.tree_tag(self.tree), n=n)

    def title(self, lang: str, n: int) -> tuple[bytes, Texture, Image] | None:
        path = self.title_path(lang, n)
        if path not in self.arc.files:
            return None
        b = self.arc.read(path)
        t = ie3_images.ctpk_textures(b)[0]
        return b, t, ie3_images.decode_texture(b, t)

    def effects(self) -> tuple[bytes, bytes]:
        path = f"{self.tree}/{EFFECTS}"
        return self.arc.read(path + ".pkh"), self.arc.read(path + ".pkb")


def cmd_list(source: Source, args: argparse.Namespace) -> int:
    count: dict[int, int] = {}
    for key, _ in read_pack(*source.effects()):
        count[key // 100] = count.get(key // 100, 0) + 1
    for t in source.techniques:
        scene = source.scene(t["id"])
        if t["name"] and t["kind"] and scene:
            print(f"{t['id']:4}  {t['kind']:8} {t['element'] or '':6} film {scene:6}  {count.get(scene, 0)} effect(s)  {t['name']}")
    return 0


def cmd_export(source: Source, args: argparse.Namespace) -> int:
    t, folder = source.find(args.technique), Path(args.folder)
    if (folder / "technique.json").exists():
        raise SystemExit(f"{folder} already holds a technique: choose another folder")
    scene, pictures = source.scene(t["id"]), 0
    for key, stored in read_pack(*source.effects()):
        if key // 100 != scene:
            continue
        d = lz10_decompress(stored)
        for tex in effect_textures(d):
            for top in ("effects", "original"):
                out = folder / top / str(key % 100)
                out.mkdir(parents=True, exist_ok=True)
                ie3_images.write_png(out / f"{picture_name(tex)}.png", ie3_images.decode_texture(d, tex))
            pictures += 1
    if not pictures:
        raise SystemExit(f"{t['name']}: no picture found in its film")
    title = source.title(source.tables.lang, t["id"])
    if title:
        ie3_images.write_png(folder / "title.png", title[2])
    about = {"id": t["id"], "from": t["name"], "name": t["name"]}
    (folder / "technique.json").write_text(json.dumps(about, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(f"{t['name']}: {pictures} pictures in {folder}")
    return 0


def _colour(text: str) -> tuple[int, int, int]:
    text = text.lstrip("#")
    if len(text) != 6 or set(text.lower()) - set("0123456789abcdef"):
        raise SystemExit(f"{text!r} is not a colour: six digits as FFCC00")
    return tuple(bytes.fromhex(text))  # type: ignore[return-value]


def paint(im: Image, dark: tuple[int, int, int], light: tuple[int, int, int]) -> None:
    """The same drawing between two colours: the darkest pixel becomes `dark`, the brightest `light`."""
    def bright(p: tuple[int, int, int, int]) -> int:
        return 35 * p[0] + 45 * p[1] + 20 * p[2]

    shown = [bright(p) for p in im.px if p[3]]
    if not shown:
        return
    low, span = min(shown), max(max(shown) - min(shown), 1)
    for k, p in enumerate(im.px):
        if p[3]:
            t = (bright(p) - low) / span
            im.px[k] = (*(round(a + (b - a) * t) for a, b in zip(dark, light)), p[3])


def cmd_colour(args: argparse.Namespace) -> int:
    name = args.picture.replace("\\", "/").removesuffix(".png")
    paths = sorted((Path(args.folder) / "effects").glob(("*/" if "/" not in name else "") + name + ".png"))
    if not paths:
        raise SystemExit(f"no picture {name} in {args.folder}/effects")
    for path in paths:
        first = Path(args.folder) / "original" / path.parent.name / path.name  # so that painting twice is the same
        im = ie3_images.read_png(first if first.exists() else path)
        paint(im, _colour(args.dark), _colour(args.light))
        ie3_images.write_png(path, im)
        print(path)
    return 0


def _seen(im: Image) -> list[tuple[int, ...]]:
    """What the eye sees of a title: an editor may save other colours under transparent pixels."""
    return [(p[0] >> 3, p[1] >> 3, p[2] >> 3) if p[3] > 127 else () for p in im.px]


def cmd_build(source: Source, args: argparse.Namespace) -> int:
    folder, mod = Path(args.folder), Path(args.mod)
    about = json.loads((folder / "technique.json").read_text(encoding="utf-8-sig"))
    if not isinstance(about, dict) or not isinstance(about.get("id"), int) or not isinstance(about.get("name"), str):
        raise SystemExit("technique.json needs an id (number) and a name")
    n, name = about["id"], about["name"].strip()
    old = source.find(str(n))
    if mod.exists() and any(mod.iterdir()) and not (mod / "mod.ini").exists():
        raise SystemExit(f"{mod} is not a mod: choose an empty or new folder")

    files: dict[str, bytes | None] = {}  # archive path -> new content, None: the game's own again

    # the effects: the mod's own file when it already changes a technique
    base, changed = f"{source.tree}/{EFFECTS}", 0
    kept = [mod / "include" / f"{base}{e}" for e in (".pkh", ".pkb")]
    pkh, pkb = (kept[0].read_bytes(), kept[1].read_bytes()) if all(p.exists() for p in kept) else source.effects()
    entries = read_pack(pkh, pkb)
    originals = dict(read_pack(*source.effects()))
    for k, (key, _) in enumerate(entries):
        pictures = folder / "effects" / str(key % 100)
        if key // 100 != source.scene(n) or not pictures.is_dir():
            continue
        d, before = bytearray(lz10_decompress(originals[key])), changed
        for tex in effect_textures(bytes(d)):
            path = pictures / f"{picture_name(tex)}.png"
            if not path.exists():
                continue
            im = ie3_images.read_png(path)
            if im.px != ie3_images.decode_texture(bytes(d), tex).px:
                ie3_images.encode_texture(d, tex, im)
                changed += 1
        entries[k] = (key, lz10_compress(bytes(d)) if changed > before else originals[key])
    if changed or all(p.exists() for p in kept):
        for e, data in zip((".pkh", ".pkb"), write_pack(pkh, entries)):
            files[base + e] = data

    # the name in the tables and the menus, then the title of the film
    title = ie3_images.read_png(folder / "title.png") if (folder / "title.png").exists() else None
    first = source.title(source.tables.lang, n)
    drawn = title is not None and (first is None or _seen(title) != _seen(first[2]))
    renamed = bool(name) and name != old["name"]
    for lang in source.langs:
        path = ie3_data.table_path(lang, source.tree, "command.STR")
        held = mod / "include" / path
        tables = ie3_data.Tables.load(source.arc, lang, source.tree)
        for kind in ("command_technique", "command_technique_grey"):
            files[ie3_images.picture_path(lang, source.tree, kind, n)] = None
        files[source.title_path(lang, n)] = None
        if not renamed and not held.exists():
            continue
        strings = bytearray(held.read_bytes() if held.exists() else tables.strs)
        at = ie3_data._u16(tables.command, n * ie3_data.COMMAND + 0x18) * ie3_data.COMMAND_STR
        strings[at : at + ie3_data.COMMAND_STR] = tables.strs[at : at + ie3_data.COMMAND_STR]
        if renamed:
            edits = {"techniques": [{"id": n, "name": name}]}
            ie3_data.write_technique_name(tables.command, strings, edits["techniques"][0])
            with tempfile.TemporaryDirectory() as tmp:
                for rel in ie3_images.build_pictures(source.arc, tables, edits, Path(tmp)):
                    files[rel.removeprefix("include/")] = (Path(tmp) / rel).read_bytes()
        files[path] = bytes(strings) if bytes(strings) != tables.strs else None
    if renamed and not drawn and first is not None:
        titles = [(t["name"], got[2]) for t in source.techniques if t["name"] and set(t["name"]) & set(name)
                  and (got := source.title(source.tables.lang, t["id"]))]
        title = draw_title(name, title_letters(titles, name), first[2].width, first[2].height)
        if title is None:
            print(f"the film title stays {old['name']!r}: draw title.png yourself (a letter the game does not have, or too long)")
    if title is not None and (drawn or renamed):
        for lang in source.langs:
            if got := source.title(lang, n):
                b, tex, _ = got
                data = bytearray(b)
                ie3_images.encode_texture(data, tex, title, ie3_images.clear_colour(b, tex))
                files[source.title_path(lang, n)] = bytes(data)

    # nothing is written before everything is ready: an error leaves the mod as it was
    for path, content in files.items():
        out = mod / "include" / path
        if content is None:
            out.unlink(missing_ok=True)
        else:
            out.parent.mkdir(parents=True, exist_ok=True)
            out.write_bytes(content)
    mod.mkdir(parents=True, exist_ok=True)
    if not (mod / "mod.ini").exists():
        (mod / "mod.ini").write_text(f"[mod]\nname = {name}\nversion = 1.0\nauthor = {args.author}\n"
                                     f"description = {old['name']} becomes {name}\ngame = {source.arc.rom.product[-4:]}\n", encoding="utf-8")
    print(f"{name} (technique {n}, {old['name']} in the game): {changed} pictures changed, in {mod}")
    return 0


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    rom = "your own decrypted IE3 .3ds dump"
    sub.add_parser("list", help="every technique").add_argument("rom", help=rom)
    p = sub.add_parser("export", help="the pictures of a technique, in a new folder")
    p.add_argument("rom", help=rom)
    p.add_argument("technique", help="its number or its name")
    p.add_argument("folder")
    p = sub.add_parser("colour", help="paint one picture, as the game has it, between two colours")
    p.add_argument("folder")
    p.add_argument("picture", help="02 (in every effect) or 1/02 (in one)")
    p.add_argument("dark", help="colour of the darkest pixel, RRGGBB")
    p.add_argument("light", help="colour of the brightest pixel, RRGGBB")
    p = sub.add_parser("build", help="the mod")
    p.add_argument("rom", help=rom)
    p.add_argument("folder")
    p.add_argument("mod")
    p.add_argument("--author", default="me")
    args = ap.parse_args(argv)
    try:
        if args.cmd == "colour":
            return cmd_colour(args)
        f, arc = ie3_data._open(args.rom)
        with f:
            return {"list": cmd_list, "export": cmd_export, "build": cmd_build}[args.cmd](Source(arc), args)
    except (ValueError, KeyError, OSError) as e:
        raise SystemExit(f"{args.cmd}: {e}") from None


if __name__ == "__main__":
    sys.exit(main())
