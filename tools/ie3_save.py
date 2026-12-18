#!/usr/bin/env python3
# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
"""Inazuma Eleven 3 (3DS, Europe) save file (`ina3{O,B,S}_save.dat`) parser, validator & editor.

Pure-Python stdlib library and CLI implementing the live-verified binary format in
docs/IE3-SAVE.md (parity across all six European cartridges: AXGP, AXGZ, AXBP, AXBZ, AXSP, AXSZ).

Examples:
  python3 tools/ie3_save.py ina3O_save.dat --check
  python3 tools/ie3_save.py ina3O_save.dat --info
  python3 tools/ie3_save.py ina3O_save.dat --players
  python3 tools/ie3_save.py ina3O_save.dat -o edited.dat --prestige 5000 --friendship 1500
  python3 tools/ie3_save.py ina3O_save.dat -o edited.dat --player-name "Mark" --team-name "Inazuma"
  python3 tools/ie3_save.py ina3O_save.dat -o edited.dat --player 1:level=25,kick=10,guard=15,control=12

Safety guarantees:
  - Never overwrites the input save file (-o/--out must point to a distinct path).
  - Verifies header invariants, runtime anti-tamper byte (0x11F1 == 0x00), and all 4 IEEE CRC32s
    before editing (all-or-nothing in memory).
  - Always updates BOTH Body master and Summary mirrors (Rule #1), recomputes summary.team_level
    (0x0055) over non-zero UIDs in lineup_story (0x3C74), and recomputes all 4 IEEE CRC32s in
    exact dependency order (extra -> body -> summary -> header).

Your save file is personal: never commit real save files or personal player names to a repository.
"""
from __future__ import annotations

import argparse
import json
import struct
import sys
import zlib
from pathlib import Path
from typing import Iterator

# ---------------------------------------------------------------------------
# Binary layout constants (all multi-byte integers are little-endian)

SIZE = 0x10000  # 65,536 bytes

# Header (0x0000..0x003F)
HEADER_CRC = 0x0000
HEADER_RANGE = (0x0004, 0x0040)  # 60 B (0x003C)
H_MAGIC = 0x0004
MAGIC = b"INAZUMA_ELEVEN3\x00"
H_SAVE_COUNT = 0x0014
H_SCHEMA_VERSION = 0x0018
SCHEMA_VERSION_VALUE = 0x24
H_RECORD_OFFSET = 0x001C
RECORD_OFFSET_VALUE = 0x40
H_SLOT_ACTIVE = 0x0024
H_HAS_EXTRA = 0x0025

# Summary (0x0040..0x00C7) — Title -> Continue card mirror
SUMMARY_CRC = 0x0040
SUMMARY_RANGE = (0x0044, 0x00C8)  # 132 B (0x0084)
BODY_CRC = 0x0044
BODY_RANGE = (0x00C8, 0x5A68)     # 22,944 B (0x59A0)
EXTRA_CRC = 0x0094
EXTRA_RANGE = (0x5A68, 0xFC70)    # 41,480 B (0xA208)

S_FORMAT_MAGIC = 0x0048
FORMAT_MAGIC_VALUE = 0x19150A04
S_SUMMARY_PLUS_BODY_SIZE = 0x004C
SUMMARY_PLUS_BODY_SIZE_VALUE = 0x5A28
S_PLAY_FRAMES = 0x0050
S_CHAPTER = 0x0054
S_TEAM_LEVEL = 0x0055
S_ACTIVE_PARTY_COUNT = 0x0056
S_ROSTER_COUNT = 0x0057
S_PRESTIGE = 0x0058
S_PLAYER_NAME = 0x005C
S_PLAYER_NAME_LEN = 24
S_TEAM_NAME = 0x0074
S_TEAM_NAME_LEN = 23
S_AREA_ID = 0x008B
S_AUX_U32 = 0x0090
S_EXTRA_SIZE = 0x0098
EXTRA_SIZE_VALUE = 0xA208
S_PARTY_FACE_UIDS = 0x00A0
S_STATE_U32 = 0x00A8  # Only Summary u32 copied into live RAM (0x08B1E300)

# Body Block 1 (0x00C8..0x11F7; 0x00C8..0x11F3 -> RAM 0x08B40B10, delta +0x08B40A48)
B_INVENTORY = 0x00C8
ITEM_COUNT = 1024
ITEM_MAX = 99
B_PLAYER_NAME = 0x04C8
B_PLAYER_NAME_LEN = 24
B_PRESTIGE = 0x04E8
B_FRIENDSHIP = 0x04EC  # Body-only!
CURRENCY_MAX = 999_999
B_PLAY_FRAMES = 0x04F0
B_AUX_U32 = 0x04F8
B_AREA_ID = 0x0500
B_CHAPTER = 0x051E
B_BATTLES_4V4_PLAYED = 0x0564
B_BATTLES_4V4_WON = 0x0568
B_OVERWORLD_PARTY_COUNT = 0x057A
B_MATCHES_11V11_WON = 0x0608
B_SOUND_MODE = 0x0BA6
B_ANTI_TAMPER_START = 0x11E0
B_ANTI_TAMPER_END = 0x11F4
B_ANTI_TAMPER_FLAG = 0x11F1  # Must remain 0x00 (clean)

SOUND_NAMES = {"speakers": 0, "headphones": 1}
SOUND_LABELS = {0: "speakers", 1: "headphones"}

# Body Block 2: 100 Recruited Player Slots (0x11F8..0x3C27, stride 0x6C = 108 B)
PLAYERS = 0x11F8
PLAYER_SIZE = 0x6C
PLAYER_SLOTS = 100
LEVEL_MIN = 1
LEVEL_MAX = 99

P_XP = 0x00                 # u32
P_UID = 0x04                # u16 (0 == empty slot)
P_GOALS = 0x06              # u16
P_GAMES = 0x0A              # u16
P_WEAR_KIT = 0x0E           # u16
P_EQUIP_BOOTS = 0x10        # u16
P_EQUIP_ACC1 = 0x12         # u16
P_EQUIP_ACC2 = 0x14         # u16
P_EQUIP_SLOT3 = 0x16        # u16 (always cleared on load; GK gloves live in Team Header)
P_TRAINED_FP = 0x18         # u16
P_TRAINED_TP = 0x1A         # u16
P_COOP_PARTNERS = 0x1C      # u16[6][2] (24 B)
P_CURRENT_FP = 0x34         # u16
P_CURRENT_TP = 0x36         # u16
P_SPECIAL_MOVES = 0x38      # u16[6] (12 B)
P_SPECIAL_MOVE_COUNT = 6
P_MOVE_EVO_USES = 0x44      # u8[6] (6 B)
P_LEVEL = 0x4A              # u8 (1..99)
P_JOIN_LEVEL = 0x4B         # u8
# Verified trained-stat byte order (NOTE: Guard/Control and Guts/Stamina ordering!)
P_TRAINED_KICK = 0x4F       # u8
P_TRAINED_BODY = 0x50       # u8
P_TRAINED_GUARD = 0x51      # u8 — Guard (NOT Control!)
P_TRAINED_CONTROL = 0x52    # u8 — Control (NOT Guard!)
P_TRAINED_SPEED = 0x53      # u8
P_TRAINED_GUTS = 0x54       # u8 — Guts (NOT Stamina!)
P_TRAINED_STAMINA = 0x55    # u8 — Stamina (NOT Guts!)
P_STATE_BYTE_56 = 0x56      # u8
P_SHIRT_NUMBER = 0x57       # u8
P_ROSTER_ORDER = 0x58       # u8
P_PLAYER_FLAGS = 0x5A       # u16
P_TRAINING_COUNT = 0x5D     # u8
P_STAT_INIT_FLAG = 0x5F     # u8
P_UNITSTAT_AUX = 0x60       # u8[4]

