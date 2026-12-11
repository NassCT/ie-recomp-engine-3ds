# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
"""tools/check_hashes.py: frame-hash checkpoints."""
import json
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import check_hashes  # noqa: E402

RUN = """top 0 aaaa
bottom 0 bbbb
top 300 cccc
bottom 300 dddd
garbage line
top 600 CCCC
bottom 600 eeee
"""


class HashesTest(unittest.TestCase):
    def test_read(self):
        frames = check_hashes.read_hashes(RUN.splitlines())
        self.assertEqual(sorted(frames), [0, 300, 600])
        self.assertEqual(frames[600], {"top": "cccc", "bottom": "eeee"})

    def test_checkpoints(self):
        frames = check_hashes.read_hashes(RUN.splitlines())
        cps = [
            {"name": "boot", "by_frame": 0, "top": "aaaa", "bottom": "bbbb"},
            {"name": "late", "by_frame": 600, "top": "cccc", "bottom": "eeee"},
            {"name": "too early", "by_frame": 300, "bottom": "eeee"},
            {"name": "after the run", "by_frame": 900, "top": "ffff"},
        ]
        self.assertEqual(check_hashes.check(cps, frames),
                         [("too early", "not seen by frame 300"), ("after the run", "run too short")])

    def test_ie3_checkpoints_are_valid(self):
        data = json.loads((ROOT / "config/ie3_eur/checkpoints.json").read_text(encoding="utf-8"))
        for cp in data["checkpoints"]:
            self.assertIsInstance(cp["by_frame"], int)
            for s in ("top", "bottom"):
                if s in cp:
                    self.assertRegex(cp[s], r"^[0-9a-f]{16}$")

    def test_dumps_list(self):
        data = json.loads((ROOT / "config/ie3_eur/dumps.json").read_text(encoding="utf-8"))
        games_h = (ROOT / "runtime/src/frontend/games.h").read_text(encoding="utf-8")
        for d in data["dumps"]:
            if d["program_id"]:
                self.assertIn("0x" + d["program_id"], games_h)


if __name__ == "__main__":
    unittest.main()
