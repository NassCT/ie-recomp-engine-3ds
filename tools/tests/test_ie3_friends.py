# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
"""Unit tests for tools/ie3_friends.py (synthetic saves only)."""
from __future__ import annotations

import contextlib
import io
import struct
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
sys.path.insert(0, str(ROOT / "tools" / "tests"))
import ie3_friends as f  # noqa: E402
import ie3_save as s  # noqa: E402
from test_ie3_save import make_synthetic_save  # noqa: E402

EXTRA = s.EXTRA_RANGE[0]


def player(slot: int) -> dict:
    return {"slot": slot, "uid": 100 + slot, "level": 10 + slot, "school": 1, "xp": 0, "goals": slot, "games": 40 - slot,
            "fp": 50, "tp": 50, "wear_kit": 1, "boots": 2, "acc1": 0, "acc2": 0, "trained_fp": 0, "trained_tp": 0,
            "moves": [0] * 6, "uses": [0] * 6, "trained": (0,) * 7, "shirt": slot + 1, "order": slot + 1,
            "flags": 0, "training_count": 0, "stat_init": 1, "aux": (0, 0, 0, 0)}


def save(name: str = "Alex", team: str = "Friends FC", count: int = 12) -> bytearray:
    d = make_synthetic_save(player_name=name, team_name=team, players=[player(i) for i in range(count)],
                            lineup_story=[100 + i for i in range(count)] + [0] * (16 - count))
    struct.pack_into("<H", d, s.T_NAME + f.H_FORMATION, 1)
    struct.pack_into("<H", d, s.T_NAME + f.H_CUP_FORMATION, 1)
    struct.pack_into("<I", d, EXTRA, f.VERSION)
    for i in range(16):  # no Connect team
        struct.pack_into("<H", d, s.T_LINEUP_CONNECT_1 + 2 * i, 0)
    s.fix_crcs(d)
    return d


