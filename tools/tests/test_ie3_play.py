# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
"""tools/ie3_play.py: scripts of inputs and their checks (no dump needed)."""
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import ie3_play  # noqa: E402


class ExpandTest(unittest.TestCase):
    def test_passes_commands_and_skips_comments(self):
        commands, expect = ie3_play.expand(["# note", "", "wait 60", "  hold a 3g  ", "until bottom ab 100"])
        self.assertEqual(commands, ["wait 60", "hold a 3g", "until bottom ab 100"])
        self.assertEqual(expect, {})

    def test_expect(self):
        _, expect = ie3_play.expand(["expect kb bottom ABCD", "expect kb top 12"])
        self.assertEqual(expect, {"kb": [("bottom", "abcd"), ("top", "12")]})
        with self.assertRaises(ValueError):
            ie3_play.expand(["expect kb left 12"])

    def test_type_taps_each_key(self):
        commands, _ = ie3_play.expand(["type 49 79 20 20 m1?"])
        taps = [c for c in commands if c.startswith("tap")]
        # m: row 3, column 6; 1: row 0, column 0; ?: row 3, column 11
        self.assertEqual(taps, ["tap 169 139 3g", "tap 49 79 3g", "tap 269 139 3g"])
        self.assertEqual(len(commands), 6)  # a lift after each key
        with self.assertRaises(ValueError):
            ie3_play.expand(["type 49 79 20 20 M"])  # capitals go through the Abc key

    def test_tap_until_retries_only_when_needed(self):
        commands, _ = ie3_play.expand(["tap-until 160 120 bottom ab 3"])
        self.assertEqual(commands, [
            "tap 160 120 3g", "until? bottom ab 120",
            "? tap 160 120 3g", "? until? bottom ab 120",
            "? tap 160 120 3g", "? until bottom ab 120",
        ])
        single, _ = ie3_play.expand(["tap-until 160 120 bottom ab 1"])
        self.assertEqual(single, ["tap 160 120 3g", "until bottom ab 120"])
        pair, _ = ie3_play.expand(["tap-until 160 120 bottom ab 2"])
        self.assertEqual(pair, [
            "tap 160 120 3g", "until? bottom ab 120",
            "? tap 160 120 3g", "? until bottom ab 120",
        ])
        with self.assertRaises(ValueError):
            ie3_play.expand(["tap-until 160 120 bottom ab 0"])


class CheckTest(unittest.TestCase):
    def test_marks_and_expectations(self):
        with tempfile.TemporaryDirectory() as d:
            path = Path(d) / "marks"
            path.write_text("kb 100 aaaa bbbb\ntimeout:cccc 900 aaaa dddd\nbad line\n")
            marks = ie3_play.read_marks(path)
        self.assertEqual(marks["kb"], {"frame": 100, "top": "aaaa", "bottom": "bbbb"})
        problems = ie3_play.check(marks, {"kb": [("bottom", "bbbb")], "gone": [("top", "1")]})
        self.assertEqual(len(problems), 2)
        self.assertIn("timeout waiting for cccc", problems[0])
        self.assertEqual(problems[1], "no mark gone")
        self.assertIn("expected eeee", ie3_play.check(marks, {"kb": [("top", "eeee")]})[1])


if __name__ == "__main__":
    unittest.main()
