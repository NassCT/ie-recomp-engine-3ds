# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
"""tools/check_package.py: no game data in packages or in the repository."""
import io
import struct
import subprocess
import sys
import tarfile
import tempfile
import unittest
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import check_package  # noqa: E402

GOOD = ["cw/clockwork", "cw/tools/ctrx", "cw/tools/recomp", "cw/sdk/recomp.h", "cw/README.txt"]


def windows_program(*libraries):
    """The smallest 64-bit Windows program that names these libraries in its import table."""
    header, optional = 0x40, 240
    names, table = b"", b""
    for lib in libraries:
        table += struct.pack("<5I", 0, 0, 0, 0x1000 + 20 * (len(libraries) + 1) + len(names), 0)
        names += lib.encode() + b"\0"
    body = table + bytes(20) + names
    raw = header + 24 + optional + 40
    out = b"MZ" + bytes(0x3A) + struct.pack("<I", header)
    out += b"PE\0\0" + struct.pack("<2H3I2H", 0x8664, 1, 0, 0, 0, optional, 0)
    out += struct.pack("<H", 0x20B) + bytes(110) + bytes(8) + struct.pack("<2I", 0x1000, len(body)) + bytes(optional - 128)
    return out + b".rdata\0\0" + struct.pack("<4I", len(body), 0x1000, len(body), raw) + bytes(16) + body


class PackageTest(unittest.TestCase):
    def test_clean_package(self):
        self.assertEqual(check_package.problems_in(GOOD), [])

    def test_game_files_are_refused(self):
        for bad in ["cw/dump/ie3.3ds", "cw/game.cia", "cw/romfs/cro/ina_menu.cro", "cw/x/code.bin",
                    "cw/gen/recomp_0000.c", "cw/gen/cro_ina_menu_002a.c", "cw/gen/cro_ina_menu.h",
                    "cw/ie3.exe", "cw/ie3_eur.dll", "cw/ie3_eur_upd.so", "cw/yw2.exe", "cw/yw3_eur",
                    "cw/saves/main.sav", "cw/saves/slot.dsv", "cw/rom/game.nds", "cw/audio/bgm.sad",
                    "cw/audio/sound.bcsar", "cw/romfs.bin", "cw/exefs.bin", "cw/banner.bin",
                    "cw/sysdata/shared_font.bin", "cw/extracted/a.txt", "cw\\dump\\ie3.3ds"]:
            with self.subTest(bad=bad):
                self.assertTrue(check_package.problems_in(GOOD + [bad]))

    def test_unsafe_archive_paths_are_refused(self):
        for bad in ["cw/../escape.txt", "/etc/passwd", "./cw/extra.txt", "cw\\..\\escape.txt"]:
            with self.subTest(bad=bad):
                problems = check_package.problems_in(GOOD + [bad])
                self.assertTrue(any("unsafe archive path" in p for p in problems), problems)

    def test_project_sources_pass(self):
        names = ["runtime/src/hle/cro.cpp", "tools/recomp/src/cro.rs", "runtime/src/arm_ops.c"]
        self.assertEqual(check_package.problems_in(names, package=False), [])

    def test_missing_tools_and_two_folders(self):
        self.assertTrue(any("recomp missing" in p for p in check_package.problems_in(GOOD[:2])))
        self.assertTrue(any("top folder" in p for p in check_package.problems_in(GOOD + ["x/y"])))

    def test_archives(self):
        with tempfile.TemporaryDirectory() as d:
            z = Path(d) / "p.zip"
            with zipfile.ZipFile(z, "w") as f:
                for n in GOOD + ["cw/dump/ie3.3ds"]:
                    f.writestr(n, b"")
            t = Path(d) / "p.tar.gz"
            with tarfile.open(t, "w:gz") as f:
                for n in GOOD:
                    info = tarfile.TarInfo(n)
                    f.addfile(info, io.BytesIO(b""))
            self.assertEqual(check_package.main([str(t)]), 0)
            self.assertEqual(check_package.main([str(z)]), 1)

    def test_windows_programs_need_nothing_a_pc_may_not_have(self):
        self.assertEqual(check_package.pe_imports(windows_program("KERNEL32.dll", "MSVCP140.dll")),
                         ["kernel32.dll", "msvcp140.dll"])
        self.assertEqual(check_package.pe_imports(windows_program()), [])
        self.assertEqual(check_package.pe_imports(b""), [])
        with tempfile.TemporaryDirectory() as d:
            def kit(**files):
                z = Path(d) / "kit.zip"
                with zipfile.ZipFile(z, "w") as f:
                    for n in GOOD:
                        f.writestr(n, b"")
                    for n, data in files.items():
                        f.writestr("cw/bin/" + n.replace("_dot_", "."), data)
                return check_package.missing_libraries(str(z))

            self.assertEqual(kit(clockwork_dot_exe=windows_program("KERNEL32.dll", "SDL3.dll")), [])
            found = kit(clockwork_dot_exe=windows_program("KERNEL32.dll", "MSVCP140.dll", "VCRUNTIME140_1.dll"))
            self.assertEqual(len(found), 2, found)
            self.assertIn("msvcp140.dll", found[0])
            self.assertEqual(kit(clockwork_dot_exe=windows_program("MSVCP140.dll"), msvcp140_dot_dll=windows_program("KERNEL32.dll")), [])
            self.assertEqual(len(kit(clockwork_dot_exe=windows_program("MSVCP140.dll")[:0x100])), 1)

    def test_repository_is_clean(self):
        try:
            subprocess.run(["git", "-C", str(ROOT), "rev-parse"], check=True, capture_output=True)
        except (OSError, subprocess.CalledProcessError):
            self.skipTest("not a git checkout")
        names = subprocess.run(["git", "-C", str(ROOT), "ls-files"], capture_output=True, text=True,
                               check=True).stdout.splitlines()
        self.assertEqual(check_package.problems_in(names, package=False), [])


if __name__ == "__main__":
    unittest.main()
