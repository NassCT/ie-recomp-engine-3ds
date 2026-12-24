# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
"""tools/ie3_play/maze.py: the way through the plan of a map (no game needed)."""
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "ie3_play"))
import maze  # noqa: E402  (finds the game process only when first used)


def wall_with_gap(gap):
    """A wall across the whole picture at y = 100, open around x = gap."""
    return {(x, y) for x in range(maze.SIZE) for y in range(99, 102) if abs(x - gap) > 8}


class MazeTest(unittest.TestCase):
    def test_pixels_and_world_points(self):
        x, z = maze.to_world(*maze.to_pixel(-7.4, -1.1))
        self.assertAlmostEqual(x, -7.4, delta=0.1)
        self.assertAlmostEqual(z, -1.1, delta=0.1)

    def test_walls_are_dark_blue_grey(self):
        self.assertTrue(maze.is_wall((33, 33, 41, 255)))
        self.assertFalse(maze.is_wall((123, 99, 82, 255)))

    def test_goes_through_the_gap(self):
        way = maze.plan((50, 80), (50, 120), maze.costs(wall_with_gap(150)), set())
        crossed = [x for x, y in way if y == 100]
        self.assertTrue(crossed)
        self.assertTrue(all(abs(x - 150) <= 8 for x in crossed))

    def test_no_way_through_what_is_shut(self):
        shut = {(x, 100) for x in range(maze.SIZE)}
        self.assertIsNone(maze.plan((50, 80), (50, 120), maze.costs(set()), shut))

    def test_a_leg_is_neither_tiny_nor_too_long(self):
        cost = maze.costs(set())
        way = maze.plan((50, 80), (120, 80), cost, set())
        self.assertAlmostEqual(maze.leg(way, cost)[0], 50 + maze.LEG * maze.SCALE, delta=1)
        self.assertEqual(maze.leg(way[:3], cost), way[2])
        self.assertEqual(maze.leg(way[:1], cost), way[0])


if __name__ == "__main__":
    unittest.main()
