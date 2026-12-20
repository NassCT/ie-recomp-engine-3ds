// Upscaling pass of FSR 1: EASU, edge adaptive spatial upsampling. It enlarges one screen to
// the size it occupies in the window.
//
// The filter implements the EASU algorithm of AMD FidelityFX Super Resolution 1
// (ffx_fsr1.h), Copyright (c) 2021 Advanced Micro Devices, Inc., distributed under the MIT
// license reproduced in LICENSE-fidelityfx-fsr.txt (licenses/fidelityfx-fsr.txt in releases).
//
// Source alpha holds the 3D mask written by gpu2d.cpp. Masked pixels (the 3D scene) go
// through EASU and come out with alpha 1; the others (2D layers: HUD, text) are resampled with
// a sharp bilinear filter, which keeps their pixels square at any scale, and come out with
// alpha 0. The mask thus reaches the RCAS pass that follows.
//
// Bindings, as SDL's GPU renderer sets them for an SDL_GPURenderState: source picture in
// t0/s0 of space 2, uniforms in b0 of space 3. tools/shaders.py compiles this file into
// runtime/src/shaders_embedded.h.

cbuffer EasuParams : register(b0, space3) {
    float4 src_extent;  // xy: source size in texels, zw: its reciprocal
    float4 dst_extent;  // xy: output size in pixels, zw: its reciprocal
};

Texture2D source_tex : register(t0, space2);
SamplerState source_smp : register(s0, space2);

// Interpolants of SDL's vertex shader, in its output order (color, then texture coordinate).
struct FragIn {
    float4 color : TEXCOORD0;
    float2 uv : TEXCOORD1;
};

// Texel at integer coordinates, clamped to the picture's border.
float3 fetch(int2 at) {
    int2 last = max(int2(src_extent.xy) - 1, int2(0, 0));
    return source_tex.Load(int3(clamp(at, int2(0, 0), last), 0)).rgb;
}

// EASU's cheap luminance estimate: r/2 + g + b/2.
float brightness(float3 rgb) { return rgb.b * 0.5 + (rgb.r * 0.5 + rgb.g); }

// Gradient along one axis through a texel of luminance mid, with neighbours before and after
// it. x: signed difference across the texel; y: that difference relative to the larger of the
// two one-sided steps, in [0, 1] (1 for a clean edge, lower for a thin line or noise).
float2 axis_gradient(float before, float mid, float after) {
    float step_max = max(abs(after - mid), abs(mid - before));
    float inv_step = step_max > 0 ? 1.0 / step_max : 0;
    float across = after - before;
    return float2(across, saturate(abs(across) * inv_step));
}

// Adds one of the four texels around the sample point to the edge estimate, weighted by its
// bilinear weight. Its neighbourhood is a plus shape: up, left, centre, right, down.
void add_edge_sample(inout float2 dir, inout float strength, float weight,
                     float up, float left, float centre, float right, float down) {
    float2 h = axis_gradient(left, centre, right);
    dir.x += h.x * weight;
    strength += h.y * h.y * weight;
    float2 v = axis_gradient(up, centre, down);
    dir.y += v.x * weight;
    strength += v.y * v.y * weight;
}

// Running sum of the filter: weighted color and total weight.
struct Kernel {
    float2 dir;      // edge direction (unit)
    float2 scale;    // footprint scale along and across the edge
    float window;    // negative lobe strength of the base window
    float limit;     // clipping of the squared distance (end of the window)
    float3 rgb;
    float total;
};

// One texel of the 12-tap kernel: an approximate Lanczos-2 lobe rotated along the edge and
// stretched by the edge strength. delta is the texel's position relative to the sample point.
void add_tap(inout Kernel k, float2 delta, float3 rgb) {
    float2 rotated = float2(delta.x * k.dir.x + delta.y * k.dir.y,
                            delta.x * -k.dir.y + delta.y * k.dir.x) * k.scale;
    float dist2 = min(rotated.x * rotated.x + rotated.y * rotated.y, k.limit);
    // [25/16 (2/5 x^2 - 1)^2 - (25/16 - 1)] * (window x^2 - 1)^2
    float base = 2.0 / 5.0 * dist2 - 1.0;
    float win = k.window * dist2 - 1.0;
    base *= base;
    win *= win;
    base = 25.0 / 16.0 * base - (25.0 / 16.0 - 1.0);
    float w = base * win;
    k.rgb += rgb * w;
    k.total += w;
}

// Sharp bilinear for 2D pixels: each source texel becomes a flat block of output pixels, and
// interpolation only happens within one output pixel of the block borders.
float3 sharp_bilinear(float2 uv) {
    float2 texel_pos = uv * src_extent.xy;
    float2 zoom = dst_extent.xy * src_extent.zw;
    float2 flat_half = 0.5 - 0.5 / zoom;
    float2 from_centre = frac(texel_pos) - 0.5;
    float2 blend = (from_centre - clamp(from_centre, -flat_half, flat_half)) * zoom + 0.5;
    return source_tex.SampleLevel(source_smp, (floor(texel_pos) + blend) * src_extent.zw, 0).rgb;
}

