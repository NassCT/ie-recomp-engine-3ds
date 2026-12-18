# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
"""Unit tests for tools/ie3_save.py and C++/Python IE3 save schema parity (synthetic saves only)."""
from __future__ import annotations

import contextlib
import io
import json
import re
import struct
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import ie3_save  # noqa: E402


def make_synthetic_save(
    *,
    save_count: int = 4,
    slot_active: int = 1,
    has_extra: int = 1,
    play_frames: int = 360_000,
    chapter: int = 3,
    area_id: int = 37,
    prestige: int = 1234,
    friendship: int = 567,
    player_name: str = "Mark",
    team_name: str = "Inazuma",
    summary_aux_u32: int = 0x11223344,
    summary_state_u32: int = 0x55667788,
    battles_4v4_played: int = 6,
    battles_4v4_won: int = 5,
    matches_11v11_won: int = 2,
    sound_mode: int = 0,
    story_step: int = 10400,
    map_label: str = "mr07b03_mn",
    location_name: str = "Raimon Gate",
    objective: str = "Head to the pitch!",
    map_id: str = "mr07b03",
    players: list[dict] | None = None,
    lineup_story: list[int] | None = None,
    overworld_party: list[int] | None = None,
    inventory: dict[int, int] | None = None,
) -> bytearray:
    """Build a valid 64 KiB synthetic IE3 save buffer (no real game data)."""
    buf = bytearray(ie3_save.SIZE)

    # Header (0x0000..0x003F)
    buf[ie3_save.H_MAGIC:ie3_save.H_MAGIC + len(ie3_save.MAGIC)] = ie3_save.MAGIC
    struct.pack_into("<I", buf, ie3_save.H_SAVE_COUNT, save_count)
    struct.pack_into("<I", buf, ie3_save.H_SCHEMA_VERSION, ie3_save.SCHEMA_VERSION_VALUE)
    struct.pack_into("<I", buf, ie3_save.H_RECORD_OFFSET, ie3_save.RECORD_OFFSET_VALUE)
    buf[ie3_save.H_SLOT_ACTIVE] = slot_active
    buf[ie3_save.H_HAS_EXTRA] = has_extra

    if slot_active == 0:
        ie3_save.fix_crcs(buf)
        return buf

    # Default roster & lineups
    if players is None:
        players = [
            {
                "slot": 0, "uid": 1, "level": 10, "join_level": 1, "xp": 1500,
                "goals": 2, "games": 5, "fp": 70, "tp": 90,
                "wear_kit": 479, "boots": 971, "acc1": 10, "acc2": 20,
                "trained_fp": 5, "trained_tp": 6,
                "moves": [422, 102, 0, 0, 0, 0], "uses": [20, 4, 0, 0, 0, 0],
                "trained": (1, 2, 3, 4, 5, 6, 7),  # kick, body, guard, control, speed, guts, stamina
                "shirt": 1, "order": 1, "flags": 0x1700, "training_count": 3, "stat_init": 1,
                "aux": (16, 25, 34, 10),
            },
            {
                "slot": 1, "uid": 2, "level": 11, "join_level": 1, "xp": 1800,
                "goals": 4, "games": 5, "fp": 65, "tp": 60,
                "wear_kit": 479, "boots": 971, "acc1": 0, "acc2": 0,
                "trained_fp": 0, "trained_tp": 0,
                "moves": [102, 0, 0, 0, 0, 0], "uses": [6, 0, 0, 0, 0, 0],
                "trained": (0, 0, 0, 0, 0, 0, 0),
                "shirt": 10, "order": 2, "flags": 0x1040, "training_count": 0, "stat_init": 1,
                "aux": (13, 21, 14, 30),
            },
            {
                "slot": 2, "uid": 11, "level": 9, "join_level": 1, "xp": 1200,
                "goals": 1, "games": 3, "fp": 62, "tp": 88,
                "wear_kit": 479, "boots": 971, "acc1": 0, "acc2": 0,
                "trained_fp": 0, "trained_tp": 0,
                "moves": [141, 0, 0, 0, 0, 0], "uses": [6, 0, 0, 0, 0, 0],
                "trained": (0, 0, 0, 0, 0, 0, 0),
                "shirt": 9, "order": 3, "flags": 0x1000, "training_count": 0, "stat_init": 1,
                "aux": (23, 13, 38, 26),
            },
        ]
    if lineup_story is None:
        lineup_story = [p["uid"] for p in players]
    if overworld_party is None:
        overworld_party = ([p["uid"] for p in players] + [0, 0, 0, 0])[:4]
    if inventory is None:
        inventory = {16: 3, 101: 1, 951: 2}

    # Summary constants & mirrors (0x0040..0x00C7)
    struct.pack_into("<I", buf, ie3_save.S_FORMAT_MAGIC, ie3_save.FORMAT_MAGIC_VALUE)
    struct.pack_into("<I", buf, ie3_save.S_SUMMARY_PLUS_BODY_SIZE, ie3_save.SUMMARY_PLUS_BODY_SIZE_VALUE)
    struct.pack_into("<I", buf, ie3_save.S_PLAY_FRAMES, play_frames)
    buf[ie3_save.S_CHAPTER] = chapter
    buf[ie3_save.S_ACTIVE_PARTY_COUNT] = sum(1 for u in lineup_story if u)
    buf[ie3_save.S_ROSTER_COUNT] = len(players)
    struct.pack_into("<I", buf, ie3_save.S_PRESTIGE, prestige)
    buf[ie3_save.S_AREA_ID] = area_id
    struct.pack_into("<I", buf, ie3_save.S_AUX_U32, summary_aux_u32)
    struct.pack_into("<I", buf, ie3_save.S_EXTRA_SIZE, ie3_save.EXTRA_SIZE_VALUE)
    for idx, uid in enumerate((overworld_party + [0, 0, 0, 0])[:4]):
        struct.pack_into("<H", buf, ie3_save.S_PARTY_FACE_UIDS + 2 * idx, uid)
    struct.pack_into("<I", buf, ie3_save.S_STATE_U32, summary_state_u32)

    # Body Block 1 (0x00C8..0x11F7)
    for item_id, count in inventory.items():
        buf[ie3_save.B_INVENTORY + item_id] = count
    ie3_save.set_player_name(buf, player_name)
    struct.pack_into("<I", buf, ie3_save.B_PRESTIGE, prestige)
    struct.pack_into("<I", buf, ie3_save.B_FRIENDSHIP, friendship)
    struct.pack_into("<I", buf, ie3_save.B_PLAY_FRAMES, play_frames)
    struct.pack_into("<I", buf, ie3_save.B_AUX_U32, summary_aux_u32)
    buf[ie3_save.B_AREA_ID] = area_id
    buf[ie3_save.B_CHAPTER] = chapter
    struct.pack_into("<I", buf, ie3_save.B_BATTLES_4V4_PLAYED, battles_4v4_played)
    struct.pack_into("<I", buf, ie3_save.B_BATTLES_4V4_WON, battles_4v4_won)
    buf[ie3_save.B_OVERWORLD_PARTY_COUNT] = sum(1 for u in overworld_party if u)
    struct.pack_into("<H", buf, ie3_save.B_MATCHES_11V11_WON, matches_11v11_won)
    buf[ie3_save.B_SOUND_MODE] = sound_mode
    buf[ie3_save.B_ANTI_TAMPER_FLAG] = 0x00

    # Body Block 2: Players (0x11F8..0x3C27)
    for idx, p in enumerate(players):
        slot = p.get("slot", idx)
        off = ie3_save.PLAYERS + slot * ie3_save.PLAYER_SIZE
        struct.pack_into("<I", buf, off + ie3_save.P_XP, p.get("xp", 0))
        struct.pack_into("<H", buf, off + ie3_save.P_UID, p["uid"])
        struct.pack_into("<H", buf, off + ie3_save.P_GOALS, p.get("goals", 0))
        struct.pack_into("<H", buf, off + ie3_save.P_GAMES, p.get("games", 0))
        struct.pack_into("<H", buf, off + ie3_save.P_WEAR_KIT, p.get("wear_kit", 0))
        struct.pack_into("<H", buf, off + ie3_save.P_EQUIP_BOOTS, p.get("boots", 0))
        struct.pack_into("<H", buf, off + ie3_save.P_EQUIP_ACC1, p.get("acc1", 0))
        struct.pack_into("<H", buf, off + ie3_save.P_EQUIP_ACC2, p.get("acc2", 0))
        struct.pack_into("<H", buf, off + ie3_save.P_TRAINED_FP, p.get("trained_fp", 0))
        struct.pack_into("<H", buf, off + ie3_save.P_TRAINED_TP, p.get("trained_tp", 0))
        struct.pack_into("<H", buf, off + ie3_save.P_CURRENT_FP, p.get("fp", 50))
        struct.pack_into("<H", buf, off + ie3_save.P_CURRENT_TP, p.get("tp", 50))
        moves = (list(p.get("moves", [])) + [0] * 6)[:6]
        uses = (list(p.get("uses", [])) + [0] * 6)[:6]
        for m_i, mid in enumerate(moves):
            struct.pack_into("<H", buf, off + ie3_save.P_SPECIAL_MOVES + 2 * m_i, mid)
            buf[off + ie3_save.P_MOVE_EVO_USES + m_i] = uses[m_i]
        buf[off + ie3_save.P_LEVEL] = p.get("level", 1)
        buf[off + ie3_save.P_JOIN_LEVEL] = p.get("join_level", 1)
        tr = p.get("trained", (0, 0, 0, 0, 0, 0, 0))
        buf[off + ie3_save.P_TRAINED_KICK] = tr[0]
        buf[off + ie3_save.P_TRAINED_BODY] = tr[1]
        buf[off + ie3_save.P_TRAINED_GUARD] = tr[2]
        buf[off + ie3_save.P_TRAINED_CONTROL] = tr[3]
        buf[off + ie3_save.P_TRAINED_SPEED] = tr[4]
        buf[off + ie3_save.P_TRAINED_GUTS] = tr[5]
        buf[off + ie3_save.P_TRAINED_STAMINA] = tr[6]
        buf[off + ie3_save.P_SHIRT_NUMBER] = p.get("shirt", 0)
        buf[off + ie3_save.P_ROSTER_ORDER] = p.get("order", 0)
        struct.pack_into("<H", buf, off + ie3_save.P_PLAYER_FLAGS, p.get("flags", 0))
        buf[off + ie3_save.P_TRAINING_COUNT] = p.get("training_count", 0)
        buf[off + ie3_save.P_STAT_INIT_FLAG] = p.get("stat_init", 1)
        aux = p.get("aux", (0, 0, 0, 0))
        buf[off + ie3_save.P_UNITSTAT_AUX:off + ie3_save.P_UNITSTAT_AUX + 4] = bytes(aux)

    # Body Block 3: Team Header & Lineups (0x3C28..0x3D23)
    ie3_save.set_team_name(buf, team_name)
    struct.pack_into("<H", buf, ie3_save.T_TEAM_ID, 16)
    struct.pack_into("<H", buf, ie3_save.T_FORMATION_ID, 1)
    struct.pack_into("<H", buf, ie3_save.T_KIT_WEARSET_ID, 481)
    struct.pack_into("<H", buf, ie3_save.T_CAPTAIN_UID, players[0]["uid"] if players else 0)
    struct.pack_into("<H", buf, ie3_save.T_DEFAULT_FIELD_BOOTS, 971)
    struct.pack_into("<H", buf, ie3_save.T_DEFAULT_GK_BOOTS, 971)
    struct.pack_into("<H", buf, ie3_save.T_GLOVES_ID, 991)
    struct.pack_into("<H", buf, ie3_save.T_EMBLEM_OR_COACH, 1)
    struct.pack_into("<H", buf, ie3_save.T_ACTIVE_GLOVES_ID, 991)
    for idx, uid in enumerate((lineup_story + [0] * 16)[:16]):
        struct.pack_into("<H", buf, ie3_save.T_LINEUP_STORY + 2 * idx, uid)
    for idx, uid in enumerate((overworld_party + [0, 0, 0, 0])[:4]):
        struct.pack_into("<H", buf, ie3_save.T_OVERWORLD_PARTY_4 + 2 * idx, uid)
        buf[ie3_save.T_OVERWORLD_PARTY_ORDER + idx] = idx + 1 if uid else 0

    # Place / Objective / Story
    buf[ie3_save.B_MAP_LABEL:ie3_save.B_MAP_LABEL + ie3_save.B_MAP_LABEL_LEN] = ie3_save.encode_text(
        map_label, ie3_save.B_MAP_LABEL_LEN
    )
    buf[ie3_save.B_LOCATION_NAME:ie3_save.B_LOCATION_NAME + ie3_save.B_LOCATION_NAME_LEN] = ie3_save.encode_text(
        location_name, ie3_save.B_LOCATION_NAME_LEN
    )
    buf[ie3_save.B_OBJECTIVE:ie3_save.B_OBJECTIVE + ie3_save.B_OBJECTIVE_LEN] = ie3_save.encode_text(
        objective, ie3_save.B_OBJECTIVE_LEN
    )
    buf[ie3_save.B_MAP_ID:ie3_save.B_MAP_ID + ie3_save.B_MAP_ID_LEN] = ie3_save.encode_text(
        map_id, ie3_save.B_MAP_ID_LEN
    )
    struct.pack_into("<i", buf, ie3_save.B_STORY_STEP, story_step)

    # Non-trivial Extra region bytes so extra_crc is exercised meaningfully
    buf[ie3_save.EXTRA_RANGE[0]] = 0x42
    buf[ie3_save.EXTRA_RANGE[1] - 1] = 0x99

    ie3_save.sync_team_level(buf)
    ie3_save.fix_crcs(buf)
    return buf


