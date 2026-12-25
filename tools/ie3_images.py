#!/usr/bin/env python3
# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
"""Inazuma Eleven 3's name pictures: export, re-import, and draw new names (roadmap 7.6).

Some screens of IE3 do not write a name with the font: they show a picture of it, made when the game was
built. The special techniques in the menus (`command_technique`: red, and grey when they cannot be used),
the teams on the versus screen (`vs_school_name`), the scoreboard (`score_school`) and the penalty screen
(`pk_school_name`). Renaming a technique in `command.STR` or a team in `team.pkb` (tools/ie3_data.py)
changes the text screens only; this tool draws the new name into the pictures too, in the same style
(the game's own font from the cartridge, the same colours, outline and shadow), and writes them in the
same mod (`include/<lang>/<tree>/data_iz/a_data_replace/<kind>/data/<file>.arc`, docs/MODS.md).

    ie3_images.py ls      <rom> [--lang en] [--kind command_technique]
    ie3_images.py export  <rom> <out dir> [--lang en] [--kind K] [names...]   (PNG, local work only)
    ie3_images.py import  <rom> <picture.png> <archive path> <mod dir>
    ie3_images.py names   <rom> <edits.json> <mod dir> [--lang en]           (the pictures of renamed
                                                                               techniques and teams)
    ie3_images.py draw    <rom> <kind> <id> <text> <out.png> [--lang en]      (preview one picture)

Formats (docs/IE3-IMAGES.md): each picture is an `ARCV` file holding a `CTPK` texture pack with one
texture (RGBA5551, PICA200 8x8 Morton tiles). The pictures and the font come from the player's own
cartridge; a mod made with this tool holds game data and is not for sharing.
"""

from __future__ import annotations

import argparse
import json
import struct
import sys
import unicodedata
import zlib
from dataclasses import dataclass
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import ie3_data  # noqa: E402

REPLACE = "data_iz/a_data_replace"

# kind -> (file name pattern, what the number is). `{tag}` is the tree's prefix (`ie03o` on Team Ogre
# Attacks!, `ie03` elsewhere), `{n:03d}` the technique id or the team's number (team.pkb 0x20).
KINDS = {
    "command_technique": ("{tag}_command_tec_bc{n:03d}.arc", "technique"),
    "command_technique_grey": ("{tag}_command_tec_bg{n:03d}.arc", "technique"),
    "vs_school_name": ("{tag}_vs_school_name_{n:03d}.arc", "team"),
    "score_school": ("{tag}_score_school_td{n:03d}.arc", "team"),
    "pk_school_name": ("{tag}_pk_school_name_t{n:03d}.arc", "team"),
}


def kind_dir(kind: str) -> str:
    return "command_technique" if kind.startswith("command_technique") else kind


def tree_tag(tree: str) -> str:
    return "ie03o" if tree.endswith("_ogre") else "ie03"


def picture_path(lang: str, tree: str, kind: str, n: int) -> str:
    name = KINDS[kind][0].format(tag=tree_tag(tree), n=n)
    return f"{lang}/{tree}/{REPLACE}/{kind_dir(kind)}/data/{name}"


# ---------------------------------------------------------------------------
# ARCV container and CTPK texture pack
# ---------------------------------------------------------------------------


def arcv_files(b: bytes) -> list[tuple[int, int]]:
    """(offset, size) of each file of an `ARCV` container."""
    if b[:4] != b"ARCV":
        raise ValueError("not an ARCV container")
    n = ie3_data._u32(b, 4)
    if 0x0C + n * 12 > len(b):
        raise ValueError("ARCV: truncated file table")
    out = []
    for k in range(n):
        off, size = struct.unpack_from("<II", b, 0x0C + k * 12)
        if off + size > len(b):
            raise ValueError("ARCV: a file runs past the end")
        out.append((off, size))
    return out


@dataclass
class Texture:
    name: str
    fmt: int
    width: int
    height: int
    offset: int  # of the texel data, in the ARCV file
    size: int


def ctpk_textures(b: bytes) -> list[Texture]:
    """The textures of every `CTPK` in an `ARCV` file (offsets relative to the ARCV file)."""
    out = []
    for base, size in arcv_files(b):
        c = b[base : base + size]
        if c[:4] != b"CTPK":
            continue
        count, tex = ie3_data._u16(c, 6), ie3_data._u32(c, 8)
        for t in range(count):
            no, sz, do, fmt, w, h = struct.unpack_from("<IIIIHH", c, 0x20 + t * 0x20)
            name = c[no : c.index(b"\0", no)].decode("ascii", "replace")
            if base + tex + do + sz > len(b):
                raise ValueError(f"CTPK {name}: texture runs past the end")
            out.append(Texture(name, fmt, w, h, base + tex + do, sz))
    return out


