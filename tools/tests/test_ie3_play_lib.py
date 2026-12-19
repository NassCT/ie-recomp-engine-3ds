# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
"""tools/ie3_play/ie3lib.py: the parts that need no running game (formation swaps, the match rule, addresses)."""
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "ie3_play"))
import ie3lib  # noqa: E402  (finds the game process only when first used)


class SwapTest(unittest.TestCase):
    def test_parse(self):
        self.assertEqual(ie3lib.parse_swap("120,58:right,right"), ((120, 58), ["right", "right"]))
        self.assertEqual(ie3lib.parse_swap("80,58:"), ((80, 58), []))
        for bad in ("120,58:sideways", "400,58:right", "120:right", "a,b:right"):
            with self.assertRaises(ValueError):
                ie3lib.parse_swap(bad)

    def test_commands_pick_carry_drop(self):
        cmds = ie3lib.swap_commands("120,58:right,right")
        self.assertEqual(cmds[0], "tap 120 58 3g")
        self.assertEqual([c for c in cmds if c.startswith("hold")],
                         ["hold a 2g", "hold right 2g", "hold right 2g", "hold a 2g"])


class MatchRuleTest(unittest.TestCase):
    def test_force_only_in_game2_second_half_when_not_ahead(self):
        self.assertTrue(ie3lib.should_force(True, True, 0, 0))
        self.assertTrue(ie3lib.should_force(True, True, 3, 4))
        self.assertFalse(ie3lib.should_force(True, True, 5, 4))
        self.assertFalse(ie3lib.should_force(True, False, 0, 3))   # first half
        self.assertFalse(ie3lib.should_force(False, True, 0, 3))   # game 1: never


class AddressTest(unittest.TestCase):
    def test_score_is_the_real_one(self):
        # 0x08B3D6DD/DE lag the real score; the bot and the presence read these
        self.assertEqual((ie3lib.VA_HOME, ie3lib.VA_AWAY), (0x08B40AE8, 0x08B40AE9))
        header = (ROOT / "runtime/src/frontend/ie3_save.h").read_text()
        self.assertIn("kVaHomeScore = 0x08B40AE8u", header)
        self.assertIn("kVaAwayScore = 0x08B40AE9u", header)

    def test_no_process_lookup_on_import(self):
        self.assertIsNone(ie3lib._proc)


def _st(mgr, vt2c="0x0", vt30="0x0"):
    return {"mgr": mgr, "vt2c": vt2c, "vt30": vt30}


class FourVFourTest(unittest.TestCase):
    def test_adv_stops_on_4v4(self):
        self.assertTrue(ie3lib.is_4v4(_st("Play", "MainPlayFormation", "SubPlayActionMini")))
        self.assertTrue(ie3lib.is_4v4(_st("Play", "MainPlayAction", "SubPlayActionMini")))
        self.assertFalse(ie3lib.is_4v4(_st("Play", "MainPlayAction", "SubPlayAction11v11")))
        self.assertFalse(ie3lib.is_4v4(_st("Adventure")))


if __name__ == "__main__":
    unittest.main()
