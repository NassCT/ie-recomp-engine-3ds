# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
"""tools/ie3_play/mini.py: what the bot presses in a match of four (no game needed)."""
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "ie3_play"))
import mini  # noqa: E402  (finds the game process only when first used)


def match(holder, ball=(255.0, 224.0), last=-1, rival=(255.0, 60.0)):
    players = {0: {"name": "Mark Evans", "place": 1, "x": 256.0, "z": 333.0},
               1: {"name": "Thor Stoutberg", "place": 2, "x": 255.0, "z": 224.0},
               2: {"name": "Axel Blaze", "place": 3, "x": 175.0, "z": 206.0},
               3: {"name": "Darren LaChance", "place": 4, "x": 326.0, "z": 206.0},
               17: {"name": "Rival", "place": 2, "x": rival[0], "z": rival[1]}}
    return {"players": players, "holder": holder, "last": last, "ball": (*ball, 0.0)}


class MiniTest(unittest.TestCase):
    def test_kicker_is_ours_and_nearest(self):
        self.assertEqual(mini.kicker(match(-1)["players"], (255.0, 223.0, 0.0)), 1)
        self.assertEqual(mini.kicker({}, (0.0, 0.0, 0.0)), -1)

    def test_restart_goes_to_the_striker_or_from_him(self):
        self.assertEqual(mini.restart(match(-1), "Axel")[0], "hold left+a 3g")
        self.assertEqual(mini.restart(match(-1, ball=(175.0, 206.0)), "Axel")[0], "hold right+a 3g")

    def test_open_play(self):
        self.assertEqual(mini.open_play(match(17), "Axel", 119)[0], "hold a 2g")  # tackle
        self.assertEqual(mini.open_play(match(1), "Axel", 119)[0], "hold left+a 3g")  # to the striker
        self.assertEqual(mini.open_play(match(-1, last=1), "Axel", 119), ["wait 2g"])  # the pass is on its way

    def test_striker_shoots_only_in_range(self):
        self.assertEqual(mini.open_play(match(2, ball=(175.0, 200.0)), "Axel", 119)[0], "hold up 5g")
        self.assertEqual(mini.open_play(match(2, ball=(100.0, 120.0)), "Axel", 119)[0], "hold up+right 5g")
        self.assertEqual(mini.open_play(match(2, ball=(250.0, 120.0)), "Axel", 119)[0], "hold b 2g")

    def test_pass_before_a_duel(self):
        near = match(1, rival=(255.0, 200.0))
        self.assertEqual(mini.open_play(near, "Axel", 119)[0], "hold left+a 3g")

    def test_striker_not_on_the_pitch(self):
        self.assertEqual(mini.open_play(match(1), "Nobody", 119)[0], "hold up 5g")


if __name__ == "__main__":
    unittest.main()