class FriendsTeams(unittest.TestCase):
    def test_block_layout(self) -> None:
        self.assertEqual(f.E_TEAMS + f.TEAMS * f.TEAM_SIZE, f.E_RECORDS)
        self.assertEqual(f.E_RECORDS + f.TEAMS * f.RECORD_SIZE, f.E_OWN_CUPS)
        self.assertEqual(f.E_OWN_CUPS + 4 * f.CUP_SIZE, f.E_CUPS)
        self.assertEqual(f.E_CUPS + f.TEAMS * f.CUP_SIZE, s.EXTRA_RANGE[1] - EXTRA)
        self.assertEqual(f.T_PLAYERS + 16 * s.PLAYER_SIZE, f.T_HEADER)
        self.assertEqual(f.T_HEADER + f.HEADER_LEN, f.T_LINEUP)

    def test_add_list_remove(self) -> None:
        mine, friend = save("Me", "Mine"), save()
        before = bytes(mine)
        self.assertEqual(f.teams(mine), [])
        self.assertEqual(f.put(mine, f.team_from_save(friend), f.record_from_save(friend)), 1)
        self.assertTrue(all(s.check(mine)["crc_ok"].values()))
        self.assertEqual(f.teams(mine), [{
            "place": 1, "player": "Alex", "team": "Friends FC", "level": 16, "chapter": 3,
            "players": [100 + i for i in range(12)]}])
        self.assertEqual(mine[s.H_HAS_EXTRA + 0x100:EXTRA], before[s.H_HAS_EXTRA + 0x100:EXTRA])  # the game itself
        f.remove(mine, 1)
        self.assertEqual(bytes(mine), before)

    def test_team_is_playable(self) -> None:
        """What the game checks before a match: used, flag, 11 known players or more, each once and in the line-up."""
        t = f.team_from_save(save())
        self.assertEqual((t[f.T_USED], t[f.T_FLAGS]), (1, 1))
        lineup = [uid for uid in s.lineup(t, f.T_LINEUP) if uid]
        players = [s.u16(t, f.T_PLAYERS + i * s.PLAYER_SIZE + s.P_UID) for i in range(16)]
        self.assertEqual(sorted(uid for uid in players if uid), sorted(lineup))
        self.assertEqual(len(set(lineup)), 12)

    def test_connect_team_first_with_its_formation(self) -> None:
        d = save()
        struct.pack_into("<H", d, s.T_NAME + f.H_FORMATION, 5)
        struct.pack_into("<H", d, s.T_NAME + f.H_CUP_FORMATION, 9)
        s.fix_crcs(d)
        self.assertEqual(s.u16(f.team_from_save(d), f.T_HEADER + f.H_FORMATION), 5)
        for i in range(11):
            struct.pack_into("<H", d, s.T_LINEUP_CONNECT_1 + 2 * i, 110 - i)
        s.fix_crcs(d)
        t = f.team_from_save(d)
        self.assertEqual(s.lineup(t, f.T_LINEUP)[:11], [110 - i for i in range(11)])
        self.assertEqual(s.u16(t, f.T_HEADER + f.H_FORMATION), 9)
        self.assertEqual(s.u16(t, f.T_HEADER + f.H_CUP_FORMATION), 5)

    def test_national_team_name_is_shortened(self) -> None:
        t = f.team_from_save(save(team="Inazuma Japan"))
        self.assertEqual(s.decode_text(t[f.T_HEADER:f.T_HEADER + 32]), "Inazuma")

    def test_record(self) -> None:
        d = save()
        struct.pack_into("<2H", d, s.T_NAME + f.H_DUELS_WON, 3, 1)
        s.fix_crcs(d)
        r = f.record_from_save(d)
        self.assertEqual(struct.unpack_from("<6H", r, f.R_SCORERS), (111, 11, 110, 10, 109, 9))
        self.assertEqual(struct.unpack_from("<6H", r, f.R_CAPPED), (100, 40, 101, 39, 102, 38))
        self.assertEqual(struct.unpack_from("<2H", r, f.R_HOURS), (1, 40))  # 360 000 frames
        self.assertEqual((r[f.R_ROSTER], r[f.R_DUELS]), (12, 75))

    def test_places(self) -> None:
        mine = save("Me", "Mine")
        for i in range(f.TEAMS):
            other = save(f"P{i}")
            self.assertEqual(f.put(mine, f.team_from_save(other), f.record_from_save(other)), i + 1)
        again = save("P4")
        self.assertEqual(f.put(mine, f.team_from_save(again), f.record_from_save(again)), 5)  # same friend
        late = save("Late")
        with self.assertRaises(s.SaveError):
            f.put(mine, f.team_from_save(late), f.record_from_save(late))
        with self.assertRaises(s.SaveError):  # taken
            f.put(mine, f.team_from_save(late), f.record_from_save(late), 11)
        f.remove(mine, 11)
        self.assertEqual(f.put(mine, f.team_from_save(late), f.record_from_save(late), 11), 11)
        for bad in (0, 21, -1):
            with self.assertRaises(s.SaveError):
                f.remove(mine, bad)

    def test_tournament(self) -> None:
        cup = bytes([0x0A, 0, 1, 2, 3, 4, 5, 15, 0, 1, 15]) + b"Alex".ljust(17, b"\0")
        own = EXTRA + f.E_OWN_CUPS
        friend = save()
        self.assertEqual(f.cup_from_save(friend), b"")
        friend[own + f.CUP_SIZE:own + 2 * f.CUP_SIZE] = cup  # in the second place
        s.fix_crcs(friend)
        self.assertEqual(f.cup_from_save(friend), cup)
        for at, value in ((0, 0x02), (0, 0x88), (0, 0x0E), (7, 16), (10, 255), (27, 65)):  # not one of the game's
            bad = bytearray(friend)
            bad[own + f.CUP_SIZE + at] = value
            with self.subTest(at=at, value=value):
                self.assertEqual(f.cup_from_save(bad), b"")
        team, record = f.team_from_save(friend), f.record_from_save(friend)
        for place, kept in ((1, False), (11, True), (12, True)):
            mine = save("Nora", "Raimon")
            f.put(mine, team, record, place, cup)
            f.put(mine, team, record, place + 1, cup)
            o = EXTRA + f.E_CUPS + (place - 1) * f.CUP_SIZE
            self.assertEqual(mine[o:o + f.CUP_SIZE], cup)
            self.assertEqual(mine[EXTRA + f.E_TEAMS + (place - 1) * f.TEAM_SIZE + f.T_FLAGS], 3)
            # Among one's own once, for a favourite; the game asks for a received team.
            self.assertEqual(mine[own:own + 4 * f.CUP_SIZE], (cup if kept else b"").ljust(4 * f.CUP_SIZE, b"\0"))

    def test_refusals(self) -> None:
        with self.assertRaises(s.SaveError):
            f.team_from_save(save(count=10))
        for at, value in ((f.H_FORMATION, 0), (f.H_FORMATION, 50), (f.H_CUP_FORMATION, 0xFFFF)):
            bad = save()
            struct.pack_into("<H", bad, s.T_NAME + at, value)
            s.fix_crcs(bad)
            with self.subTest(at=at, value=value):
                self.assertEqual(s.u16(f.team_from_save(bad), f.T_HEADER + at), 1)
        # Past the end of the tables: kit, gloves (twice), a player's boots and technique.
        for at, value in ((s.T_NAME + 0x26, f.KITS), (s.T_NAME + 0x34, f.ITEMS), (s.T_NAME + 0x4A, f.ITEMS),
                          (0x11F8 + 0x10, f.ITEMS), (0x11F8 + f.PARTNERS, f.UIDS), (0x11F8 + 0x38 + 10, f.MOVES)):
            bad = save()
            struct.pack_into("<H", bad, at, value)
            s.fix_crcs(bad)
            with self.subTest(at=at), self.assertRaisesRegex(s.SaveError, "tables"):
                f.team_from_save(bad)
        for at, value in ((0x11F8 + s.P_LEVEL, b"\0"), (s.T_NAME, b"A" * 0x20)):
            bad = save()
            bad[at:at + len(value)] = value
            s.fix_crcs(bad)
            with self.subTest(at=at), self.assertRaises(s.SaveError):
                f.team_from_save(bad)
        self.assertEqual(f.team_from_save(save())[f.T_HEADER + f.H_CREST], f.CRESTS[0])
        old = save()
        struct.pack_into("<I", old, EXTRA, 1)
        s.fix_crcs(old)
        with self.assertRaises(s.SaveError):
            f.teams(old)
        broken = save()
        broken[EXTRA + 100] ^= 1
        with self.assertRaises(s.SaveError):
            f.teams(broken)
        with self.assertRaises(s.SaveError):
            f.team_from_save(make_synthetic_save(slot_active=0))

    def test_command_line(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            mine, friend, out = (Path(tmp) / n for n in ("mine.dat", "friend.dat", "out.dat"))
            mine.write_bytes(save("Me", "Mine"))
            friend.write_bytes(save())
            with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
                self.assertEqual(f.main([str(mine), "--add", str(friend)]), 1)  # no -o
                link = Path(tmp) / "link.dat"
                link.hardlink_to(mine)
                for source in (mine, friend, link):
                    self.assertEqual(f.main([str(mine), "--add", str(friend), "-o", str(source)]), 1)
                self.assertEqual(f.main([str(mine), "--add", str(friend), "--place", "11", "-o", str(out)]), 0)
            self.assertEqual(f.teams(out.read_bytes())[0]["place"], 11)
            self.assertEqual(f.teams(mine.read_bytes()), [])


if __name__ == "__main__":
    unittest.main()
