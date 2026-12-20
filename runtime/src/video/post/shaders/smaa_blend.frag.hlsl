// SMAA 1x, pass 3 of 3: neighbourhood blending of the picture with the weights of
// smaa_weights.frag.hlsl, bound at t1 (setup in smaa.hlsli).
//
// 2D pixels (alpha 0 in the 3D mask) are returned unchanged, and the mask is carried over in
// the alpha channel for the filter or FSR 1 pass that may follow.
//
// tools/shaders.py compiles this file into runtime/src/shaders_embedded.h.

#define SMAA_BLEND_PASS
#include "smaa.hlsli"

float4 main(FragIn input) : SV_Target {
    float2 uv = input.uv;
    float4 here = colorTex.SampleLevel(colorTex_smp, uv, 0);
    if (here.a < 0.5) {
        return here;
    }
    float4 neighbours;
    SMAANeighborhoodBlendingVS(uv, neighbours);
    float3 blended = SMAANeighborhoodBlendingPS(uv, neighbours, colorTex, blendTex).rgb;
    return float4(blended, here.a);
}