class TextCodecTest(unittest.TestCase):
    def test_german_eszett_and_left_brace_do_not_collide(self):
        encoded = ie3_save.encode_text("Fußballstraße", 24)
        self.assertEqual(len(encoded), 24)
        self.assertEqual(encoded[:14], b"Fu\x7bballstra\x7be\x00")
        self.assertEqual(ie3_save.decode_text(encoded), "Fußballstraße")

        brace = ie3_save.encode_text("{Aß}", 16)
        self.assertEqual(brace[:6], b"\x81\x6fA\x7b}\x00")
        self.assertEqual(ie3_save.decode_text(brace), "{Aß}")

    def test_eu_charset_high_full_roundtrip(self):
        for idx, ch in enumerate(ie3_save.EU_CHARSET_HIGH):
            byte_val = 0xA1 + idx
            if ch is None:
                self.assertEqual(byte_val, 0xB0)
                self.assertEqual(ie3_save.decode_text(bytes([byte_val, 0x00])), "")
            else:
                enc = ie3_save.encode_text(ch, 4)
                self.assertEqual(enc, bytes([byte_val, 0, 0, 0]))
                self.assertEqual(ie3_save.decode_text(enc), ch)

    def test_cpp_reference_decode_vectors(self):
        # Exact vectors from runtime/tests/test_ie3_save.cpp
        eu_raw = bytes([
            0xDF, ord("C"), ord("a"), ord("f"), 0xBA, ord(" "), ord("c"), 0xB6, ord("u"), ord("r"),
            ord(" "), 0xB8, ord("a"), ord(" "), 0xC2, ord("o"), ord(" "), 0xB0, 0xCE, 0xA5, 0x00,
        ])
        self.assertEqual(ie3_save.decode_text(eu_raw), "¡Café cœur ça ño €¿")

        sjis_punct = bytes([
            ord("M"), ord("a"), ord("r"), ord("k"), 0x81, 0x66, ord("s"), 0x81, 0x40,
            0x81, 0x69, ord("A"), 0x81, 0x5E, ord("B"), 0x81, 0x6A,
            0x81, 0x45, 0x81, 0x5B, 0x81, 0x7C, 0x00,
        ])
        self.assertEqual(ie3_save.decode_text(sjis_punct), "Mark's (A/B)·ー-")

        fw_ascii = bytes([0x82, 0x60, 0x82, 0x50, 0x82, 0x9A, 0x00])
        self.assertEqual(ie3_save.decode_text(fw_ascii), "A1z")

        weird = bytes([ord("O"), ord("K"), 0x89, 0x99, 0x01, 0x7F, ord("!"), 0xE0])
        self.assertEqual(ie3_save.decode_text(weird), "OK!")

    def test_hiragana_and_katakana_roundtrip(self):
        # Includes Katakana boundary across 0x7E (ミ U+30DF) and 0x80 (ム U+30E0)
        sample = "いなずまイナズマミムヶー"
        enc = ie3_save.encode_text(sample, 32)
        self.assertEqual(ie3_save.decode_text(enc), sample)

    def test_encode_rejects_unsupported_chars_and_overflow(self):
        with self.assertRaises(ie3_save.SaveError):
            ie3_save.encode_text("Bad\x01Char", 16)
        with self.assertRaises(ie3_save.SaveError):
            ie3_save.encode_text("漢字", 16)
        # Boundary: 22 bytes fits in 23-byte buffer (+ NUL), 23 bytes does not
        ok = ie3_save.encode_text("A" * 22, 23)
        self.assertEqual(len(ok), 23)
        self.assertEqual(ok[-1], 0)
        with self.assertRaises(ie3_save.SaveError):
            ie3_save.encode_text("A" * 23, 23)