# Body Block 3: Team Header & 5 Lineups (0x3C28..0x3D23)
T_NAME = 0x3C28
T_NAME_LEN = 32
T_TEAM_ID = 0x3C48
T_FORMATION_ID = 0x3C4A
T_KIT_WEARSET_ID = 0x3C4E
T_CAPTAIN_UID = 0x3C56
T_DEFAULT_FIELD_BOOTS = 0x3C58
T_DEFAULT_GK_BOOTS = 0x3C5A
T_GLOVES_ID = 0x3C5C
T_EMBLEM_OR_COACH = 0x3C70
T_ACTIVE_GLOVES_ID = 0x3C72
T_LINEUP_STORY = 0x3C74
T_LINEUP_BATTLE = 0x3C94
T_OVERWORLD_PARTY_4 = 0x3CB4
T_OVERWORLD_PARTY_AUX = 0x3CBC
T_OVERWORLD_PARTY_ORDER = 0x3CBE
T_LINEUP_CONNECT_1 = 0x3CC4
T_LINEUP_CONNECT_2 = 0x3CE4
T_LINEUP_CONNECT_3 = 0x3D04
LINEUP_COUNT = 16

# Location / Objective / Story (0x4944..0x5A2B)
B_MAP_LABEL = 0x4D4C
B_MAP_LABEL_LEN = 32
B_LOCATION_NAME = 0x4D8C
B_LOCATION_NAME_LEN = 64
B_OBJECTIVE = 0x4DCE
B_OBJECTIVE_LEN = 64
B_MAP_ID = 0x4E8C
B_MAP_ID_LEN = 32
B_STORY_STEP = 0x54B4  # i32

# Editable player slot fields: canonical name -> (offset, struct_fmt, min_val, max_val)
PLAYER_FIELD_SPECS: dict[str, tuple[int, str, int, int]] = {
    "xp": (P_XP, "<I", 0, 0xFFFFFFFF),
    "goals_scored": (P_GOALS, "<H", 0, 0xFFFF),
    "games_played": (P_GAMES, "<H", 0, 0xFFFF),
    "wear_kit_id": (P_WEAR_KIT, "<H", 0, 0xFFFF),
    "equip_boots": (P_EQUIP_BOOTS, "<H", 0, 0xFFFF),
    "equip_accessory_1": (P_EQUIP_ACC1, "<H", 0, 0xFFFF),
    "equip_accessory_2": (P_EQUIP_ACC2, "<H", 0, 0xFFFF),
    "trained_fp_bonus": (P_TRAINED_FP, "<H", 0, 0xFFFF),
    "trained_tp_bonus": (P_TRAINED_TP, "<H", 0, 0xFFFF),
    "current_fp": (P_CURRENT_FP, "<H", 0, 0xFFFF),
    "current_tp": (P_CURRENT_TP, "<H", 0, 0xFFFF),
    "level": (P_LEVEL, "<B", LEVEL_MIN, LEVEL_MAX),
    "join_level": (P_JOIN_LEVEL, "<B", LEVEL_MIN, LEVEL_MAX),
    "trained_kick": (P_TRAINED_KICK, "<B", 0, 255),
    "trained_body": (P_TRAINED_BODY, "<B", 0, 255),
    "trained_guard": (P_TRAINED_GUARD, "<B", 0, 255),
    "trained_control": (P_TRAINED_CONTROL, "<B", 0, 255),
    "trained_speed": (P_TRAINED_SPEED, "<B", 0, 255),
    "trained_guts": (P_TRAINED_GUTS, "<B", 0, 255),
    "trained_stamina": (P_TRAINED_STAMINA, "<B", 0, 255),
    "shirt_number": (P_SHIRT_NUMBER, "<B", 0, 99),
    "training_count": (P_TRAINING_COUNT, "<B", 0, 255),
    **{f"move{i}": (P_SPECIAL_MOVES + 2 * i, "<H", 0, 0xFFFF) for i in range(P_SPECIAL_MOVE_COUNT)},
    **{f"move_uses{i}": (P_MOVE_EVO_USES + i, "<B", 0, 255) for i in range(P_SPECIAL_MOVE_COUNT)},
}

PLAYER_FIELD_ALIASES: dict[str, str] = {
    "goals": "goals_scored",
    "games": "games_played",
    "matches": "games_played",
    "wear_kit": "wear_kit_id",
    "boots": "equip_boots",
    "accessory1": "equip_accessory_1",
    "accessory2": "equip_accessory_2",
    "acc1": "equip_accessory_1",
    "acc2": "equip_accessory_2",
    "trained_fp": "trained_fp_bonus",
    "trained_tp": "trained_tp_bonus",
    "fp": "current_fp",
    "tp": "current_tp",
    "kick": "trained_kick",
    "body": "trained_body",
    "guard": "trained_guard",
    "control": "trained_control",
    "speed": "trained_speed",
    "guts": "trained_guts",
    "stamina": "trained_stamina",
    "shirt": "shirt_number",
}

# ---------------------------------------------------------------------------
# Hybrid EU / Shift-JIS charset (1:1 match with runtime/src/frontend/ie3_save.cpp)

EU_CHARSET_HIGH: tuple[str | None, ...] = (
    # 0xA1..0xA8
    "Ù", "Ú", "Û", "Ü", "¿", "Í", "Ï", "Ð",
    # 0xA9..0xB0 (0xB0 has no glyph)
    "Ñ", "Ò", "Ó", "Ô", "Õ", "Ö", "Ø", None,
    # 0xB1..0xB8
    "à", "á", "â", "ã", "ä", "œ", "æ", "ç",
    # 0xB9..0xC0
    "è", "é", "ê", "ë", "ì", "í", "î", "ï",
    # 0xC1..0xC8
    "ð", "ñ", "ò", "ó", "ô", "õ", "ö", "„",
    # 0xC9..0xD0
    "ù", "ú", "û", "ü", "ý", "€", "ÿ", "À",
    # 0xD1..0xD8
    "Á", "Â", "Ã", "Ä", "Œ", "Æ", "Ç", "È",
    # 0xD9..0xDF
    "É", "Ê", "Ë", "Ì", "Î", "Ý", "¡",
)

_EU_ENCODE_MAP: dict[str, int] = {
    ch: 0xA1 + idx for idx, ch in enumerate(EU_CHARSET_HIGH) if ch is not None
}

_SJIS_81_DECODE: dict[int, str] = {
    0x40: " ",
    0x41: ",", 0x43: ",",
    0x42: ".", 0x44: ".",
    0x45: "·",
    0x46: ":",
    0x47: ";",
    0x48: "?",
    0x49: "!",
    0x51: "_",
    0x5B: "ー",
    0x5C: "—",
    0x5D: "-", 0x7C: "-",
    0x5E: "/",
    0x60: "~",
    0x63: "…",
    0x65: "'", 0x66: "'",
    0x67: '"', 0x68: '"',
    0x69: "(", 0x6A: ")",
    0x6D: "[", 0x6E: "]",
    0x6F: "{", 0x70: "}",
    0x75: "「", 0x76: "」",
    0x7B: "+",
    0x7E: "×",
    0x81: "=",
    0x93: "%",
    0x94: "#",
    0x95: "&",
    0x96: "*",
    0x97: "@",
}

