// Sharpening pass of FSR 1: RCAS, robust contrast adaptive sharpening, applied pixel for pixel
// to the output of easu.frag.hlsl.
//
// The filter implements the RCAS algorithm of AMD FidelityFX Super Resolution 1
// (ffx_fsr1.h), Copyright (c) 2021 Advanced Micro Devices, Inc., distributed under the MIT
// license reproduced in LICENSE-fidelityfx-fsr.txt (licenses/fidelityfx-fsr.txt in releases).
//
// Only pixels whose alpha is set (the 3D mask, passed on by EASU) are sharpened; 2D pixels
// are copied. The output is opaque.
//
// Bindings: see easu.frag.hlsl. tools/shaders.py compiles this file into
// runtime/src/shaders_embedded.h.

cbuffer RcasParams : register(b0, space3) {
    float4 extent;  // xy: picture size in pixels, zw: its reciprocal
    float4 tuning;  // x: sharpness as a linear factor, exp2(-stops); 1 is the strongest
};

Texture2D source_tex : register(t0, space2);
SamplerState source_smp : register(s0, space2);

// Interpolants of SDL's vertex shader, in its output order (color, then texture coordinate).
struct FragIn {
    float4 color : TEXCOORD0;
    float2 uv : TEXCOORD1;
};

// Upper bound of the negative lobe weight, which keeps the kernel's sum positive.
static const float kMaxLobe = 0.25 - 1.0 / 16.0;

// Texel at integer coordinates, clamped to the picture's border.
float3 fetch(int2 at) {
    int2 last = max(int2(extent.xy) - 1, int2(0, 0));
    return source_tex.Load(int3(clamp(at, int2(0, 0), last), 0)).rgb;
}

float4 main(FragIn input) : SV_Target {
    int2 last = max(int2(extent.xy) - 1, int2(0, 0));
    int2 at = clamp(int2(input.uv * extent.xy), int2(0, 0), last);
    float4 here = source_tex.Load(int3(at, 0));
    if (here.a < 0.5) {
        return float4(here.rgb, 1.0);
    }

    // Plus-shaped neighbourhood around the pixel c:
    //      up
    // left  c  right
    //     down
    float3 up = fetch(at + int2(0, -1));
    float3 left = fetch(at + int2(-1, 0));
    float3 c = here.rgb;
    float3 right = fetch(at + int2(1, 0));
    float3 down = fetch(at + int2(0, 1));
    float3 ring_min = min(min(up, left), min(right, down));
    float3 ring_max = max(max(up, left), max(right, down));

    // Largest negative lobe for which the result stays within [0, 1] on every channel:
    // one bound keeps the darkest value above 0, the other the brightest below 1.
    // Clamp denominators away from zero so pure black/white neighborhoods never produce 0/0 NaN.
    float3 to_black = min(ring_min, c) / max(4.0 * max(ring_max, c), 1e-5);
    float3 to_white = (1.0 - max(ring_max, c)) / min(4.0 * min(ring_min, c) - 4.0, -1e-5);
    float3 per_channel = max(-to_black, to_white);
    float lobe = max(-kMaxLobe, min(max(per_channel.r, max(per_channel.g, per_channel.b)), 0.0)) * tuning.x;

    // Normalized 5-tap kernel: centre weight 1, each neighbour weight lobe (negative).
    float3 sharpened = (lobe * (up + left + right + down) + c) / (4.0 * lobe + 1.0);
    return float4(saturate(sharpened), 1.0);
}