class CrcAndValidationTest(unittest.TestCase):
    def test_crc32_standard_vector(self):
        self.assertEqual(ie3_save.crc32(b"123456789", 0, 9), 0xCBF43926)

    def test_valid_active_and_no_extra_saves(self):
        buf = make_synthetic_save(has_extra=1)
        chk = ie3_save.verify(buf)
        self.assertTrue(chk["all_ok"])
        self.assertEqual(set(chk["crc_ok"].keys()), {"header", "summary", "body", "extra"})

        buf_no_extra = make_synthetic_save(has_extra=0)
        # Mutating Extra region while has_extra == 0 must not fail validation
        buf_no_extra[ie3_save.EXTRA_RANGE[0] + 10] ^= 0xFF
        chk2 = ie3_save.verify(buf_no_extra)
        self.assertTrue(chk2["all_ok"])
        self.assertEqual(set(chk2["crc_ok"].keys()), {"header", "summary", "body"})

    def test_four_crc_corruption_detection_and_fix_order(self):
        base = make_synthetic_save(has_extra=1)

        # 1) Header CRC
        b = bytearray(base)
        b[ie3_save.H_SAVE_COUNT] ^= 0x01
        chk = ie3_save.check(b)
        self.assertFalse(chk["crc_ok"]["header"])
        self.assertTrue(chk["crc_ok"]["summary"] and chk["crc_ok"]["body"] and chk["crc_ok"]["extra"])

        # 2) Summary CRC
        b = bytearray(base)
        b[ie3_save.S_PLAY_FRAMES] ^= 0x80
        chk = ie3_save.check(b)
        self.assertTrue(chk["crc_ok"]["header"])
        self.assertFalse(chk["crc_ok"]["summary"])

        # 3) Body CRC
        b = bytearray(base)
        b[ie3_save.B_BATTLES_4V4_WON] ^= 0x01
        chk = ie3_save.check(b)
        self.assertTrue(chk["crc_ok"]["header"] and chk["crc_ok"]["summary"])
        self.assertFalse(chk["crc_ok"]["body"])

        # 4) Extra CRC
        b = bytearray(base)
        b[ie3_save.EXTRA_RANGE[0] + 123] ^= 0xAA
        chk = ie3_save.check(b)
        self.assertTrue(chk["crc_ok"]["header"] and chk["crc_ok"]["summary"] and chk["crc_ok"]["body"])
        self.assertFalse(chk["crc_ok"]["extra"])

        # Mutate ALL 4 regions simultaneously and call fix_crcs() once -> must pass verify()
        b = bytearray(base)
        b[ie3_save.H_SAVE_COUNT] ^= 0x01
        b[ie3_save.S_STATE_U32] ^= 0x02
        b[ie3_save.B_BATTLES_4V4_PLAYED] ^= 0x04
        b[ie3_save.EXTRA_RANGE[0] + 4096] ^= 0x08
        ie3_save.fix_crcs(b)
        self.assertTrue(ie3_save.verify(b)["all_ok"])

    def test_empty_corrupt_and_anti_tamper_handling(self):
        empty = make_synthetic_save(slot_active=0)
        chk = ie3_save.check(empty)
        self.assertTrue(chk["all_ok"])
        self.assertEqual(chk["slot_active"], 0)
        self.assertTrue(ie3_save.info(empty)["empty"])
        self.assertTrue(ie3_save.verify(empty, require_active=False)["all_ok"])
        with self.assertRaises(ie3_save.SaveError):
            ie3_save.verify(empty, require_active=True)

        # slot_active == 2 (corrupt)
        corrupt = bytearray(make_synthetic_save())
        corrupt[ie3_save.H_SLOT_ACTIVE] = 2
        with self.assertRaises(ie3_save.SaveError):
            ie3_save.check(corrupt)

        # Non-zero anti-tamper byte 0x11F1
        tainted = make_synthetic_save()
        tainted[ie3_save.B_ANTI_TAMPER_FLAG] = 0x01
        ie3_save.fix_crcs(tainted)
        chk_t = ie3_save.check(tainted)
        self.assertFalse(chk_t["anti_tamper_ok"])
        self.assertFalse(chk_t["all_ok"])
        with self.assertRaises(ie3_save.SaveError):
            ie3_save.verify(tainted)

    def test_structural_rejections(self):
        valid = make_synthetic_save()
        with self.assertRaises(ie3_save.SaveError):
            ie3_save.check(valid[:-1])
        with self.assertRaises(ie3_save.SaveError):
            ie3_save.check(bytearray(ie3_save.SIZE))
        for off, bad_val in (
            (ie3_save.H_SCHEMA_VERSION, 0x25),
            (ie3_save.H_RECORD_OFFSET, 0x80),
            (ie3_save.S_FORMAT_MAGIC, 0xDEADBEEF),
            (ie3_save.S_SUMMARY_PLUS_BODY_SIZE, 0x1234),
            (ie3_save.S_EXTRA_SIZE, 0x1234),
        ):
            b = bytearray(valid)
            struct.pack_into("<I", b, off, bad_val)
            with self.assertRaises(ie3_save.SaveError):
                ie3_save.check(b)