float4 main(FragIn input) : SV_Target {
    float2 out_pos = input.uv * dst_extent.xy;  // centre of this output pixel
    float2 src_pos = out_pos * src_extent.xy * dst_extent.zw;
    int2 src_last = max(int2(src_extent.xy) - 1, int2(0, 0));
    int2 src_at = clamp(int2(src_pos), int2(0, 0), src_last);
    if (source_tex.Load(int3(src_at, 0)).a < 0.5) {
        return float4(sharp_bilinear(input.uv), 0.0);
    }

    // The 12 source texels around the sample point, pXY with X the column and Y the row in
    // a 4x4 block whose corners are left out; p11 is the texel up and left of the point:
    //       p10 p20
    //   p01 p11 p21 p31
    //   p02 p12 p22 p32
    //       p13 p23
    float2 corner = src_pos - 0.5;
    float2 cell = floor(corner);
    float2 frac_pos = corner - cell;
    int2 base = int2(cell);
    float3 p10 = fetch(base + int2(0, -1));
    float3 p20 = fetch(base + int2(1, -1));
    float3 p01 = fetch(base + int2(-1, 0));
    float3 p11 = fetch(base);
    float3 p21 = fetch(base + int2(1, 0));
    float3 p31 = fetch(base + int2(2, 0));
    float3 p02 = fetch(base + int2(-1, 1));
    float3 p12 = fetch(base + int2(0, 1));
    float3 p22 = fetch(base + int2(1, 1));
    float3 p32 = fetch(base + int2(2, 1));
    float3 p13 = fetch(base + int2(0, 2));
    float3 p23 = fetch(base + int2(1, 2));
    float y10 = brightness(p10), y20 = brightness(p20);
    float y01 = brightness(p01), y11 = brightness(p11), y21 = brightness(p21), y31 = brightness(p31);
    float y02 = brightness(p02), y12 = brightness(p12), y22 = brightness(p22), y32 = brightness(p32);
    float y13 = brightness(p13), y23 = brightness(p23);

    // Edge direction and strength, bilinearly blended from the four inner texels.
    float fx = frac_pos.x, fy = frac_pos.y;
    float2 dir = 0;
    float strength = 0;
    add_edge_sample(dir, strength, (1 - fx) * (1 - fy), y10, y01, y11, y21, y12);
    add_edge_sample(dir, strength, fx * (1 - fy), y20, y11, y21, y31, y22);
    add_edge_sample(dir, strength, (1 - fx) * fy, y11, y02, y12, y22, y13);
    add_edge_sample(dir, strength, fx * fy, y21, y12, y22, y32, y23);

    // Normalize the direction; a vanishing one falls back to the x axis.
    float dir_len2 = dir.x * dir.x + dir.y * dir.y;
    bool flat = dir_len2 < 1.0 / 32768.0;
    float inv_len = flat ? 1 : rsqrt(dir_len2);
    dir.x = flat ? 1 : dir.x;
    dir *= inv_len;
    // Strength from [0, 2] to [0, 1], squared to favour clear edges.
    strength = strength * 0.5;
    strength *= strength;
    // Diagonals stretch further (up to sqrt(2)) than axis-aligned edges.
    float diag = (dir.x * dir.x + dir.y * dir.y) / max(abs(dir.x), abs(dir.y));

    Kernel k;
    k.dir = dir;
    k.scale = float2(1 + (diag - 1) * strength, 1 - 0.5 * strength);
    k.window = 0.5 + ((1.0 / 4.0 - 0.04) - 0.5) * strength;
    k.limit = 1.0 / k.window;
    k.rgb = 0;
    k.total = 0;
    add_tap(k, float2(0, -1) - frac_pos, p10);
    add_tap(k, float2(1, -1) - frac_pos, p20);
    add_tap(k, float2(-1, 1) - frac_pos, p02);
    add_tap(k, float2(0, 1) - frac_pos, p12);
    add_tap(k, float2(0, 0) - frac_pos, p11);
    add_tap(k, float2(-1, 0) - frac_pos, p01);
    add_tap(k, float2(1, 1) - frac_pos, p22);
    add_tap(k, float2(2, 1) - frac_pos, p32);
    add_tap(k, float2(2, 0) - frac_pos, p31);
    add_tap(k, float2(1, 0) - frac_pos, p21);
    add_tap(k, float2(1, 2) - frac_pos, p23);
    add_tap(k, float2(0, 2) - frac_pos, p13);

    // Deringing: the result stays within the range of the 2x2 texels around the point.
    float3 floor_rgb = min(min(p11, p21), min(p12, p22));
    float3 ceil_rgb = max(max(p11, p21), max(p12, p22));
    return float4(clamp(k.rgb / max(k.total, 1e-5), floor_rgb, ceil_rgb), 1.0);
}
