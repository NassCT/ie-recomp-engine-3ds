# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
"""Accessibility settings of IE3, as on the DS games (roadmap 7.6): colour-vision filters
(daltonization), flash limiter, size and contrast of the pause menu, presses instead of held keys.

runtime/tests/test_accessibility.cpp (a ctest) checks runtime/src/frontend/accessibility.h alone.
These tests read the sources: the [accessibility] defaults (all off), the pause menu's rows, the
window's hooks, and the GPU passes (shaders/a11y_*.frag) against their embedded copies.
"""
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FRONT = ROOT / "runtime" / "src" / "frontend"
POST = ROOT / "runtime" / "src" / "video" / "post"
KEYS = ("color_filter", "color_strength", "ui_scale", "high_contrast", "reduce_flashes", "hold_toggles", "match_markers")


class AccessibilitySettingsTest(unittest.TestCase):
    def test_defaults_off(self):
        text = (FRONT / "ie_config.cpp").read_text(encoding="utf-8")
        section = text.split('"[accessibility]\\n"')[1].split('"\\n"')[0]
        for line in ("color_filter = off", "color_strength = 100", "ui_scale = 100", "high_contrast = false",
                     "reduce_flashes = false", "hold_toggles = false", "match_markers = false"):
            self.assertIn(line + "\\n", section, line)
        header = (FRONT / "settings.h").read_text(encoding="utf-8")
        for decl in ('std::string color_filter = "off";', "int color_strength = 100;", "int ui_scale = 100;",
                     "bool high_contrast = false;", "bool reduce_flashes = false;", "bool hold_toggles = false;", "bool match_markers = false;"):
            self.assertIn(decl, header)

    def test_read_written_and_shared(self):
        text = (FRONT / "ie_config.cpp").read_text(encoding="utf-8")
        for key in KEYS:
            self.assertIn(f'"accessibility", "{key}"', text)
        # preferences are shared by every game: copied into the sibling .ini files like the controls
        propagate = text.split("void propagate_ie3_controls")[1]
        self.assertIn("store_accessibility(other, v);", propagate)

    def test_pause_menu(self):
        ui = (FRONT / "pause_menu.cpp").read_text(encoding="utf-8")
        self.assertIn('section_header(ui::L("COLOURS AND FLASHES"));', ui)
        for row in ("a11y_filter", "a11y_strength", "a11y_scale", "a11y_contrast", "a11y_flashes", "a11y_hold", "a11y_match_markers"):
            self.assertIn(f'"{row}"', ui)
        self.assertIn("case kPageAccessibility: draw_accessibility_page(); break;", ui)
        # the notices follow the chosen size too
        self.assertEqual(ui.count("0.72f, 1.45f) * g_ui_scale;"), 2)

    def test_texts_in_every_language(self):
        for lang in ("fr", "it", "ja", "es", "de"):
            cat = (FRONT / "ui" / f"ui_lang_{lang}.h").read_text(encoding="utf-8")
            for key in ("COLOURS AND FLASHES", "Colour filter", "Filter strength", "Menu size", "High contrast",
                        "Reduce flashes", "Press instead of hold", "Protanopia", "Deuteranopia", "Tritanopia"):
                self.assertIn(f'{{"{key}",', cat, f"{lang}: {key}")

    def test_window_hooks(self):
        sdl = (FRONT / "sdl.cpp").read_text(encoding="utf-8")
        self.assertIn("post_passes.configure_accessibility(", sdl)
        self.assertIn("sub_post.configure_accessibility(", sdl)
        self.assertIn("cpu_a11y.process(i,", sdl)  # software renderer frames without shader passes
        self.assertIn("sync_accessibility(); // the pause menu's Accessibility page may have changed it", sdl)
        self.assertIn("if (s.hold_toggles) {", sdl)
        self.assertIn("!s.hold_toggles", sdl)
        self.assertIn("settings().match_markers && trials_shown()", sdl)


def _tool(*names):
    for name in names:
        if shutil.which(name):
            return name
    return None


class AccessibilityShadersTest(unittest.TestCase):
    def test_msl_bindings(self):
        header = (POST / "a11y_shaders.h").read_text(encoding="utf-8")
        for sym in ("kA11yColorMsl", "kA11yLumaMsl"):
            raw = bytes(int(b) for b in re.search(rf"{sym}\[\] = \{{([^}}]*)\}}", header).group(1).split(",") if b.strip())
            msl = raw.decode("utf-8")
            self.assertIn("fragment main0_out main0(", msl)
            for binding in ("[[buffer(0)]]", "[[texture(0)]]", "[[texture(1)]]", "[[sampler(0)]]", "[[sampler(1)]]"):
                self.assertIn(binding, msl, f"{sym}: {binding}")

    @unittest.skipUnless(_tool("glslc") and _tool("spirv-cross"), "no glslc or spirv-cross")
    def test_embedded_copies_up_to_date(self):
        with tempfile.TemporaryDirectory() as tmp:
            copy = Path(tmp) / "repo"
            (copy / "tools").mkdir(parents=True)
            (copy / "runtime" / "src" / "video" / "post").mkdir(parents=True)
            shutil.copy(ROOT / "tools" / "build-a11y-shaders.sh", copy / "tools")
            shutil.copytree(POST / "shaders", copy / "runtime" / "src" / "video" / "post" / "shaders")
            run = subprocess.run(["sh", str(copy / "tools" / "build-a11y-shaders.sh")], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stderr)
            fresh = (copy / "runtime" / "src" / "video" / "post" / "a11y_shaders.h").read_text(encoding="utf-8")
            self.assertEqual(fresh, (POST / "a11y_shaders.h").read_text(encoding="utf-8"),
                             "run tools/build-a11y-shaders.sh")


if __name__ == "__main__":
    unittest.main()