# PICA200 texel formats: 0 RGBA8, 1 RGB8, 2 RGBA5551, 3 RGB565, 4 RGBA4, 5 LA8, 7 L8, 8 A8, 9 LA4
BPP = {0: 4, 1: 3, 2: 2, 3: 2, 4: 2, 5: 2, 7: 1, 8: 1, 9: 1}

# position of texel k of an 8x8 tile (Morton order)
_MORTON = [
    (sum(((k >> (2 * i)) & 1) << i for i in range(3)), sum(((k >> (2 * i + 1)) & 1) << i for i in range(3)))
    for k in range(64)
]


_MORTON_INDEX = {m: k for k, m in enumerate(_MORTON)}


def _c5(v: int) -> int:
    return (v << 3) | (v >> 2)


def _c6(v: int) -> int:
    return (v << 2) | (v >> 4)


def decode_texel(fmt: int, raw: bytes) -> tuple[int, int, int, int]:
    if fmt == 0:
        a, b, g, r = raw
        return r, g, b, a
    if fmt == 1:
        b, g, r = raw
        return r, g, b, 255
    if fmt in (2, 3, 4):
        v = raw[0] | raw[1] << 8
        if fmt == 2:
            return _c5(v >> 11 & 31), _c5(v >> 6 & 31), _c5(v >> 1 & 31), 255 if v & 1 else 0
        if fmt == 3:
            return _c5(v >> 11 & 31), _c6(v >> 5 & 63), _c5(v & 31), 255
        return (v >> 12 & 15) * 17, (v >> 8 & 15) * 17, (v >> 4 & 15) * 17, (v & 15) * 17
    if fmt == 5:
        return raw[1], raw[1], raw[1], raw[0]
    if fmt == 7:
        return raw[0], raw[0], raw[0], 255
    if fmt == 8:
        return 255, 255, 255, raw[0]
    if fmt == 9:
        return (raw[0] >> 4) * 17, (raw[0] >> 4) * 17, (raw[0] >> 4) * 17, (raw[0] & 15) * 17
    raise ValueError(f"texture format {fmt} is not supported")


def encode_texel(fmt: int, p: tuple[int, int, int, int]) -> bytes:
    r, g, b, a = p
    if fmt == 0:
        return bytes((a, b, g, r))
    if fmt == 1:
        return bytes((b, g, r))
    if fmt == 2:
        v = (r >> 3) << 11 | (g >> 3) << 6 | (b >> 3) << 1 | (1 if a >= 128 else 0)
    elif fmt == 3:
        v = (r >> 3) << 11 | (g >> 2) << 5 | (b >> 3)
    elif fmt == 4:
        v = (r >> 4) << 12 | (g >> 4) << 8 | (b >> 4) << 4 | (a >> 4)
    elif fmt == 5:
        return bytes((a, (r * 77 + g * 150 + b * 29) >> 8))
    elif fmt == 7:
        return bytes(((r * 77 + g * 150 + b * 29) >> 8,))
    elif fmt == 8:
        return bytes((a,))
    elif fmt == 9:
        return bytes((((r * 77 + g * 150 + b * 29) >> 12) << 4 | a >> 4,))
    else:
        raise ValueError(f"texture format {fmt} is not supported")
    return struct.pack("<H", v)


class Image:
    """RGBA pixels, row by row from the top."""

    def __init__(self, width: int, height: int, px: list[tuple[int, int, int, int]] | None = None):
        self.width, self.height = width, height
        self.px = px if px is not None else [(0, 0, 0, 0)] * (width * height)

    def get(self, x: int, y: int) -> tuple[int, int, int, int]:
        return self.px[y * self.width + x]

    def put(self, x: int, y: int, p: tuple[int, int, int, int]) -> None:
        if 0 <= x < self.width and 0 <= y < self.height:
            self.px[y * self.width + x] = p


def decode_texture(b: bytes, t: Texture) -> Image:
    bpp = BPP.get(t.fmt)
    if bpp is None:
        raise ValueError(f"{t.name}: texture format {t.fmt} is not supported")
    if t.width % 8 or t.height % 8 or t.width * t.height * bpp > t.size:
        raise ValueError(f"{t.name}: unexpected texture size")
    im = Image(t.width, t.height)
    i = t.offset
    for ty in range(0, t.height, 8):
        for tx in range(0, t.width, 8):
            for x, y in _MORTON:
                im.px[(ty + y) * t.width + tx + x] = decode_texel(t.fmt, b[i : i + bpp])
                i += bpp
    return im


