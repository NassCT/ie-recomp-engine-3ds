# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
"""The second window draws its screen through the same anti-aliasing and FSR 1 passes as the main window."""
import unittest
from pathlib import Path

SDL = (Path(__file__).resolve().parents[2] / "runtime/src/frontend/sdl.cpp").read_text(encoding="utf-8")


class SecondWindowPost(unittest.TestCase):
    def test_passes_follow_the_settings(self):
        self.assertEqual(SDL.count("sub_post.configure(post::aa_from_name(s.post_aa), post::fsr_from_name(s.upscaler));"), 2)

    def test_drawn_through_the_passes(self):
        self.assertIn("if (!sub_post.draw(draw_tex, src, dst, sub_px, mode, 1.0f, sec, screen_serial[sec])) {", SDL)
        self.assertIn("if (s.filter == FILTER_LCD && !sub_post.fsr()) overlay_lcd_mask(sub.renderer", SDL)

    def test_released_before_its_renderer(self):
        close = SDL.index("auto close_second_window")
        release = SDL.index("sub_post.set_renderer(nullptr);", close)
        destroy = SDL.index("SDL_DestroyRenderer(sub.renderer)", close)
        self.assertLess(release, destroy)
        self.assertIn("sub_post.set_renderer(sub.renderer);", SDL)


if __name__ == "__main__":
    unittest.main()
