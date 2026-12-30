# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
"""Only synthetic inputs: the real atmosphere comparison needs a player's cartridge."""
import sys
import json
from types import SimpleNamespace
from unittest.mock import patch
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "ie3_play"))
from atmosphere_check import OUTDOOR, INDOOR, SLOTS, Session, confirm_field, config, safe_copy, compare_cpu, reference_capture, sha


class AtmosphereHarness(unittest.TestCase):
    def field(self, map_label):
        return dict(map=map_label, scene=3, pending=0, menu=0, fade=[0, 0],
                    dirty=0, field_class=0xF3E8A8, field_state=0, bag_button=0x400,
                    bag_sprite=6, bag_visible=1)

    def test_requires_positive_free_field(self):
        for label in (OUTDOOR, INDOOR):
            state = self.field(label)
            confirm_field(state, label)
            for key, bad in (("scene", 2), ("pending", 1), ("menu", 1), ("fade", [0, 1]),
                             ("dirty", 1), ("field_state", 13), ("bag_button", 1),
                             ("bag_sprite", 0), ("bag_visible", 0), ("map", "mr99i99_mn")):
                with self.subTest(key=key), self.assertRaises(RuntimeError):
                    confirm_field(dict(state, **{key: bad}), label)
        self.assertEqual(set(SLOTS.values()), {5, 6})

    def test_configs_differ_only_in_trials(self):
        with tempfile.TemporaryDirectory() as td:
            a, b = Path(td) / "a.ini", Path(td) / "b.ini"
            config(a, "default", "cpu", 2)
            config(b, "fog", "cpu", 2)
            self.assertEqual(a.read_text().replace("sky_weather = default", "sky_weather = fog"), b.read_text())
            self.assertIn("layout = stacked", a.read_text())
            self.assertIn("resolution_3d = 2", a.read_text())

    def test_copy_never_overwrites_or_follows_symlinks(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            src, dst = root / "a", root / "b"
            src.write_bytes(b"fixture")
            safe_copy(src, dst)
            self.assertEqual(dst.read_bytes(), b"fixture")
            with self.assertRaises(ValueError):
                safe_copy(src, dst)
            link = root / "link"
            try:
                link.symlink_to(src)
            except OSError:
                self.skipTest("symlinks unavailable")
            with self.assertRaises(ValueError):
                safe_copy(link, root / "c")

    def test_wait_sequence_has_completion_fence(self):
        session = Session.__new__(Session)
        session.args = SimpleNamespace(timeout=42)
        session.resource_check = lambda: None
        commands = []
        session.m = SimpleNamespace(send=lambda cmds, timeout: (commands.extend(cmds), timeout)[1])
        self.assertEqual(session.send(["state load 6", "wait 120g"]), 42)
        self.assertEqual(commands, ["state load 6", "wait 120g", "log atmosphere commands complete"])

    def test_door_settle_waits_without_stale_input(self):
        session = Session.__new__(Session)
        session.m = object()
        moves = []
        session.send = lambda cmds: moves.extend(cmds)
        hidden = dict(self.field(INDOOR), bag_visible=0)
        with patch("atmosphere_check.guard", side_effect=[hidden, self.field(INDOOR)]):
            session.settle(INDOOR)
        self.assertEqual(moves, ["wait 15g"])

    def test_reference_reuse_requires_the_same_real_slot(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            folder = root / "outdoor-default"
            state = folder / "data/savestates/ie3ogre-slot6.state"
            state.parent.mkdir(parents=True)
            state.write_bytes(b"synthetic-checkpoint")
            (folder / "game.log").write_text("state: slot 6 loaded")
            (folder / "data/ie3ogre.ini").write_text("sky_time = default\nsky_weather = default\n")
            image = folder / "ctl/sample.png"
            image.parent.mkdir()
            image.write_bytes(b"synthetic-test-path")
            value = {"image": str(image), "gpu_active": False, "state": self.field(OUTDOOR)}
            (root / "comparison.json").write_text(json.dumps({OUTDOOR: {"default": value}}))
            self.assertEqual(reference_capture(root, {"slots": {OUTDOOR: sha(state)}}, OUTDOOR), value)
            with self.assertRaises(RuntimeError):
                reference_capture(root, {"slots": {OUTDOOR: "different"}}, OUTDOOR)

    def test_raw_cpu_lcd_regions(self):
        try:
            from PIL import Image
        except ImportError:
            self.skipTest("Pillow needed only for local image comparison")
        with tempfile.TemporaryDirectory() as td:
            p = Path(td)
            a = Image.new("RGB", (800, 960), "black")
            a.save(p / "a.png")
            b = a.copy()
            b.putpixel((10, 20), (1, 0, 0))  # upper LCD
            b.putpixel((80, 480), (0, 1, 0)) # lower LCD
            b.putpixel((0, 480), (0, 0, 1))  # outside lower LCD
            b.save(p / "b.png")
            self.assertEqual(compare_cpu(p / "a.png", p / "b.png"),
                             {"upper_changed_pixels": 1, "lower_changed_pixels": 1})


if __name__ == "__main__":
    unittest.main()
