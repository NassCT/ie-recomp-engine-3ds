#!/usr/bin/env python3
"""Collect locally supplied license notices for an explicitly versioned Android kit.

This inventory covers supplied texts, not a legal review or approval to publish.
No network access or game data is needed.
"""
from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import subprocess

from phone_kit import ROOT, ensure_new, notice_files


def collect(args) -> None:
    ensure_new(args.out)
    args.out.mkdir(parents=True)
    records, missing = [], []

    def add(name, data, component, version, license, source):
        data.decode("utf-8")
        p = args.out / name
        ensure_new(p)
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(data)
        records.append(dict(path="licenses/" + name, size=len(data),
                            sha256=hashlib.sha256(data).hexdigest(),
                            component=component, version=version, license=license, source=source))

    def local(name, path, component, version, license, source):
        if not path.is_file():
            missing.append(f"{component} {version}: supplied text unavailable ({source})")
            return
        add(name, path.read_bytes(), component, version, license, source)

    def ds(name, path, component, license, version=None):
        data = subprocess.check_output(["git", "-C", str(args.ds_repo), "show", f"{args.ds_commit}:{path}"])
        add("ds/" + name, data, component, version or args.ds_commit, license, f"DS engine {args.ds_commit}: {path}")

    ds("LICENSE.txt", "LICENSE", "IE Recomp DS", "MIT")
    ds("THIRD_PARTY.md", "THIRD_PARTY_NOTICES.md", "IE Recomp DS notice inventory", "Multiple")
    ds("ZXing.txt", "android/licenses/ZXing.txt", "ZXing", "Apache-2.0")
    for effect in ("fidelityfx-fsr", "smaa"):
        ds(effect + ".txt", "runtime/shaders/LICENSE-" + effect + ".txt", effect, "MIT")
    for font in ("BarlowSemiCondensed", "Kanit", "NotoSansJP"):
        ds(font + ".txt", "runtime/ui/fonts/OFL-" + font + ".txt", font, "OFL-1.1")
    commit = subprocess.check_output(["git", "-C", str(ROOT), "rev-parse", "HEAD"], text=True).strip()
    for path, name, component, license, version in (
        ("LICENSE", "LICENSE.txt", "IE Recomp 3DS / Clockwork", "MIT", commit),
        ("THIRD_PARTY.md", "THIRD_PARTY.md", "IE Recomp 3DS notice inventory (incl. Zakuro)", "Multiple", commit),
        ("runtime/third_party/imgui/LICENSE.txt", "imgui.txt", "Dear ImGui", "MIT", "1.92.2"),
        *[(f"runtime/src/video/post/shaders/LICENSE-{e}.txt", e + ".txt", e, "MIT", commit)
          for e in ("fidelityfx-fsr", "smaa")],
        *[(f"runtime/src/frontend/ui/fonts/OFL-{f}.txt", f + ".txt", f, "OFL-1.1", commit)
          for f in ("BarlowSemiCondensed", "Inter", "Kanit", "NotoSansJP")],
    ):
        local("3ds/" + name, ROOT / path, component, version, license, f"3DS engine {commit}: {path}")
    for path, component, version, name in (
        (args.sdl_license, "SDL3", "3.4.18", "SDL3.txt"),
        (args.ds_imgui_license, "Dear ImGui (DS host)", "1.92.9b", "imgui.txt"),
    ):
        if path:
            local("runtime/" + name, path, component, version, "zlib" if name == "SDL3.txt" else "MIT",
                  f"{component} {version}: supplied upstream license text")
        else:
            missing.append(f"{component} {version}: upstream license text not supplied")
    # stb's supplied notice is the terminal block comment, not a standalone
    # file. Copy only its literal text (never source code).
    marker = b"This software is available under 2 licenses -- choose whichever you prefer."
    for scope, root, version in (
        ("3ds", ROOT / "runtime/third_party/imgui", "1.92.2"),
        ("ds", args.ds_imgui_license.parent if args.ds_imgui_license else None, "1.92.9b"),
    ):
        for component in ("rectpack", "textedit", "truetype"):
            header = f"imstb_{component}.h"
            path = root / header if root else None
            if path is None or not path.is_file():
                missing.append(f"stb {component} (Dear ImGui {version}): source license comment unavailable")
                continue
            data = path.read_bytes()
            start = data.rfind(marker)
            end = data.rfind(b"*/")
            if start < 0 or end < start or data[end+2:].strip() or b"ALTERNATIVE A - MIT License" not in data[start:end] or b"ALTERNATIVE B - Public Domain" not in data[start:end]:
                missing.append(f"stb {component} (Dear ImGui {version}): terminal license comment not recognized")
                continue
            add(f"{scope}/stb-{component}.txt", data[start:end], f"stb {component}",
                f"bundled in Dear ImGui {version}", "MIT OR Unlicense",
                f"Dear ImGui {version}: {header}, terminal license comment (verbatim)")
    for component in ("llvm", "clang", "lld", "libcxx", "libcxxabi", "libunwind", "compiler-rt", ""):
        path = (component + "/" if component else "") + "LICENSE.TXT"
        local("llvm/" + (component or "project") + ".txt", args.llvm_source / path,
              component or "LLVM project", "21.1.8", "Apache-2.0 WITH LLVM-exception", f"LLVM 21.1.8 source: {path}")
    for name in ("NOTICE", "NOTICE.toolchain"):
        local("ndk/" + name + ".txt", args.ndk / name, "Android NDK", "r29 (29.0.14206865)",
              "Multiple", f"NDK r29 distribution: {name}")
    rustdocs = args.rust_toolchain / "share/doc/rust"
    local("rust/COPYRIGHT-library.html.txt", rustdocs / "COPYRIGHT-library.html", "Rust standard library",
          args.rust_version, "Multiple", "Rust toolchain share/doc/rust/COPYRIGHT-library.html (verbatim HTML)")
    for p in sorted((rustdocs / "licenses").glob("*.txt")):
        local("rust/reference/" + p.name, p, "Rust toolchain license reference", args.rust_version,
              p.stem, f"Rust toolchain share/doc/rust/licenses/{p.name}")
    metadata = json.loads(args.cargo_metadata.read_text(encoding="utf-8"))
    nodes = {n["id"]: n for n in metadata["resolve"]["nodes"]}
    packages = {p["id"]: p for p in metadata["packages"]}
    pending = [p["id"] for p in packages.values() if p["name"] == "ie3-phone" and not p["source"]]
    if len(pending) != 1:
        raise ValueError("metadata must include exactly one local ie3-phone package")
    seen = set()
    while pending:
        ident = pending.pop()
        if ident in seen:
            continue
        seen.add(ident)
        pending.extend(d["pkg"] for d in nodes[ident]["deps"]
                       if any(k["kind"] in (None, "build") for k in d["dep_kinds"]))
        p = packages[ident]
        if p["source"] is None:
            continue
        name, version = p["name"], p["version"]
        folder = Path(p["manifest_path"]).parent
        files = sorted(x for x in folder.iterdir() if x.is_file()
                       and x.name.upper().startswith(("LICENSE", "LICENCE", "COPYRIGHT", "NOTICE")))
        if p.get("license_file"):
            declared = folder / p["license_file"]
            if declared.is_file() and declared not in files:
                files.append(declared)
        if not files:
            missing.append(f"{name} {version}: no standalone license/copyright text in supplied crate")
        for path in files:
            filename = path.name if path.suffix in (".txt", ".md") else path.name + ".txt"
            add(f"cargo/{name}-{version}/{filename}", path.read_bytes(), name, version,
                p.get("license") or "Not specified", f"Cargo registry package {name} {version}: {path.relative_to(folder).as_posix()}")
        if name == "cesu8" and not (folder / "LICENSE-RUST.txt").exists():
            missing.append("cesu8 1.1.0: README refers to LICENSE-RUST.txt, absent from supplied crate")
    notes = [
        "Texts preserved byte-for-byte; index identifies supplied texts only, not a legal compliance assessment.",
        "Inventory includes runtime/APK notices as well as kit/compiler notices; inclusion does not assert every reference license is linked.",
        "SDL, Dear ImGui, NDK, LLVM and Rust versions identify the audited build inputs; re-audit if versions or dependencies change.",
        "No game cartridge, extracted content, or generated game code is included.",
    ]
    index = dict(format_version=1, files=sorted(records, key=lambda x: x["path"]),
                 missing=sorted(missing), notes=notes)
    (args.out / "INDEX.json").write_text(json.dumps(index, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    print(f"Validated {len(notice_files(args.out))-1} notices; {len(missing)} audit gaps")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("ds-repo", "llvm-source", "ndk", "rust-toolchain", "cargo-metadata", "out"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--ds-commit", required=True)
    parser.add_argument("--rust-version", required=True)
    parser.add_argument("--sdl-license", type=Path)
    parser.add_argument("--ds-imgui-license", type=Path)
    collect(parser.parse_args())
