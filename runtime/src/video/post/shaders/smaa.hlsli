// Shared setup of the three SMAA 1x passes (smaa_edges, smaa_weights and smaa_blend
// .frag.hlsl). The algorithm itself is the reference implementation, smaa/SMAA.hlsl, included
// unmodified (SMAA by Jorge Jimenez et al., Copyright (C) 2013, MIT license reproduced in
// LICENSE-smaa.txt, licenses/smaa.txt in releases; github.com/iryoku/smaa). This file only
// supplies the porting layer SMAA.hlsl expects (SMAA_CUSTOM_SL), at its high quality preset.
//
// Samplers: SDL's GPU renderer binds each texture together with a sampler of its own (t0/s0
// is the picture being drawn, t1/s1 onward the extra ones of the render state), so the
// porting macros sample a texture named T with the sampler named T_smp. A pass defines
// SMAA_EDGES_PASS, SMAA_WEIGHTS_PASS or SMAA_BLEND_PASS before including this file and binds
// only the textures it reads; the sampler names of the other textures SMAA.hlsl mentions
// resolve to an unbound placeholder, which the compilers remove since nothing samples it.

cbuffer SmaaParams : register(b0, space3) {
    float4 rt_metrics;  // xy: size of one texel in uv (1 / picture size), zw: picture size
};

#if defined(SMAA_EDGES_PASS)
Texture2D colorTex : register(t0, space2);
SamplerState colorTex_smp : register(s0, space2);
#elif defined(SMAA_WEIGHTS_PASS)
Texture2D edgesTex : register(t0, space2);
SamplerState edgesTex_smp : register(s0, space2);
Texture2D areaTex : register(t1, space2);    // bilinear sampler
SamplerState areaTex_smp : register(s1, space2);
Texture2D searchTex : register(t2, space2);  // point sampler
SamplerState searchTex_smp : register(s2, space2);
#elif defined(SMAA_BLEND_PASS)
Texture2D colorTex : register(t0, space2);
SamplerState colorTex_smp : register(s0, space2);
Texture2D blendTex : register(t1, space2);
SamplerState blendTex_smp : register(s1, space2);
#else
#error define SMAA_EDGES_PASS, SMAA_WEIGHTS_PASS or SMAA_BLEND_PASS before including smaa.hlsli
#endif

SamplerState unbound_smp;
#if defined(SMAA_WEIGHTS_PASS)
#define colorTex_smp unbound_smp
#else
#define edgesTex_smp unbound_smp
#define areaTex_smp unbound_smp
#define searchTex_smp unbound_smp
#endif
#if !defined(SMAA_BLEND_PASS)
#define blendTex_smp unbound_smp
#endif
// Textures SMAA.hlsl only samples in functions these passes never call.
#define tex_smp unbound_smp
#define currentColorTex_smp unbound_smp
#define previousColorTex_smp unbound_smp

// Porting layer. Every fetch is an explicit level-0 sample with the texture's own sampler;
// whether it filters is decided by how the host created that sampler.
#define SMAA_CUSTOM_SL 1
#define SMAA_PRESET_HIGH
#define SMAA_RT_METRICS rt_metrics
#define SMAATexture2D(tex) Texture2D tex
#define SMAATexturePass2D(tex) tex
#define SMAA_FETCH(tex, coord) tex.SampleLevel(tex##_smp, coord, 0)
#define SMAA_FETCH_OFFSET(tex, coord, offset) tex.SampleLevel(tex##_smp, coord, 0, offset)
#define SMAASample(tex, coord) SMAA_FETCH(tex, coord)
#define SMAASamplePoint(tex, coord) SMAA_FETCH(tex, coord)
#define SMAASampleOffset(tex, coord, offset) SMAA_FETCH_OFFSET(tex, coord, offset)
#define SMAASampleLevelZero(tex, coord) SMAA_FETCH(tex, coord)
#define SMAASampleLevelZeroPoint(tex, coord) SMAA_FETCH(tex, coord)
#define SMAASampleLevelZeroOffset(tex, coord, offset) SMAA_FETCH_OFFSET(tex, coord, offset)
#define SMAA_FLATTEN [flatten]
#define SMAA_BRANCH [branch]

#include "smaa/SMAA.hlsl"

// Interpolants of SDL's vertex shader, in its output order (color, then texture coordinate);
// see fxaa.frag.hlsl.
struct FragIn {
    float4 color : TEXCOORD0;
    float2 uv : TEXCOORD1;
};
