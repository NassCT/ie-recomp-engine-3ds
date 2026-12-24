# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
"""tools/ie3_play/mini.py: what the bot presses in a match of four (no game needed)."""
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "ie3_play"))
import mini  # noqa: E402  (finds the game process only when first used)


def match(holder, z=224.0):
    players = {1: {"name": "Thor Stoutberg", "place": 2, "x": 255.0, "z": 224.0},
               2: {"name": "Axel Blaze", "place": 3, "x": 175.0, "z": 206.0},
               17: {"name": "Rival", "place": 2, "x": 255.0, "z": 223.0}}
    return {"players": players, "holder": holder, "ball": (255.0, z, 0.0)}


class MiniTest(unittest.TestCase):
    def test_kicker_is_ours(self):
        self.assertEqual(mini.kicker(match(-1)["players"]), 1)
        self.assertEqual(mini.kicker({}), -1)

    def test_kick_off_goes_to_the_striker(self):
        self.assertEqual(mini.kick_off(match(-1), "Axel")[0], "hold left+a 3g")

    def test_open_play(self):
        self.assertEqual(mini.open_play(match(17), "Axel", 150)[0], "hold a 2g")
        self.assertEqual(mini.open_play(match(1), "Axel", 150)[0], "hold left+a 3g")
        self.assertEqual(mini.open_play(match(2), "Axel", 150)[0], "hold up 8g")
        self.assertEqual(mini.open_play(match(2, 140.0), "Axel", 150)[0], "hold b 2g")
        self.assertEqual(mini.open_play(match(1, 100.0), "Axel", 150)[0], "hold b 2g")

    def test_striker_not_on_the_pitch(self):
        self.assertEqual(mini.open_play(match(1), "Nobody", 150)[0], "hold up 8g")


if __name__ == "__main__":
    unittest.main()
