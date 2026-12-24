#!/usr/bin/env python3
"""Read and change Inazuma Eleven 3's game tables (roadmap 7.6, 4.1, 4.3: what ie1_data and
ie2_data do for the DS games, IE3 gets).

The tables live in the cartridge's RomFS, inside `archive_op.fa` (a Level-5 `B123` archive;
`archive_bp.fa`, `archive_sp.fa`… in the other editions),
per language and per game tree: `<lang>/<tree>/data_iz/logic/<table>`. This tool reads them
straight from the player's own `.3ds` dump (decrypted, "NoCrypto"), without unpacking the
1 GB archive, and writes a mod the 3DS engine loads (`include/<archive path>`, docs/MODS.md):

    ie3_data.py ls        <rom> [--lang en] [--tree inazuma3_ogre]
    ie3_data.py extract   <rom> <out dir> [names...]     (local work only)
    ie3_data.py export    <rom> <out.json>
    ie3_data.py apply     <rom> <edits.json> <mod dir> [--no-pictures]
    ie3_data.py randomize <rom> <mod dir> --seed N [--no-elements] [--no-techniques] [--no-stats] [--no-power]

The tree defaults to the cartridge's own (Team Ogre Attacks!: `inazuma3_ogre`); `apply` and
`randomize` write every language of the cartridge unless `--lang` names one.

The JSON holds the players (`unitbase.dat`: names, position, element, sex, curve; and
`unitstat.dat`: FP, TP, stats, special techniques, see docs/IE3-DATA.md) and the special
techniques (`command.dat`: kind, TP cost, power, element; name from `command.STR`) and the
teams (`team.pkb`: name, formation, kit, captain, boots, gloves, players and shirt numbers).
`apply` writes back only the fields given; every other byte stays as the cartridge has it. A renamed
technique or team is also drawn into the pictures some screens show instead of text (tools/ie3_images.py).
The mod is made from the player's own cartridge: it holds game data and is not for sharing.
"""

from __future__ import annotations

import argparse
import json
import random
import struct
import sys
import zlib
from dataclasses import dataclass
from pathlib import Path
from typing import BinaryIO

MEDIA = 0x200
ARCHIVE = "archive_op.fa"
LOGIC = "data_iz/logic"
TREES = ("inazuma3_ogre", "inazuma3")
LANGS = ("en", "fr", "de", "es", "it")

# ---------------------------------------------------------------------------
# Cartridge: NCSD -> NCCH (partition 0) -> RomFS (IVFC level 3)
# ---------------------------------------------------------------------------


def _u16(d: bytes, o: int) -> int:
    return struct.unpack_from("<H", d, o)[0]


def _u32(d: bytes, o: int) -> int:
    return struct.unpack_from("<I", d, o)[0]


def _u64(d: bytes, o: int) -> int:
    return struct.unpack_from("<Q", d, o)[0]