def encode_texture(b: bytearray, t: Texture, im: Image, clear: tuple[int, int, int, int] | None = None) -> None:
    """Writes `im` over texture `t` of the ARCV file `b`, in place (same size, same format). `clear` is
    the colour stored in the fully transparent texels (the original's, so filtering looks the same)."""
    if (im.width, im.height) != (t.width, t.height):
        raise ValueError(f"{t.name}: the picture must be {t.width}x{t.height}, not {im.width}x{im.height}")
    bpp = BPP.get(t.fmt)
    if bpp is None:
        raise ValueError(f"{t.name}: texture format {t.fmt} is not supported")
    i = t.offset
    for ty in range(0, t.height, 8):
        for tx in range(0, t.width, 8):
            for x, y in _MORTON:
                p = im.px[(ty + y) * t.width + tx + x]
                if clear is not None and p[3] == 0:
                    p = clear
                b[i : i + bpp] = encode_texel(t.fmt, p)
                i += bpp


def clear_colour(b: bytes, t: Texture) -> tuple[int, int, int, int] | None:
    """The colour the original keeps in its transparent texels (the most common one)."""
    seen: dict[tuple[int, int, int, int], int] = {}
    for p in decode_texture(b, t).px:
        if p[3] == 0:
            seen[p] = seen.get(p, 0) + 1
    return max(seen, key=lambda k: seen[k]) if seen else None


# ---------------------------------------------------------------------------
# PNG (no third-party module: the tool runs with Python alone)
# ---------------------------------------------------------------------------


def write_png(path: Path, im: Image) -> None:
    raw = bytearray()
    for y in range(im.height):
        raw.append(0)
        for p in im.px[y * im.width : (y + 1) * im.width]:
            raw += bytes(p)

    def chunk(kind: bytes, data: bytes) -> bytes:
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)

    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", im.width, im.height, 8, 6, 0, 0, 0))
                     + chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b""))