class MirrorAndTeamLevelTest(unittest.TestCase):
    def test_team_level_half_up_rounding_and_lineup_story_scoping(self):
        # Bench player (uid 99, level 99) is NOT in lineup_story -> must NOT affect team_level.
        cases = [
            ([1, 2], 2),              # 1.5 -> 2
            ([1, 1, 2], 1),           # 1.33 -> 1
            ([1, 2, 2], 2),           # 1.67 -> 2
            ([1, 1, 1, 2], 1),        # 1.25 -> 1
            ([1, 1, 2, 2], 2),        # 1.50 -> 2
            ([10, 11, 9], 10),        # exact 10
            ([50, 1, 1, 1, 2, 1, 1, 1, 2, 1, 1], 6),  # sum=62, (62+5)//11 = 6
        ]
        for levels, expected in cases:
            with self.subTest(levels=levels):
                roster = [{"slot": i, "uid": i + 1, "level": lv} for i, lv in enumerate(levels)]
                roster.append({"slot": 99, "uid": 999, "level": 99})  # bench only
                buf = make_synthetic_save(players=roster, lineup_story=[i + 1 for i in range(len(levels))])
                self.assertEqual(ie3_save.compute_team_level(buf), expected)
                self.assertEqual(buf[ie3_save.S_TEAM_LEVEL], expected)

    def test_mirror_mismatch_detection(self):
        buf = make_synthetic_save()
        self.assertEqual(ie3_save.mirror_mismatches(buf), [])

        # Modify only Body prestige without Summary -> flagged
        struct.pack_into("<I", buf, ie3_save.B_PRESTIGE, 9999)
        mismatches = ie3_save.mirror_mismatches(buf)
        self.assertTrue(any("prestige_points" in m for m in mismatches))


