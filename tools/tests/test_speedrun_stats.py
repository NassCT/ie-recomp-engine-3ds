"""Speedrun timer and match statistics, as on the DS games (docs/IE3-PARITY.md, roadmap 7.6).

The logic is tested in C++ (runtime/tests/test_speedrun.cpp, ctest). Here: the settings keep the DS
games' keys and defaults, the pause menu has the same entries, the assisted-run marking is wired to
rewind, fast forward, quick-save loads and memory pokes, and the six languages have the texts.
"""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FRONT = ROOT / "runtime" / "src" / "frontend"


def catalogue(lang):
    text = (FRONT / "ui" / f"ui_lang_{lang}.h").read_text(encoding="utf-8")
    return dict(re.findall(r'    \{"((?:[^"\\]|\\.)*)",\n     "((?:[^"\\]|\\.)*)"\},\n', text))


class SpeedrunStatsTest(unittest.TestCase):
    def test_settings_as_on_ds(self):
        ini = (FRONT / "ie_config.cpp").read_text(encoding="utf-8")
        # [ui], the DS games' keys: the timer off by default (Solo only), the card too (not ready: both hidden).
        for line in ('"match_stats = false\\n"', '"speedrun_timer = false\\n"', '"speedrun_corner = top_left\\n"'):
            self.assertIn(line, ini)
        for key in ("match_stats", "speedrun_timer", "speedrun_corner"):
            self.assertIn(f'ini.set("ui", "{key}"', ini)

    def test_pause_menu_entries(self):
        menu = (FRONT / "pause_menu.cpp").read_text(encoding="utf-8")
        self.assertIn('section_header(ui::L("SPEEDRUN"));', menu)
        self.assertIn('{kPageMatch, "Match", "info"}', menu)
        self.assertIn('{kPageSpeedrun, "Speedrun", "refresh"}', menu)
        self.assertIn('ui::L("Match statistics")', menu)

    def test_assisted_runs(self):
        sdl = (FRONT / "sdl.cpp").read_text(encoding="utf-8")
        self.assertIn('speedrun::assist("rewind")', sdl)
        self.assertIn('speedrun::assist("fast_forward")', sdl)
        self.assertIn('speedrun::assist("debug")', sdl)  # the control folder's "poke"
        state = (ROOT / "runtime" / "src" / "savestate.cpp").read_text(encoding="utf-8")
        self.assertIn('frontend::speedrun::assist("save_state")', state)

    def test_training_is_local_trial(self):
        ui = (FRONT / "pause_menu.cpp").read_text(encoding="utf-8")
        game = (FRONT / "speedrun_run.cpp").read_text(encoding="utf-8")
        self.assertIn("!v.detailed || !trials_shown()", ui)
        self.assertIn("training_interrupted_ = true", game)
        self.assertIn("training_interrupted_ = false", game)

    def test_translated(self):
        texts = ["Speedrun timer", "Match statistics", "MATCH STATISTICS", "Possession", "Balls won", "ASSISTED", "TP spent", "TRAINING TARGETS", "Target reached", "Budget exceeded",
                 "Win:", "New run", "Chapter %d", "The end", "Speedrun", "Match"]
        for lang in ("fr", "it", "ja", "es", "de"):
            rows = catalogue(lang)
            for text in texts:
                self.assertTrue(rows.get(text, "").strip(), f"{lang}: {text!r} not translated")


if __name__ == "__main__":
    unittest.main()
