#!/usr/bin/env python3
# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
"""Checks a package of tools/package.sh, or the files git would commit, for game data.

  python3 tools/check_package.py dist/clockwork-linux-x86_64.tar.gz [...]
  python3 tools/check_package.py --git          # the repository's tracked files

Refused: anything that could be game data or game code (a dump or title image, an unpacked
RomFS or ExeFS, a CRO module, a save or savestate, the C the recompiler made from a game, a
built game module), and a package without the clockwork program or its tools. The game is
built on the player's PC from their own dump; packages and the repository hold only the
project's own code.
"""
import subprocess
import sys
import tarfile
import zipfile
from pathlib import PurePosixPath

# 3DS/DS dumps and title images, unpacked modules, saves and savestates.
FORBIDDEN_SUFFIXES = {".3ds", ".cci", ".cia", ".cxi", ".app", ".3dsx", ".cro", ".crs", ".crr",
                      ".nds", ".dsv", ".sav", ".state", ".savestate", ".bcfnt", ".bcstm", ".bcwav",
                      ".bcsar", ".sad"}
# What ctrx writes from a dump, and the recompiler's output for a game.
FORBIDDEN_NAMES = {"code.bin", "exheader.bin", "shared_font.bin", "romfs.bin", "exefs.bin",
                   "banner.bin", "icon.bin", "funcs.h", "lookup.c", "cro_lookup.c"}
FORBIDDEN_PARTS = {"romfs", "exefs", "extracted", "generated", "savestates", "sysdata"}
# Built game executables/modules: ie3*, yw*, blasters*, busters2*.
GAME_STEM_PREFIXES = ("ie3", "ie3_eur", "yw1", "yw2", "yw3", "blasters", "busters2")
BINARY_SUFFIXES = {"", ".exe", ".so", ".dll", ".dylib", ".pdb"}
# The generated C is split in chunks: recomp_0000.c, cro_<module>_0000.c, and cro_<module>.h.
GENERATED_PREFIXES = ("recomp_", "cro_")
# The project's own sources that start like generated chunks.
ALLOWED = {"runtime/src/hle/cro.cpp", "runtime/src/hle/cro.h", "tools/recomp/src/cro.rs"}


def problems_in(names, package=True):
    """Problems in a list of paths; a package's paths start with one top folder."""
    out = []
    norm = [n.replace("\\", "/") for n in names]
    files = [n for n in norm if not n.endswith("/")]
    if package:
        tops = {n.split("/", 1)[0] for n in files}
        if len(tops) != 1:
            out.append(f"more than one top folder: {sorted(tops)}")
    for name in files:
        raw_parts = name.split("/")
        p = PurePosixPath(name)
        if package and (name.startswith("/") or ".." in raw_parts or "." in raw_parts):
            out.append(f"unsafe archive path: {name}")
            continue
        inner = "/".join(p.parts[1:]) if package else name
        if inner in ALLOWED:
            continue
        if p.suffix.lower() in FORBIDDEN_SUFFIXES:
            out.append(f"forbidden file type: {name}")
        if p.name.lower() in FORBIDDEN_NAMES:
            out.append(f"game file: {name}")
        stem_lc = p.stem.lower()
        if any(stem_lc == pref or stem_lc.startswith(pref + "_") for pref in GAME_STEM_PREFIXES) \
                and p.suffix.lower() in BINARY_SUFFIXES:
            out.append(f"game program: {name}")
        tail = p.stem.rsplit("_", 1)[-1]
        if p.suffix == ".c" and p.name.startswith(GENERATED_PREFIXES) and len(tail) == 4 \
                and all(c in "0123456789abcdef" for c in tail):
            out.append(f"generated code: {name}")
        if p.suffix == ".h" and p.name.startswith("cro_"):
            out.append(f"generated header: {name}")
        folders = set(p.parts[1 if package else 0:-1])
        if FORBIDDEN_PARTS & {f.lower() for f in folders}:
            out.append(f"game folder: {name}")
    if package:
        stems = {PurePosixPath(n).stem for n in files}
        for needed in ("clockwork", "ctrx", "recomp"):
            if needed not in stems:
                out.append(f"{needed} missing")
    return out


def package_names(path):
    if path.endswith(".zip"):
        with zipfile.ZipFile(path) as z:
            return z.namelist()
    with tarfile.open(path) as t:
        return [m.name + ("/" if m.isdir() else "") for m in t.getmembers()]


def main(argv):
    if not argv:
        print(__doc__.strip())
        return 2
    bad = 0
    for arg in argv:
        if arg == "--git":
            names = subprocess.run(["git", "ls-files"], capture_output=True, text=True,
                                   check=True).stdout.splitlines()
            found = problems_in(names, package=False)
        else:
            found = problems_in(package_names(arg))
        for p in found:
            print(f"{arg}: {p}")
        bad += len(found)
    if bad:
        return 1
    print("ok")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