_SJIS_81_ENCODE: dict[str, bytes] = {
    "{": bytes([0x81, 0x6F]),  # 0x7B is German 'ß' in EU code.bin
    "·": bytes([0x81, 0x45]),
    "ー": bytes([0x81, 0x5B]),
    "—": bytes([0x81, 0x5C]),
    "…": bytes([0x81, 0x63]),
    "「": bytes([0x81, 0x75]),
    "」": bytes([0x81, 0x76]),
    "×": bytes([0x81, 0x7E]),
}


class SaveError(Exception):
    """Raised when an IE3 save image or edit request is invalid."""


# ---------------------------------------------------------------------------
# Primitive binary & checksum helpers

def u8(d: bytes | bytearray, off: int) -> int:
    return d[off]


def u16(d: bytes | bytearray, off: int) -> int:
    return struct.unpack_from("<H", d, off)[0]


def u32(d: bytes | bytearray, off: int) -> int:
    return struct.unpack_from("<I", d, off)[0]


def i32(d: bytes | bytearray, off: int) -> int:
    return struct.unpack_from("<i", d, off)[0]


def crc32(d: bytes | bytearray, start: int, end: int) -> int:
    """Standard IEEE 802.3 CRC32 (poly 0xEDB88320, init 0xFFFFFFFF, xorout 0xFFFFFFFF)."""
    return zlib.crc32(memoryview(d)[start:end]) & 0xFFFFFFFF


