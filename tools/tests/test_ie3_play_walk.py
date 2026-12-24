# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
"""tools/ie3_play/walkxy.py: which buttons go toward a point (no game needed)."""
import math
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "ie3_play"))
import walkxy  # noqa: E402  (finds the game process only when first used)


class StepTest(unittest.TestCase):
    def test_default_camera(self):
        self.assertEqual(walkxy.step_command(5, 0, 0.5), "hold right 20g")
        self.assertEqual(walkxy.step_command(-5, 5, 0.5), "hold down+left 20g")
        self.assertIsNone(walkxy.step_command(0.2, 0.2, 0.5))

    def test_camera_turned_by_an_eighth(self):
        """Seen in Zoolan's mansion: Down goes toward +X +Z, Right toward +X -Z."""
        turn = math.pi / 4
        self.assertEqual(walkxy.step_command(5, 5, 0.5, turn), "hold down 20g")
        self.assertEqual(walkxy.step_command(5, -5, 0.5, turn), "hold right 20g")
        self.assertEqual(walkxy.step_command(5, 0, 0.5, turn), "hold down+right 20g")
        self.assertIsNone(walkxy.step_command(0.2, 0.2, 0.5, turn))


if __name__ == "__main__":
    unittest.main()