class EditAndSafetyTest(unittest.TestCase):
    def test_apply_updates_body_and_summary_mirrors_and_preserves_area_id(self):
        buf = make_synthetic_save(area_id=42)
        done = ie3_save.apply(
            buf,
            prestige=999_999,
            friendship=888_888,
            player_name="Léoß",
            team_name="Fußball Café 1234567",  # 20 bytes
            sound="headphones",
            team_gloves=995,
            items=[(0, 1), (1023, 99)],
        )
        self.assertTrue(done)
        self.assertTrue(ie3_save.verify(buf)["all_ok"])
        self.assertEqual(ie3_save.mirror_mismatches(buf), [])

        inf = ie3_save.info(buf)
        # Currencies: prestige mirrored in BOTH, friendship Body-only
        self.assertEqual(inf["summary"]["prestige_points"], 999_999)
        self.assertEqual(inf["body"]["prestige_points"], 999_999)
        self.assertEqual(inf["body"]["friendship_points"], 888_888)
        # Names mirrored in BOTH, area_id untouched at 0x008B
        self.assertEqual(inf["summary"]["player_name"], "Léoß")
        self.assertEqual(inf["body"]["player_name"], "Léoß")
        self.assertEqual(inf["summary"]["team_name"], "Fußball Café 1234567")
        self.assertEqual(inf["team"]["name"], "Fußball Café 1234567")
        self.assertEqual(buf[ie3_save.S_AREA_ID], 42)
        self.assertEqual(buf[ie3_save.B_AREA_ID], 42)
        # Sound, team gloves (both slots), and inventory boundary slots
        self.assertEqual(inf["body"]["sound_mode"], 1)
        self.assertEqual(inf["body"]["sound_mode_name"], "headphones")
        self.assertEqual(inf["team"]["team_gloves_id"], 995)
        self.assertEqual(inf["team"]["active_gloves_id"], 995)
        self.assertEqual(buf[ie3_save.B_INVENTORY + 0], 1)
        self.assertEqual(buf[ie3_save.B_INVENTORY + 1023], 99)

    def test_player_slot_exact_byte_offsets_for_guard_control_and_guts_stamina(self):
        buf = make_synthetic_save()
        ie3_save.apply(
            buf,
            player_edits=[
                (1, "level", 50),
                (1, "xp", 123456),
                (1, "kick", 11),
                (1, "body", 22),
                (1, "guard", 33),
                (1, "control", 44),
                (1, "speed", 55),
                (1, "guts", 66),
                (1, "stamina", 77),
                (1, "fp", 120),
                (1, "tp", 140),
                (1, "trained_fp", 15),
                (1, "trained_tp", 25),
                (1, "move2", 512),
                (1, "move_uses2", 40),
                (1, "boots", 980),
                (1, "acc1", 111),
                (1, "acc2", 222),
                (1, "goals", 17),
                (1, "games", 29),
                (1, "shirt", 7),
                (1, "training_count", 9),
            ],
        )
        self.assertTrue(ie3_save.verify(buf)["all_ok"])
        self.assertEqual(ie3_save.mirror_mismatches(buf), [])

        _, off = ie3_save.find_player(buf, 1)
        # CRITICAL live-verified byte order assertions:
        self.assertEqual(buf[off + 0x4F], 11)  # trained_kick
        self.assertEqual(buf[off + 0x50], 22)  # trained_body
        self.assertEqual(buf[off + 0x51], 33)  # trained_guard (NOT control!)
        self.assertEqual(buf[off + 0x52], 44)  # trained_control (NOT guard!)
        self.assertEqual(buf[off + 0x53], 55)  # trained_speed
        self.assertEqual(buf[off + 0x54], 66)  # trained_guts (NOT stamina!)
        self.assertEqual(buf[off + 0x55], 77)  # trained_stamina (NOT guts!)

        p1 = ie3_save.read_player(buf, 0, off)
        self.assertEqual(p1["level"], 50)
        self.assertEqual(p1["xp"], 123456)
        self.assertEqual(p1["trained_stats"], {
            "kick": 11, "body": 22, "guard": 33, "control": 44, "speed": 55, "guts": 66, "stamina": 77,
        })
        self.assertEqual(p1["special_moves"][2], 512)
        self.assertEqual(p1["move_evolution_uses"][2], 40)
        self.assertEqual(p1["equip_boots"], 980)
        self.assertEqual(p1["equip_accessory_1"], 111)
        self.assertEqual(p1["equip_accessory_2"], 222)
        # Summary team_level recomputed from [50, 11, 9] -> sum=70, (70 + 1) // 3 = 23
        self.assertEqual(buf[ie3_save.S_TEAM_LEVEL], 23)

    def test_refuses_equip_slot_3_and_invalid_bounds_atomically(self):
        buf = make_synthetic_save()
        snapshot = bytes(buf)

        # equip_slot_3 / gloves on a player must be refused cleanly
        for bad_field in ("equip_slot_3", "slot3", "gloves"):
            with self.assertRaises(ie3_save.SaveError) as ctx:
                ie3_save.apply(buf, prestige=5000, player_edits=[(1, bad_field, 991)])
            self.assertIn("Team Header", str(ctx.exception))
            self.assertEqual(bytes(buf), snapshot)  # All-or-nothing atomicity

        # Out-of-range currency / level / item / unknown UID
        for kwargs in (
            {"prestige": 1_000_000},
            {"friendship": -1},
            {"items": [(1024, 1)]},
            {"items": [(1, 100)]},
            {"player_edits": [(1, "level", 0)]},
            {"player_edits": [(1, "level", 100)]},
            {"player_edits": [(9999, "level", 10)]},
            {"team_name": "X" * 23},  # exceeds Summary 22 B + NUL
        ):
            with self.assertRaises(ie3_save.SaveError):
                ie3_save.apply(buf, **kwargs)
            self.assertEqual(bytes(buf), snapshot)

    def test_generic_assignments_syntax(self):
        buf = make_synthetic_save()
        done = ie3_save.apply(
            buf,
            assignments=[
                "prestige=7777",
                "friendship=3333",
                "player_name=Endou",
                "team_name=Raimon",
                "sound=1",
                "team.gloves=999",
                "item.50=12",
                "player.2.level=40",
                "player.2.guard=25",
            ],
        )
        self.assertEqual(len(done), 9)
        self.assertTrue(ie3_save.verify(buf)["all_ok"])
        self.assertEqual(ie3_save.mirror_mismatches(buf), [])
        # [10, 40, 9] -> sum=59, (59+1)//3 = 20
        self.assertEqual(buf[ie3_save.S_TEAM_LEVEL], 20)


