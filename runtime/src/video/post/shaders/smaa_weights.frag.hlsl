// SMAA 1x, pass 2 of 3: blending weights computed from the edges of smaa_edges.frag.hlsl
// (setup in smaa.hlsli). t1 is SMAA's precomputed area texture and t2 its search texture,
// uploaded once by host.cpp from smaa/AreaTex.h and smaa/SearchTex.h.
//
// tools/shaders.py compiles this file into runtime/src/shaders_embedded.h.

#define SMAA_WEIGHTS_PASS
#include "smaa.hlsli"

float4 main(FragIn input) : SV_Target {
    float2 pixel;
    float4 neighbours[3];
    SMAABlendingWeightCalculationVS(input.uv, pixel, neighbours);
    // No temporal subsample indices: SMAA 1x.
    const float4 subsample = float4(0, 0, 0, 0);
    return SMAABlendingWeightCalculationPS(input.uv, pixel, neighbours, edgesTex, areaTex, searchTex, subsample);
}
