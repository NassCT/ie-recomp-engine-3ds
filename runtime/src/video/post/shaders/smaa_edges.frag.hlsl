// SMAA 1x, pass 1 of 3: luma edge detection on one screen, at the screen's own resolution
// (setup in smaa.hlsli).
//
// Source alpha holds the 3D mask written by gpu2d.cpp. An edge is kept only when the pixels
// on both sides of it belong to the 3D scene, so 2D layers (HUD, text) are never blended,
// neither with the 3D nor with each other. Pixels without edges are discarded (SMAA's luma
// detection does the same), so the host clears the target beforehand.
//
// tools/shaders.py compiles this file into runtime/src/shaders_embedded.h.

#define SMAA_EDGES_PASS
#include "smaa.hlsli"

float4 main(FragIn input) : SV_Target {
    float2 uv = input.uv;
    if (colorTex.SampleLevel(colorTex_smp, uv, 0).a < 0.5) {
        discard;
    }
    float4 neighbours[3];
    SMAAEdgeDetectionVS(uv, neighbours);
    float2 edges = SMAALumaEdgeDetectionPS(uv, neighbours, colorTex);
    // SMAA's edges are stored on the left (x) and top (y) borders of each pixel.
    float left_mask = colorTex.SampleLevel(colorTex_smp, neighbours[0].xy, 0).a;
    float top_mask = colorTex.SampleLevel(colorTex_smp, neighbours[0].zw, 0).a;
    return float4(edges * step(0.5, float2(left_mask, top_mask)), 0, 0);
}
