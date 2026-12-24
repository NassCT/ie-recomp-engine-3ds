# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
"""tools/ie3_play/maze.py: the way around the walls met so far (no game needed)."""
import os
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "ie3_play"))
os.environ.setdefault("IE3_PLAY_SESSION", tempfile.gettempdir())
import maze  # noqa: E402


class MazeTest(unittest.TestCase):
    def test_straight_line_without_walls(self):
        way = maze.plan((0, 0), (5, 0), set(), 10)
        self.assertEqual(way, [(x, 0) for x in range(6)])
        self.assertEqual(maze.straight(way), 4)

    def test_goes_round_a_wall(self):
        walls = set()
        maze.add_wall(walls, (1, 0), (2, 0))
        way = maze.plan((0, 0), (3, 0), walls, 10)
        self.assertEqual(len(way), 6)
        self.assertNotIn(((1, 0), (2, 0)), list(zip(way, way[1:])))

    def test_no_way_and_already_there(self):
        walls = set()
        for dx, dz in maze.STEPS:
            maze.add_wall(walls, (0, 0), (dx, dz))
        self.assertIsNone(maze.plan((0, 0), (3, 0), walls, 5))
        self.assertEqual(maze.plan((2, 2), (2, 2), walls, 5), [(2, 2)])

    def test_other_doors_are_closed_but_not_the_goal(self):
        def to_cell(x, z):
            return round(x), round(z)

        walls = set()
        maze.close_doors(walls, (5, 0), to_cell, [("mr00b01", 5, 0), ("mr00b02", -5, 0)])
        self.assertIsNone(maze.plan((0, 0), (-5, 0), walls, 10))
        self.assertIsNotNone(maze.plan((0, 0), (5, 0), walls, 10))


if __name__ == "__main__":
    unittest.main()
