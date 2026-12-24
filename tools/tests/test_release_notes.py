# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
"""The 3DS kit's release notes: six languages, the same entries, notes for VERSION."""
from __future__ import annotations

import tempfile
import unittest
from pathlib import Path

import release_notes

ROOT = Path(__file__).resolve().parents[2]


class ReleaseNotesTest(unittest.TestCase):
    def test_repository_notes_are_complete(self):
        self.assertEqual(release_notes.check_notes(), [])

    def test_release_text_has_every_language_english_first(self):
        version = (ROOT / "VERSION").read_text(encoding="utf-8").strip()
        text = release_notes.release_text(version)
        markers = [line for line in text.splitlines() if line.startswith("<!-- lang:")]
        self.assertEqual(markers[0], "<!-- lang:en -->")
        self.assertEqual(sorted(m[10:12] for m in markers), sorted(release_notes.REQUIRED_LANGS))

    def test_mismatched_entries_are_reported(self):
        with tempfile.TemporaryDirectory() as tmp:
            notes = Path(tmp)
            (notes / "en.md").write_text("## 1.0.0\n\n- **A**: a.\n- **B**: b.\n", encoding="utf-8")
            (notes / "fr.md").write_text("## 1.0.0\n\n- **A** : a.\n", encoding="utf-8")
            problems = release_notes.check_notes(notes, version="1.0.0", required_langs=("en", "fr"))
            self.assertTrue(any("fr.md" in p and "entries" in p for p in problems), problems)

    def test_english_notes_are_required(self):
        with tempfile.TemporaryDirectory() as tmp:
            notes = Path(tmp)
            (notes / "en.md").write_text("## 1.0.0\n\n- **A**: a.\n", encoding="utf-8")
            with self.assertRaises(SystemExit):
                release_notes.release_text("2.0.0", notes)


if __name__ == "__main__":
    unittest.main()
