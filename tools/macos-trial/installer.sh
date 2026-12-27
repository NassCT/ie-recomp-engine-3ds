#!/bin/bash
# Installs the IE3 trial kit (kit/ beside this file) for the launcher 0.1.34 on a Mac. Its messages are for
# the project's owner, in French.
#   bash installer.sh            install
#   bash installer.sh annuler    put everything back
# Never touches the saves, the cartridges or the games already prepared.
set -euo pipefail
ici=$(cd "$(dirname "$0")" && pwd)
base=${IE_BASE:-"$HOME/Library/Application Support/IE Recomp"}
kit="$base/kit-3ds"; garde="$base/essai-mac-ie3"; sdl="$base/game/libSDL3.0.dylib"

if pgrep -x clockwork >/dev/null || pgrep -f 'Recomp[^/]*\.app/Contents/MacOS/' >/dev/null; then
    echo "Ferme d'abord IE Recomp et le jeu, puis relance la commande."; exit 1
fi

if [ "${1:-}" = annuler ]; then
    [ -f "$garde/installe" ] || { echo "Rien à annuler."; exit 0; }
    [ ! -f "$kit/essai-mac" ] || rm -rf "$kit"
    if [ -d "$garde/kit-3ds" ] && [ ! -e "$kit" ]; then mv "$garde/kit-3ds" "$kit"; fi
    if [ -f "$garde/libSDL3.0.dylib" ]; then
        cp "$garde/libSDL3.0.dylib" "$sdl.neuf"; mv -f "$sdl.neuf" "$sdl"
    fi
    rm -rf "$garde"
    echo "C'est annulé : le kit de test est retiré, tes sauvegardes n'ont pas bougé."; exit 0
fi

[ "$(uname -m)" = arm64 ] || echo "Attention : ce Mac n'a pas de puce Apple."
[ -d "$base" ] || { echo "Ouvre une fois IE Recomp, ferme-le, puis relance la commande."; exit 1; }
mkdir -p "$garde"
rm -rf "$kit.neuf"; cp -Rp "$ici/kit" "$kit.neuf"; touch "$kit.neuf/essai-mac"
xattr -dr com.apple.quarantine "$kit.neuf" 2>/dev/null || true
chmod +x "$kit.neuf"/bin/*
"$kit.neuf/bin/clockwork" --help >/dev/null || { rm -rf "$kit.neuf"; echo "Le programme du kit ne démarre pas sur ce Mac. Envoie ce texte."; exit 1; }
# IE1 and IE2 already put SDL3 in the game folder IE3 shares. A kit with its own would have the launcher
# rewrite that file in place, and macOS may then refuse to start the games: IE3 uses theirs when it can.
if [ -f "$sdl" ]; then
    vu=$(mktemp -d)
    cp "$kit.neuf/bin/clockwork" "$sdl" "$vu/"
    if "$vu/clockwork" --help >/dev/null 2>&1; then
        rm -rf "$kit.neuf/lib"
    else
        [ -f "$garde/libSDL3.0.dylib" ] || cp "$sdl" "$garde/libSDL3.0.dylib"
        cp "$sdl" "$sdl.neuf"; mv -f "$sdl.neuf" "$sdl"
    fi
    rm -rf "$vu"
fi
if [ -d "$kit" ]; then
    if [ -f "$garde/installe" ]; then rm -rf "$kit"; else mv "$kit" "$garde/kit-3ds"; fi
fi
mv "$kit.neuf" "$kit"; touch "$garde/installe"
echo "Kit IE3 de test installé (version $(cat "$kit/version.txt")). Ouvre IE Recomp et ajoute ta cartouche d'IE3."
