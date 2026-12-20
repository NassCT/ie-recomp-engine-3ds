// FXAA post-process anti-aliasing for one screen, at the screen's own resolution. It follows
// the algorithm of Timothy Lottes' FXAA 3.11 (NVIDIA), quality variant: local contrast test,
// edge orientation, search along the edge for its two ends, then one bilinear fetch shifted
// across the edge, plus a little extra blur for single-pixel details.
//
// Source alpha holds the 3D mask written by gpu2d.cpp: only 3D pixels are filtered, 2D pixels
// (HUD, text) are returned unchanged.
//
// Bindings, as SDL's GPU renderer sets them for an SDL_GPURenderState: source picture in
// t0/s0 of space 2 (bilinear sampler), uniforms in b0 of space 3. tools/shaders.py compiles
// this file into runtime/src/shaders_embedded.h.

cbuffer FxaaParams : register(b0, space3) {
    float4 px;  // xy: size of one texel in uv (1 / picture size), zw: picture size
};

Texture2D source_tex : register(t0, space2);
SamplerState source_smp : register(s0, space2);

// Interpolants of SDL's vertex shader. SDL's built-in shaders reach Direct3D 12 through
// SPIR-V cross-compilation, so its vertex outputs are named TEXCOORD0 (color) and TEXCOORD1
// (texture coordinate); SPIR-V links them by location, i.e. by order.
struct FragIn {
    float4 color : TEXCOORD0;
    float2 uv : TEXCOORD1;
};

// Tuning: contrast thresholds within the ranges FXAA 3.11 documents, light sub-pixel blur.
static const float kContrastRatio = 0.166;   // minimum contrast, relative to the brightest
static const float kContrastFloor = 0.0312;  // minimum contrast in dark areas
static const float kSubpixBlend = 0.25;      // strength of the sub-pixel blur

// Search along the edge: stride of each step, in texels.
static const int kSearchSteps = 10;
static const float kSearchStride[kSearchSteps] = {1.0, 1.0, 1.0, 1.0, 1.0, 1.5, 2.0, 2.0, 4.0, 8.0};

float rgb_luma(float3 rgb) { return dot(rgb, float3(0.299, 0.587, 0.114)); }

float luma_at(float2 uv) { return rgb_luma(source_tex.SampleLevel(source_smp, uv, 0).rgb); }

float4 main(FragIn input) : SV_Target {
    float2 uv = input.uv;
    float4 here = source_tex.SampleLevel(source_smp, uv, 0);
    if (here.a < 0.5) {
        return here;
    }

    // Contrast over the direct neighbours: flat areas are left alone.
    float c = rgb_luma(here.rgb);
    float up = luma_at(uv + float2(0, -px.y));
    float down = luma_at(uv + float2(0, px.y));
    float left = luma_at(uv + float2(-px.x, 0));
    float right = luma_at(uv + float2(px.x, 0));
    float darkest = min(c, min(min(up, down), min(left, right)));
    float brightest = max(c, max(max(up, down), max(left, right)));
    float contrast = brightest - darkest;
    if (contrast < max(kContrastFloor, brightest * kContrastRatio)) {
        return here;
    }

    float up_left = luma_at(uv + float2(-px.x, -px.y));
    float up_right = luma_at(uv + float2(px.x, -px.y));
    float down_left = luma_at(uv + float2(-px.x, px.y));
    float down_right = luma_at(uv + float2(px.x, px.y));

    // Sub-pixel blur: how far the pixel stands out from its 3x3 neighbourhood's low-pass.
    float low_pass = (2.0 * (up + down + left + right) + up_left + up_right + down_left + down_right) / 12.0;
    float subpix = saturate(abs(low_pass - c) / contrast);
    subpix = smoothstep(0.0, 1.0, subpix);
    subpix = subpix * subpix * kSubpixBlend;

    // Edge orientation from second differences: rows versus columns.
    float rows = abs(up_left + down_left - 2.0 * left) + 2.0 * abs(up + down - 2.0 * c) + abs(up_right + down_right - 2.0 * right);
    float columns = abs(up_left + up_right - 2.0 * up) + 2.0 * abs(left + right - 2.0 * c) + abs(down_left + down_right - 2.0 * down);
    bool along_x = rows >= columns;

    // Which side of the edge the pixel borders: the neighbour across it with the larger step.
    float before = along_x ? up : left;
    float after = along_x ? down : right;
    float step_before = before - c, step_after = after - c;
    bool toward_before = abs(step_before) >= abs(step_after);
    float threshold = 0.25 * max(abs(step_before), abs(step_after));
    float across = along_x ? px.y : px.x;  // uv step across the edge, signed toward the side
    float edge_luma;
    if (toward_before) {
        across = -across;
        edge_luma = 0.5 * (before + c);
    } else {
        edge_luma = 0.5 * (after + c);
    }

    // Walk both ways along the edge line (half a texel toward that side) until the luma
    // departs from the edge's average by the threshold, or the steps run out.
    float2 on_edge = uv;
    if (along_x) on_edge.y += across * 0.5;
    else on_edge.x += across * 0.5;
    float2 along = along_x ? float2(px.x, 0) : float2(0, px.y);
    float2 neg_uv = on_edge - along, pos_uv = on_edge + along;
    float neg_delta = luma_at(neg_uv) - edge_luma, pos_delta = luma_at(pos_uv) - edge_luma;
    bool neg_end = abs(neg_delta) >= threshold, pos_end = abs(pos_delta) >= threshold;
    for (int s = 1; s < kSearchSteps && !(neg_end && pos_end); s++) {
        if (!neg_end) {
            neg_uv -= along * kSearchStride[s];
            neg_delta = luma_at(neg_uv) - edge_luma;
            neg_end = abs(neg_delta) >= threshold;
        }
        if (!pos_end) {
            pos_uv += along * kSearchStride[s];
            pos_delta = luma_at(pos_uv) - edge_luma;
            pos_end = abs(pos_delta) >= threshold;
        }
    }

    // Shift across the edge by how close the pixel is to the nearer end, but only when the
    // luma at that end goes the other way from the pixel's (so this pixel lies on the edge).
    float to_neg = along_x ? uv.x - neg_uv.x : uv.y - neg_uv.y;
    float to_pos = along_x ? pos_uv.x - uv.x : pos_uv.y - uv.y;
    bool neg_nearer = to_neg < to_pos;
    float nearest = min(to_neg, to_pos);
    float edge_shift = 0.5 - nearest / (to_neg + to_pos);
    bool on_edge_side = ((neg_nearer ? neg_delta : pos_delta) < 0.0) != (c < edge_luma);
    float shift = max(on_edge_side ? edge_shift : 0.0, subpix);

    float2 fetch_uv = uv;
    if (along_x) fetch_uv.y += shift * across;
    else fetch_uv.x += shift * across;
    return float4(source_tex.SampleLevel(source_smp, fetch_uv, 0).rgb, here.a);
}
