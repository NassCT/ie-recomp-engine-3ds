#!/usr/bin/env python3
"""Builds /home/antigravity/.cache/ie3-play/modules/ie3_eur.so using clang -j2."""
import concurrent.futures
import subprocess
import sys
import time
from pathlib import Path

REPO = Path("/home/antigravity/NassCT/ie-recomp-engine-3ds")
WORK = Path("/home/antigravity/.cache/ie3-play")
GEN = WORK / "generated-ie3_eur"
OBJ = WORK / "obj"
OUT = WORK / "modules" / "ie3_eur.so"

OBJ.mkdir(parents=True, exist_ok=True)
OUT.parent.mkdir(parents=True, exist_ok=True)

sources = sorted(GEN.glob("*.c"))
sources += [
    REPO / "runtime/module/module.c",
    REPO / "runtime/src/arm_ops.c",
]

def compile_one(src: Path) -> Path:
    obj = OBJ / (src.stem + ".o")
    if obj.exists() and obj.stat().st_mtime >= src.stat().st_mtime:
        return obj
    # Use -O1 for code.bin (audio/movie/system hot paths) and module/arm_ops, -O0 for huge CRO files for fast build
    opt = "-O0" if src.name.startswith("cro_") else "-O1"
    cmd = [
        "clang", "-c", opt, "-fPIC", "-fvisibility=hidden",
        "-ffp-contract=off", "-fwrapv", "-w",
        f"-I{REPO / 'runtime/include'}",
        f"-I{GEN}",
        str(src), "-o", str(obj),
    ]
    res = subprocess.run(cmd, capture_output=True, text=True)
    if res.returncode != 0:
        raise RuntimeError(f"Failed compiling {src.name}:\n{res.stderr}")
    return obj

t0 = time.monotonic()
objects = []
done = 0
with concurrent.futures.ThreadPoolExecutor(max_workers=2) as pool:
    futs = {pool.submit(compile_one, s): s for s in sources}
    for fut in concurrent.futures.as_completed(futs):
        src = futs[fut]
        obj = fut.result()
        objects.append(obj)
        done += 1
        if done % 10 == 0 or done == len(sources):
            print(f"[{done}/{len(sources)}] {src.name} ({time.monotonic()-t0:.1f}s)", flush=True)

objects.sort()
rsp = WORK / "objects.rsp"
rsp.write_text("\n".join(str(o) for o in objects) + "\n")
print(f"Linking {OUT} ({len(objects)} objects)...", flush=True)
res = subprocess.run(
    ["clang", "-shared", "-o", str(OUT), f"@{rsp}", "-lm"],
    capture_output=True, text=True,
)
if res.returncode != 0:
    print(res.stderr, file=sys.stderr)
    sys.exit(res.returncode)
print(f"Built {OUT} ({OUT.stat().st_size / (1024*1024):.1f} MiB) in {time.monotonic()-t0:.1f}s", flush=True)
