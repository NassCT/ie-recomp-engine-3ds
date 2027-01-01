#version 450
// Soft shadows where surfaces come close to each other: soft_shadows.cpp's, on the graphics card. Two passes: the light
// left at squares of pixels, how far they are and how much they face the sun, then the mean of the squares around each
// pixel, which its colour is multiplied by. Half of it is given out: the blend doubles it, for the sun goes above 1.

layout(set = 2, binding = 0) uniform sampler2D depths; // of the 3D
layout(set = 2, binding = 1) uniform sampler2D squares; // SOFTEN: the first pass's

layout(set = 3, binding = 0) uniform Shadows {
    vec4 to_place;  // from a pixel to its place before the camera: x * w = (column * x + y) * w, then z, w for the rows
    vec4 to_far;    // x: a, y: b (soft_shadows.h, View), z: 1 with a W-buffer, w: pixels to a square
    ivec4 size;     // squares across and down
    vec4 sun;       // the way to it, and how much of it there is
};

layout(location = 0) out vec4 color;

const float kReach = 3.0, kDark = 1.15, kNothingBeyond = 260.0;
const float kRound = 0.35; // soft_shadows.h
const float kSunUp = 0.30; // the ground's share of the sun: it keeps its colour
const int kTaps = 14;

float far_at(ivec2 pixel) {
    float depth = texelFetch(depths, pixel, 0).r;
    if (depth >= 0.9999999) return 0.0;
    float w = to_far.z != 0.0 ? (depth + to_far.y) * to_far.x : to_far.x / (depth + to_far.y);
    return w > 0.0 && w < kNothingBeyond * 4.0 ? w : 0.0;
}

#ifdef SOFTEN
vec3 square_at(ivec2 o) {
    return any(lessThan(o, ivec2(0))) || any(greaterThanEqual(o, size.xy)) ? vec3(0.0) : texelFetch(squares, o, 0).rgb;
}
void main() {
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    float here = far_at(pixel);
    if (here <= 0.0 || here > kNothingBeyond) discard;
    int square = int(to_far.w);
    ivec2 at = pixel / square, over = (pixel - at * square) * 2;
    ivec2 first = at + ivec2(over.x >= square ? -1 : -2, over.y >= square ? -1 : -2);
    float near_enough = 0.4 + here * 0.02, sum = 0.0, faces = 0.0, n = 0.0, m = 0.0;
    // the sun's squares stand further apart on what is near in a scene of a match (soft_shadows.cpp)
    float apart = to_far.z != 0.0 ? clamp(kRound / (abs(to_place.x) * to_far.w) / here, 1.0, 6.0) : 1.0;
    for (int j = 0; j < 4; j++) {
        for (int i = 0; i < 4; i++) {
            ivec2 o = first + ivec2(i, j);
            vec3 there = square_at(o);
            if (there.g > 0.0 && abs(there.g - here) <= near_enough) sum += there.r, n += 1.0;
            if (sun.w <= 0.0) continue;
            there = square_at(first + 2 + ivec2(floor((vec2(i, j) - 1.5) * apart)));
            if (there.g > 0.0 && abs(there.g - here) <= near_enough) faces += there.b, m += 1.0;
        }
    }
    if (n <= 0.0) discard;
    if (m > 0.0) faces /= m;
    vec3 light = faces > 0.0 ? mix(vec3(1.0), vec3(1.50, 1.26, 0.92), min(1.0, faces * 2.0))
                             : mix(vec3(1.0), vec3(0.55, 0.62, 0.84), min(1.0, faces * -1.3));
    light *= sum / n;
    if (all(lessThan(abs(light - 1.0), vec3(0.005)))) discard; // as it was, to the bit: half of it twice may not be, on some cards
    color = vec4(light * 0.5, 0.5);
}
#else
ivec2 middle(ivec2 square) { return square * int(to_far.w) + int(to_far.w) / 2; }
vec3 place(ivec2 square, float w) {
    vec2 pixel = vec2(middle(square));
    return vec3(pixel.x * to_place.x + to_place.y, pixel.y * to_place.z + to_place.w, -1.0) * w;
}

// To the neighbour on the side where the distance changes least; false: nothing there.
bool side(ivec2 at, ivec2 d, vec3 p, float here, out vec3 way) {
    float least = 1e9;
    way = vec3(0.0);
    for (int s = -1; s <= 1; s += 2) {
        ivec2 o = at + d * s;
        if (any(lessThan(o, ivec2(0))) || any(greaterThanEqual(o, size.xy))) continue;
        float there = far_at(middle(o));
        if (there <= 0.0 || abs(there - here) >= least) continue;
        least = abs(there - here);
        way = (place(o, there) - p) * float(s);
    }
    return least < 1e9;
}

float light_at(ivec2 at, float here, out float faces) {
    faces = 0.0;
    if (here <= 0.0 || here > kNothingBeyond) return 1.0;
    float reach = min(kReach / (abs(to_place.x) * to_far.w) / here, 48.0);
    if (reach < 1.5 && sun.w <= 0.0) return 1.0;
    vec3 p = place(at, here), across, down;
    if (!side(at, ivec2(1, 0), p, here, across) || !side(at, ivec2(0, 1), p, here, down)) return 1.0;
    vec3 n = cross(down, across);
    float len = length(n);
    if (len <= 0.0) return 1.0;
    n *= (dot(n, p) > 0.0 ? -1.0 : 1.0) / len;
    float fade = clamp((kNothingBeyond - here) / (kNothingBeyond * 0.3), 0.0, 1.0);
    faces = (dot(n, sun.xyz) - kSunUp) * sun.w * fade;
    if (reach < 1.5) return 1.0;
    float turn = float((at.x & 3) * 4 + (at.y & 3)) * (6.2831853 / 16.0), bias = 0.12 + here * 0.0006, taken = 0.0;
    for (int k = 0; k < kTaps; k++) {
        float r = (float(k) + 0.5) / float(kTaps), angle = turn + float(k) * 2.3999632;
        ivec2 o = at + ivec2(floor(vec2(cos(angle), sin(angle)) * r * reach + 0.5));
        if (any(lessThan(o, ivec2(0))) || any(greaterThanEqual(o, size.xy))) continue;
        float there = far_at(middle(o));
        if (there <= 0.0) continue;
        vec3 to = place(o, there) - p;
        float d2 = dot(to, to), above = dot(to, n) - bias;
        if (above <= 0.0 || d2 >= kReach * kReach) continue;
        taken += above / sqrt(d2 + 0.01) * (1.0 - d2 / (kReach * kReach));
    }
    return 1.0 - fade * min(0.75, taken / float(kTaps) * 2.0 * kDark);
}

void main() {
    ivec2 at = ivec2(gl_FragCoord.xy);
    float here = far_at(middle(at));
    float faces, light = light_at(at, here, faces);
    color = vec4(light, here, faces, 1.0);
}
#endif