def format_play_time(frames: int) -> str:
    total_seconds = frames // 60
    hours = total_seconds // 3600
    minutes = (total_seconds // 60) % 60
    seconds = total_seconds % 60
    return f"{hours}:{minutes:02d}:{seconds:02d}"


# ---------------------------------------------------------------------------
# Hybrid EU / Shift-JIS text decoding & encoding

def decode_text(raw: bytes | bytearray) -> str:
    """Decode an IE3 EU/Shift-JIS NUL-terminated buffer into UTF-8 (ASCII-trimmed)."""
    out: list[str] = []
    n = len(raw)
    i = 0
    while i < n:
        b = raw[i]
        if b == 0x00:
            break
        if b == 0x7B:
            # Verified in EU code.bin: 0x7B ('{') encodes German sharp s ('ß').
            out.append("ß")
            i += 1
            continue
        if 0x20 <= b <= 0x7E:
            out.append(chr(b))
            i += 1
            continue
        if 0xA1 <= b <= 0xDF:
            ch = EU_CHARSET_HIGH[b - 0xA1]
            if ch is not None:
                out.append(ch)
            i += 1
            continue
        if ((0x81 <= b <= 0x9F) or (0xE0 <= b <= 0xFC)) and i + 1 < n:
            b2 = raw[i + 1]
            if b2 == 0x00:
                break
            if b == 0x81:
                mapped = _SJIS_81_DECODE.get(b2)
                if mapped is not None:
                    out.append(mapped)
            elif b == 0x82:
                if 0x4F <= b2 <= 0x58:
                    out.append(chr(ord("0") + (b2 - 0x4F)))
                elif 0x60 <= b2 <= 0x79:
                    out.append(chr(ord("A") + (b2 - 0x60)))
                elif 0x81 <= b2 <= 0x9A:
                    out.append(chr(ord("a") + (b2 - 0x81)))
                elif 0x9F <= b2 <= 0xF1:
                    out.append(chr(0x3041 + (b2 - 0x9F)))
            elif b == 0x83:
                if 0x40 <= b2 <= 0x7E:
                    out.append(chr(0x30A1 + (b2 - 0x40)))
                elif 0x80 <= b2 <= 0x96:
                    out.append(chr(0x30E0 + (b2 - 0x80)))
            i += 2
            continue
        i += 1
    return "".join(out).strip(" \t\r\n")


def encode_text(text: str, max_len: int) -> bytes:
    """Encode a Unicode string into a NUL-terminated fixed-width IE3 EU/Shift-JIS buffer.

    Reserves at least 1 trailing NUL byte (maximum payload length is `max_len - 1`).
    Maps 'ß' -> 0x7B, '{' -> 0x81 0x6F, EU_CHARSET_HIGH -> 0xA1..0xDF, and supported
    Shift-JIS symbols/Hiragana/Katakana to their 2-byte sequences.
    """
    if max_len < 1:
        raise SaveError(f"max_len must be >= 1, got {max_len}")
    buf = bytearray()
    for ch in text:
        cp = ord(ch)
        if ch == "ß":
            buf.append(0x7B)
        elif ch in _SJIS_81_ENCODE:
            buf.extend(_SJIS_81_ENCODE[ch])
        elif 0x20 <= cp <= 0x7E:
            buf.append(cp)
        elif ch in _EU_ENCODE_MAP:
            buf.append(_EU_ENCODE_MAP[ch])
        elif 0x3041 <= cp <= 0x3093:
            buf.extend((0x82, 0x9F + (cp - 0x3041)))
        elif 0x30A1 <= cp <= 0x30DF:
            buf.extend((0x83, 0x40 + (cp - 0x30A1)))
        elif 0x30E0 <= cp <= 0x30F6:
            buf.extend((0x83, 0x80 + (cp - 0x30E0)))
        else:
            raise SaveError(
                f"unsupported character {ch!r} (U+{cp:04X}) for IE3 EU/Shift-JIS text encoding"
            )
    if len(buf) > max_len - 1:
        raise SaveError(
            f"encoded text {text!r} is {len(buf)} bytes (max {max_len - 1} bytes + NUL)"
        )
    buf.extend(b"\x00" * (max_len - len(buf)))
    return bytes(buf)


# ---------------------------------------------------------------------------
# Structure & 4-CRC32 validation / recomputation

def _validate_header_structure(d: bytes | bytearray) -> tuple[int, int]:
    """Validate container size, magic, schema_version, record_offset, and slot_active."""
    if len(d) != SIZE:
        raise SaveError(f"{len(d)} bytes: an IE3 save is {SIZE} bytes (0x{SIZE:X})")
    if bytes(d[H_MAGIC:H_MAGIC + len(MAGIC)]) != MAGIC:
        raise SaveError("not an Inazuma Eleven 3 save (missing 'INAZUMA_ELEVEN3\\0' at 0x0004)")
    schema = u32(d, H_SCHEMA_VERSION)
    if schema != SCHEMA_VERSION_VALUE:
        raise SaveError(f"unexpected schema_version {schema:#x} (expected {SCHEMA_VERSION_VALUE:#x})")
    rec_off = u32(d, H_RECORD_OFFSET)
    if rec_off != RECORD_OFFSET_VALUE:
        raise SaveError(f"unexpected record_offset {rec_off:#x} (expected {RECORD_OFFSET_VALUE:#x})")
    slot_active = u8(d, H_SLOT_ACTIVE)
    if slot_active not in (0, 1):
        raise SaveError(f"corrupt or unsupported slot_active state {slot_active} (expected 0 or 1)")
    has_extra = u8(d, H_HAS_EXTRA)
    return slot_active, has_extra


def check(d: bytes | bytearray) -> dict:
    """Validate container & header structure and inspect all applicable CRCs and anti-tamper byte.

    Raises SaveError on structural mismatches (wrong size, magic, schema, slot_active=2, or
    wrong Summary/Extra layout constants on an active save). CRC mismatches and non-zero
    0x11F1 are reported in the returned dict so `--check` can diagnose every failing field.
    """
    slot_active, has_extra = _validate_header_structure(d)
    crcs: dict[str, tuple[int, int]] = {
        "header": (u32(d, HEADER_CRC), crc32(d, *HEADER_RANGE)),
    }
    if slot_active == 1:
        fmagic = u32(d, S_FORMAT_MAGIC)
        if fmagic != FORMAT_MAGIC_VALUE:
            raise SaveError(f"unexpected format_magic {fmagic:#x} at 0x0048 (expected {FORMAT_MAGIC_VALUE:#x})")
        sb_size = u32(d, S_SUMMARY_PLUS_BODY_SIZE)
        if sb_size != SUMMARY_PLUS_BODY_SIZE_VALUE:
            raise SaveError(
                f"unexpected summary_plus_body_size {sb_size:#x} at 0x004C "
                f"(expected {SUMMARY_PLUS_BODY_SIZE_VALUE:#x})"
            )
        crcs["summary"] = (u32(d, SUMMARY_CRC), crc32(d, *SUMMARY_RANGE))
        crcs["body"] = (u32(d, BODY_CRC), crc32(d, *BODY_RANGE))
        if has_extra != 0:
            extra_size = u32(d, S_EXTRA_SIZE)
            if extra_size != EXTRA_SIZE_VALUE:
                raise SaveError(
                    f"unexpected extra_size {extra_size:#x} at 0x0098 (expected {EXTRA_SIZE_VALUE:#x})"
                )
            crcs["extra"] = (u32(d, EXTRA_CRC), crc32(d, *EXTRA_RANGE))

    crc_ok = {name: stored == computed for name, (stored, computed) in crcs.items()}
    anti_tamper_byte = u8(d, B_ANTI_TAMPER_FLAG)
    anti_tamper_ok = (slot_active == 0) or (anti_tamper_byte == 0x00)
    return {
        "slot_active": slot_active,
        "has_extra": has_extra,
        "crcs": crcs,
        "crc_ok": crc_ok,
        "anti_tamper_byte": anti_tamper_byte,
        "anti_tamper_ok": anti_tamper_ok,
        "all_ok": all(crc_ok.values()) and anti_tamper_ok,
    }


def verify(d: bytes | bytearray, *, require_active: bool = True) -> dict:
    """Validate structure, all applicable CRC32s, anti-tamper byte (0x11F1 == 0x00), and active slot."""
    res = check(d)
    bad_crcs = [name for name, ok in res["crc_ok"].items() if not ok]
    if bad_crcs:
        raise SaveError(f"invalid IEEE CRC32 checksum ({', '.join(bad_crcs)})")
    if require_active and res["slot_active"] == 0:
        raise SaveError("save slot is empty (slot_active == 0): no active game data to edit")
    if not res["anti_tamper_ok"]:
        raise SaveError(
            f"runtime anti-tamper byte at 0x11F1 is non-zero ({res['anti_tamper_byte']:#04x})"
        )
    return res


def fix_crcs(d: bytearray) -> dict[str, int]:
    """Recompute all applicable IEEE CRC32 checksums in exact dependency order.

    Order for active saves (slot_active == 1):
      1. extra_crc   @ 0x0094 over 0x5A68..0xFC6F (0xA208 B) if u8[0x0025] != 0
      2. body_crc    @ 0x0044 over 0x00C8..0x5A67 (0x59A0 B)
      3. summary_crc @ 0x0040 over 0x0044..0x00C7 (0x0084 B)
      4. header_crc  @ 0x0000 over 0x0004..0x003F (0x003C B)
    """
    slot_active, has_extra = _validate_header_structure(d)
    written: dict[str, int] = {}
    if slot_active == 1:
        if has_extra != 0:
            ecrc = crc32(d, *EXTRA_RANGE)
            struct.pack_into("<I", d, EXTRA_CRC, ecrc)
            written["extra"] = ecrc
        bcrc = crc32(d, *BODY_RANGE)
        struct.pack_into("<I", d, BODY_CRC, bcrc)
        written["body"] = bcrc

        scrc = crc32(d, *SUMMARY_RANGE)
        struct.pack_into("<I", d, SUMMARY_CRC, scrc)
        written["summary"] = scrc

    hcrc = crc32(d, *HEADER_RANGE)
    struct.pack_into("<I", d, HEADER_CRC, hcrc)
    written["header"] = hcrc
    return written


# ---------------------------------------------------------------------------
# Roster, lineup & Body-vs-Summary inspection helpers

def player_slots(d: bytes | bytearray) -> Iterator[tuple[int, int]]:
    """Yield `(slot_index, file_offset)` for every occupied player record (`u16[+0x04] != 0`)."""
    for slot in range(PLAYER_SLOTS):
        off = PLAYERS + slot * PLAYER_SIZE
        if u16(d, off + P_UID) != 0:
            yield slot, off


def find_player(d: bytes | bytearray, uid: int) -> tuple[int, int]:
    """Return `(slot_index, file_offset)` for recruited player `uid`, or raise SaveError."""
    if uid <= 0 or uid > 0xFFFF:
        raise SaveError(f"invalid player uid {uid} (expected 1..65535)")
    for slot, off in player_slots(d):
        if u16(d, off + P_UID) == uid:
            return slot, off
    raise SaveError(f"player uid {uid} is not recruited in this save")


def read_player(d: bytes | bytearray, slot: int, off: int) -> dict:
    """Decode one 108-byte (`0x6C`) player slot record into a structured dictionary."""
    partners_flat = struct.unpack_from("<12H", d, off + P_COOP_PARTNERS)
    coop_partners = [[partners_flat[2 * i], partners_flat[2 * i + 1]] for i in range(P_SPECIAL_MOVE_COUNT)]
    return {
        "slot": slot,
        "offset": hex(off),
        "uid": u16(d, off + P_UID),
        "level": u8(d, off + P_LEVEL),
        "join_level": u8(d, off + P_JOIN_LEVEL),
        "xp": u32(d, off + P_XP),
        "goals_scored": u16(d, off + P_GOALS),
        "games_played": u16(d, off + P_GAMES),
        "current_fp": u16(d, off + P_CURRENT_FP),
        "current_tp": u16(d, off + P_CURRENT_TP),
        "trained_fp_bonus": u16(d, off + P_TRAINED_FP),
        "trained_tp_bonus": u16(d, off + P_TRAINED_TP),
        "trained_stats": {
            "kick": u8(d, off + P_TRAINED_KICK),
            "body": u8(d, off + P_TRAINED_BODY),
            "guard": u8(d, off + P_TRAINED_GUARD),
            "control": u8(d, off + P_TRAINED_CONTROL),
            "speed": u8(d, off + P_TRAINED_SPEED),
            "guts": u8(d, off + P_TRAINED_GUTS),
            "stamina": u8(d, off + P_TRAINED_STAMINA),
        },
        "wear_kit_id": u16(d, off + P_WEAR_KIT),
        "equip_boots": u16(d, off + P_EQUIP_BOOTS),
        "equip_accessory_1": u16(d, off + P_EQUIP_ACC1),
        "equip_accessory_2": u16(d, off + P_EQUIP_ACC2),
        "equip_slot_3": u16(d, off + P_EQUIP_SLOT3),
        "special_moves": list(struct.unpack_from(f"<{P_SPECIAL_MOVE_COUNT}H", d, off + P_SPECIAL_MOVES)),
        "move_evolution_uses": list(d[off + P_MOVE_EVO_USES:off + P_MOVE_EVO_USES + P_SPECIAL_MOVE_COUNT]),
        "coop_move_partners": coop_partners,
        "state_byte_56": u8(d, off + P_STATE_BYTE_56),
        "shirt_number": u8(d, off + P_SHIRT_NUMBER),
        "roster_order": u8(d, off + P_ROSTER_ORDER),
        "player_flags": u16(d, off + P_PLAYER_FLAGS),
        "training_count": u8(d, off + P_TRAINING_COUNT),
        "stat_init_flag": u8(d, off + P_STAT_INIT_FLAG),
        "unitstat_aux": list(d[off + P_UNITSTAT_AUX:off + P_UNITSTAT_AUX + 4]),
    }


def read_players(d: bytes | bytearray) -> list[dict]:
    """Return all occupied recruited player records in slot order."""
    return [read_player(d, slot, off) for slot, off in player_slots(d)]


def lineup(d: bytes | bytearray, offset: int = T_LINEUP_STORY) -> list[int]:
    """Read a 16-entry `u16` squad lineup array from the Team block."""
    return list(struct.unpack_from(f"<{LINEUP_COUNT}H", d, offset))


def compute_team_level(d: bytes | bytearray) -> int:
    """Compute summary.team_level (0x0055): `(sum + n // 2) // n` over non-zero UIDs in lineup_story."""
    levels_by_uid = {u16(d, off + P_UID): u8(d, off + P_LEVEL) for _, off in player_slots(d)}
    story_levels = [levels_by_uid[uid] for uid in lineup(d, T_LINEUP_STORY) if uid and uid in levels_by_uid]
    if not story_levels:
        return u8(d, S_TEAM_LEVEL)
    n = len(story_levels)
    return (sum(story_levels) + n // 2) // n


def sync_team_level(d: bytearray) -> int:
    """Recompute and write `summary.team_level` (0x0055) from `lineup_story` (0x3C74)."""
    lvl = compute_team_level(d)
    d[S_TEAM_LEVEL] = lvl
    return lvl


def mirror_mismatches(d: bytes | bytearray) -> list[str]:
    """List any mismatches between Body master fields and Summary mirror fields."""
    if u8(d, H_SLOT_ACTIVE) != 1:
        return []
    issues: list[str] = []
    if u32(d, S_PLAY_FRAMES) != u32(d, B_PLAY_FRAMES):
        issues.append(f"play_frames (summary={u32(d, S_PLAY_FRAMES)}, body={u32(d, B_PLAY_FRAMES)})")
    if u8(d, S_CHAPTER) != u8(d, B_CHAPTER):
        issues.append(f"chapter (summary={u8(d, S_CHAPTER)}, body={u8(d, B_CHAPTER)})")
    if u32(d, S_PRESTIGE) != u32(d, B_PRESTIGE):
        issues.append(f"prestige_points (summary={u32(d, S_PRESTIGE)}, body={u32(d, B_PRESTIGE)})")
    if u8(d, S_AREA_ID) != u8(d, B_AREA_ID):
        issues.append(f"area_id (summary={u8(d, S_AREA_ID)}, body={u8(d, B_AREA_ID)})")
    if u32(d, S_AUX_U32) != u32(d, B_AUX_U32):
        issues.append(f"summary_aux_u32 (summary={u32(d, S_AUX_U32):#x}, body={u32(d, B_AUX_U32):#x})")
    s_player = decode_text(d[S_PLAYER_NAME:S_PLAYER_NAME + S_PLAYER_NAME_LEN])
    b_player = decode_text(d[B_PLAYER_NAME:B_PLAYER_NAME + B_PLAYER_NAME_LEN])
    if s_player != b_player:
        issues.append(f"player_name (summary={s_player!r}, body={b_player!r})")
    s_team = decode_text(d[S_TEAM_NAME:S_TEAM_NAME + S_TEAM_NAME_LEN])
    b_team = decode_text(d[T_NAME:T_NAME + T_NAME_LEN])
    if s_team != b_team:
        issues.append(f"team_name (summary={s_team!r}, body={b_team!r})")
    s_faces = list(struct.unpack_from("<4H", d, S_PARTY_FACE_UIDS))
    b_faces = list(struct.unpack_from("<4H", d, T_OVERWORLD_PARTY_4))
    if s_faces != b_faces:
        issues.append(f"party_face_uids (summary={s_faces}, body={b_faces})")
    calc_tl = compute_team_level(d)
    if u8(d, S_TEAM_LEVEL) != calc_tl:
        issues.append(f"team_level (summary={u8(d, S_TEAM_LEVEL)}, computed={calc_tl})")
    active_party = sum(1 for uid in lineup(d, T_LINEUP_STORY) if uid != 0)
    if u8(d, S_ACTIVE_PARTY_COUNT) != active_party:
        issues.append(f"active_party_count (summary={u8(d, S_ACTIVE_PARTY_COUNT)}, lineup_story={active_party})")
    roster_cnt = sum(1 for _ in player_slots(d))
    if u8(d, S_ROSTER_COUNT) != roster_cnt:
        issues.append(f"roster_count (summary={u8(d, S_ROSTER_COUNT)}, occupied_slots={roster_cnt})")
    return issues


def info(d: bytes | bytearray) -> dict:
    """Parse an IE3 save image into a complete JSON-serializable inspection dictionary."""
    chk = check(d)
    slot_active = chk["slot_active"]
    out: dict = {
        "header": {
            "magic": bytes(d[H_MAGIC:H_MAGIC + len(MAGIC)]).rstrip(b"\x00").decode("ascii", "replace"),
            "save_count": u32(d, H_SAVE_COUNT),
            "schema_version": hex(u32(d, H_SCHEMA_VERSION)),
            "record_offset": hex(u32(d, H_RECORD_OFFSET)),
            "slot_active": slot_active,
            "has_extra": chk["has_extra"],
            "crc_ok": chk["crc_ok"],
            "anti_tamper_byte": hex(chk["anti_tamper_byte"]),
            "anti_tamper_ok": chk["anti_tamper_ok"],
            "all_ok": chk["all_ok"],
        },
    }
    if slot_active == 0:
        out["empty"] = True
        return out

    s_frames = u32(d, S_PLAY_FRAMES)
    b_frames = u32(d, B_PLAY_FRAMES)
    snd = u8(d, B_SOUND_MODE)
    mismatches = mirror_mismatches(d)

    out["empty"] = False
    out["mirrors_in_sync"] = len(mismatches) == 0
    if mismatches:
        out["mirror_mismatches"] = mismatches

    out["summary"] = {
        "format_magic": hex(u32(d, S_FORMAT_MAGIC)),
        "summary_plus_body_size": hex(u32(d, S_SUMMARY_PLUS_BODY_SIZE)),
        "play_frames": s_frames,
        "play_time": format_play_time(s_frames),
        "chapter": u8(d, S_CHAPTER),
        "team_level": u8(d, S_TEAM_LEVEL),
        "active_party_count": u8(d, S_ACTIVE_PARTY_COUNT),
        "roster_count": u8(d, S_ROSTER_COUNT),
        "prestige_points": u32(d, S_PRESTIGE),
        "player_name": decode_text(d[S_PLAYER_NAME:S_PLAYER_NAME + S_PLAYER_NAME_LEN]),
        "team_name": decode_text(d[S_TEAM_NAME:S_TEAM_NAME + S_TEAM_NAME_LEN]),
        "area_id": u8(d, S_AREA_ID),
        "summary_aux_u32": hex(u32(d, S_AUX_U32)),
        "extra_size": hex(u32(d, S_EXTRA_SIZE)),
        "party_face_uids": list(struct.unpack_from("<4H", d, S_PARTY_FACE_UIDS)),
        "summary_state_u32": hex(u32(d, S_STATE_U32)),
    }
    out["body"] = {
        "player_name": decode_text(d[B_PLAYER_NAME:B_PLAYER_NAME + B_PLAYER_NAME_LEN]),
        "prestige_points": u32(d, B_PRESTIGE),
        "friendship_points": u32(d, B_FRIENDSHIP),
        "play_frames": b_frames,
        "play_time": format_play_time(b_frames),
        "summary_aux_u32": hex(u32(d, B_AUX_U32)),
        "area_id": u8(d, B_AREA_ID),
        "chapter": u8(d, B_CHAPTER),
        "battles_4v4_played": u32(d, B_BATTLES_4V4_PLAYED),
        "battles_4v4_won": u32(d, B_BATTLES_4V4_WON),
        "overworld_party_count": u8(d, B_OVERWORLD_PARTY_COUNT),
        "matches_11v11_won": u16(d, B_MATCHES_11V11_WON),
        "sound_mode": snd,
        "sound_mode_name": SOUND_LABELS.get(snd, "unknown"),
        "story_step": i32(d, B_STORY_STEP),
    }
    out["place"] = {
        "map_label": decode_text(d[B_MAP_LABEL:B_MAP_LABEL + B_MAP_LABEL_LEN]),
        "location_name": decode_text(d[B_LOCATION_NAME:B_LOCATION_NAME + B_LOCATION_NAME_LEN]),
        "objective": decode_text(d[B_OBJECTIVE:B_OBJECTIVE + B_OBJECTIVE_LEN]),
        "map_id": decode_text(d[B_MAP_ID:B_MAP_ID + B_MAP_ID_LEN]),
    }
    out["team"] = {
        "name": decode_text(d[T_NAME:T_NAME + T_NAME_LEN]),
        "team_id": u16(d, T_TEAM_ID),
        "formation_id": u16(d, T_FORMATION_ID),
        "kit_wearset_id": u16(d, T_KIT_WEARSET_ID),
        "captain_uid": u16(d, T_CAPTAIN_UID),
        "default_field_boots": u16(d, T_DEFAULT_FIELD_BOOTS),
        "default_gk_boots": u16(d, T_DEFAULT_GK_BOOTS),
        "team_gloves_id": u16(d, T_GLOVES_ID),
        "team_emblem_or_coach": u16(d, T_EMBLEM_OR_COACH),
        "active_gloves_id": u16(d, T_ACTIVE_GLOVES_ID),
        "lineup_story": lineup(d, T_LINEUP_STORY),
        "lineup_battle": lineup(d, T_LINEUP_BATTLE),
        "overworld_party_4": list(struct.unpack_from("<4H", d, T_OVERWORLD_PARTY_4)),
        "overworld_party_aux": u16(d, T_OVERWORLD_PARTY_AUX),
        "overworld_party_order": list(d[T_OVERWORLD_PARTY_ORDER:T_OVERWORLD_PARTY_ORDER + 4]),
        "lineup_connect_1": lineup(d, T_LINEUP_CONNECT_1),
        "lineup_connect_2": lineup(d, T_LINEUP_CONNECT_2),
        "lineup_connect_3": lineup(d, T_LINEUP_CONNECT_3),
        "computed_team_level": compute_team_level(d),
    }
    out["inventory"] = [
        {"id": item_id, "count": d[B_INVENTORY + item_id]}
        for item_id in range(ITEM_COUNT)
        if d[B_INVENTORY + item_id] != 0
    ]
    out["players"] = read_players(d)
    return out


# ---------------------------------------------------------------------------
# Safe editing helpers (always write BOTH Body master & Summary mirrors)

def _parse_int(value: int | str, low: int, high: int, what: str) -> int:
    if isinstance(value, bool):
        raise SaveError(f"{what}: boolean is not a valid integer")
    if isinstance(value, int):
        n = value
    else:
        try:
            n = int(str(value).strip(), 0)
        except ValueError:
            raise SaveError(f"{what}: {value!r} is not an integer") from None
    if not low <= n <= high:
        raise SaveError(f"{what}: {n} is out of range ({low}..{high})")
    return n


def set_prestige(d: bytearray, value: int | str) -> int:
    """Set Prestige points (0..999,999) in BOTH Body (0x04E8) and Summary (0x0058)."""
    n = _parse_int(value, 0, CURRENCY_MAX, "prestige")
    struct.pack_into("<I", d, B_PRESTIGE, n)
    struct.pack_into("<I", d, S_PRESTIGE, n)
    return n


def set_friendship(d: bytearray, value: int | str) -> int:
    """Set Friendship points (0..999,999) in Body (0x04EC; Body-only field)."""
    n = _parse_int(value, 0, CURRENCY_MAX, "friendship")
    struct.pack_into("<I", d, B_FRIENDSHIP, n)
    return n


def set_player_name(d: bytearray, name: str) -> str:
    """Encode and write player_name to BOTH Body (0x04C8, 24 B) and Summary (0x005C, 24 B)."""
    encoded = encode_text(name, S_PLAYER_NAME_LEN)
    d[B_PLAYER_NAME:B_PLAYER_NAME + B_PLAYER_NAME_LEN] = encoded
    d[S_PLAYER_NAME:S_PLAYER_NAME + S_PLAYER_NAME_LEN] = encoded
    return decode_text(encoded)


def set_team_name(d: bytearray, name: str) -> str:
    """Encode and write team_name to BOTH Body (0x3C28, 32 B) and Summary (0x0074, 23 B)."""
    # Cap at Summary's 23-byte buffer (22 payload bytes + NUL) so both mirrors stay identical
    # without ever touching area_id at 0x008B.
    summary_buf = encode_text(name, S_TEAM_NAME_LEN)
    body_buf = summary_buf + b"\x00" * (T_NAME_LEN - S_TEAM_NAME_LEN)
    d[T_NAME:T_NAME + T_NAME_LEN] = body_buf
    d[S_TEAM_NAME:S_TEAM_NAME + S_TEAM_NAME_LEN] = summary_buf
    return decode_text(summary_buf)


def set_sound_mode(d: bytearray, value: int | str) -> int:
    """Set System sound mode at Body 0x0BA6 (0 = speakers, 1 = headphones)."""
    if isinstance(value, str) and value.strip().lower() in SOUND_NAMES:
        n = SOUND_NAMES[value.strip().lower()]
    else:
        n = _parse_int(value, 0, 1, "sound")
    d[B_SOUND_MODE] = n
    return n


def set_item(d: bytearray, item_id: int | str, count: int | str) -> tuple[int, int]:
    """Set inventory item quantity (id 0..1023, count 0..99) at Body 0x00C8 + item_id."""
    k = _parse_int(item_id, 0, ITEM_COUNT - 1, "item_id")
    c = _parse_int(count, 0, ITEM_MAX, f"item.{k}")
    d[B_INVENTORY + k] = c
    return k, c


def set_team_gloves(d: bytearray, item_id: int | str) -> int:
    """Set team GK gloves ID in BOTH Team Header slots (0x3C5C and 0x3C72)."""
    gid = _parse_int(item_id, 0, 0xFFFF, "team_gloves")
    struct.pack_into("<H", d, T_GLOVES_ID, gid)
    struct.pack_into("<H", d, T_ACTIVE_GLOVES_ID, gid)
    return gid


def resolve_player_field(field: str) -> str:
    """Normalize a player field name or short alias; refuse equip_slot_3 explicitly."""
    key = field.strip().lower()
    if key in ("equip_slot_3", "slot3", "gloves"):
        raise SaveError(
            "player equip_slot_3 (+0x16) is always cleared on load; "
            "edit GK gloves in the Team Header instead (--team-gloves / team.gloves)"
        )
    canonical = PLAYER_FIELD_ALIASES.get(key, key)
    if canonical not in PLAYER_FIELD_SPECS:
        allowed = ", ".join(sorted(PLAYER_FIELD_SPECS))
        raise SaveError(f"unknown player field {field!r} (allowed: {allowed})")
    return canonical


def set_player_field(d: bytearray, uid: int | str, field: str, value: int | str) -> tuple[int, str, int]:
    """Edit a verified field on recruited player `uid`; recomputes `summary.team_level` on level change."""
    uid_int = _parse_int(uid, 1, 0xFFFF, "player uid")
    canonical = resolve_player_field(field)
    _, off = find_player(d, uid_int)
    rel_off, fmt, low, high = PLAYER_FIELD_SPECS[canonical]
    n = _parse_int(value, low, high, f"player.{uid_int}.{canonical}")
    struct.pack_into(fmt, d, off + rel_off, n)
    if canonical == "level":
        sync_team_level(d)
    return uid_int, canonical, n


def parse_player_spec(spec: str) -> list[tuple[int, str, str]]:
    """Parse `UID:field=val[,field2=val2...]` or `UID.field=val` into `(uid, field, raw_val)` tuples."""
    if ":" in spec:
        uid_s, rest = spec.split(":", 1)
        uid = _parse_int(uid_s, 1, 0xFFFF, "player uid")
        edits: list[tuple[int, str, str]] = []
        for chunk in rest.split(","):
            chunk = chunk.strip()
            if not chunk:
                continue
            field, eq, val = chunk.partition("=")
            if not eq:
                raise SaveError(f"--player {spec!r}: expected field=value")
            edits.append((uid, field.strip(), val.strip()))
        if not edits:
            raise SaveError(f"--player {spec!r}: no field=value pairs given")
        return edits
    if "." in spec:
        uid_s, rest = spec.split(".", 1)
        uid = _parse_int(uid_s, 1, 0xFFFF, "player uid")
        field, eq, val = rest.partition("=")
        if not eq:
            raise SaveError(f"--player {spec!r}: expected UID.field=value or UID:field=value")
        return [(uid, field.strip(), val.strip())]
    raise SaveError(f"--player {spec!r}: expected UID:field=value or UID.field=value")


def apply(
    d: bytearray,
    *,
    prestige: int | str | None = None,
    friendship: int | str | None = None,
    player_name: str | None = None,
    team_name: str | None = None,
    sound: int | str | None = None,
    team_gloves: int | str | None = None,
    items: list[tuple[int | str, int | str]] | None = None,
    player_edits: list[tuple[int | str, str, int | str]] | None = None,
    assignments: list[str] | None = None,
) -> list[str]:
    """Apply confirmed edits atomically (all-or-nothing) with mirror sync, team_level & 4-CRC32 update."""
    verify(d, require_active=True)
    work = bytearray(d)
    done: list[str] = []

    if prestige is not None:
        val = set_prestige(work, prestige)
        done.append(f"prestige={val}")
    if friendship is not None:
        val = set_friendship(work, friendship)
        done.append(f"friendship={val}")
    if player_name is not None:
        set_player_name(work, player_name)
        done.append(f"player_name={player_name!r}")
    if team_name is not None:
        set_team_name(work, team_name)
        done.append(f"team_name={team_name!r}")
    if sound is not None:
        val = set_sound_mode(work, sound)
        done.append(f"sound={SOUND_LABELS[val]}")
    if team_gloves is not None:
        val = set_team_gloves(work, team_gloves)
        done.append(f"team.gloves={val}")
    for item_id, count in items or []:
        k, c = set_item(work, item_id, count)
        done.append(f"item.{k}={c}")
    for uid, field, val in player_edits or []:
        u, canon, n = set_player_field(work, uid, field, val)
        done.append(f"player.{u}.{canon}={n}")

    for raw in assignments or []:
        lhs, eq, rhs = raw.partition("=")
        if not eq:
            raise SaveError(f"{raw!r}: expected field=value")
        key = lhs.strip()
        parts = key.split(".")
        if key in ("prestige", "money"):
            val = set_prestige(work, rhs)
            done.append(f"prestige={val}")
        elif key == "friendship":
            val = set_friendship(work, rhs)
            done.append(f"friendship={val}")
        elif key == "player_name":
            set_player_name(work, rhs)
            done.append(f"player_name={rhs!r}")
        elif key == "team_name":
            set_team_name(work, rhs)
            done.append(f"team_name={rhs!r}")
        elif key == "sound":
            val = set_sound_mode(work, rhs)
            done.append(f"sound={SOUND_LABELS[val]}")
        elif key == "team.gloves":
            val = set_team_gloves(work, rhs)
            done.append(f"team.gloves={val}")
        elif len(parts) == 2 and parts[0] == "item":
            k, c = set_item(work, parts[1], rhs)
            done.append(f"item.{k}={c}")
        elif len(parts) == 3 and parts[0] == "player":
            u, canon, n = set_player_field(work, parts[1], parts[2], rhs)
            done.append(f"player.{u}.{canon}={n}")
        else:
            raise SaveError(
                f"{key!r}: unsupported assignment "
                "(use prestige, friendship, player_name, team_name, sound, team.gloves, "
                "item.ID, or player.UID.FIELD)"
            )

    if work[B_ANTI_TAMPER_FLAG] != 0x00:
        raise SaveError(
            f"refusing to write save: anti-tamper byte at 0x11F1 is {work[B_ANTI_TAMPER_FLAG]:#04x}"
        )

    sync_team_level(work)
    fix_crcs(work)
    d[:] = work
    return done


# ---------------------------------------------------------------------------
# CLI formatting & entry point

def _format_players_table(players: list[dict]) -> str:
    if not players:
        return "(no recruited players)"
    header = (
        f"{'Slot':>4} {'UID':>5} {'Lv':>3} {'XP':>9} {'FP':>4} {'TP':>4} "
        f"{'Kik':>3} {'Bod':>3} {'Grd':>3} {'Ctl':>3} {'Spd':>3} {'Gut':>3} {'Sta':>3}  Moves"
    )
    lines = [header, "-" * len(header)]
    for p in players:
        st = p["trained_stats"]
        moves = [m for m in p["special_moves"] if m != 0]
        moves_str = ",".join(str(m) for m in moves) if moves else "-"
        lines.append(
            f"{p['slot']:>4} {p['uid']:>5} {p['level']:>3} {p['xp']:>9} "
            f"{p['current_fp']:>4} {p['current_tp']:>4} "
            f"{st['kick']:>3} {st['body']:>3} {st['guard']:>3} {st['control']:>3} "
            f"{st['speed']:>3} {st['guts']:>3} {st['stamina']:>3}  {moves_str}"
        )
    return "\n".join(lines)


def _check_distinct_out(save_path: Path, out_path: Path) -> None:
    if out_path.exists() and out_path.resolve() == save_path.resolve():
        raise SaveError("--out is the input save itself: write edits to a separate file")


def build_parser() -> argparse.ArgumentParser:
    ap = argparse.ArgumentParser(
        prog="ie3_save.py",
        description="Inspect, verify, and safely edit Inazuma Eleven 3 (3DS EU) save files.",
    )
    ap.add_argument("save", type=Path, help="path to ina3{O,B,S}_save.dat")

    # Inspection / verification
    ap.add_argument("--check", action="store_true", help="verify structure, 0x11F1 == 0x00, and all 4 IEEE CRC32s")
    ap.add_argument("--info", action="store_true", help="print full save metadata, mirrors, team, and roster as JSON")
    ap.add_argument("--players", action="store_true", help="list all occupied recruited player slots")
    ap.add_argument("--json", action="store_true", help="emit JSON output for --check and --players")

    # Safe editing options (require -o/--out)
    ap.add_argument("-o", "--out", type=Path, help="output save path for edits (never overwrites input)")
    ap.add_argument("--prestige", type=str, help="set Prestige points (0..999999) in Body and Summary")
    ap.add_argument("--friendship", type=str, help="set Friendship points (0..999999) in Body")
    ap.add_argument("--player-name", type=str, help="set player name (EU/Shift-JIS) in Body and Summary")
    ap.add_argument("--team-name", type=str, help="set team name (EU/Shift-JIS) in Body and Summary")
    ap.add_argument("--sound", type=str, help="set sound mode: speakers (0) or headphones (1)")
    ap.add_argument("--team-gloves", type=str, help="set GK gloves ID in Team Header (0x3C5C & 0x3C72)")
    ap.add_argument("--item", action="append", default=[], metavar="ID=COUNT", help="set inventory item quantity (0..99)")
    ap.add_argument(
        "--player",
        action="append",
        default=[],
        metavar="UID:FIELD=VAL",
        help="edit recruited player slot (e.g. 1:level=25,kick=10,guard=15,control=12)",
    )
    ap.add_argument(
        "--set",
        dest="assignments",
        action="append",
        default=[],
        metavar="FIELD=VAL",
        help="generic assignment (prestige=N, friendship=N, item.ID=N, player.UID.FIELD=N, ...)",
    )
    ap.add_argument(
        "--fix-crc",
        action="store_true",
        help="recompute summary.team_level and all 4 IEEE CRC32s without requiring valid input CRCs",
    )
    return ap


def main(argv: list[str] | None = None) -> int:
    ap = build_parser()
    args = ap.parse_args(argv)

    has_edits = any([
        args.prestige is not None,
        args.friendship is not None,
        args.player_name is not None,
        args.team_name is not None,
        args.sound is not None,
        args.team_gloves is not None,
        bool(args.item),
        bool(args.player),
        bool(args.assignments),
    ])
    has_action = args.check or args.info or args.players or has_edits or args.fix_crc
    if not has_action:
        ap.print_help(sys.stderr)
        return 2

    try:
        raw = args.save.read_bytes()
    except OSError as e:
        print(f"error: cannot read {args.save}: {e}", file=sys.stderr)
        return 1

    try:
        if has_edits or args.fix_crc:
            if args.out is None:
                raise SaveError("editing or --fix-crc requires -o/--out PATH (input is never overwritten)")
            _check_distinct_out(args.save, args.out)
            buf = bytearray(raw)
            if args.fix_crc and not has_edits:
                chk = check(buf)
                if not chk["anti_tamper_ok"]:
                    raise SaveError(
                        f"runtime anti-tamper byte at 0x11F1 is non-zero ({chk['anti_tamper_byte']:#04x})"
                    )
                if chk["slot_active"] == 1:
                    sync_team_level(buf)
                written = fix_crcs(buf)
                args.out.write_bytes(bytes(buf))
                summary = ", ".join(f"{k}={v:#010x}" for k, v in written.items())
                print(f"{args.out}: crc fixed ({summary})")
                raw = bytes(buf)
            else:
                item_pairs: list[tuple[str, str]] = []
                for spec in args.item:
                    k_s, eq, c_s = spec.partition("=")
                    if not eq:
                        raise SaveError(f"--item {spec!r}: expected ID=COUNT")
                    item_pairs.append((k_s.strip(), c_s.strip()))
                player_edits: list[tuple[int, str, str]] = []
                for spec in args.player:
                    player_edits.extend(parse_player_spec(spec))
                done = apply(
                    buf,
                    prestige=args.prestige,
                    friendship=args.friendship,
                    player_name=args.player_name,
                    team_name=args.team_name,
                    sound=args.sound,
                    team_gloves=args.team_gloves,
                    items=item_pairs,
                    player_edits=player_edits,
                    assignments=args.assignments,
                )
                args.out.write_bytes(bytes(buf))
                print(f"{args.out}: {', '.join(done)}")
                raw = bytes(buf)

        if args.check:
            chk = check(raw)
            mismatches = mirror_mismatches(raw) if chk["slot_active"] == 1 else []
            payload = {
                "slot_active": chk["slot_active"],
                "has_extra": chk["has_extra"],
                "crc_ok": chk["crc_ok"],
                "crcs": {
                    k: {"stored": f"{s:#010x}", "computed": f"{c:#010x}"}
                    for k, (s, c) in chk["crcs"].items()
                },
                "anti_tamper_byte": f"{chk['anti_tamper_byte']:#04x}",
                "anti_tamper_ok": chk["anti_tamper_ok"],
                "mirrors_in_sync": len(mismatches) == 0,
                "mirror_mismatches": mismatches,
                "all_ok": chk["all_ok"],
            }
            if args.json:
                print(json.dumps(payload, ensure_ascii=False, indent=2))
            else:
                status = "OK" if chk["all_ok"] else "FAIL"
                crc_parts = " ".join(f"{k}={'ok' if ok else 'BAD'}" for k, ok in chk["crc_ok"].items())
                slot_lbl = "active" if chk["slot_active"] == 1 else "empty"
                print(
                    f"{status}: slot={slot_lbl} {crc_parts} "
                    f"anti_tamper(0x11F1)={chk['anti_tamper_byte']:#04x}"
                )
                if mismatches:
                    print(f"warning: Body/Summary mirror mismatch: {', '.join(mismatches)}", file=sys.stderr)
            if not chk["all_ok"]:
                return 1

        if args.info:
            print(json.dumps(info(raw), ensure_ascii=False, indent=2))

        if args.players:
            chk = check(raw)
            if chk["slot_active"] == 0:
                players: list[dict] = []
            else:
                players = read_players(raw)
            if args.json:
                print(json.dumps(players, ensure_ascii=False, indent=2))
            else:
                print(_format_players_table(players))

        return 0
    except SaveError as e:
        print(f"error: {e}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