class RomFs:
    """The RomFS of a decrypted `.3ds` (or `.cci`) dump, read on demand."""

    def __init__(self, f: BinaryIO):
        self.f = f
        head = self._read(0, 0x200)
        ncch = 0
        if head[0x100:0x104] == b"NCSD":
            ncch = _u32(head, 0x120) * MEDIA
            head = self._read(ncch, 0x200)
        if head[0x100:0x104] != b"NCCH":
            raise ValueError("not a 3DS cartridge dump (no NCSD/NCCH header)")
        if not head[0x18F] & 0x4:
            raise ValueError("the cartridge dump is encrypted: a decrypted dump is needed")
        self.product = head[0x150:0x160].split(b"\0", 1)[0].decode("ascii", "replace")
        romfs = ncch + _u32(head, 0x1B0) * MEDIA
        if _u32(head, 0x1B4) == 0:
            raise ValueError("the cartridge has no RomFS")
        ivfc = self._read(romfs, 0x60)
        if ivfc[:4] != b"IVFC":
            raise ValueError("RomFS missing IVFC magic")
        block = 1 << _u32(ivfc, 0x4C)
        l3 = romfs + -(-(0x60 + _u32(ivfc, 0x08)) // block) * block
        h = self._read(l3, 0x28)
        dmeta = self._read(l3 + _u32(h, 0x0C), _u32(h, 0x10))
        fmeta = self._read(l3 + _u32(h, 0x1C), _u32(h, 0x20))
        data = l3 + _u32(h, 0x24)
        self.files: dict[str, tuple[int, int]] = {}

        def name(meta: bytes, at: int, n: int) -> str:
            return meta[at : at + n].decode("utf-16-le")

        def walk(d: int, path: str, depth: int) -> None:
            if depth > 64:
                raise ValueError("RomFS directory tree too deep")
            fi = _u32(dmeta, d + 0x0C)
            while fi != 0xFFFFFFFF:
                n = name(fmeta, fi + 0x20, _u32(fmeta, fi + 0x1C))
                self.files[path + n] = (data + _u64(fmeta, fi + 0x08), _u64(fmeta, fi + 0x10))
                fi = _u32(fmeta, fi + 0x04)
            c = _u32(dmeta, d + 0x08)
            while c != 0xFFFFFFFF:
                walk(c, path + name(dmeta, c + 0x18, _u32(dmeta, c + 0x14)) + "/", depth + 1)
                c = _u32(dmeta, c + 0x04)

        walk(0, "", 0)

    def _read(self, off: int, n: int) -> bytes:
        self.f.seek(off)
        b = self.f.read(n)
        if len(b) != n:
            raise ValueError("the cartridge dump is truncated")
        return b

    def open(self, path: str) -> tuple[int, int]:
        if path not in self.files:
            raise KeyError(f"{path}: not in the RomFS")
        return self.files[path]


# ---------------------------------------------------------------------------
# Level-5 B123 archive (docs/MODS.md, "Level-5 archives")
# ---------------------------------------------------------------------------


def sszl_decompress(d: bytes) -> bytes:
    """`SSZL` files: LZSS, a 4,096-byte ring starting at 0xFEE (docs/MODS.md)."""
    size = _u32(d, 0x0C) if len(d) >= 0x10 else 0
    out = bytearray()
    ring = bytearray(4096)
    r = 0xFEE
    i = 0x10
    while i < len(d) and len(out) < size:
        flags = d[i]
        i += 1
        for bit in range(8):
            if i >= len(d) or len(out) >= size:
                break
            if flags & (1 << bit):
                b = d[i]
                i += 1
                out.append(b)
                ring[r] = b
                r = (r + 1) & 0xFFF
            else:
                if i + 1 >= len(d):
                    break
                lo, hi = d[i], d[i + 1]
                i += 2
                off = lo | ((hi & 0xF0) << 4)
                n = (hi & 0x0F) + 3
                for k in range(n):
                    b = ring[(off + k) & 0xFFF]
                    out.append(b)
                    ring[r] = b
                    r = (r + 1) & 0xFFF
    return bytes(out)


def archive_name(rom: RomFs) -> str:
    """The archive at the root of the RomFS: each edition calls its own `archive_<edition><languages>.fa`."""
    return next((n for n in sorted(rom.files) if n.startswith("archive_") and n.endswith(".fa")), ARCHIVE)


class B123:
    """The file index of a `B123` archive stored in the RomFS at `base`."""

    def __init__(self, rom: RomFs, path: str | None = None):
        self.rom = rom
        self.path = path = path or archive_name(rom)
        self.base, self.size = rom.open(path)
        h = rom._read(self.base, 0x48)
        if h[:4] != b"B123":
            raise ValueError(f"{path}: not a Level-5 B123 archive")
        dirs_off, files_off, names_off, data_off = _u32(h, 4), _u32(h, 0x0C), _u32(h, 0x10), _u32(h, 0x14)
        ndirs, nfiles = _u16(h, 0x18), _u32(h, 0x1C)
        dirs = rom._read(self.base + dirs_off, ndirs * 24)
        files = rom._read(self.base + files_off, nfiles * 16)
        names = rom._read(self.base + names_off, data_off - names_off)

        def cstr(at: int) -> str:
            end = names.index(b"\0", at)
            return names[at:end].decode("latin-1")

        self.data = data_off
        self.files: dict[str, tuple[int, int]] = {}
        for k in range(ndirs):
            d = dirs[k * 24 : (k + 1) * 24]
            count, first, fnames, dname = _u16(d, 4), _u32(d, 0x0C), _u32(d, 8), _u32(d, 0x14)
            dir_name = cstr(dname)
            for j in range(first, first + count):
                e = files[j * 16 : (j + 1) * 16]
                self.files[dir_name + cstr(fnames + _u32(e, 4))] = (_u32(e, 8), _u32(e, 12))

    def read(self, path: str) -> bytes:
        if path not in self.files:
            raise KeyError(f"{path}: not in {self.path}")
        off, size = self.files[path]
        raw = self.rom._read(self.base + self.data + off, size)
        return sszl_decompress(raw) if raw[:4] == b"SSZL" else raw


def default_tree(product: str) -> str:
    """Team Ogre Attacks! (`AXGP`, `AXGZ`) plays the `inazuma3_ogre` tree; the others `inazuma3`."""
    return TREES[0] if product.endswith(("AXGP", "AXGZ")) else TREES[1]


def languages(arc: "B123", tree: str) -> list[str]:
    """The languages that have this tree's player table, in the usual order."""
    return [lang for lang in LANGS if table_path(lang, tree, "unitbase.dat") in arc.files]


def table_path(lang: str, tree: str, name: str) -> str:
    return f"{lang}/{tree}/{LOGIC}/{name}"


# ---------------------------------------------------------------------------
# Tables (docs/IE3-DATA.md)
# ---------------------------------------------------------------------------

UNIT = 104  # unitbase.dat record
NAME_LEN, SHORT_OFF, SHORT_LEN = 28, 0x1C, 16
CURVE_OFF, SEX_OFF, POS_OFF, ELEM_OFF = 0x4C, 0x5A, 0x5D, 0x62
POSITIONS = {2: "GK", 4: "DF", 6: "MF", 8: "FW"}
ELEMENTS = {1: "wind", 2: "wood", 3: "fire", 4: "earth"}
COMMAND = 36  # command.dat record
COMMAND_STR = 32  # command.STR record
KINDS = {5: "dribble", 6: "block", 7: "shoot", 8: "catch", 9: "skill"}

# The game's letters (as the launcher's save and data editors): ASCII, with 0x7B for `ß`; the
# European letters at 0xA1..0xDF (bytes Shift-JIS keeps for half-width katakana; the cartridge's
# `font/CodeTable.bin` pairs them); anything else as a 2-byte Shift-JIS letter (`’` is 0x81 0x66).
EU_HIGH = "ÙÚÛÜ¿ÍÏÐÑÒÓÔÕÖØ\0àáâãäœæçèéêëìíîïðñòóôõö„ùúûüý€ÿÀÁÂÃÄŒÆÇÈÉÊËÌÎÝ¡"
assert len(EU_HIGH) == 63


def dec_name(raw: bytes) -> str:
    raw = raw.split(b"\0", 1)[0]
    out, i = [], 0
    while i < len(raw):
        b = raw[i]
        if b == 0x7B:
            out.append("ß")
        elif b < 0x80:
            out.append(chr(b))
        elif 0xA1 <= b <= 0xDF:
            out.append(EU_HIGH[b - 0xA1].strip("\0"))
        elif (0x81 <= b <= 0x9F or 0xE0 <= b <= 0xFC) and i + 1 < len(raw):
            ch = raw[i : i + 2].decode("cp932", "replace")
            out.append(chr(ord(ch) - 0xFEE0) if "\uff01" <= ch <= "\uff5e" else " " if ch == "\u3000" else ch)
            i += 1
        else:
            out.append("\ufffd")
        i += 1
    return "".join(out)


def enc_name(text: str, size: int) -> bytes:
    raw = bytearray()
    for ch in text:
        if ch == "ß":
            raw.append(0x7B)
        elif ch == "{":
            raw += b"\x81\x6f"
        elif 0x20 <= ord(ch) <= 0x7E:
            raw.append(ord(ch))
        elif ch != "\0" and ch in EU_HIGH:
            raw.append(0xA1 + EU_HIGH.index(ch))
        else:
            try:
                two = ch.encode("cp932")
            except UnicodeEncodeError:
                two = b""
            if len(two) != 2 or ch.isspace() or not ch.isprintable():
                raise ValueError(f"{text!r}: {ch!r} is not one of the game's letters")
            raw += two
    if len(raw) >= size:
        raise ValueError(f"{text!r}: longer than {size - 1} letters")
    return bytes(raw)


def _inv(d: dict[int, str]) -> dict[str, int]:
    return {v: k for k, v in d.items()}


# unitstat.dat: 72 bytes a player, same order as unitbase.dat. Each byte is stored hidden, as
# item.dat's names are: stored = rotl2(value) ^ 0xAD (so a zero reads 0xAD), and the fields sit at
# scattered offsets. Worked out from the English, French and German cartridge, each stat checked
# on the game's own status screen (docs/IE3-DATA.md).
STAT = 72


def stat_byte(raw: int) -> int:
    v = raw ^ 0xAD
    return ((v >> 2) | (v << 6)) & 0xFF


def stat_raw(value: int) -> int:
    v = value & 0xFF
    return (((v << 2) | (v >> 6)) & 0xFF) ^ 0xAD


# name -> offset of the byte (all one byte; the bytes between are zero high bytes).
STAT_FIELDS: dict[str, int] = {
    "fp": 1, "fp99": 5, "tp": 3, "tp99": 9,
    "kick": 15, "kick99": 16,
    "body": 29, "body99": 10,
    "control": 25, "control99": 32,
    "guard": 27, "guard99": 18,
    "speed": 35, "speed99": 30,
    "stamina": 41, "stamina99": 42,
    "guts": 37, "guts99": 38,
}
# The growth curve (1 to 5) of each: the row of status_up.dat that says how much of the way from
# the level 1 value to the level 99 one is done at each level (docs/IE3-DATA.md).
STAT_CURVES: dict[str, int] = {
    "fp": 11, "tp": 7, "kick": 17, "body": 21, "control": 31, "guard": 23, "speed": 39, "stamina": 43, "guts": 33,
}
# The order of the list an export held before the curves had names; such a file still applies.
STAT_CURVES_LIST = ("tp", "fp", "kick", "body", "guard", "control", "guts", "speed", "stamina")
# The 4 special techniques: (id low byte, id high byte, level it is learnt at, flag).
# Level 1: known from the start; 100: not by level (a manual or the story).
STAT_TECHS = ((49, 40, 45, 46), (51, 52, 47, 48), (57, 44, 53, 56), (59, 60, 55, 58))
COMMAND_FIELDS: dict[str, tuple[int, str]] = {
    "tp": (0x04, "H"),
    "power": (0x06, "B"),  # one byte; 0x07 is a separate field (non-zero on 40 techniques)
    "element": (0x08, "B"),
    "partners": (0x0A, "B"),
}


def read_players(unit: bytes, stat: bytes | None = None) -> list[dict]:
    out = []
    for i in range(len(unit) // UNIT):
        r = unit[i * UNIT : (i + 1) * UNIT]
        p = {
            "id": i,
            "name": dec_name(r[:NAME_LEN]),
            "short": dec_name(r[SHORT_OFF : SHORT_OFF + SHORT_LEN]),
            "curve": r[CURVE_OFF],
            "position": POSITIONS.get(r[POS_OFF] >> 4, ""),
            "element": ELEMENTS.get(r[ELEM_OFF], ""),
            "female": r[SEX_OFF] == 2,
        }
        if stat is not None and len(stat) >= (i + 1) * STAT:
            r = [stat_byte(x) for x in stat[i * STAT : (i + 1) * STAT]]
            for k, o in STAT_FIELDS.items():
                p[k] = r[o]
            p["curves"] = {k: r[o] for k, o in STAT_CURVES.items()}
            p["techniques"] = [{"id": r[lo] | r[hi] << 8, "level": r[lv]} for lo, hi, lv, _ in STAT_TECHS]
        out.append(p)
    return out


def read_techniques(cmd: bytes, strs: bytes) -> list[dict]:
    out = []
    for i in range(len(cmd) // COMMAND):
        r = cmd[i * COMMAND : (i + 1) * COMMAND]
        kind = KINDS.get(r[0], "")
        idx = _u16(r, 0x18)
        name = dec_name(strs[idx * COMMAND_STR : (idx + 1) * COMMAND_STR]) if strs else ""
        t = {"id": i, "name": name, "kind": kind}
        for k, (o, fmt) in COMMAND_FIELDS.items():
            v = struct.unpack_from("<" + fmt, r, o)[0]
            t[k] = ELEMENTS.get(v, "") if k == "element" else v
        out.append(t)
    return out


def write_player(unit: bytearray, stat: bytearray | None, p: dict) -> None:
    i = int(p["id"])
    if not 0 <= i < len(unit) // UNIT:
        raise ValueError(f"player {i}: no such record")
    o = i * UNIT
    if "name" in p:
        raw = enc_name(p["name"], NAME_LEN)
        unit[o : o + NAME_LEN] = raw + bytes(NAME_LEN - len(raw))
    if "short" in p:
        raw = enc_name(p["short"], SHORT_LEN)
        unit[o + SHORT_OFF : o + SHORT_OFF + SHORT_LEN] = raw + bytes(SHORT_LEN - len(raw))
    if "curve" in p:
        unit[o + CURVE_OFF] = int(p["curve"]) & 0xFF
    if p.get("position"):
        v = _inv(POSITIONS).get(p["position"])
        if v is None:
            raise ValueError(f"player {i}: position {p['position']!r} (GK, DF, MF, FW)")
        unit[o + POS_OFF] = (v << 4) | (unit[o + POS_OFF] & 0x0F)
    if p.get("element"):
        v = _inv(ELEMENTS).get(p["element"])
        if v is None:
            raise ValueError(f"player {i}: element {p['element']!r}")
        unit[o + ELEM_OFF] = v
    if "female" in p:
        unit[o + SEX_OFF] = 2 if p["female"] else 1
    if stat is None:
        return
    base = i * STAT

    def put(o: int, v: int, what: str) -> None:
        if not 0 <= int(v) <= 0xFF:
            raise ValueError(f"player {i}: {what} {v} out of 0..255")
        stat[base + o] = stat_raw(int(v))

    for k, o in STAT_FIELDS.items():
        if k in p:
            put(o, p[k], k)
    if "curves" in p:
        curves = p["curves"] if isinstance(p["curves"], dict) else dict(zip(STAT_CURVES_LIST, p["curves"]))
        for k, v in curves.items():
            if k not in STAT_CURVES:
                raise ValueError(f"player {i}: no curve {k!r}")
            if not 0 <= int(v) <= 5:  # the game reads a row of status_up.dat without checking
                raise ValueError(f"player {i}: {k} curve {v} (1 to 5)")
            put(STAT_CURVES[k], v, "curve")
    if "techniques" in p:
        for (lo, hi, lv, _), t in zip(STAT_TECHS, p["techniques"]):
            t = {"id": t} if isinstance(t, int) else t
            if "id" in t:
                v = int(t["id"])
                if not 0 <= v < 0x200:
                    raise ValueError(f"player {i}: technique {v} out of 0..511")
                put(lo, v & 0xFF, "technique")
                put(hi, v >> 8, "technique")
            if "level" in t:
                put(lv, t["level"], "technique level")


def write_technique(cmd: bytearray, t: dict) -> None:
    i = int(t["id"])
    if not 0 <= i < len(cmd) // COMMAND:
        raise ValueError(f"technique {i}: no such record")
    o = i * COMMAND
    for k, (off, fmt) in COMMAND_FIELDS.items():
        if k not in t:
            continue
        v = t[k]
        if k == "element":
            v = _inv(ELEMENTS).get(v, v) if isinstance(v, str) else v
        struct.pack_into("<" + fmt, cmd, o + off, int(v))


TEAM = 352  # team.pkb record
TEAM_NAME = 32
PLACES = 36  # team.pkb 0x40: 8 bytes each (uid, shirt number, place, two bytes not known)
TEAM_FIELDS = {"formation": 0x22, "kit": 0x26, "captain": 0x2E, "boots": 0x30, "boots2": 0x32, "gloves": 0x34}


def read_teams(team: bytes) -> list[dict]:
    out = []
    for i in range(len(team) // TEAM):
        r = team[i * TEAM : (i + 1) * TEAM]
        t = {"id": i, "number": _u16(r, 0x20), "name": dec_name(r[:TEAM_NAME])}
        for k, o in TEAM_FIELDS.items():
            t[k] = _u16(r, o)
        t["players"] = [
            {"uid": _u16(r, 0x40 + 8 * k), "shirt": r[0x42 + 8 * k]}
            for k in range(PLACES)
            if _u16(r, 0x40 + 8 * k)
        ]
        out.append(t)
    return out


def write_team(team: bytearray, t: dict) -> None:
    i = int(t["id"])
    if not 0 <= i < len(team) // TEAM:
        raise ValueError(f"team {i}: no such record")
    o = i * TEAM
    if "name" in t:
        raw = enc_name(t["name"], TEAM_NAME)
        team[o : o + TEAM_NAME] = raw + bytes(TEAM_NAME - len(raw))
    for k, off in TEAM_FIELDS.items():
        if k in t:
            v = int(t[k])
            if not 0 <= v <= 0xFFFF:
                raise ValueError(f"team {i}: {k} {v} out of range")
            struct.pack_into("<H", team, o + off, v)
    if "players" in t:
        players = list(t["players"])
        if len(players) > PLACES:
            raise ValueError(f"team {i}: more than {PLACES} players")
        for k in range(PLACES):
            e = o + 0x40 + 8 * k
            if k < len(players):
                uid, shirt = int(players[k]["uid"]), int(players[k].get("shirt", team[e + 2] or k + 1))
                if not 0 < uid <= 0xFFFF or not 0 <= shirt <= 99:
                    raise ValueError(f"team {i}: place {k + 1}: uid {uid}, shirt {shirt}")
                if not _u16(team, e):  # a new place: number it as the game does
                    team[e + 3] = k + 1
                struct.pack_into("<HB", team, e, uid, shirt)
            else:
                team[e : e + 8] = bytes(8)


# ---------------------------------------------------------------------------
# Game data in one language and tree
# ---------------------------------------------------------------------------


@dataclass
class Tables:
    lang: str
    tree: str
    unit: bytes
    stat: bytes
    command: bytes
    strs: bytes
    team: bytes = b""

    @classmethod
    def load(cls, arc: B123, lang: str, tree: str) -> "Tables":
        def get(n: str) -> bytes:
            return arc.read(table_path(lang, tree, n))

        return cls(lang, tree, get("unitbase.dat"), get("unitstat.dat"), get("command.dat"), get("command.STR"),
                   get("team.pkb"))

    def export(self) -> dict:
        return {
            "game": "ie3",
            "lang": self.lang,
            "tree": self.tree,
            "players": read_players(self.unit, self.stat),
            "techniques": read_techniques(self.command, self.strs),
            "teams": read_teams(self.team),
        }


def write_technique_name(cmd: bytes, strs: bytearray, t: dict) -> None:
    """A technique's name, in `command.STR` (the record its `command.dat` entry names at 0x18)."""
    i = int(t["id"])
    if not 0 <= i < len(cmd) // COMMAND:
        raise ValueError(f"technique {i}: no such record")
    at = _u16(cmd, i * COMMAND + 0x18) * COMMAND_STR
    if at + COMMAND_STR > len(strs):
        raise ValueError(f"technique {i}: no name in command.STR")
    raw = enc_name(t["name"], COMMAND_STR)
    strs[at : at + COMMAND_STR] = raw + bytes(COMMAND_STR - len(raw))


def build_mod(base: Tables, edits: dict, mod_dir: Path, title: str = "IE3 data mod", game: str = "AXGP") -> list[str]:
    """Write the changed tables as `include/<archive path>` files; return the files written."""
    unit, stat, cmd, team = bytearray(base.unit), bytearray(base.stat), bytearray(base.command), bytearray(base.team)
    strs = bytearray(base.strs)
    for p in edits.get("players", []):
        write_player(unit, stat, p)
    for t in edits.get("techniques", []):
        write_technique(cmd, t)
        if "name" in t:
            write_technique_name(cmd, strs, t)
    for t in edits.get("teams", []):
        write_team(team, t)
    written = []
    for n, before, after in (("unitbase.dat", base.unit, unit), ("unitstat.dat", base.stat, stat), ("command.dat", base.command, cmd),
                              ("command.STR", base.strs, strs), ("team.pkb", base.team, team)):
        if bytes(after) == before:
            continue
        rel = Path("include") / table_path(base.lang, base.tree, n)
        out = mod_dir / rel
        out.parent.mkdir(parents=True, exist_ok=True)
        out.write_bytes(bytes(after))
        written.append(rel.as_posix())
    mod_dir.mkdir(parents=True, exist_ok=True)
    (mod_dir / "mod.ini").write_text(f"[mod]\nname = {title}\ngame = {game}\n", encoding="utf-8")
    (mod_dir / "ie3_data.json").write_text(json.dumps(edits, ensure_ascii=False, indent=1) + "\n", encoding="utf-8")
    return written


# ---------------------------------------------------------------------------
# Randomizer (same idea as the DS tools: one seed, the same mod every time)
# ---------------------------------------------------------------------------


STAT_PAIRS = ("fp", "tp", "kick", "body", "control", "guard", "speed", "stamina", "guts")


def randomize(data: dict, seed: int, *, elements: bool = True, techniques: bool = True, stats: bool = True,
              power: bool = True) -> dict:
    """A seeded set of changes (the same seed gives the same mod). Players keep their names and
    positions; a technique is swapped only for another one-player technique of the same kind
    (a keeper keeps catches), at the same learning level; stats and powers move by -20 %..+25 %."""
    rng = random.Random(seed)
    players = [p for p in data["players"] if p["name"] and p["position"]]
    solo = [t for t in data["techniques"] if t["kind"] and t["name"] and not t.get("partners")]
    by_kind: dict[str, list[int]] = {}
    for t in solo:
        by_kind.setdefault(t["kind"], []).append(t["id"])
    kind_of = {t["id"]: t["kind"] for t in solo}
    edits: dict = {"seed": seed, "players": [], "techniques": []}
    for p in players:
        e: dict = {"id": p["id"]}
        if elements:
            e["element"] = rng.choice(list(ELEMENTS.values()))
        if techniques and p.get("techniques"):
            new, taken = [], {t["id"] for t in p["techniques"]}
            for t in p["techniques"]:
                pool = [x for x in by_kind.get(kind_of.get(t["id"], ""), []) if x not in taken]
                if t["id"] in kind_of and pool:
                    pick = rng.choice(pool)
                    taken.add(pick)
                    new.append({"id": pick})
                else:
                    new.append({"id": t["id"]})
            e["techniques"] = new
        if stats and "fp" in p:
            for k in STAT_PAIRS:
                f = rng.uniform(0.8, 1.25)
                for key in (k, k + "99"):
                    if p[key] > 0:
                        e[key] = max(1, min(255, round(p[key] * f)))
        if len(e) > 1:
            edits["players"].append(e)
    if power or elements:
        for t in solo:
            e = {"id": t["id"]}
            if elements and t.get("element"):
                e["element"] = rng.choice(list(ELEMENTS.values()))
            if power and t.get("power"):
                e["power"] = max(1, min(0xFF, round(t["power"] * rng.uniform(0.85, 1.2))))
            if len(e) > 1:
                edits["techniques"].append(e)
    return edits


# ---------------------------------------------------------------------------
# Command line
# ---------------------------------------------------------------------------


def _open(rom: str) -> tuple[BinaryIO, B123]:
    f = open(rom, "rb")
    return f, B123(RomFs(f))


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0], formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)

    def common(p: argparse.ArgumentParser) -> None:
        p.add_argument("rom", help="your own decrypted IE3 .3ds dump")
        p.add_argument("--lang", choices=LANGS,
                       help="language of the tables (export: en if there; apply, randomize: every language)")
        p.add_argument("--tree", choices=TREES, help="game tree (default: the cartridge's own)")

    p = sub.add_parser("ls", help="list the tables of one language and tree")
    common(p)
    p = sub.add_parser("extract", help="copy tables out of the archive (local work only)")
    common(p)
    p.add_argument("out")
    p.add_argument("names", nargs="*")
    p = sub.add_parser("export", help="players and techniques as JSON")
    common(p)
    p.add_argument("out")
    p = sub.add_parser("apply", help="write a JSON of changes as a mod")
    common(p)
    p.add_argument("edits")
    p.add_argument("mod")
    p.add_argument("--no-pictures", action="store_true",
                   help="do not redraw the name pictures of renamed techniques and teams (ie3_images.py)")
    p = sub.add_parser("randomize", help="a seeded random mod")
    common(p)
    p.add_argument("mod")
    p.add_argument("--seed", type=int, required=True)
    for flag in ("elements", "techniques", "stats", "power"):
        p.add_argument(f"--no-{flag}", action="store_true", help=f"keep the {flag}")
    a = ap.parse_args(argv)

    f, arc = _open(a.rom)
    with f:
        tree = a.tree or default_tree(arc.rom.product)
        langs = languages(arc, tree)
        if not langs:
            raise SystemExit(f"no {tree} tables in this cartridge")
        lang = a.lang or ("en" if "en" in langs else langs[0])
        prefix = f"{lang}/{tree}/{LOGIC}/"
        if a.cmd == "ls":
            for path, (_, size) in sorted(arc.files.items()):
                if path.startswith(prefix):
                    print(f"{size:>9}  {path[len(prefix):]}")
            return 0
        if a.cmd == "extract":
            out = Path(a.out)
            out.mkdir(parents=True, exist_ok=True)
            names = a.names or [p[len(prefix):] for p in arc.files if p.startswith(prefix)]
            for n in names:
                (out / n).parent.mkdir(parents=True, exist_ok=True)
                (out / n).write_bytes(arc.read(prefix + n))
            print(f"{len(names)} tables -> {out}")
            return 0
        base = Tables.load(arc, lang, tree)
        if a.cmd == "export":
            Path(a.out).write_text(json.dumps(base.export(), ensure_ascii=False, indent=1) + "\n", encoding="utf-8")
            print(f"{len(base.unit) // UNIT} players, {len(base.command) // COMMAND} techniques, "
                  f"{len(base.team) // TEAM} teams -> {a.out}")
            return 0
        if a.cmd == "apply":
            edits = json.loads(Path(a.edits).read_text(encoding="utf-8"))
            title = "IE3 data mod"
        else:
            edits = randomize(base.export(), a.seed, elements=not a.no_elements, techniques=not a.no_techniques,
                              stats=not a.no_stats, power=not a.no_power)
            title = f"IE3 randomizer (seed {a.seed})"
        written = []
        for each in [a.lang] if a.lang else langs:
            tables = Tables.load(arc, each, tree)
            written += build_mod(tables, edits, Path(a.mod), title=title, game=arc.rom.product[-4:])
            if not getattr(a, "no_pictures", True):
                # renamed techniques and teams are also drawn into the game's name pictures (ie3_images.py)
                import ie3_images
                written += ie3_images.build_pictures(arc, tables, edits, Path(a.mod))
        print("\n".join(written) or "nothing changed")
        return 0

if __name__ == "__main__":
    sys.exit(main())
