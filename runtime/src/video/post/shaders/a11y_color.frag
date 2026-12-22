#version 450
// Accessibility colour pass on a finished 3DS screen ([accessibility] color_filter and
// reduce_flashes), the GPU twin of runtime/src/frontend/accessibility.h: the colours are first
// darkened by the flash limiter's factor (u_state.b, from a11y_luma.frag), then the 3x3
// daltonization matrix is applied in linear RGB (greys, black and white unchanged).
//
// Bindings, as SDL's GPU renderer sets them for an SDL_GPURenderState: the picture drawn at set 2
// binding 0, the limiter's 1x1 state at binding 1, the uniforms at set 3 binding 0. SDL's vertex
// shader gives the colour at location 0 and the texture coordinate at location 1.
// tools/build-a11y-shaders.sh compiles this file into a11y_shaders.h.

layout(location = 0) in vec4 v_color;
layout(location = 1) in vec2 v_uv;
layout(location = 0) out vec4 o_color;

layout(set = 2, binding = 0) uniform sampler2D u_source;
layout(set = 2, binding = 1) uniform sampler2D u_state;

layout(set = 3, binding = 0, std140) uniform A11yColor {
    vec4 row0;  // the matrix's rows (xyz), linear RGB
    vec4 row1;
    vec4 row2;
    vec4 flags; // x: 1 = the matrix is on, y: 1 = the flash factor is on
};

vec3 to_linear(vec3 c) {
    return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), c));
}

vec3 to_srgb(vec3 c) {
    c = clamp(c, 0.0, 1.0);
    return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(vec3(0.0031308), c));
}

void main() {
    vec4 here = textureLod(u_source, v_uv, 0.0);
    vec3 c = here.rgb;
    if (flags.y > 0.5) {
        vec4 state = textureLod(u_state, vec2(0.5), 0.0);
        if (state.a > 0.5) c *= state.b;
    }
    if (flags.x > 0.5) {
        vec3 lin = to_linear(c);
        c = to_srgb(vec3(dot(row0.xyz, lin), dot(row1.xyz, lin), dot(row2.xyz, lin)));
    }
    o_color = vec4(c, here.a);
}