def read_png(path: Path) -> Image:
    """PNG of up to 8 bits a channel: grey, RGB, palette, grey+alpha or RGBA, not interlaced."""
    d = path.read_bytes()
    if d[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError(f"{path}: not a PNG")
    i, idat, plte, trns = 8, bytearray(), b"", b""
    w = h = depth = ctype = inter = 0
    while i + 8 <= len(d):
        n, kind = struct.unpack_from(">I4s", d, i)
        data = d[i + 8 : i + 8 + n]
        i += 12 + n
        if kind == b"IHDR":
            w, h, depth, ctype, _, _, inter = struct.unpack(">IIBBBBB", data)
        elif kind == b"PLTE":
            plte = data
        elif kind == b"tRNS":
            trns = data
        elif kind == b"IDAT":
            idat += data
        elif kind == b"IEND":
            break
    small = depth in (1, 2, 4) and ctype in (0, 3)  # several pixels in a byte
    if not (depth == 8 or small) or inter or ctype not in (0, 2, 3, 4, 6):
        raise ValueError(f"{path}: only non-interlaced PNGs of 8 bits or less a channel are read")
    ch = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[ctype]
    raw = zlib.decompress(bytes(idat))
    stride = (w * ch * depth + 7) // 8
    rows, prev, at = [], bytearray(stride), 0
    for _ in range(h):
        f, line = raw[at], bytearray(raw[at + 1 : at + 1 + stride])
        at += 1 + stride
        for x in range(stride):
            a = line[x - ch] if x >= ch else 0
            b, c = prev[x], prev[x - ch] if x >= ch else 0
            if f == 1:
                line[x] = (line[x] + a) & 255
            elif f == 2:
                line[x] = (line[x] + b) & 255
            elif f == 3:
                line[x] = (line[x] + ((a + b) >> 1)) & 255
            elif f == 4:
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                line[x] = (line[x] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        rows.append(line)
        prev = line
    if small:
        scale = 255 // ((1 << depth) - 1) if ctype == 0 else 1
        rows = [bytes((line[x * depth // 8] >> (8 - depth - x * depth % 8) & (1 << depth) - 1) * scale for x in range(w)) for line in rows]
    clear = None  # the colour a grey or RGB picture calls transparent
    if trns and ctype in (0, 2):
        clear = bytes(v * (scale if small else 1) & 255 for v in struct.unpack(f">{ch}H", trns[: 2 * ch]))
    px = []
    for line in rows:
        for x in range(w):
            v = line[x * ch : (x + 1) * ch]
            if ctype == 0:
                px.append((v[0], v[0], v[0], 0 if bytes(v) == clear else 255))
            elif ctype == 2:
                px.append((v[0], v[1], v[2], 0 if bytes(v) == clear else 255))
            elif ctype == 3:
                k = v[0]
                px.append((plte[3 * k], plte[3 * k + 1], plte[3 * k + 2], trns[k] if k < len(trns) else 255))
            elif ctype == 4:
                px.append((v[0], v[0], v[0], v[1]))
            else:
                px.append((v[0], v[1], v[2], v[3]))
    return Image(w, h, px)


# ---------------------------------------------------------------------------
# The game's font (BCFNT, A4 sheets) and the text drawn with it
# ---------------------------------------------------------------------------


class Font:
    """A `CFNT` font of the cartridge (`font/FONT8.bcfnt`, `font/FONT12.bcfnt`)."""

    def __init__(self, b: bytes):
        if b[:4] != b"CFNT":
            raise ValueError("not a BCFNT font")
        u16, u32 = ie3_data._u16, ie3_data._u32
        f = u16(b, 0x06)  # header size: FINF follows
        glyph_at, width_at, map_at = u32(b, f + 0x10) - 8, u32(b, f + 0x14) - 8, u32(b, f + 0x18) - 8
        t = glyph_at
        self.cell_w, self.cell_h, self.baseline = b[t + 8], b[t + 9], b[t + 10]
        sheet_size = u32(b, t + 12)
        sheets, fmt, self.cols, self.rows, sw, sh = struct.unpack_from("<HHHHHH", b, t + 16)
        data = u32(b, t + 28)
        if fmt != 0x0B:
            raise ValueError(f"font sheet format {fmt}: only A4 is read")
        self.sheet_w, self.sheet_h = sw, sh
        self.sheets = [b[data + s * sheet_size : data + (s + 1) * sheet_size] for s in range(sheets)]
        self.widths: dict[int, tuple[int, int, int]] = {}
        o, guard = width_at, 0
        while o > 0 and guard < 64:
            first, last, nxt = u16(b, o + 8), u16(b, o + 10), u32(b, o + 12)
            for i in range(first, last + 1):
                p = o + 16 + (i - first) * 3
                self.widths[i] = (struct.unpack_from("b", b, p)[0], b[p + 1], b[p + 2])
            o, guard = nxt - 8 if nxt else 0, guard + 1
        self.map: dict[int, int] = {}
        o, guard = map_at, 0
        while o > 0 and guard < 64:
            lo, hi, how, nxt = u16(b, o + 8), u16(b, o + 10), u16(b, o + 12), u32(b, o + 16)
            p = o + 20
            if how == 0:
                g = u16(b, p)
                for c in range(lo, hi + 1):
                    self.map[c] = g + c - lo
            elif how == 1:
                for c in range(lo, hi + 1):
                    g = u16(b, p + 2 * (c - lo))
                    if g != 0xFFFF:
                        self.map[c] = g
            else:
                for j in range(u16(b, p)):
                    self.map[u16(b, p + 2 + 4 * j)] = u16(b, p + 4 + 4 * j)
            o, guard = nxt - 8 if nxt else 0, guard + 1
        self._cache: dict[int, tuple[list[list[int]], int, int, int]] = {}

    def _alpha(self, sheet: int, x: int, y: int) -> int:
        tile = (y // 8) * (self.sheet_w // 8) + x // 8
        k = _MORTON_INDEX[(x % 8, y % 8)]
        v = self.sheets[sheet][(tile * 64 + k) >> 1]
        return (v >> 4) if k & 1 else (v & 15)

    def glyph(self, ch: str) -> tuple[list[list[int]], int, int, int] | None:
        """(alpha rows 0..15, left, glyph width, advance) of a letter, or None if the font has none."""
        g = self.map.get(ord(ch))
        if g is None:
            return None
        if g not in self._cache:
            per = self.cols * self.rows
            sheet, r = divmod(g, per)
            row, col = divmod(r, self.cols)
            x0, y0 = col * (self.cell_w + 1) + 1, row * (self.cell_h + 1) + 1  # cells keep a 1-pixel border
            left, gw, adv = self.widths.get(g, (0, self.cell_w, self.cell_w))
            rows = [[self._alpha(sheet, x0 + x, y0 + y) for x in range(gw)] for y in range(self.cell_h)]
            self._cache[g] = (rows, left, gw, adv)
        return self._cache[g]


# Accents the fonts lack (the game draws its accented letters another way): the bare letter, then a
# mark of a few pixels above it (below it for the cedilla), dx from the letter's middle, dy from its top.
MARKS = {
    "\u0301": [(0, -2), (1, -3)],  # acute
    "\u0300": [(0, -2), (-1, -3)],  # grave
    "\u0302": [(-1, -2), (0, -3), (1, -2)],  # circumflex
    "\u0308": [(-1, -2), (1, -2)],  # diaeresis
    "\u0303": [(-1, -2), (0, -3), (1, -2), (2, -3)],  # tilde
    "\u030a": [(0, -3), (-1, -2), (1, -2), (0, -1)],  # ring
}
CEDILLA = "\u0327"


def text_mask(font: Font, text: str, bold_x: int = 1, bold_y: int = 0, threshold: int = 8, tracking: int = 0,
              space: int = 0, tall: int = 0) -> tuple[int, int, set]:
    """The pixels of `text` (a set of (x, y)), its width and height: each letter's pixels at or above
    `threshold` (0..15), `tracking` more pixels between letters and `space` more for a space, stretched to
    `tall` pixels from the top of a capital to the baseline (nearest row; 0: as the font is), then made
    `bold_x`/`bold_y` pixels bolder to the right/down."""
    ink: set[tuple[int, int]] = set()
    x = 0
    fallback = font.glyph("?")
    for ch in text:
        parts = unicodedata.normalize("NFD", ch)
        base, marks = parts[0], parts[1:]
        g = font.glyph(base) or font.glyph(unicodedata.normalize("NFKC", base)[:1]) or fallback
        if g is None:
            continue
        rows, left, gw, adv = g
        mine = {(x + left + gx, gy) for gy, row in enumerate(rows) for gx, a in enumerate(row) if a >= threshold}
        if marks and mine:
            top = min(y for _, y in mine)
            bottom = max(y for _, y in mine)
            mid = x + left + gw // 2
            for m in marks:
                if m == CEDILLA:
                    mine |= {(mid, bottom + 1), (mid - 1, bottom + 2)}
                for dx, dy in MARKS.get(m, []):
                    mine.add((mid + dx, top + dy))
        ink |= mine
        x += adv + tracking + (space if base == " " else 0)
    if tall:
        cap = font.glyph("H")
        top = min((gy for gy, row in enumerate(cap[0]) if any(a >= threshold for a in row)), default=0) if cap else 0
        have = font.baseline - top + 1  # the baseline is the last row of a capital
        extra = tall - have
        if have > 0 and 0 < extra <= have:
            # the game's lettering is taller than the font: the first rows of the capitals (and of the
            # tall letters) are drawn twice, as its thick top bars are; the rest moves down
            def rows_of(py: int) -> list[int]:
                if py < top:
                    return [py]
                if py < top + extra:
                    return [top + 2 * (py - top), top + 2 * (py - top) + 1]
                return [py + extra]
            ink = {(px, ny) for px, py in ink for ny in rows_of(py)}
    for _ in range(bold_x):
        ink |= {(px + 1, py) for px, py in ink}
    for _ in range(bold_y):
        ink |= {(px, py + 1) for px, py in ink}
    return x + bold_x, font.cell_h + bold_y, ink


def squeeze(ink: set, width: int, target: int) -> set:
    """Narrows the text to `target` pixels (nearest column), as the game's own long names are."""
    if width <= target or target <= 0:
        return ink
    out = set()
    for x, y in ink:
        out.add((x * target // width, y))
    return out


# ---------------------------------------------------------------------------
# Styles: what the game's pictures look like (measured on the cartridge's own pictures)
# ---------------------------------------------------------------------------


@dataclass
class Style:
    font: str  # font/<font>.bcfnt
    bold_x: int
    bold_y: int
    outline: int  # pixels of outline around the letters (square)
    shadow: bool  # a shadow one pixel down and right of the letters
    align: str  # "left" or "center"
    tall: int = 0  # capital height (pixels) the font is stretched to
    tracking: int = 1  # pixels between letters, and more for a space:
    space: int = 2
    short: bool = False  # a name too wide keeps its first words (the penalty screen shows "Royal")
    threshold: int = 8  # a font pixel this opaque (0..15) is part of a letter


STYLES = {
    "command_technique": Style("FONT8", 1, 0, 2, True, "left", tall=8),
    "command_technique_grey": Style("FONT8", 1, 0, 2, True, "left", tall=8),
    "vs_school_name": Style("FONT12", 0, 0, 2, False, "center", tall=12, threshold=6),
    "score_school": Style("FONT8", 1, 0, 1, False, "center", tall=8),
    "pk_school_name": Style("FONT8", 1, 0, 1, False, "center", tall=8, short=True),
}


def _mask(font: Font, text: str, style: Style) -> tuple[int, int, set]:
    return text_mask(font, text, style.bold_x, style.bold_y, style.threshold, tracking=style.tracking,
                     space=style.space, tall=style.tall)


def _dilate(ink: set, r: int) -> set:
    out = set(ink)
    for x, y in ink:
        for dy in range(-r, r + 1):
            for dx in range(-r, r + 1):
                out.add((x + dx, y + dy))
    return out


@dataclass
class Look:
    """A picture read back: its colours by role, where the text sits, and what else is drawn (a badge)."""

    fill: tuple
    edge: tuple
    shadow: tuple | None
    box: tuple[int, int, int, int]  # left, top, right, bottom of the text (outline included)
    extra: list  # [(x, y, colour)] of the parts that are not the text (the combination badge)


def read_look(im: Image, style: Style) -> Look:
    opaque = [(x, y) for y in range(im.height) for x in range(im.width) if im.get(x, y)[3]]
    if not opaque:
        raise ValueError("an empty picture")
    count: dict = {}
    edge_count: dict = {}
    for x, y in opaque:
        p = im.get(x, y)
        count[p] = count.get(p, 0) + 1
        if any(not (0 <= x + dx < im.width and 0 <= y + dy < im.height) or im.get(x + dx, y + dy)[3] == 0
               for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1))):
            edge_count[p] = edge_count.get(p, 0) + 1
    edge = max(edge_count, key=lambda k: edge_count[k])
    inner = sorted((c for c in count if c != edge), key=lambda c: -count[c])
    shadow = None
    if style.shadow and len(inner) >= 2:
        # the shadow colour is the one whose pixels have letter colour up and to the left
        def score(c):
            return sum(1 for x, y in opaque if im.get(x, y) == c and x and y and im.get(x - 1, y - 1) not in (c, edge)
                       and im.get(x - 1, y - 1)[3])
        a, b = inner[0], inner[1]
        shadow = a if score(a) > score(b) else b
        fill = b if shadow == a else a
    else:
        fill = inner[0] if inner else edge
    roles = {fill, edge, shadow}
    # a badge (the blue « C » of some techniques): the pixels of other colours and their outline
    badge = {(x, y) for x, y in opaque if im.get(x, y) not in roles}
    badge |= {(x + dx, y + dy) for x, y in badge for dx in (-1, 0, 1) for dy in (-1, 0, 1)
              if 0 <= x + dx < im.width and 0 <= y + dy < im.height and im.get(x + dx, y + dy) == edge}
    extra = [(x, y, im.get(x, y)) for x, y in sorted(badge)]
    text = {xy for xy in opaque if xy not in badge} or set(opaque)
    xs, ys = [x for x, _ in text], [y for _, y in text]
    return Look(fill, edge, shadow, (min(xs), min(ys), max(xs), max(ys)), extra)


def draw_text(font: Font, text: str, style: Style, look: Look, width: int, height: int, max_w: int,
              offset: tuple[int, int]) -> Image:
    """The picture of `text`: letters, shadow, outline, laid out as `look` says."""
    pad = max(style.outline, 1 if style.shadow else 0)  # what the outline and shadow add on the right
    room = max_w - style.outline - pad

    def measure(t: str) -> tuple[int, set]:
        _, _, ink = _mask(font, t, style)
        if not ink:
            return 0, ink
        x0 = min(x for x, _ in ink)
        ink = {(x - x0, y) for x, y in ink}
        return max(x for x, _ in ink) + 1, ink

    w, ink = measure(text)
    if style.short and w > room:
        words = text.split()
        for k in range(len(words) - 1, 0, -1):
            w2, ink2 = measure(" ".join(words[:k]))
            if w2 <= room:
                w, ink = w2, ink2
                break
        else:
            if len(words) > 1:
                w, ink = measure(words[0])
    if w > room:
        ink = squeeze(ink, w, room)
        w = room
    shadow = {(x + 1, y + 1) for x, y in ink} if style.shadow else set()
    edge = _dilate(ink, style.outline)
    full_w = w + style.outline + pad
    left, top, right, _ = look.box
    if style.align == "left":
        ox = left + style.outline
    else:
        ox = (left + right + 1) // 2 - full_w // 2 + style.outline
    ox, oy = ox + offset[0], offset[1]
    im = Image(width, height)
    for layer, colour in ((edge, look.edge), (shadow, look.shadow), (ink, look.fill)):
        if colour is None:
            continue
        for x, y in layer:
            im.put(x + ox, y + oy, colour)
    if look.extra:
        dx = (ox + w - 1 + pad) - right
        for x, y, c in look.extra:
            im.put(x + dx, y, c)
    return im


def ink_top(font: Font, text: str, style: Style) -> int:
    _, _, ink = _mask(font, text, style)
    return min((y for _, y in ink), default=0)


# ---------------------------------------------------------------------------
# One cartridge: the pictures, the fonts, and new names drawn into them
# ---------------------------------------------------------------------------


class Pictures:
    def __init__(self, arc: ie3_data.B123, lang: str, tree: str):
        self.arc, self.lang, self.tree = arc, lang, tree
        self._fonts: dict[str, Font] = {}
        self._room: dict[str, int] = {}

    def font(self, name: str) -> Font:
        if name not in self._fonts:
            self._fonts[name] = Font(self.arc.read(f"font/{name}.bcfnt"))
        return self._fonts[name]

    def path(self, kind: str, n: int) -> str:
        return picture_path(self.lang, self.tree, kind, n)

    def has(self, kind: str, n: int) -> bool:
        return self.path(kind, n) in self.arc.files

    def room(self, kind: str) -> int:
        """The widest text of this kind among the cartridge's own pictures: how wide a new name may be."""
        if kind not in self._room:
            prefix = f"{self.lang}/{self.tree}/{REPLACE}/{kind_dir(kind)}/data/"
            stem = KINDS[kind][0].split("{n")[0].format(tag=tree_tag(self.tree))
            widest = 0
            for p in self.arc.files:
                if p.startswith(prefix) and p[len(prefix):].startswith(stem):
                    b = self.arc.read(p)
                    t = ctpk_textures(b)[0]
                    im = decode_texture(b, t)
                    xs = [i % im.width for i, px in enumerate(im.px) if px[3]]
                    if xs:
                        widest = max(widest, max(xs) - min(xs) + 1)
            self._room[kind] = widest
        return self._room[kind]

    def render(self, kind: str, n: int, new_name: str, old_name: str) -> tuple[bytes, Image]:
        """The picture file of `kind` number `n` with `new_name` drawn in place of `old_name`."""
        path = self.path(kind, n)
        b = bytearray(self.arc.read(path))
        t = ctpk_textures(b)[0]
        before = decode_texture(b, t)
        style = STYLES[kind]
        look = read_look(before, style)
        font = self.font(style.font)
        new_text, old_text = new_name.strip(), old_name.strip()  # as tools/ie3_data.py reads them
        # vertical place: the old name's letters drawn by us sit where the picture's letters are
        top = look.box[1] + style.outline - ink_top(font, old_text or "A", style)
        # as wide as the game's widest name of this kind (the menus show no more of the picture), less
        # what a badge takes
        max_w = self.room(kind)
        if look.extra:
            max_w -= max(x for x, _, _ in look.extra) - look.box[2]
        max_w = min(max_w, t.width - look.box[0] if style.align == "left" else t.width)
        im = draw_text(font, new_text, style, look, t.width, t.height, max_w, (0, top))
        encode_texture(b, t, im, clear_colour(bytes(b), t))
        return bytes(b), im


def name_edits(base: ie3_data.Tables, edits: dict) -> list[tuple[str, int, str, str]]:
    """(kind, number, new name, old name) of every picture a JSON of changes needs redrawn."""
    data = base.export()
    techs = {t["id"]: t for t in data["techniques"]}
    teams = {t["id"]: t for t in data["teams"]}
    out = []
    for e in edits.get("techniques", []):
        t = techs.get(int(e.get("id", -1)))
        if t and "name" in e and e["name"] != t["name"]:
            for kind in ("command_technique", "command_technique_grey"):
                out.append((kind, t["id"], e["name"], t["name"]))
    for e in edits.get("teams", []):
        t = teams.get(int(e.get("id", -1)))
        if t and "name" in e and e["name"] != t["name"]:
            for kind in ("vs_school_name", "score_school", "pk_school_name"):
                out.append((kind, t["number"], e["name"], t["name"]))
    return out


def build_pictures(arc: ie3_data.B123, base: ie3_data.Tables, edits: dict, mod_dir: Path) -> list[str]:
    """Writes the pictures of the renamed techniques and teams into the mod; returns the files written."""
    pics = Pictures(arc, base.lang, base.tree)
    written = []
    for kind, n, new, old in name_edits(base, edits):
        if not pics.has(kind, n):
            continue
        data, _ = pics.render(kind, n, new, old)
        rel = Path("include") / pics.path(kind, n)
        out = mod_dir / rel
        out.parent.mkdir(parents=True, exist_ok=True)
        out.write_bytes(data)
        written.append(rel.as_posix())
    return written


# ---------------------------------------------------------------------------
# Command line
# ---------------------------------------------------------------------------


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0], formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)

    def common(p: argparse.ArgumentParser) -> None:
        p.add_argument("rom", help="your own decrypted IE3 .3ds dump")
        p.add_argument("--lang", choices=ie3_data.LANGS, help="language (default: en if there)")
        p.add_argument("--tree", choices=ie3_data.TREES, help="game tree (default: the cartridge's own)")

    p = sub.add_parser("ls", help="list the name pictures")
    common(p)
    p.add_argument("--kind", choices=sorted({kind_dir(k) for k in KINDS}))
    p = sub.add_parser("export", help="pictures as PNG (local work only)")
    common(p)
    p.add_argument("out")
    p.add_argument("--kind", choices=sorted({kind_dir(k) for k in KINDS}))
    p.add_argument("names", nargs="*", help="archive paths (default: every picture of the kind)")
    p = sub.add_parser("import", help="a PNG back into its picture, as a mod")
    common(p)
    p.add_argument("png")
    p.add_argument("path", help="archive path of the picture, as `ls` gives it")
    p.add_argument("mod")
    p = sub.add_parser("names", help="draw the renamed techniques and teams of a JSON of changes")
    common(p)
    p.add_argument("edits")
    p.add_argument("mod")
    p = sub.add_parser("draw", help="preview one picture with a new name")
    common(p)
    p.add_argument("kind", choices=sorted(KINDS))
    p.add_argument("id", type=int, help="technique id, or team id (team.pkb record)")
    p.add_argument("text")
    p.add_argument("out")
    a = ap.parse_args(argv)

    f, arc = ie3_data._open(a.rom)
    with f:
        tree = a.tree or ie3_data.default_tree(arc.rom.product)
        langs = ie3_data.languages(arc, tree)
        if not langs:
            raise SystemExit(f"no {tree} tables in this cartridge")
        lang = a.lang or ("en" if "en" in langs else langs[0])
        if a.cmd in ("ls", "export"):
            prefix = f"{lang}/{tree}/{REPLACE}/"
            kinds = [a.kind] if a.kind else sorted({kind_dir(k) for k in KINDS})
            paths = a.names if a.cmd == "export" and a.names else sorted(
                p for p in arc.files if any(p.startswith(f"{prefix}{k}/data/") for k in kinds))
            if a.cmd == "ls":
                print("\n".join(paths))
                return 0
            out = Path(a.out)
            out.mkdir(parents=True, exist_ok=True)
            for p in paths:
                b = arc.read(p)
                for t in ctpk_textures(b):
                    write_png(out / (Path(p).stem + ".png"), decode_texture(b, t))
            print(f"{len(paths)} pictures -> {out}")
            return 0
        if a.cmd == "import":
            b = bytearray(arc.read(a.path))
            t = ctpk_textures(b)[0]
            encode_texture(b, t, read_png(Path(a.png)), clear_colour(bytes(b), t))
            out = Path(a.mod) / "include" / a.path
            out.parent.mkdir(parents=True, exist_ok=True)
            out.write_bytes(bytes(b))
            print(out)
            return 0
        if a.cmd == "draw":
            base = ie3_data.Tables.load(arc, lang, tree).export()
            if KINDS[a.kind][1] == "technique":
                n, old = a.id, base["techniques"][a.id]["name"]
            else:
                n, old = base["teams"][a.id]["number"], base["teams"][a.id]["name"]
            _, im = Pictures(arc, lang, tree).render(a.kind, n, a.text, old)
            write_png(Path(a.out), im)
            print(a.out)
            return 0
        edits = json.loads(Path(a.edits).read_text(encoding="utf-8"))
        written = []
        for each in [a.lang] if a.lang else langs:
            written += build_pictures(arc, ie3_data.Tables.load(arc, each, tree), edits, Path(a.mod))
        print("\n".join(written) or "no picture to draw")
        return 0


if __name__ == "__main__":
    sys.exit(main())
