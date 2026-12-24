"""tools/ui_lang_community.py: the menu's community languages, made from the DS engine's files."""
import contextlib
import io
import re
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from tools import ui_lang_community as tool

HEAD = "# language: Polski\n# authors: one, two\n"


class UiLangCommunityTest(unittest.TestCase):
    def folder(self, **files):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        for name, text in files.items():
            (Path(tmp.name) / f"{name}.tsv").write_text(text, encoding="utf-8")
        return Path(tmp.name)

    def test_reads_a_file(self):
        path = self.folder(pl=HEAD + "# a remark\n\nA\\nB\tC\\nD\n") / "pl.tsv"
        self.assertEqual(tool.read_language(path), ("Polski", ["one", "two"], {"A\nB": "C\nD"}))

    def test_refuses_a_bad_file(self):
        for text in ("A\tB\n", "# language: Polski\nA\tB\n", HEAD + "A\n", HEAD + "A\tB\tC\n"):
            with self.assertRaises(ValueError):
                tool.read_language(self.folder(pl=text) / "pl.tsv")

    def test_keeps_only_what_the_menu_can_show(self):
        texts = {"Load %d": "Wczytaj %d", "Save %d": "Zapisz", " by ": "przez", "Glyph": "\U0001F600", "Empty": "",
                 "Other": "Inne", "%s of %d": "%d z %s"}
        wanted = ["Load %d", "Save %d", " by ", "Glyph", "Empty", "Missing", "%s of %d"]
        kept = tool.shown(texts, wanted, set(range(0x20, 0x180)))
        self.assertEqual(kept, {"Load %d": "Wczytaj %d", " by ": " przez "})

    def test_the_ds_games_may_write_other_capitals(self):
        texts = {"Team level 25": "Poziom 25", "D-pad ": "Krzyżak ", "SHORTCUTS": "SKRÓTY", "Quick saves": "Zapisy",
                 "On": "", "ON": "WŁ."}
        wanted = ["Team Level 25", "D-Pad", "Shortcuts", "quick saves", "On"]
        kept = tool.shown(texts, wanted, set(range(0x20, 0x180)))
        self.assertEqual(kept, {"Team Level 25": "Poziom 25", "D-Pad": "Krzyżak"})

    def test_a_language_with_nothing_to_show_is_left_out(self):
        files, report = tool.render(self.folder(nl=HEAD + "Language\t\nNot in IE3\tx\n", sv=HEAD + "Language\tSpråk\n"))
        self.assertEqual(sorted(files), ["ui_lang_sv.h", "ui_languages.h"])
        self.assertNotIn('"nl"', files["ui_languages.h"])
        self.assertIn("nl: left out", report[0])

    def test_the_project_languages_are_not_read(self):
        with contextlib.redirect_stdout(io.StringIO()) as out:
            self.assertEqual(tool.main([str(self.folder(fr=HEAD + "Language\tLangue\n"))]), 1)
        self.assertIn("no community language", out.getvalue())

    def test_a_language_is_generated(self):
        with mock.patch.object(tool, "already", return_value={}):
            files, report = tool.render(self.folder(**{"pt-BR": HEAD + "Language\tIdioma\nNot in IE3\tx\n"}))
        self.assertEqual(sorted(files), ["ui_lang_pt-BR.h", "ui_languages.h"])
        self.assertIn('kUiPtBr[] = {\n    {"Language",\n     "Idioma"},\n};', files["ui_lang_pt-BR.h"])
        self.assertIn('{"pt-BR", "Polski", kUiPtBr, "one, two"}', files["ui_languages.h"])
        self.assertTrue(report[0].startswith("pt-BR: 1 of "))

    def test_what_the_ds_games_drop_stays_translated(self):
        with mock.patch.object(tool, "already", return_value={"Language": "Język", "Achievements": "Osiągnięcia"}):
            files, _ = tool.render(self.folder(pl=HEAD + "Language\tMowa\nAchievements\t\n"))
        self.assertIn('"Mowa"', files["ui_lang_pl.h"])
        self.assertIn('"Osiągnięcia"', files["ui_lang_pl.h"])

    def test_the_committed_files_fit_the_menu(self):
        wanted, characters = set(tool.menu_texts()), tool.menu_characters()
        listed = re.findall(r'\{"([^"]+)", "[^"]+", kUi\w+, "[^"]+"\}', (tool.UI / "ui_languages.h").read_text("utf-8"))
        self.assertLessEqual({"pl", "pt-BR"}, set(listed))
        for code in listed:
            rows = tool._ENTRY.findall((tool.UI / f"ui_lang_{code}.h").read_text(encoding="utf-8"))
            self.assertTrue(rows, code)
            for en, tr in ((tool.unescape(a), tool.unescape(b)) for a, b in rows):
                self.assertIn(en, wanted)
                self.assertTrue(tool.keeps_formats(en, tr), en)
                self.assertTrue(all(ord(c) in characters for c in tr), en)


if __name__ == "__main__":
    unittest.main()
