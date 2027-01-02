# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
from unittest import mock
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import check_package  # noqa: E402
import kit  # noqa: E402


def _build_synthetic_ncch_bytes() -> bytes:
    """Builds a minimal decrypted synthetic NCCH (no game data) with ExeFS .code and IVFC RomFS."""
    none = 0xFFFF_FFFF

    def push_dir(buf: bytearray, parent: int, sibling: int, child: int, file_off: int, name: str) -> int:
        off = len(buf)
        nb = name.encode("utf-16-le")
        buf += struct.pack("<IIIIII", parent, sibling, child, file_off, none, len(nb))
        buf += nb
        while len(buf) % 4:
            buf.append(0)
        return off

    def push_file(buf: bytearray, parent: int, sibling: int, data_off: int, size: int, name: str) -> int:
        off = len(buf)
        nb = name.encode("utf-16-le")
        buf += struct.pack("<IIQQII", parent, sibling, data_off, size, none, len(nb))
        buf += nb
        while len(buf) % 4:
            buf.append(0)
        return off

    dm = bytearray()
    fm = bytearray()
    f_cro = push_file(fm, 0x18, none, 0, 4, "ina_main3ogre.cro")
    f_crs = push_file(fm, 0x18, f_cro, 4, 3, "STATIC.CRS")
    f_dat = push_file(fm, 0, none, 7, 2, "data.bin")
    push_dir(dm, 0, none, 0x18, f_dat, "")
    sub = push_dir(dm, 0, none, none, f_crs, "dll")
    assert sub == 0x18

    payload = b"CRO0CRSXY"
    l3_off = 0x1000
    dir_off = 0x40
    file_off = (dir_off + len(dm) + 3) & ~3
    data_off = (file_off + len(fm) + 15) & ~15
    romfs_len = (l3_off + data_off + len(payload) + 0x1FF) & ~0x1FF
    romfs = bytearray(romfs_len)
    romfs[0:4] = b"IVFC"
    struct.pack_into("<I", romfs, 0x08, 0x20)
    struct.pack_into("<I", romfs, 0x4C, 12)  # block_shift = 12 (0x1000)
    struct.pack_into("<II", romfs, l3_off + 0x0C, dir_off, len(dm))
    struct.pack_into("<III", romfs, l3_off + 0x1C, file_off, len(fm), data_off)
    romfs[l3_off + dir_off : l3_off + dir_off + len(dm)] = dm
    romfs[l3_off + file_off : l3_off + file_off + len(fm)] = fm
    romfs[l3_off + data_off : l3_off + data_off + len(payload)] = payload

    exefs_off = 0x600
    exefs_size = 0x400
    romfs_off = exefs_off + exefs_size
    ncch = bytearray(romfs_off + len(romfs))
    ncch[0x100:0x104] = b"NCCH"
    struct.pack_into("<Q", ncch, 0x118, 0x0004_0000_000F_4800)
    ncch[0x150:0x15A] = b"CTR-P-AXGP"
    struct.pack_into("<I", ncch, 0x180, 0x400)
    ncch[0x18D] = 0x2  # Executable
    ncch[0x18F] = 0x4  # NoCrypto
    struct.pack_into("<II", ncch, 0x1A0, exefs_off // 0x200, exefs_size // 0x200)
    struct.pack_into("<II", ncch, 0x1B0, romfs_off // 0x200, len(romfs) // 0x200)
    ncch[0x200:0x206] = b"IE3EUR"
    ncch[0x20D] = 1  # code_compressed
    ncch[exefs_off : exefs_off + 5] = b".code"
    struct.pack_into("<II", ncch, exefs_off + 8, 0, 16)
    ncch[romfs_off : romfs_off + len(romfs)] = romfs
    return bytes(ncch)


def _ctrx_command() -> list[str] | None:
    exe = "ctrx.exe" if os.name == "nt" else "ctrx"
    for candidate in (
        ROOT / "target" / "release" / exe,
        ROOT / "target" / "debug" / exe,
        ROOT / "tools" / "ctrx" / "target" / "release" / exe,
        ROOT / "tools" / "ctrx" / "target" / "debug" / exe,
    ):
        if candidate.is_file():
            return [str(candidate)]
    if shutil.which("cargo"):
        return ["cargo", "run", "--quiet", "-p", "ctrx", "--"]
    return None


class KitTest(unittest.TestCase):
    def _make_fake_bins(self, root: Path):
        fake_bin = root / "bins"
        fake_bin.mkdir(exist_ok=True)
        cw = fake_bin / "clockwork"
        ctrx = fake_bin / "ctrx"
        recomp = fake_bin / "recomp"
        sdl = fake_bin / "libSDL3.so.0"
        for p in (cw, ctrx, recomp, sdl):
            p.write_bytes(b"stub")
        return cw, ctrx, recomp, sdl

    def test_build_and_validate_kit_zip(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            cw, ctrx, recomp, sdl = self._make_fake_bins(root)

            stage = root / "kit-3ds"
            kit.build_kit_dir(stage, cw, ctrx, recomp, libs=[sdl], version="0.1.0-test")

            self.assertEqual((stage / "version.txt").read_text(encoding="utf-8").strip(), "0.1.0-test")
            game_txt = (stage / "game.txt").read_text(encoding="utf-8")
            self.assertIn("engine=3ds", game_txt)
            self.assertIn("game=ie3_eur", game_txt)
            self.assertIn(
                "versions=AXGP:ie3ogre,AXGZ:ie3ogre-esit,AXBP:ie3bomb,AXBZ:ie3bomb-esit,AXSP:ie3spark,AXSZ:ie3spark-esit",
                game_txt,
            )
            for tagged in (False, True):  # Inazuma Eleven GO: in the test kits, never in a public release
                with mock.patch.dict(os.environ, {"GITHUB_REF_TYPE": "tag" if tagged else "branch"}):
                    kit.build_kit_dir(stage, cw, ctrx, recomp, libs=[sdl], version="0.1.0-test")
                self.assertEqual("iego" in (stage / "game.txt").read_text(encoding="utf-8"), not tagged)
            for name in ("recomp.h", "recomp_module.h", "module.c", "arm_ops.c"):
                self.assertTrue((stage / "sdk" / name).is_file(), f"sdk/{name}")
            self.assertTrue((stage / "lib" / "libSDL3.so.0").is_file())
            self.assertTrue((stage / "dumps.json").is_file())
            self.assertFalse((stage / "toolchain.txt").exists())
            ach_file = stage / "achievements" / "achievements.json"
            self.assertTrue(ach_file.is_file())
            ach_doc = json.loads(ach_file.read_text(encoding="utf-8"))
            ach_list = ach_doc.get("achievements", [])
            self.assertEqual(len(ach_list), 32)
            self.assertEqual(sum(a.get("points", 0) for a in ach_list), 585)
            story_fin = [a for a in ach_list if a.get("id") == "story_finished"]
            self.assertEqual(len(story_fin), 1)
            self.assertEqual(story_fin[0].get("type"), "win")
            for lic in (
                "LICENSE",
                "THIRD_PARTY.md",
                "LICENSE-imgui.txt",
                "OFL-BarlowSemiCondensed.txt",
                "OFL-Inter.txt",
                "OFL-Kanit.txt",
                "OFL-NotoSansJP.txt",
            ):
                self.assertTrue((stage / "licenses" / lic).is_file(), f"licenses/{lic}")

            archive = root / "ie-recomp-kit-3ds-linux-x86_64.zip"
            kit.write_kit_zip(stage, archive)
            problems = check_package.problems_in(check_package.package_names(str(archive)))
            self.assertEqual(problems, [])

    def test_windows_kit_names_its_compiler(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            cw, ctrx, recomp, _ = self._make_fake_bins(root)
            exe = cw.rename(cw.with_name("clockwork.exe"))
            stage = kit.build_kit_dir(root / "kit-3ds", exe, ctrx, recomp, version="0.1.0-test")
            lines = (stage / "toolchain.txt").read_text(encoding="utf-8").splitlines()
            values = dict(line.split("=", 1) for line in lines)
            self.assertEqual(set(values), {"url", "sha256", "size", "dir"})
            self.assertTrue(values["url"].startswith("https://"))
            self.assertRegex(values["sha256"], r"^[0-9a-f]{64}$")
            self.assertGreater(int(values["size"]), 0)

    def test_lib_license_auto_discovery_and_explicit_flag(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            cw, ctrx, recomp, _ = self._make_fake_bins(root)

            # 1. CMake install prefix layout: <prefix>/lib/libSDL3.so.0 + <prefix>/share/licenses/SDL3/LICENSE.txt
            cmake_prefix = root / "sdl-cmake"
            (cmake_prefix / "lib").mkdir(parents=True)
            (cmake_prefix / "share" / "licenses" / "SDL3").mkdir(parents=True)
            sdl_so = cmake_prefix / "lib" / "libSDL3.so.0"
            sdl_so.write_bytes(b"elf")
            (cmake_prefix / "share" / "licenses" / "SDL3" / "LICENSE.txt").write_text("zlib SDL3\n", encoding="utf-8")

            stage1 = root / "kit-cmake"
            kit.build_kit_dir(stage1, cw, ctrx, recomp, libs=[sdl_so], version="0.1.0-test")
            self.assertEqual((stage1 / "licenses" / "LICENSE-SDL3.txt").read_text(encoding="utf-8"), "zlib SDL3\n")

            # 2. vcpkg prefix layout: <prefix>/bin/SDL3.dll + <prefix>/share/sdl3/copyright
            vcpkg_prefix = root / "vcpkg"
            (vcpkg_prefix / "bin").mkdir(parents=True)
            (vcpkg_prefix / "share" / "sdl3").mkdir(parents=True)
            sdl_dll = vcpkg_prefix / "bin" / "SDL3.dll"
            sdl_dll.write_bytes(b"pe")
            (vcpkg_prefix / "share" / "sdl3" / "copyright").write_text("vcpkg SDL3\n", encoding="utf-8")

            stage2 = root / "kit-vcpkg"
            kit.build_kit_dir(stage2, cw, ctrx, recomp, libs=[sdl_dll], version="0.1.0-test")
            self.assertEqual((stage2 / "licenses" / "LICENSE-SDL3.txt").read_text(encoding="utf-8"), "vcpkg SDL3\n")

            # 3. Homebrew prefix layout: <prefix>/lib/libSDL3.0.dylib + <prefix>/LICENSE.txt
            brew_prefix = root / "brew-sdl3"
            (brew_prefix / "lib").mkdir(parents=True)
            sdl_dylib = brew_prefix / "lib" / "libSDL3.0.dylib"
            sdl_dylib.write_bytes(b"macho")
            (brew_prefix / "LICENSE.txt").write_text("brew SDL3\n", encoding="utf-8")

            stage3 = root / "kit-brew"
            kit.build_kit_dir(stage3, cw, ctrx, recomp, libs=[sdl_dylib], version="0.1.0-test")
            self.assertEqual((stage3 / "licenses" / "LICENSE-SDL3.txt").read_text(encoding="utf-8"), "brew SDL3\n")

            # 4. Explicit --license DEST=PATH and --license PATH override/add notices cleanly
            custom_lic = root / "custom-notice.txt"
            custom_lic.write_text("custom notice\n", encoding="utf-8")
            override_sdl = root / "override-sdl.txt"
            override_sdl.write_text("explicit SDL3\n", encoding="utf-8")

            out_dir = root / "kit-explicit"
            rc = kit.main([
                "--clockwork", str(cw),
                "--ctrx", str(ctrx),
                "--recomp", str(recomp),
                "--lib", str(sdl_so),
                "--license", f"LICENSE-SDL3.txt={override_sdl}",
                "--license", str(custom_lic),
                "--out", str(out_dir),
            ])
            self.assertEqual(rc, 0)
            self.assertEqual((out_dir / "licenses" / "LICENSE-SDL3.txt").read_text(encoding="utf-8"), "explicit SDL3\n")
            self.assertEqual((out_dir / "licenses" / "custom-notice.txt").read_text(encoding="utf-8"), "custom notice\n")

            # 5. Unsafe license filename or missing file raises cleanly
            with self.assertRaises(ValueError):
                kit.parse_license_spec("../escape.txt=/tmp/x")
            with self.assertRaises(FileNotFoundError):
                kit.build_kit_dir(
                    root / "kit-bad",
                    cw,
                    ctrx,
                    recomp,
                    extra_licenses=[("missing.txt", root / "nope.txt")],
                )

    def test_missing_binary_or_lib_raises(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            cw, ctrx, recomp, _ = self._make_fake_bins(root)
            absent = root / "missing_file"

            with self.assertRaises(FileNotFoundError):
                kit.build_kit_dir(root / "out1", absent, ctrx, recomp)
            with self.assertRaises(FileNotFoundError):
                kit.build_kit_dir(root / "out2", cw, absent, recomp)
            with self.assertRaises(FileNotFoundError):
                kit.build_kit_dir(root / "out3", cw, ctrx, absent)
            with self.assertRaises(FileNotFoundError):
                kit.build_kit_dir(root / "out4", cw, ctrx, recomp, libs=[absent])

    def test_cli_main_directory_and_zip_cleanup(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            cw, ctrx, recomp, sdl = self._make_fake_bins(root)

            out_dir = root / "unpacked-kit"
            rc = kit.main([
                "--clockwork", str(cw),
                "--ctrx", str(ctrx),
                "--recomp", str(recomp),
                "--lib", str(sdl),
                "--out", str(out_dir),
            ])
            self.assertEqual(rc, 0)
            expected_ver = (ROOT / "VERSION").read_text(encoding="utf-8").strip()
            self.assertEqual((out_dir / "version.txt").read_text(encoding="utf-8").strip(), expected_ver)
            self.assertTrue((out_dir / "bin" / "clockwork").is_file())

            out_zip = root / "ie-recomp-kit-3ds-test.zip"
            rc = kit.main([
                "--clockwork", str(cw),
                "--ctrx", str(ctrx),
                "--recomp", str(recomp),
                "--version", "9.9.9-ci",
                "--out", str(out_zip),
            ])
            self.assertEqual(rc, 0)
            self.assertTrue(out_zip.is_file())
            self.assertFalse((root / f".stage-{out_zip.stem}").exists())
            self.assertEqual(check_package.problems_in(check_package.package_names(str(out_zip))), [])

    def test_read_version_and_ie3_versions(self):
        with tempfile.TemporaryDirectory() as tmp:
            empty_root = Path(tmp)
            self.assertEqual(kit.read_version(empty_root, None), "0.1.0-dev")
            self.assertEqual(kit.read_version(empty_root, " 1.2.3 "), "1.2.3")
            (empty_root / "VERSION").write_text("0.4.2\n", encoding="utf-8")
            self.assertEqual(kit.read_version(empty_root, None), "0.4.2")

        versions_list = kit.read_ie3_versions(ROOT)
        self.assertEqual(
            versions_list,
            [
                ("AXGP", "ie3ogre"),
                ("AXGZ", "ie3ogre-esit"),
                ("AXBP", "ie3bomb"),
                ("AXBZ", "ie3bomb-esit"),
                ("AXSP", "ie3spark"),
                ("AXSZ", "ie3spark-esit"),
            ],
        )

    def test_ctrx_inspect_json_on_synthetic_ncch(self):
        cmd = _ctrx_command()
        if cmd is None:
            self.skipTest("ctrx binary and cargo are unavailable")

        with tempfile.TemporaryDirectory() as tmp:
            tmp_dir = Path(tmp)
            ncch_bytes = _build_synthetic_ncch_bytes()
            dump_path = tmp_dir / "synthetic.cxi"
            dump_path.write_bytes(ncch_bytes)

            proc = subprocess.run(
                [*cmd, "inspect", "--json", str(dump_path)],
                cwd=ROOT,
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertEqual(proc.returncode, 0, msg=proc.stderr)
            data = json.loads(proc.stdout)
            self.assertEqual(data["title_id"], "00040000000F4800")
            self.assertEqual(data["product_code"], "CTR-P-AXGP")
            self.assertEqual(data["title"], "IE3EUR")
            self.assertEqual(data["size"], len(ncch_bytes))
            self.assertEqual(data["partition_size"], len(ncch_bytes))
            self.assertTrue(data["code_compressed"])
            self.assertEqual(data["code_size"], 16)
            self.assertGreater(data["romfs_size"], 0)
            self.assertEqual(data["romfs_files"], 3)
            self.assertEqual(data["cro_count"], 2)
            self.assertEqual(data["modules"], ["dll/STATIC.CRS", "dll/ina_main3ogre.cro"])
            # inspect must not write any files into the dump directory
            self.assertEqual(sorted(p.name for p in tmp_dir.iterdir()), ["synthetic.cxi"])

            # Truncated / invalid file must exit non-zero cleanly
            bad_path = tmp_dir / "truncated.cxi"
            bad_path.write_bytes(b"NOT_A_DUMP")
            bad = subprocess.run(
                [*cmd, "inspect", "--json", str(bad_path)],
                cwd=ROOT,
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertNotEqual(bad.returncode, 0)


if __name__ == "__main__":
    unittest.main()
