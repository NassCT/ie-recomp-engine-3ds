# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import check_package  # noqa: E402
import kit  # noqa: E402


class KitTest(unittest.TestCase):
    def test_build_and_validate_kit_zip(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            fake_bin = root / "bins"
            fake_bin.mkdir()
            cw = fake_bin / "clockwork"
            ctrx = fake_bin / "ctrx"
            recomp = fake_bin / "recomp"
            sdl = fake_bin / "libSDL3.so.0"
            for p in (cw, ctrx, recomp, sdl):
                p.write_bytes(b"stub")

            stage = root / "kit-3ds"
            kit.build_kit_dir(stage, cw, ctrx, recomp, libs=[sdl], version="0.1.0-test")

            self.assertEqual((stage / "version.txt").read_text(encoding="utf-8").strip(), "0.1.0-test")
            game_txt = (stage / "game.txt").read_text(encoding="utf-8")
            self.assertIn("engine=3ds", game_txt)
            self.assertIn("game=ie3_eur", game_txt)
            self.assertIn("AXGP:ie3ogre", game_txt)
            self.assertIn("AXBP:ie3bomb", game_txt)
            self.assertIn("AXSP:ie3spark", game_txt)
            for name in ("recomp.h", "recomp_module.h", "module.c", "arm_ops.c"):
                self.assertTrue((stage / "sdk" / name).is_file(), f"sdk/{name}")
            self.assertTrue((stage / "lib" / "libSDL3.so.0").is_file())
            self.assertTrue((stage / "dumps.json").is_file())
            self.assertTrue((stage / "licenses" / "LICENSE").is_file())
            self.assertTrue((stage / "licenses" / "LICENSE-imgui.txt").is_file())

            archive = root / "ie-recomp-kit-3ds-linux-x86_64.zip"
            kit.write_kit_zip(stage, archive)
            problems = check_package.problems_in(check_package.package_names(str(archive)))
            self.assertEqual(problems, [])


if __name__ == "__main__":
    unittest.main()
