#!/usr/bin/env python3
# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
"""Builds an IE Recomp 3DS kit directory or zip archive from built clockwork/ctrx/recomp binaries.

Usage:
  python3 tools/kit.py --clockwork build/clockwork --ctrx target/release/ctrx \\
      --recomp target/release/recomp --lib /path/to/libSDL3.so.0 \\
      [--license LICENSE-SDL3.txt=/path/to/LICENSE.txt] --out dist/ie-recomp-kit-3ds.zip

The kit contains only the project's own code and tools (never game data):
  version.txt, game.txt, dumps.json, bin/{clockwork,ctrx,recomp}, lib/ (optional runtime libs),
  sdk/{recomp.h,recomp_module.h,module.c,arm_ops.c}, licenses/
"""
import argparse
import json
import os
import re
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
    ("runtime/src/frontend/ui/fonts/OFL-Inter.txt", "OFL-Inter.txt"),
    ("runtime/src/frontend/ui/fonts/OFL-Kanit.txt", "OFL-Kanit.txt"),
    ("runtime/src/frontend/ui/fonts/OFL-NotoSansJP.txt", "OFL-NotoSansJP.txt"),
    ("runtime/src/video/post/shaders/LICENSE-fidelityfx-fsr.txt", "LICENSE-fidelityfx-fsr.txt"),
    ("runtime/src/video/post/shaders/LICENSE-smaa.txt", "LICENSE-smaa.txt"),
)

_LIB_EXT_RE = re.compile(r"(\.so(\.[0-9]+)*|\.dylib|\.dll)$", re.IGNORECASE)
_LIB_VERSION_RE = re.compile(r"\.[0-9]+(\.[0-9]+)*$")
_NOTICE_NAMES = ("LICENSE.txt", "LICENSE", "COPYING", "COPYING.txt", "copyright")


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
        "AXGZ": "ie3ogre-esit",
        "AXBP": "ie3bomb",
        "AXBZ": "ie3bomb-esit",
        "AXSP": "ie3spark",
        "AXSZ": "ie3spark-esit",
    }
    versions: list[tuple[str, str]] = []
    for entry in data.get("dumps", []):
        product = entry.get("product") or entry.get("product_code") or ""
        code = product.rsplit("-", 1)[-1]
        if code in stems:
            versions.append((code, stems[code]))
    return versions


def _lib_package_stem(lib_path: Path) -> str:
    """Derives a clean package identifier from a shared library filename (e.g. libSDL3.so.0 -> SDL3)."""
    name = lib_path.name
    stripped = _LIB_EXT_RE.sub("", name)
    if stripped.lower().startswith("lib") and len(stripped) > 3:
        stripped = stripped[3:]
    stripped = _LIB_VERSION_RE.sub("", stripped)
    return stripped or lib_path.stem


def _find_case_insensitive_dir(parent: Path, target_name: str) -> Path | None:
    if not parent.is_dir():
        return None
    want = target_name.lower()
    for entry in sorted(parent.iterdir()):
        if entry.is_dir() and entry.name.lower() == want:
            return entry
    return None


def _first_notice_file(directory: Path) -> Path | None:
    if not directory.is_dir():
        return None
    for fname in _NOTICE_NAMES:
        cand = directory / fname
        if cand.is_file():
            return cand
    return None


def discover_lib_license(lib_path: Path) -> tuple[str, Path] | None:
    """Finds a third-party license notice for a bundled shared library in standard layouts.

    Searches sibling files, CMake `<prefix>/share/licenses/<pkg>/LICENSE.txt`,
    vcpkg `<prefix>/share/<pkg>/copyright`, and Homebrew `<prefix>/LICENSE.txt`.
    """
    pkg = _lib_package_stem(lib_path)
    dst_name = f"LICENSE-{pkg}.txt"
    roots: list[Path] = []
    for cand in (lib_path, lib_path.resolve()):
        if cand.parent not in roots:
            roots.append(cand.parent)

    for lib_dir in roots:
        for fname in (f"LICENSE-{pkg}.txt", f"{pkg}-LICENSE.txt", f"{pkg}.txt", *_NOTICE_NAMES):
            cand = lib_dir / fname
            if cand.is_file():
                return dst_name, cand

        if lib_dir.name.lower() in {"lib", "lib64", "bin", "release", "debug"}:
            prefix = lib_dir.parent
            lic_dir = _find_case_insensitive_dir(prefix / "share" / "licenses", pkg)
            if lic_dir:
                found = _first_notice_file(lic_dir)
                if found:
                    return dst_name, found
            share_pkg = _find_case_insensitive_dir(prefix / "share", pkg)
            if share_pkg:
                found = _first_notice_file(share_pkg)
                if found:
                    return dst_name, found
            found = _first_notice_file(prefix)
            if found:
                return dst_name, found

    return None


