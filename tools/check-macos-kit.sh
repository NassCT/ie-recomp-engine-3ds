#!/bin/bash
# On a Mac: what the launcher does with the kit (ie-recomp, src-tauri/src/prepare_3ds.rs), without a
# game. Both architectures, nothing linked outside the kit and the system, the program starts from a
# game folder, a game module compiles, links and loads, and Metal takes every shader.
#   tools/check-macos-kit.sh <kit.zip>
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
unzip -q "$1" -d "$work/kit"
kit=$(dirname "$(find "$work/kit" -name version.txt)")

for f in "$kit"/bin/{clockwork,ctrx,recomp} "$kit"/lib/*.dylib; do
    name=$(basename "$f")
    lipo "$f" -verify_arch arm64 x86_64 || { echo "$name is not universal: $(lipo -archs "$f")"; exit 1; }
    codesign --verify "$f" || { echo "$name: its signature is not valid"; exit 1; }
    for arch in arm64 x86_64; do
        outside=$(otool -arch "$arch" -L "$f" | tail -n +2 | awk '{print $1}' | grep -vE '^(@rpath/|/usr/lib/|/System/)' || true)
        [ -z "$outside" ] || { echo "$name ($arch) needs $outside"; exit 1; }
        min=$(vtool -arch "$arch" -show-build "$f" | awk '/minos|version/ && !n++ {print $2}')
        case $min in 10.*|11.*) ;; *) echo "$name ($arch) needs macOS $min"; exit 1 ;; esac
    done
    echo "$name: universal, macOS $min"
done

# the launcher's game folder: the program and SDL3 side by side
mkdir "$work/game"
cp "$kit/bin/clockwork" "$kit"/lib/*.dylib "$work/game/"
"$work/game/clockwork" --help > /dev/null
"$kit/bin/clockwork" --help > /dev/null
for tool in ctrx recomp; do
    set +e; "$kit/bin/$tool" --help > /dev/null 2>&1; code=$?; set -e
    [ "$code" -lt 126 ] || { echo "$tool does not start ($code)"; exit 1; }
done
echo "the programs start"

# a game module with no function in it, built with the launcher's flags
cat > "$work/none.c" <<'C'
#include "recomp_module.h"
const RecompEntry recomp_functions[1] = {{0}};
const size_t recomp_function_count = 0;
const RecompModule recomp_cro_modules[1] = {{0}};
const size_t recomp_cro_module_count = 0;
C
cat > "$work/load.c" <<'C'
#include "recomp_module.h"
#include <dlfcn.h>
#include <stdio.h>
int main(int argc, char **argv) {
    void *so = argc > 1 ? dlopen(argv[1], RTLD_NOW) : 0;
    ClockworkModuleEntry entry = so ? (ClockworkModuleEntry)dlsym(so, CLOCKWORK_MODULE_ENTRY) : 0;
    ClockworkHost host = {CLOCKWORK_MODULE_VERSION};
    if (!entry || !entry(&host)) return printf("the module does not load: %s\n", dlerror()), 1;
    return 0;
}
C
for arch in arm64 x86_64; do
    mkdir "$work/$arch"
    for c in "$work/none.c" "$kit/sdk/module.c" "$kit/sdk/arm_ops.c"; do
        cc -arch "$arch" -c -O2 -ffp-contract=off -fwrapv -w -fPIC -fvisibility=hidden "-I$kit/sdk" "$c" \
            -o "$work/$arch/$(basename "$c" .c).o"
    done
    cc -arch "$arch" -dynamiclib -o "$work/$arch/ie3_eur.dylib" "$work/$arch"/*.o
done
cc "-I$kit/sdk" "$work/load.c" -o "$work/load"
"$work/load" "$work/$(uname -m)/ie3_eur.dylib"
echo "a game module builds and loads"

# the shaders, as SDL gives them to Metal: compiled from their source by the system
python3 - "$root" "$work" <<'PY'
import pathlib, re, sys
root, work = map(pathlib.Path, sys.argv[1:])
(work / "msl").mkdir()
count = 0
for path in (root / "runtime/src/video/gpu/shaders.inc", *sorted((root / "runtime/src/video/post").glob("*.h"))):
    for name, body in re.findall(r"(\w*msl\w*)\s*\[\d*\]\s*=\s*\{([^}]*)\}", path.read_text(encoding="utf-8"), re.I):
        data = bytes(int(b, 0) for b in re.findall(r"0x[0-9a-fA-F]+|\d+", body))
        (work / "msl" / f"{name}.metal").write_bytes(data.rstrip(b"\0"))
        count += 1
assert count >= 14, f"only {count} Metal shaders found"
PY
cat > "$work/shaders.swift" <<'SWIFT'
import Foundation
import Metal
guard let device = MTLCreateSystemDefaultDevice() else { print("no Metal device here"); exit(1) }
let folder = CommandLine.arguments[1]
var bad = false
let files = try FileManager.default.contentsOfDirectory(atPath: folder).sorted()
for file in files {
    let source = try String(contentsOfFile: folder + "/" + file, encoding: .utf8)
    do {
        let library = try device.makeLibrary(source: source, options: nil)
        if library.functionNames.isEmpty { print("\(file): no function"); bad = true }
    } catch { print("\(file): \(error)"); bad = true }
}
if bad { exit(1) }
print("\(files.count) shaders taken by \(device.name)")
SWIFT
env -u MACOSX_DEPLOYMENT_TARGET swiftc "$work/shaders.swift" -o "$work/shaders"
"$work/shaders" "$work/msl"

# the owner's trial installer, on a pretend game folder: IE1's SDL3 is left alone, and undoing puts all back
trial="$work/trial"; base="$work/base"
mkdir -p "$trial" "$base/game" "$base/kit-3ds"
cp "$root/tools/macos-trial/installer.sh" "$trial/"
cp -Rp "$kit" "$trial/kit"
cp "$kit"/lib/libSDL3.0.dylib "$base/game/"
echo before > "$base/kit-3ds/version.txt"
sdl_id=$(stat -f '%i %m' "$base/game/libSDL3.0.dylib")
for again in 1 2; do IE_BASE="$base" /bin/bash "$trial/installer.sh"; done
[ ! -e "$base/kit-3ds/lib" ]
cp "$base/kit-3ds/bin/clockwork" "$base/game/"
"$base/game/clockwork" --help > /dev/null
IE_BASE="$base" /bin/bash "$trial/installer.sh" annuler
[ "$(cat "$base/kit-3ds/version.txt")" = before ]
[ "$(stat -f '%i %m' "$base/game/libSDL3.0.dylib")" = "$sdl_id" ]
rm -rf "$base/kit-3ds" "$base/game/libSDL3.0.dylib"
IE_BASE="$base" /bin/bash "$trial/installer.sh"
[ -f "$base/kit-3ds/lib/libSDL3.0.dylib" ]
IE_BASE="$base" /bin/bash "$trial/installer.sh" annuler
[ ! -e "$base/kit-3ds" ]
echo "the trial installer installs and undoes"
