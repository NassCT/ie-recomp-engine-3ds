#!/usr/bin/env python3
# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
"""Builds an IE Recomp 3DS kit directory or zip archive from built clockwork/ctrx/recomp binaries.

Usage:
  python3 tools/kit.py --clockwork build/clockwork --ctrx tools/ctrx/target/release/ctrx \\
      --recomp tools/recomp/target/release/recomp --out dist/ie-recomp-kit-3ds.zip

The kit contains only the project's own code and tools (never game data):
  version.txt, game.txt, dumps.json, bin/{clockwork,ctrx,recomp}, lib/ (optional runtime libs),
  sdk/{recomp.h,recomp_module.h,module.c,arm_ops.c}, licenses/
"""
import argparse
import json
import os
import shutil
import sys
import zipfile
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent

SDK_FILES = (
    ("runtime/include/recomp.h", "recomp.h"),
    ("runtime/include/recomp_module.h", "recomp_module.h"),
    ("runtime/module/module.c", "module.c"),
    ("runtime/src/arm_ops.c", "arm_ops.c"),
)

LICENSE_FILES = (
    ("LICENSE", "LICENSE"),
    ("THIRD_PARTY.md", "THIRD_PARTY.md"),
    ("runtime/third_party/imgui/LICENSE.txt", "LICENSE-imgui.txt"),
    ("runtime/src/frontend/ui/fonts/OFL-BarlowSemiCondensed.txt", "OFL-BarlowSemiCondensed.txt"),
    ("runtime/src/frontend/ui/fonts/OFL-Kanit.txt", "OFL-Kanit.txt"),
    ("runtime/src/frontend/ui/fonts/OFL-NotoSansJP.txt", "OFL-NotoSansJP.txt"),
)


def read_version(repo_root: Path, explicit: str | None) -> str:
    if explicit:
        return explicit.strip()
    version_file = repo_root / "VERSION"
    if version_file.is_file():
        return version_file.read_text(encoding="utf-8").strip()
    return "0.1.0-dev"


def read_ie3_versions(repo_root: Path) -> list[tuple[str, str]]:
    dumps_path = repo_root / "config" / "ie3_eur" / "dumps.json"
    data = json.loads(dumps_path.read_text(encoding="utf-8"))
    stems = {
        "AXGP": "ie3ogre",
        "AXBP": "ie3bomb",
        "AXSP": "ie3spark",
    }
    versions: list[tuple[str, str]] = []
    for entry in data.get("dumps", []):
        product = entry.get("product") or entry.get("product_code") or ""
        code = product.rsplit("-", 1)[-1]
        if code in stems:
            versions.append((code, stems[code]))
    return versions


def build_kit_dir(
    out_dir: Path,
    clockwork: Path,
    ctrx: Path,
    recomp: Path,
    libs: list[Path] | None = None,
    version: str | None = None,
    repo_root: Path = REPO_ROOT,
) -> Path:
    for label, p in (("clockwork", clockwork), ("ctrx", ctrx), ("recomp", recomp)):
        if not p.is_file():
            raise FileNotFoundError(f"required binary not found: {label} ({p})")

    if out_dir.exists():
        shutil.rmtree(out_dir)
    bin_dir = out_dir / "bin"
    sdk_dir = out_dir / "sdk"
    lic_dir = out_dir / "licenses"
    bin_dir.mkdir(parents=True, exist_ok=True)
    sdk_dir.mkdir(parents=True, exist_ok=True)
    lic_dir.mkdir(parents=True, exist_ok=True)

    ver = read_version(repo_root, version)
    versions = read_ie3_versions(repo_root)
    version_spec = ",".join(f"{code}:{stem}" for code, stem in versions)

    (out_dir / "version.txt").write_text(f"{ver}\n", encoding="utf-8")
    (out_dir / "game.txt").write_text(
        f"engine=3ds\ngame=ie3_eur\nstem=ie3\nversions={version_spec}\n",
        encoding="utf-8",
    )
    shutil.copy2(repo_root / "config" / "ie3_eur" / "dumps.json", out_dir / "dumps.json")

    for src in (clockwork, ctrx, recomp):
        shutil.copy2(src, bin_dir / src.name)

    if libs:
        lib_dir = out_dir / "lib"
        lib_dir.mkdir(parents=True, exist_ok=True)
        for lib in libs:
            if not lib.is_file():
                raise FileNotFoundError(f"shared library not found: {lib}")
            shutil.copy2(lib, lib_dir / lib.name)

    for rel, dst_name in SDK_FILES:
        src = repo_root / rel
        if not src.is_file():
            raise FileNotFoundError(f"SDK file not found: {src}")
        shutil.copy2(src, sdk_dir / dst_name)

    for rel, dst_name in LICENSE_FILES:
        src = repo_root / rel
        if src.is_file():
            shutil.copy2(src, lic_dir / dst_name)

    return out_dir


def write_kit_zip(kit_dir: Path, zip_path: Path, top_folder: str | None = None) -> Path:
    top = top_folder or zip_path.stem
    zip_path.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(zip_path, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        for root, _, files in os.walk(kit_dir):
            root_path = Path(root)
            for fname in sorted(files):
                full = root_path / fname
                rel = full.relative_to(kit_dir).as_posix()
                zf.write(full, f"{top}/{rel}")
    return zip_path


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Package an IE Recomp 3DS kit.")
    parser.add_argument("--clockwork", required=True, type=Path, help="Path to clockwork executable")
    parser.add_argument("--ctrx", required=True, type=Path, help="Path to ctrx executable")
    parser.add_argument("--recomp", required=True, type=Path, help="Path to recomp executable")
    parser.add_argument("--lib", action="append", default=[], type=Path, help="Runtime shared library to bundle")
    parser.add_argument("--version", default=None, help="Kit version string (default: VERSION file)")
    parser.add_argument("--out", required=True, type=Path, help="Output directory or .zip path")
    args = parser.parse_args(argv)

    if args.out.suffix.lower() == ".zip":
        stage = args.out.parent / f".stage-{args.out.stem}"
        try:
            build_kit_dir(stage, args.clockwork, args.ctrx, args.recomp, args.lib, args.version)
            write_kit_zip(stage, args.out)
        finally:
            shutil.rmtree(stage, ignore_errors=True)
    else:
        build_kit_dir(args.out, args.clockwork, args.ctrx, args.recomp, args.lib, args.version)

    print(f"kit written to {args.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
