#version 450
// Flash limiter of a 3DS screen ([accessibility] reduce_flashes), the GPU twin of
// a11y::FlashLimiter (runtime/src/frontend/accessibility.h), drawn into a 1x1 target once per new
// frame of the screen. The mean brightness of the picture (Rec. 709 weights on the sRGB values,
// 32 x 24 samples) is compared with the brightness shown last: a rise of more than `max_step`
// is a flash, and the picture is darkened (factor in b) so that it only rises by that step.
//
// State (the 1x1 target, read back at binding 1 the next time): r + g / 255 = the brightness
// shown (16 bits over two channels), b = the factor for this frame, a = 1 once valid.
// tools/build-a11y-shaders.sh compiles this file into a11y_shaders.h.

layout(location = 0) in vec4 v_color;
layout(location = 1) in vec2 v_uv;
layout(location = 0) out vec4 o_color;

layout(set = 2, binding = 0) uniform sampler2D u_source;
layout(set = 2, binding = 1) uniform sampler2D u_state;

layout(set = 3, binding = 0, std140) uniform A11yLuma {
    vec4 params; // x: max_step (0.06), y: 1 = start again (no brightness shown yet)
};

void main() {
    float sum = 0.0;
    for (int j = 0; j < 24; j++) {
        for (int i = 0; i < 32; i++) {
            vec2 uv = vec2((float(i) + 0.5) / 32.0, (float(j) + 0.5) / 24.0);
            sum += dot(textureLod(u_source, uv, 0.0).rgb, vec3(0.2126, 0.7152, 0.0722));
        }
    }
    float luma = sum / 768.0;
    vec4 prev = textureLod(u_state, vec2(0.5), 0.0);
    float shown = prev.r + prev.g / 255.0;
    float factor = 1.0;
    if (params.y < 0.5 && prev.a > 0.5 && luma > shown + params.x) {
        float target = shown + params.x;
        factor = luma > 0.0 ? target / luma : 1.0;
        shown = target;
    } else {
        shown = luma;
    }
    shown = clamp(shown, 0.0, 1.0);
    float hi = floor(shown * 255.0) / 255.0;
    o_color = vec4(hi, fract(shown * 255.0), factor, 1.0);
}
