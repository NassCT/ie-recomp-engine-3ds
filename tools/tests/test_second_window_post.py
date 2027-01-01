# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
"""The second window draws its screen through the same passes as the main window."""
import unittest
from pathlib import Path

SDL = (Path(__file__).resolve().parents[2] / "runtime/src/frontend/sdl.cpp").read_text(encoding="utf-8")


class SecondWindowPost(unittest.TestCase):
    def test_passes_follow_the_settings(self):
        self.assertEqual(SDL.count("sub_post.configure(post::aa_from_name(s.post_aa), false);"), 1)
        # the settings again, or the console's picture (F10, a trial): both windows change together
        follow = "post_passes.configure(post::aa_from_name(shown_edges(s)), false);\n        sub_post.configure(post::aa_from_name(shown_edges(s)), false);"
        self.assertEqual(SDL.count(follow), 2)

    def test_drawn_through_the_passes(self):
        self.assertIn("if (!sub_post.draw(draw_tex, src, dst, sub_px, mode, 1.0f, sec, screen_serial[sec])) {", SDL)
        self.assertIn("if (shown_filter(s) == FILTER_LCD && !sub_post.fsr()) overlay_lcd_mask(sub.renderer", SDL)

    def test_released_before_its_renderer(self):
        close = SDL.index("auto close_second_window")
        release = SDL.index("sub_post.set_renderer(nullptr);", close)
        destroy = SDL.index("SDL_DestroyRenderer(sub.renderer)", close)
        self.assertLess(release, destroy)
        self.assertIn("sub_post.set_renderer(sub.renderer);", SDL)


if __name__ == "__main__":
    unittest.main()