class CliTest(unittest.TestCase):
    def _run_cli(self, argv: list[str]) -> tuple[int, str, str]:
        out_buf, err_buf = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out_buf), contextlib.redirect_stderr(err_buf):
            rc = ie3_save.main(argv)
        return rc, out_buf.getvalue(), err_buf.getvalue()

    def test_cli_check_info_players_and_edit_roundtrip(self):
        with tempfile.TemporaryDirectory() as td:
            td_path = Path(td)
            src = td_path / "ina3O_save.dat"
            out = td_path / "edited.dat"
            src.write_bytes(bytes(make_synthetic_save()))

            # --check
            rc, stdout, _ = self._run_cli([str(src), "--check"])
            self.assertEqual(rc, 0)
            self.assertIn("OK:", stdout)

            rc, stdout, _ = self._run_cli([str(src), "--check", "--json"])
            self.assertEqual(rc, 0)
            self.assertTrue(json.loads(stdout)["all_ok"])

            # --info
            rc, stdout, _ = self._run_cli([str(src), "--info"])
            self.assertEqual(rc, 0)
            data = json.loads(stdout)
            self.assertEqual(data["summary"]["player_name"], "Mark")
            self.assertEqual(data["body"]["friendship_points"], 567)
            self.assertTrue(data["mirrors_in_sync"])

            # --players (table and JSON)
            rc, stdout, _ = self._run_cli([str(src), "--players"])
            self.assertEqual(rc, 0)
            self.assertIn("Grd", stdout)
            rc, stdout, _ = self._run_cli([str(src), "--players", "--json"])
            self.assertEqual(rc, 0)
            self.assertEqual(len(json.loads(stdout)), 3)

            # Refuse overwriting input in-place and missing --out
            rc, _, stderr = self._run_cli([str(src), "--prestige", "5000"])
            self.assertEqual(rc, 1)
            self.assertIn("--out", stderr)

            rc, _, stderr = self._run_cli([str(src), "-o", str(src), "--prestige", "5000"])
            self.assertEqual(rc, 1)
            self.assertIn("separate file", stderr)

            # Full edit into separate file
            rc, stdout, _ = self._run_cli([
                str(src), "-o", str(out),
                "--prestige", "4242",
                "--friendship", "1313",
                "--player-name", "Fuß",
                "--team-name", "Éclair",
                "--item", "5=15",
                "--player", "1:level=30,guard=21,control=22,guts=23,stamina=24",
                "--check",
            ])
            self.assertEqual(rc, 0)
            self.assertIn("OK:", stdout)

            # Verify edited file and confirm source file is untouched
            ed = ie3_save.info(out.read_bytes())
            self.assertTrue(ed["header"]["all_ok"])
            self.assertTrue(ed["mirrors_in_sync"])
            self.assertEqual(ed["summary"]["prestige_points"], 4242)
            self.assertEqual(ed["body"]["friendship_points"], 1313)
            self.assertEqual(ed["summary"]["player_name"], "Fuß")
            self.assertEqual(ed["body"]["player_name"], "Fuß")
            self.assertEqual(ed["summary"]["team_name"], "Éclair")
            self.assertEqual(ed["team"]["name"], "Éclair")
            self.assertEqual(ie3_save.info(src.read_bytes())["summary"]["prestige_points"], 1234)

    def test_cli_fix_crc_and_bad_check_exit_code(self):
        with tempfile.TemporaryDirectory() as td:
            td_path = Path(td)
            bad = td_path / "bad.dat"
            fixed = td_path / "fixed.dat"
            buf = make_synthetic_save()
            buf[ie3_save.B_BATTLES_4V4_WON] ^= 0x05  # invalidate body_crc
            bad.write_bytes(bytes(buf))

            rc, stdout, _ = self._run_cli([str(bad), "--check"])
            self.assertEqual(rc, 1)
            self.assertIn("FAIL:", stdout)

            rc, _, _ = self._run_cli([str(bad), "-o", str(fixed), "--fix-crc", "--check"])
            self.assertEqual(rc, 0)
            self.assertTrue(ie3_save.verify(fixed.read_bytes())["all_ok"])

            # No action returns 2
            rc, _, _ = self._run_cli([str(fixed)])
            self.assertEqual(rc, 2)


