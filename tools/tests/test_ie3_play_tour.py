"""The story autopilot (tools/ie3_play/tour.py): the parts that need no running game."""
import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "ie3_play"))
import tour  # noqa: E402


class Tour(unittest.TestCase):
    def test_exit_bytes(self):
        raw = tour.exit_to("mr22b02", (1.5, -2.0), (23.5, 7.0))
        self.assertEqual(len(raw), tour.EXIT_SIZE)
        self.assertEqual(struct.unpack_from("<6i", raw), (6144, 0, -8192, 3 * 4096, 40 * 4096, 3 * 4096))
        self.assertEqual(raw[0x22:0x2A], b"mr22b02\0")
        self.assertEqual(raw[0x43], 0xFF)
        self.assertEqual(struct.unpack_from("<3i", raw, 0x44), (96256, 0, 28672))

    def test_map_places(self):
        door = [0] * 18
        door[15], door[17] = 4096, -8192
        recs = [(1, 0x14020, [0, 0, 0, 4096, 0, 8192]), (2, 0x14021, [0, 1, 300]), (3, 0x24027, door),
                (4, 0x14020, [0, 0, 0, 0, 0, 0]), (5, 0x14021, [0, 2, 9, 6, 0, 0, 0, 0, 0, 0, 12288, 0, 16384])]
        areas, ways = tour.map_places(recs, {3: ["mr22b01_mn"], 5: ["mr22i03_mn"]})
        self.assertEqual(areas, {300: (1.0, 2.0)})
        self.assertEqual(ways, [("mr22b01", 1.0, -2.0), ("mr22i03", 3.0, 4.0)])

    def test_goals(self):
        def when(people, step=51500):
            return {"map": "mr22b02", "step": step, "people": people}
        found = [(when([]), [], {7: (1.0, 2.0)}), (when([7]), [32051500], {}), (when([300]), [32051510], {}),
                 (when([7]), [32055900], {}), (when([7], None), [32051500], {})]
        self.assertEqual(tour.goals_of(found, {"mr22b02": {300: (5.0, 6.0)}}),
                         {51500: [("mr22b02", [(1.0, 2.0, "talk")]), ("mr22b02", [(5.0, 6.0, "area")])]})


if __name__ == "__main__":
    unittest.main()
