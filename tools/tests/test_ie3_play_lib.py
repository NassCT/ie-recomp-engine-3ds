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

    def test_feed(self):
        players = {3: {"name": "Nathan Swift", "place": 4, "x": 300, "z": 600},
                   9: {"name": "Axel Blaze", "place": 10, "x": 310, "z": 400}}
        self.assertEqual(ie3lib.feed_command({"players": players, "holder": 3}, "Axel"), "up")
        self.assertEqual(ie3lib.feed_command({"players": players, "holder": 9}, "Axel"), "")
        self.assertIsNone(ie3lib.feed_command({"players": players, "holder": 20}, "Axel"))
        self.assertIsNone(ie3lib.feed_command({"players": players, "holder": 3}, "Mark"))

    def test_half_time(self):
        self.assertTrue(ie3lib.is_half_time("HalfTimeResults", 0x3A))
        self.assertTrue(ie3lib.is_half_time("HalfTimeFormation", 0x3A))
        self.assertFalse(ie3lib.is_half_time("HalfTimeFormation", 0))   # the formation screen before kick-off


class AddressTest(unittest.TestCase):
    def test_score_is_the_real_one(self):
        # 0x08B3D6DD/DE lag the real score; the bot and the presence read these
        self.assertEqual((ie3lib.VA_HOME, ie3lib.VA_AWAY), (0x08B40AE8, 0x08B40AE9))
        header = (ROOT / "runtime/src/frontend/ie3_save.h").read_text()
        self.assertIn("kVaHomeScore = 0x08B40AE8u", header)
        self.assertIn("kVaAwayScore = 0x08B40AE9u", header)

    def test_match_memory_as_the_engine_reads_it(self):
        # docs/IE3-MATCH.md: the roster pointer, the ball and the match clock, as ie3_match_memory.h has them
        header = (ROOT / "runtime/src/frontend/ie3_match_memory.h").read_text()
        self.assertIn(f"kVaRosterPtr = 0x{ie3lib.VA_ROSTER_PTR:08X}u", header)
        self.assertIn(f"kVaBall = 0x{ie3lib.VA_BALL:08X}u", header)
        self.assertIn(f"kVaMatchMinutes = 0x{ie3lib.VA_MATCH_MINUTES:08X}u", header)
        self.assertIn("kBallHolder = 0x48", header)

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

    def test_start_button_of_random_and_story_battles(self):
        try:
            from PIL import Image, ImageDraw
        except ImportError:
            self.skipTest("Pillow missing")
        import tempfile
        floor, blue, red = (245, 200, 140), (73, 123, 148), (153, 84, 84)
        with tempfile.TemporaryDirectory() as tmp:
            def shot(buttons):
                im = Image.new("RGB", (400, 480), floor)
                d = ImageDraw.Draw(im)
                for (x0, x1), col in buttons:  # touch x range, bottom screen at +40, +240
                    d.rectangle((40 + x0, 240 + 208, 40 + x1, 240 + 234), fill=col)
                path = Path(tmp) / f"s{len(buttons)}.png"
                im.save(path)
                return path
            # random battle: Run away, Start (middle), Menu
            self.assertEqual(ie3lib.mini_start_touch(shot([((10, 90), blue), ((120, 200), blue),
                                                          ((230, 310), red)])), (160, 220))
            # story battle: Start at 90,220 and Menu only
            self.assertEqual(ie3lib.mini_start_touch(shot([((50, 130), blue), ((230, 310), red)])), (90, 220))


if __name__ == "__main__":
    unittest.main()


class WalkXYTest(unittest.TestCase):
    def test_step_command(self):
        import walkxy
        self.assertIsNone(walkxy.step_command(0.2, -0.3, 0.6))
        self.assertEqual(walkxy.step_command(5.0, 0.1, 0.6), "hold right 20g")
        self.assertEqual(walkxy.step_command(-1.0, -1.0, 0.6), "hold up+left 6g")
        self.assertEqual(walkxy.step_command(0.0, 0.7, 0.6), "hold down 4g")


class XrefTest(unittest.TestCase):
    def test_index_of_pool_loads(self):
        # xref.py reads the recompiled C's comments: "ldr rN, [0x<pool>]" lines by pool offset
        import tempfile
        import xref
        with tempfile.TemporaryDirectory() as d:
            (Path(d) / "cro_ina_main3ogre_0001.c").write_text(
                "    /* 00030010: ldr r3, [0x300d0] */\n    /* 00030014: push {r4, r5} */\n"
                "    /* 00030018: ldr r0, [0x300d0] */\n    /* 0003001c: ldr r4, [r3] */\n")
            pools, lines = xref.load_index(d)
        self.assertEqual(pools, {0x300D0: [0x30010, 0x30018]})
        self.assertEqual(lines[0x3001C], "ldr r4, [r3]")
