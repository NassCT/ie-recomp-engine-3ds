"""Tests of tools/ie3_control_words.py on made-up pictures (no game data)."""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import ie3_control_words as cw  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]


class ControlWords(unittest.TestCase):
    def test_hash_bytes_tells_pictures_apart(self):
        self.assertNotEqual(cw.hash_bytes(bytes(64)), cw.hash_bytes(bytes(63) + b"\1"))
        self.assertLess(cw.hash_bytes(b"x" * 100), 1 << 64)

    def test_the_tables_hold_no_text_of_the_game(self):
        table = (ROOT / "runtime/src/game/control_words_pictures.inc").read_text(encoding="utf-8")
        self.assertNotIn('"', table)  # numbers and kinds only

    def test_each_sentence_is_ours_in_the_five_languages(self):
        data = (ROOT / "runtime/src/game/control_words_data.inc").read_text(encoding="utf-8")
        # the Italian cartridge says the same words twice where the others have two lines
        for language, lines in {"English": 23, "French": 23, "German": 23, "Spanish": 23, "Italian": 22}.items():
            self.assertEqual(data.count(f"Language::{language},"), lines)


if __name__ == "__main__":
    unittest.main()