def parse_license_spec(spec: str) -> tuple[str, Path]:
    """Parses `--license [DEST_NAME=]PATH` into `(dest_name, source_path)`."""
    if "=" in spec:
        dst_name, raw_path = spec.split("=", 1)
        dst_name = dst_name.strip()
        src = Path(raw_path)
    else:
        src = Path(spec)
        dst_name = src.name
    if not dst_name or dst_name in {".", ".."} or "/" in dst_name or "\\" in dst_name:
        raise ValueError(f"unsafe license filename: {dst_name!r}")
    return dst_name, src


# The C++ compiler the launcher downloads on Windows to build the game (it reads toolchain.txt).
LLVM_MINGW_DIR = "llvm-mingw-20260922-ucrt-x86_64"
WINDOWS_TOOLCHAIN = (
    f"url=https://github.com/mstorsjo/llvm-mingw/releases/download/20260922/{LLVM_MINGW_DIR}.zip\n"
    "sha256=e3ad77d117a4bea19a7a3b333341824d79a5a371004a10e25b8504e7b3047666\n"
    "size=190725905\n"
    f"dir={LLVM_MINGW_DIR}\n"
)


def build_kit_dir(
    out_dir: Path,
    clockwork: Path,
    ctrx: Path,
    recomp: Path,
    libs: list[Path] | None = None,
    version: str | None = None,
    repo_root: Path = REPO_ROOT,
    extra_licenses: list[tuple[str, Path]] | None = None,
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
    # Inazuma Eleven GO is in the test kits only: the kit of a public release (built from a tag) leaves it out.
    experimental = "" if os.environ.get("GITHUB_REF_TYPE") == "tag" else "experimental=iego_eur\n"
    (out_dir / "game.txt").write_text(
        f"engine=3ds\ngame=ie3_eur\nstem=ie3\nversions={version_spec}\n{experimental}",
        encoding="utf-8",
    )
    if clockwork.suffix.lower() == ".exe":
        (out_dir / "toolchain.txt").write_bytes(WINDOWS_TOOLCHAIN.encode("utf-8"))
    shutil.copy2(repo_root / "config" / "ie3_eur" / "dumps.json", out_dir / "dumps.json")

    ach_src = repo_root / "config" / "ie3_eur" / "achievements" / "achievements.json"
    if ach_src.is_file():
        ach_dir = out_dir / "achievements"
        ach_dir.mkdir(parents=True, exist_ok=True)
        shutil.copy2(ach_src, ach_dir / "achievements.json")

    for src in (clockwork, ctrx, recomp):
        shutil.copy2(src, bin_dir / src.name)

    discovered_lib_licenses: dict[str, Path] = {}
    if libs:
        lib_dir = out_dir / "lib"
        lib_dir.mkdir(parents=True, exist_ok=True)
        for lib in libs:
            if not lib.is_file():
                raise FileNotFoundError(f"shared library not found: {lib}")
            shutil.copy2(lib, lib_dir / lib.name)
            found = discover_lib_license(lib)
            if found:
                dst_name, lic_src = found
                discovered_lib_licenses.setdefault(dst_name, lic_src)

    for rel, dst_name in SDK_FILES:
        src = repo_root / rel
        if not src.is_file():
            raise FileNotFoundError(f"SDK file not found: {src}")
        shutil.copy2(src, sdk_dir / dst_name)

    for rel, dst_name in LICENSE_FILES:
        src = repo_root / rel
        if not src.is_file():
            raise FileNotFoundError(f"required license file not found: {src}")
        shutil.copy2(src, lic_dir / dst_name)

    for dst_name, src in sorted(discovered_lib_licenses.items()):
        shutil.copy2(src, lic_dir / dst_name)

    if extra_licenses:
        for dst_name, src in extra_licenses:
            if not dst_name or dst_name in {".", ".."} or "/" in dst_name or "\\" in dst_name:
                raise ValueError(f"unsafe license filename: {dst_name!r}")
            if not src.is_file():
                raise FileNotFoundError(f"license file not found: {src}")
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
    parser.add_argument(
        "--license",
        action="append",
        default=[],
        help="Extra third-party license notice to include in licenses/ (PATH or DEST_NAME=PATH)",
    )
    parser.add_argument("--version", default=None, help="Kit version string (default: VERSION file)")
    parser.add_argument("--out", required=True, type=Path, help="Output directory or .zip path")
    args = parser.parse_args(argv)

    extra_licenses = [parse_license_spec(spec) for spec in args.license]

    if args.out.suffix.lower() == ".zip":
        stage = args.out.parent / f".stage-{args.out.stem}"
        try:
            build_kit_dir(
                stage,
                args.clockwork,
                args.ctrx,
                args.recomp,
                args.lib,
                args.version,
                extra_licenses=extra_licenses,
            )
            write_kit_zip(stage, args.out)
        finally:
            shutil.rmtree(stage, ignore_errors=True)
    else:
        build_kit_dir(
            args.out,
            args.clockwork,
            args.ctrx,
            args.recomp,
            args.lib,
            args.version,
            extra_licenses=extra_licenses,
        )

    print(f"kit written to {args.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
