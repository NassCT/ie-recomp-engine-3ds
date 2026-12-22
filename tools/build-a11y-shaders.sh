#!/bin/sh
# Compiles the accessibility passes (runtime/src/video/post/shaders/a11y_*.frag, GLSL) to SPIR-V
# (Vulkan) and Metal Shading Language 2.3, and embeds them in runtime/src/video/post/a11y_shaders.h
# (committed, so building the game needs no shader tools). No DXIL: IE3 offers no Direct3D 12.
#
# Usage: tools/build-a11y-shaders.sh   (needs glslc or glslangValidator, and spirv-cross)
set -e
R=$(cd "$(dirname "$0")/.." && pwd)
S=$R/runtime/src/video/post/shaders
OUT=$R/runtime/src/video/post/a11y_shaders.h
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

spirv() { # $1 source, $2 output, $3 optimize (1) or keep names (0)
    if command -v glslc >/dev/null 2>&1; then
        if [ "$3" = 1 ]; then glslc -O --target-env=vulkan1.0 "$1" -o "$2"; else glslc --target-env=vulkan1.0 "$1" -o "$2"; fi
    elif command -v glslangValidator >/dev/null 2>&1; then
        glslangValidator -V --target-env vulkan1.0 "$1" -o "$2" >/dev/null
    else
        echo "error: need glslc or glslangValidator in PATH" >&2
        exit 1
    fi
}
command -v spirv-cross >/dev/null 2>&1 || { echo "error: need spirv-cross in PATH" >&2; exit 1; }

emit() { # $1 symbol, $2 file
    echo "inline const unsigned char ${1}[] = {"
    od -An -v -tu1 "$2" | sed 's/^ *//; s/  */,/g; s/$/,/; s/^/    /'
    echo "};"
}

{
    echo "// The accessibility passes (colour-vision filter, flash limiter), compiled from"
    echo "// runtime/src/video/post/shaders/a11y_*.frag by tools/build-a11y-shaders.sh. Do not edit."
    echo "#pragma once"
    echo ""
    echo "#include \"shaders_embedded.h\""
    echo ""
    echo "namespace post {"
    echo ""
    for name in a11y_color a11y_luma; do
        spirv "$S/$name.frag" "$TMP/$name.spv" 1
        spirv "$S/$name.frag" "$TMP/$name.named.spv" 0
        # set 2 binding N -> [[texture(N)]] / [[sampler(N)]], set 3 binding 0 -> [[buffer(0)]] (SDL's Metal tables)
        spirv-cross --msl --msl-version 20300 --msl-decoration-binding "$TMP/$name.named.spv" --output "$TMP/$name.metal"
        sym=$(echo "$name" | sed 's/_\(.\)/\U\1/g; s/^a/A/')
        emit "k${sym}Spirv" "$TMP/$name.spv"
        emit "k${sym}Msl" "$TMP/$name.metal"
        echo "inline constexpr EmbeddedShader k${sym}Shader = {k${sym}Spirv, sizeof k${sym}Spirv, nullptr, 0, k${sym}Msl, sizeof k${sym}Msl};"
        echo ""
    done
    echo "} // namespace post"
} > "$OUT"
echo "wrote $OUT"
