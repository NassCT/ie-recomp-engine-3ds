#!/usr/bin/env bash
# Packages a release of Clockwork for this OS: dist/clockwork-<name>.zip (Windows) or .tar.gz.
#
#   tools/package.sh <name> <folder with the built clockwork executable>
#
# The package holds the clockwork program (launcher and runtime, no game), the libraries it needs,
# the tools that unpack and recompile a dump (tools/), and the sources compiled with a game's
# generated code into its module (sdk/). Whoever runs it supplies dumps of their own cartridges;
# the launcher builds each game from them on their PC. Expects `cargo build --release` done.
set -euo pipefail
if [ "$#" -ne 2 ]; then
    echo "usage: tools/package.sh <name> <bin-dir>" >&2
    exit 2
fi
R=$(cd "$(dirname "$0")/.." && pwd)
NAME=$1
BIN=$2
case "$NAME" in
    ""|*/*|*..*)
        echo "invalid package name: $NAME" >&2
        exit 2
        ;;
esac
if [[ ! "$NAME" =~ ^[A-Za-z0-9._-]+$ ]]; then
    echo "invalid package name (allowed: A-Za-z0-9._-): $NAME" >&2
    exit 2
fi
OUT=$R/dist/clockwork-$NAME
rm -rf -- "$OUT"
mkdir -p -- "$OUT/tools" "$OUT/sdk" "$OUT/licenses"

case "$(uname -s)" in
MINGW* | MSYS* | CYGWIN*) OS=windows X=.exe ;;
Darwin) OS=macos X= ;;
*) OS=linux X= ;;
esac

cp -- "$BIN/clockwork$X" "$OUT/"
cp -- "$R/target/release/ctrx$X" "$R/target/release/recomp$X" "$OUT/tools/"
cp -- "$R/runtime/include/recomp.h" "$R/runtime/include/recomp_module.h" "$R/runtime/module/module.c" \
    "$R/runtime/src/arm_ops.c" "$OUT/sdk/"
cp -- "$R/LICENSE" "$R/THIRD_PARTY.md" \
    "$R/runtime/src/frontend/ui/fonts/OFL-BarlowSemiCondensed.txt" \
    "$R/runtime/src/frontend/ui/fonts/OFL-Inter.txt" \
    "$R/runtime/src/frontend/ui/fonts/OFL-Kanit.txt" \
    "$R/runtime/src/frontend/ui/fonts/OFL-NotoSansJP.txt" "$OUT/licenses/"
cp -- "$R/runtime/third_party/imgui/LICENSE.txt" "$OUT/licenses/LICENSE-imgui.txt"

case "$OS" in
windows)
    cp -- "$BIN"/*.dll "$OUT/" # SDL3 and its runtime dependencies
    ;;
macos)
    # Homebrew's libraries, copied in and pointed at from the program
    dylibbundler -od -b -x "$OUT/clockwork" -d "$OUT/lib" -p @executable_path/lib/ > /dev/null
    # changing their install names undid their signatures; Apple Silicon runs only signed code
    for f in "$OUT/clockwork" "$OUT/lib"/*.dylib; do codesign --force -s - "$f"; done
    ;;
linux)
    # SDL3 goes with it (few distributions have it yet)
    mkdir -p -- "$OUT/lib"
    sdl=$(ldd "$OUT/clockwork" | awk '/libSDL3/ {print $3; exit}')
    if [ -n "$sdl" ] && [ -f "$sdl" ]; then
        cp -L -- "$sdl" "$OUT/lib/"
        sdl_prefix=$(cd "$(dirname "$sdl")/.." && pwd)
        if [ -f "$sdl_prefix/share/licenses/SDL3/LICENSE.txt" ]; then
            cp -- "$sdl_prefix/share/licenses/SDL3/LICENSE.txt" "$OUT/licenses/LICENSE-SDL3.txt"
        elif [ -f "$sdl_prefix/LICENSE.txt" ]; then
            cp -- "$sdl_prefix/LICENSE.txt" "$OUT/licenses/LICENSE-SDL3.txt"
        fi
    fi
    patchelf --set-rpath '$ORIGIN/lib' "$OUT/clockwork"
    strip -- "$OUT/clockwork"
    ;;
esac

case "$OS" in
windows) COMPILER='Visual Studio'"'"'s C++ compiler: install "Build Tools for Visual Studio" (free, from
  visualstudio.microsoft.com/downloads) with "Desktop development with C++".' ;;
macos) COMPILER='Apple'"'"'s C compiler: run  xcode-select --install  in Terminal.' ;;
linux) COMPILER='a C compiler: gcc or clang (the build-essential or base-devel package).' ;;
esac
case "$OS" in
windows) DATA='%APPDATA%\yw2-recomp' RUN='clockwork.exe' ;;
macos) DATA='~/Library/Application Support/yw2-recomp' RUN='./clockwork from Terminal. The first time, let macOS run
     programs that aren'"'"'t from the App Store:  xattr -dr com.apple.quarantine <this folder>' ;;
linux) DATA='~/.local/share/yw2-recomp' RUN='./clockwork' ;;
esac

cat > "$OUT/README.txt" <<EOF
IE Recomp 3DS Engine (based on Clockwork)
=========================================

No game is included. You play from decrypted dumps of cartridges you own: dump each one with
GodMode9 on a 3DS ([C:] GAMECART -> "Dump cart (trimmed)", then "Decrypt file" if needed).

The engine builds each game module from your dump on your PC, once. That needs
$COMPILER

To play
  1. Run $RUN (or launch through the IE Recomp launcher: github.com/NassCT/ie-recomp)
  2. Pick your decrypted dump.
  3. The game module builds on your PC, then press Play.

Saves, settings, mods and built game modules are kept in $DATA (or the folder passed with --data-dir).

tools/ holds ctrx (unpacks a dump) and recomp (recompiles it to C);
sdk/ holds the sources compiled with a game's code; licenses/ holds third-party notices.
Source: github.com/NassCT/ie-recomp-engine-3ds
EOF

cd "$R/dist"
if [ "$OS" = windows ]; then
    ARCHIVE="$R/dist/clockwork-$NAME.zip"
    rm -f -- "$ARCHIVE"
    7z a "$ARCHIVE" "clockwork-$NAME" > /dev/null
    echo "packaged dist/clockwork-$NAME.zip"
else
    ARCHIVE="$R/dist/clockwork-$NAME.tar.gz"
    rm -f -- "$ARCHIVE"
    tar czf "$ARCHIVE" "clockwork-$NAME"
    echo "packaged dist/clockwork-$NAME.tar.gz"
fi
if command -v python3 >/dev/null 2>&1; then
    python3 "$R/tools/check_package.py" "$ARCHIVE"
fi