class SpecAndCppParityTest(unittest.TestCase):
    def test_python_offsets_match_cpp_ie3_save_h(self):
        header_text = (ROOT / "runtime" / "src" / "frontend" / "ie3_save.h").read_text(encoding="utf-8")
        expected_pairs = {
            "kMinSaveSize": ie3_save.SIZE,
            "kHeaderCrcOffset": ie3_save.HEADER_CRC,
            "kHeaderCrcRangeStart": ie3_save.HEADER_RANGE[0],
            "kHeaderCrcRangeSize": ie3_save.HEADER_RANGE[1] - ie3_save.HEADER_RANGE[0],
            "kMagicOffset": ie3_save.H_MAGIC,
            "kSaveCountOffset": ie3_save.H_SAVE_COUNT,
            "kSchemaVersionOffset": ie3_save.H_SCHEMA_VERSION,
            "kExpectedSchemaVersion": ie3_save.SCHEMA_VERSION_VALUE,
            "kRecordOffsetField": ie3_save.H_RECORD_OFFSET,
            "kExpectedRecordOffset": ie3_save.RECORD_OFFSET_VALUE,
            "kSlotActiveOffset": ie3_save.H_SLOT_ACTIVE,
            "kHasExtraOffset": ie3_save.H_HAS_EXTRA,
            "kSummaryCrcOffset": ie3_save.SUMMARY_CRC,
            "kSummaryCrcRangeStart": ie3_save.SUMMARY_RANGE[0],
            "kSummaryCrcRangeSize": ie3_save.SUMMARY_RANGE[1] - ie3_save.SUMMARY_RANGE[0],
            "kBodyCrcOffset": ie3_save.BODY_CRC,
            "kBodyCrcRangeStart": ie3_save.BODY_RANGE[0],
            "kBodyCrcRangeSize": ie3_save.BODY_RANGE[1] - ie3_save.BODY_RANGE[0],
            "kExtraCrcOffset": ie3_save.EXTRA_CRC,
            "kExtraCrcRangeStart": ie3_save.EXTRA_RANGE[0],
            "kExtraCrcRangeSize": ie3_save.EXTRA_RANGE[1] - ie3_save.EXTRA_RANGE[0],
            "kPlayFramesOffset": ie3_save.S_PLAY_FRAMES,
            "kChapterOffset": ie3_save.S_CHAPTER,
            "kTeamLevelOffset": ie3_save.S_TEAM_LEVEL,
            "kActivePartyCountOffset": ie3_save.S_ACTIVE_PARTY_COUNT,
            "kRosterCountOffset": ie3_save.S_ROSTER_COUNT,
            "kPrestigePointsOffset": ie3_save.S_PRESTIGE,
            "kPlayerNameOffset": ie3_save.S_PLAYER_NAME,
            "kPlayerNameMaxLen": ie3_save.S_PLAYER_NAME_LEN,
            "kTeamNameOffset": ie3_save.S_TEAM_NAME,
            "kTeamNameMaxLen": ie3_save.S_TEAM_NAME_LEN,
            "kBattles4v4WonOffset": ie3_save.B_BATTLES_4V4_WON,
            "kMatches11v11WonOffset": ie3_save.B_MATCHES_11V11_WON,
            "kLocationNameOffset": ie3_save.B_LOCATION_NAME,
            "kLocationNameMaxLen": ie3_save.B_LOCATION_NAME_LEN,
            "kStoryStepOffset": ie3_save.B_STORY_STEP,
        }
        for cpp_name, py_val in expected_pairs.items():
            m = re.search(rf"\b{cpp_name}\s*=\s*(0x[0-9A-Fa-f]+|\d+)", header_text)
            self.assertIsNotNone(m, f"Missing {cpp_name} in runtime/src/frontend/ie3_save.h")
            assert m is not None
            cpp_val = int(m.group(1), 0)
            self.assertEqual(cpp_val, py_val, f"Drift on {cpp_name}: C++={cpp_val:#x}, Python={py_val:#x}")

    def test_docs_ie3_save_documents_critical_rules_and_offsets(self):
        doc = (ROOT / "docs" / "IE3-SAVE.md").read_text(encoding="utf-8")
        for needle in (
            "0x08B40B10",
            "+0x08B40A48",
            "0x08B1E300",
            "0x11F1",
            "0x19150A04",
            "0x5A28",
            "0xA208",
            "trained_guard",
            "trained_control",
            "trained_guts",
            "trained_stamina",
            "lineup_story",
            "0x3C74",
            "tools/ie3_save.py",
        ):
            self.assertIn(needle, doc, f"docs/IE3-SAVE.md missing {needle!r}")
        self.assertNotIn("/home/", doc)


if __name__ == "__main__":
    unittest.main()
