#!/usr/bin/env python3
"""Build the game-free 3DS phone preparation extension (roadmap 2.7.e).

The extension reuses the already built AArch64 LLVM compiler from a DS .iekit.
It contains the game's-independent C ABI, source wrappers, minimal standard C
header declarations and *symbol-only* link stubs. The player's cartridge and all
generated code are absent from this pack.

  python tools/phone_kit.py pack --ndk /path/to/ndk --out build/phone-3ds/pack
  python tools/phone_kit.py extend --pack build/phone-3ds/pack \
      --preparer target/aarch64-linux-android/release/libie3_prepare.so \
      --ds-kit /local/preparation.iekit --ds-sha256 <pinned-sha256> \
      --out build/phone-3ds/preparation.iekit

No licence acceptance, release creation, or game compilation happens here.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import re
from pathlib import Path, PurePosixPath
import shutil
import struct
import subprocess
import zipfile

ROOT = Path(__file__).resolve().parents[1]
GAME = "ie3_eur"
TARGET = "aarch64-linux-android24"
SDL_VERSION = "3.4.18"
MAX_KIT_BYTES = 512 << 20
MAX_KIT_ENTRIES = 2048
SYMBOLS = {
    "c": ("memcpy", "memmove", "memset", "memcmp"),
    "m": ("fabs", "fabsf", "sqrt", "sqrtf", "trunc", "truncf", "floor", "floorf", "ceil", "ceilf"),
}
MODULES = {"AXGP": "ie3ogre", "AXGZ": "ie3ogre-esit", "AXBP": "ie3bomb", "AXBZ": "ie3bomb-esit",
           "AXSP": "ie3spark", "AXSZ": "ie3spark-esit"}
C_FLAGS = [f"--target={TARGET}", "-std=c17", "-O2", "-w", "-fPIC", "-fvisibility=hidden", "-ffp-contract=off",
           "-fwrapv", "-fno-stack-protector", "-mno-outline-atomics", "-nostdinc", "-I{pack}/include", "-I{gen}"]
LINK_FLAGS = ["-shared", "--fix-cortex-a53-843419", "-z", "now", "-z", "relro", "-z", "max-page-size=16384",
              "--hash-style=gnu", "--eh-frame-hdr", "-m", "aarch64linux", "--no-undefined", "--build-id=sha1",
              "--strip-all", "-soname", "libie3_eur.so", "-o", "{out}", "@{objects}", "-L{pack}/lib", "-lm", "-lc"]


def digest(path: Path) -> str:
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def write(path: Path, text: str) -> None:
    path.write_text(text.rstrip("\n") + "\n", encoding="utf-8", newline="\n")


def ensure_new(path: Path) -> None:
    if path.exists():
        raise ValueError(f"output already exists: {path} (choose a new path)")


def find_toolchain(ndk: Path) -> Path:
    paths = sorted((ndk / "toolchains/llvm/prebuilt").glob("*"))
    for path in paths:
        if (path / "bin/clang").is_file() and (path / "bin/llvm-nm").is_file():
            return path
    raise ValueError("could not find the installed NDK LLVM toolchain")


def empty_library(toolchain: Path, out: Path, name: str, symbols: tuple[str, ...]) -> None:
    """The linker needs only the public ABI symbol names. Android supplies the
    real system shared library at execution. Do not copy any NDK binaries."""
    real = toolchain / "sysroot/usr/lib/aarch64-linux-android/24" / f"lib{name}.so"
    nm = subprocess.run([str(toolchain / "bin/llvm-nm"), "-D", "--defined-only", "-P", str(real)],
                        capture_output=True, text=True, check=True).stdout
    defined = {line.split()[0].split("@")[0] for line in nm.splitlines() if line.strip()}
    absent = set(symbols) - defined
    if absent:
        raise ValueError(f"Android API24 lib{name}.so lacks {sorted(absent)}")
    source = out / f"{name}.s"
    lines = [".text"]
    for sym in sorted(symbols):
        lines += [f".globl {sym}", f".type {sym}, %function", f"{sym}: .word 0", f".size {sym}, 4"]
    write(source, "\n".join(lines))
    subprocess.run([str(toolchain / "bin/clang"), f"--target={TARGET}", "-fuse-ld=lld", "-nostdlib", "-shared",
                    f"-Wl,-soname,lib{name}.so,-z,max-page-size=16384", "-o", str(out / f"lib{name}.so"), str(source)], check=True)
    source.unlink()  # temporary assembler, not a source or player file


def describe(out: Path, sdl: str) -> None:
    catalog = json.loads((ROOT / "config" / GAME / "dumps.json").read_text(encoding="utf-8"))["dumps"]
    engine = (ROOT / "VERSION").read_text().strip()
    known = []
    for dump in catalog:
        code = dump["product"].removeprefix("CTR-P-")
        module = MODULES[code]
        known.append(f"{dump['program_id']}\t{code}\t{module}")
        manifest = {"format_version": 1, "abi_version": 3, "host_only": True, "engine_version": engine,
                    "sdl_version": sdl, "abi": "arm64-v8a", "module_id": module, "game_id": GAME,
                    "game_code": code, "region": "EU", "languages": dump["languages"],
                    "title": f"Inazuma Eleven 3: {dump['version']}", "subtitle": "", "library": "libie3_eur.so",
                    "library_sha256": "{library_sha256}", "pak": "", "pak_sha256": "",
                    "achievements": "achievements/achievements.json", "signer_fingerprint": "", "signature": "",
                    "engine": "3ds", "cartridge_sha256": "{cartridge_sha256}"}
        write(out / f"module-{module}.json", json.dumps(manifest, indent=2, ensure_ascii=False))
    if len(known) != len(MODULES) or {line.split("\t")[1] for line in known} != set(MODULES):
        raise ValueError("the kit does not describe exactly the six 3DS editions")
    write(out / "dumps.tsv", "\n".join(known))
    write(out / "compile.txt", "\n".join(C_FLAGS))
    write(out / "link.txt", "\n".join(LINK_FLAGS))
    whole = hashlib.sha256()
    for p in sorted(x for x in out.rglob("*") if x.is_file()):
        whole.update(f"{p.relative_to(out).as_posix()} {digest(p)}\n".encode())
    write(out / "pack-id", whole.hexdigest())


def pack(ndk: Path, out: Path, sdl: str) -> None:
    ensure_new(out)
    toolchain = find_toolchain(ndk)
    out.mkdir(parents=True)
    (out / "include").mkdir()
    (out / "lib").mkdir()
    (out / "achievements").mkdir()
    for filename in ("recomp.h", "recomp_module.h"):
        shutil.copy2(ROOT / "runtime/include" / filename, out / "include")
    for filename in ("stddef.h", "stdint.h", "string.h", "math.h"):
        shutil.copy2(ROOT / "tools/phone/include" / filename, out / "include")
    shutil.copy2(ROOT / "runtime/module/module.c", out)
    shutil.copy2(ROOT / "runtime/src/arm_ops.c", out)
    shutil.copy2(ROOT / "config" / GAME / "achievements/achievements.json", out / "achievements")
    for name, symbols in SYMBOLS.items():
        empty_library(toolchain, out / "lib", name, symbols)
    describe(out, sdl)
    check_pack(out)
    print(f"3DS phone pack: {out} ({sum(p.stat().st_size for p in out.rglob('*') if p.is_file())} bytes; no game code/data)")


def check_pack(folder: Path) -> None:
    exact = {"pack-id", "compile.txt", "link.txt", "dumps.tsv", "module.c", "arm_ops.c", "achievements/achievements.json"}
    exact |= {f"include/{n}" for n in ("recomp.h", "recomp_module.h", "stddef.h", "stdint.h", "string.h", "math.h")}
    exact |= {f"lib/lib{n}.so" for n in SYMBOLS}
    exact |= {f"module-{m}.json" for m in MODULES.values()}
    actual = {p.relative_to(folder).as_posix() for p in folder.rglob("*") if p.is_file()}
    if actual != exact:
        raise ValueError(f"unexpected pack contents: extra={actual-exact}, missing={exact-actual}")
    if any(p.is_symlink() for p in folder.rglob("*")):
        raise ValueError("symlinks are not allowed in a pack")
    # Check that the source payloads are exactly the project's own files, not a
    # generated cartridge translation put in their place.
    project = {"module.c": ROOT / "runtime/module/module.c", "arm_ops.c": ROOT / "runtime/src/arm_ops.c",
               "include/recomp.h": ROOT / "runtime/include/recomp.h", "include/recomp_module.h": ROOT / "runtime/include/recomp_module.h",
               "achievements/achievements.json": ROOT / "config" / GAME / "achievements/achievements.json"}
    project.update({f"include/{n}": ROOT / "tools/phone/include" / n for n in ("stddef.h", "stdint.h", "string.h", "math.h")})
    for name, source in project.items():
        if digest(folder / name) != digest(source):
            raise ValueError(f"pack file differs from project source: {name}")
    for lib, symbols in SYMBOLS.items():
        path = folder / "lib" / f"lib{lib}.so"
        arm64_elf(path)
        if path.stat().st_size > 64 * 1024 or elf_symbols(path) != set(symbols):
            raise ValueError(f"not a symbol-only system library: {path.name}")
    whole = hashlib.sha256()
    for name in sorted(actual - {"pack-id"}):
        whole.update(f"{name} {digest(folder / name)}\n".encode())
    if (folder / "pack-id").read_text().strip() != whole.hexdigest():
        raise ValueError("pack fingerprint mismatch")


def arm64_elf(path: Path) -> None:
    with path.open("rb") as f:
        h = f.read(64)
        if h[:6] != b"\x7fELF\x02\x01" or len(h) != 64 or struct.unpack_from("<HH", h, 16) != (3, 183):
            raise ValueError(f"not an ARM64 shared library: {path}")
        off, size, count = struct.unpack_from("<Q", h, 32)[0], *struct.unpack_from("<HH", h, 54)
        if size < 56 or off + size * count > path.stat().st_size:
            raise ValueError("bad ELF header")
        f.seek(off)
        loads = 0
        for _ in range(count):
            p = f.read(size)
            if struct.unpack_from("<I", p)[0] == 1:
                loads += 1
                offset, vaddr = struct.unpack_from("<QQ", p, 8)
                align = struct.unpack_from("<Q", p, 48)[0]
                if align < 16384 or offset % 16384 != vaddr % 16384:
                    raise ValueError("library was not aligned for 16 KiB pages")
        if not loads:
            raise ValueError("library has no loadable segments")


def elf_symbols(path: Path) -> set[str]:
    """Defined, externally visible dynamic symbols, without an NDK binary."""
    data = path.read_bytes()
    sh = struct.unpack_from("<Q", data, 40)[0]
    size, count = struct.unpack_from("<HH", data, 58)
    if size < 64 or sh + size * count > len(data):
        raise ValueError("bad ELF section headers")
    def section(i):
        if i >= count:
            raise ValueError("bad ELF section index")
        at = sh + size * i
        off, length = struct.unpack_from("<QQ", data, at + 24)
        if off + length > len(data):
            raise ValueError("bad ELF section range")
        return data[off:off+length]
    exports = set()
    for i in range(count):
        at = sh + size * i
        if struct.unpack_from("<I", data, at + 4)[0] != 11:  # SHT_DYNSYM
            continue
        symbols = section(i)
        strings = section(struct.unpack_from("<I", data, at + 40)[0])
        entry_size = struct.unpack_from("<Q", data, at + 56)[0]
        if entry_size < 24 or len(symbols) % entry_size:
            raise ValueError("bad ELF symbols")
        for p in range(0, len(symbols), entry_size):
            offset, info, other, index = struct.unpack_from("<IBBH", symbols, p)
            if info >> 4 not in (1, 2) or other & 3 != 0 or index == 0:
                continue
            end = strings.find(b"\0", offset)
            if end < 0:
                raise ValueError("bad ELF symbol name")
            exports.add(strings[offset:end].decode("ascii"))
    return exports


def safe_member(name: str) -> bool:
    p = PurePosixPath(name)
    return bool(name) and not p.is_absolute() and not any(x in ("", ".", "..") for x in name.split("/")) and "\\" not in name


def notice_files(folder: Path) -> dict[str, Path]:
    """Accept only a bounded, explicitly indexed collection of UTF-8 notice texts."""
    if folder.is_symlink() or not folder.is_dir():
        raise ValueError("notices must be a real directory")
    actual = {}
    total = 0
    for p in folder.rglob("*"):
        if p.is_symlink():
            raise ValueError("symlink in notices")
        if p.is_dir():
            continue
        name = "licenses/" + p.relative_to(folder).as_posix()
        if not p.is_file() or not safe_member(name) or not re.fullmatch(r"[a-zA-Z0-9._/-]+", name):
            raise ValueError("unsafe notice path")
        if name != "licenses/INDEX.json" and p.suffix not in (".txt", ".md"):
            raise ValueError("non-text notice member")
        size = p.stat().st_size
        total += size
        if size > 4 << 20 or total > 16 << 20 or len(actual) >= 256:
            raise ValueError("notice budget exceeded")
        if "\x00" in p.read_text(encoding="utf-8"):
            raise ValueError("NUL in notice text")
        actual[name] = p
    if "licenses/INDEX.json" not in actual:
        raise ValueError("missing notice index")
    index = json.loads(actual["licenses/INDEX.json"].read_text(encoding="utf-8"))
    if not isinstance(index, dict) or set(index) != {"format_version", "files", "missing", "notes"} or type(index["format_version"]) is not int or index["format_version"] != 1:
        raise ValueError("invalid notice index")
    def valid_text(value):
        return isinstance(value, str) and len(value) <= 4096 and "\x00" not in value
    for key in ("missing", "notes"):
        if not isinstance(index[key], list) or len(index[key]) > 256 or not all(valid_text(s) for s in index[key]):
            raise ValueError("invalid notice annotations")
    if not isinstance(index["files"], list):
        raise ValueError("invalid notice files")
    seen = set()
    for entry in index["files"]:
        if not isinstance(entry, dict) or set(entry) != {"path", "size", "sha256", "component", "version", "license", "source"}:
            raise ValueError("invalid notice metadata")
        if not all(valid_text(entry[key]) for key in ("path", "sha256", "component", "version", "license", "source")):
            raise ValueError("invalid notice metadata text")
        name = entry["path"]
        if name in seen or name not in actual or name == "licenses/INDEX.json":
            raise ValueError("unknown or duplicate indexed notice")
        p = actual[name]
        if type(entry["size"]) is not int or entry["size"] != p.stat().st_size or not re.fullmatch(r"[0-9a-f]{64}", entry["sha256"]) or entry["sha256"] != digest(p):
            raise ValueError("notice size or digest mismatch")
        seen.add(name)
    if seen != set(actual) - {"licenses/INDEX.json"}:
        raise ValueError("unindexed notice text")
    return actual


def extend(ds: Path, ds_sha: str, preparer: Path, folder: Path, out: Path,
           notices: Path | None = None) -> None:
    ensure_new(out)
    if len(ds_sha) != 64 or digest(ds) != ds_sha.lower():
        raise ValueError("DS kit does not match its pinned SHA-256")
    check_pack(folder)
    arm64_elf(preparer)
    exports = elf_symbols(preparer)
    required = {"ie3_prepare_local", "Java_io_github_nassct_ierecomp_PhonePreparer_prepare3ds",
                "Java_io_github_nassct_ierecomp_PhonePreparer_identify3ds"}
    if preparer.name != "libie3_prepare.so" or not required.issubset(exports) or "clockwork_module" in exports:
        raise ValueError("expected the game-free phone preparer library")
    added = {"libie3_prepare.so": preparer}
    added.update({f"packs/{GAME}/{p.relative_to(folder).as_posix()}": p for p in folder.rglob("*") if p.is_file()})
    if notices is not None:
        added.update(notice_files(notices))
    with zipfile.ZipFile(ds) as source:
        items = source.infolist()
        names = [e.filename for e in items]
        if not names or names[0] != "kit.txt" or "libie_compiler.so" not in names or len(set(names)) != len(names):
            raise ValueError("invalid DS phone kit")
        if set(names) & set(added) or any(not safe_member(n) for n in names):
            raise ValueError("unexpected or duplicate kit member")
        if len(items) + len(added) > MAX_KIT_ENTRIES or sum(e.file_size for e in items) + sum(p.stat().st_size for p in added.values()) > MAX_KIT_BYTES:
            raise ValueError("combined kit exceeds the Android unpacking budget")
        out.parent.mkdir(parents=True, exist_ok=True)
        with zipfile.ZipFile(out, "x", compression=zipfile.ZIP_DEFLATED, compresslevel=6) as target:
            for item in items:
                info = zipfile.ZipInfo(item.filename)
                info.compress_type = zipfile.ZIP_DEFLATED
                with source.open(item) as f, target.open(info, "w") as t:
                    shutil.copyfileobj(f, t, 65536)
            for name, path in sorted(added.items()):
                info = zipfile.ZipInfo(name)
                info.compress_type = zipfile.ZIP_DEFLATED
                with path.open("rb") as f, target.open(info, "w") as t:
                    shutil.copyfileobj(f, t, 65536)
    with zipfile.ZipFile(out) as result:
        if result.testzip() is not None:
            raise ValueError("combined kit CRC check failed")
    print(f"combined kit: {out} ({out.stat().st_size} bytes), SHA-256 {digest(out)}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    make = sub.add_parser("pack")
    make.add_argument("--ndk", type=Path, required=True)
    make.add_argument("--out", type=Path, required=True)
    make.add_argument("--sdl-version", default=SDL_VERSION)
    add = sub.add_parser("extend")
    add.add_argument("--ds-kit", type=Path, required=True)
    add.add_argument("--ds-sha256", required=True)
    add.add_argument("--preparer", type=Path, required=True)
    add.add_argument("--pack", type=Path, required=True)
    add.add_argument("--out", type=Path, required=True)
    add.add_argument("--notices", type=Path, help="directory with validated notice text and INDEX.json")
    args = parser.parse_args()
    if args.command == "pack":
        pack(args.ndk, args.out, args.sdl_version)
    else:
        extend(args.ds_kit, args.ds_sha256, args.preparer, args.pack, args.out, args.notices)
