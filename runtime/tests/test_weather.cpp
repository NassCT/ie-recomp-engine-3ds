#include "video/weather.h"

#include <cassert>
#include <cmath>
#include <cstdio>

namespace w = pica::weather;

// The CPU rasterizer unpacks the table on use. The GPU packs the same values into
// its existing float texture; the existing shader selects the same index and delta.
float cpu(const w::Lut &lut, float z, bool flipped) {
    const float i = (flipped ? 1 - z : z) * 128;
    const float whole = std::clamp(std::floor(i), 0.0f, 127.0f);
    const uint32_t e = lut[size_t(whole)];
    const float delta = float(int32_t(e << 19) >> 19) / 2047.0f;
    return std::clamp(float((e >> 13) & 0x7FF) / 2047.0f + delta * (i - whole), 0.0f, 1.0f);
}
float gpu(const w::Lut &lut, float z, bool flipped) {
    std::array<std::array<float, 2>, 128> texture{};
    for (size_t i = 0; i < texture.size(); ++i) {
        const uint32_t e = lut[i];
        texture[i] = {float((e >> 13) & 0x7FF) / 2047.0f, float(int32_t(e << 19) >> 19) / 2047.0f};
    }
    const float index = (flipped ? 1 - z : z) * 128;
    const float whole = std::clamp(std::floor(index), 0.0f, 127.0f);
    const auto &v = texture[size_t(whole)];
    return std::clamp(v[0] + v[1] * (index - whole), 0.0f, 1.0f);
}

int main() {
    assert(w::mode_from_name("rain") == w::Mode::Default); // no fake option for unsupported weather
    assert(w::strength(w::Mode::Default, UINT64_MAX) == 0);
    assert(w::strength(w::Mode::Fog, 0) == 16);
    assert(w::strength(w::Mode::Dynamic, 0) == 0 && w::strength(w::Mode::Dynamic, 589) == 0);
    assert(w::strength(w::Mode::Dynamic, 595) == 8 && w::strength(w::Mode::Dynamic, 600) == 16);
    assert(w::strength(w::Mode::Dynamic, 1195) == 8 && w::strength(w::Mode::Dynamic, 1200) == 0);
    for (uint64_t t = 0; t < 1200; ++t) {
        const int a = w::strength(w::Mode::Dynamic, t), b = w::strength(w::Mode::Dynamic, t + 1);
        assert(a >= 0 && a <= 16 && std::abs(a - b) <= 2);
        assert(a == w::strength(w::Mode::Dynamic, t + 1200));
    }
    for (unsigned test = 0; test < 4; ++test) assert(!w::choose(w::Mode::Fog, 0, test, false, {}).active());
    assert(!w::choose(w::Mode::Fog, 0, 4, true, {}).active()); // original guest fog wins
    assert(!w::choose(w::Mode::Default, 0, 4, false, {}).active());
    const auto f = w::choose(w::Mode::Fog, 0, 4, false, {}), rev = w::choose(w::Mode::Fog, 0, 7, false, {.7f, .76f, .91f});
    assert(f.active() && !f.flipped && rev.flipped);
    assert(rev.color[0] < f.color[0] && rev.color[1] < f.color[1] && rev.color[2] < f.color[2]);
    for (int level = 0; level <= w::kStrengths; ++level) {
        const auto &lut = *w::table(level);
        assert(&lut == w::table(level).get()); // immutable table reused for every draw
        float before = 1;
        for (int step = 0; step <= 512; ++step) {
            float z = float(step) / 512;
            const float a = cpu(lut, z, false), b = gpu(lut, z, false);
            assert(std::fabs(a - b) < 1e-6f && std::fabs(a - cpu(lut, 1-z, true)) < 1e-6f);
            assert(std::fabs(a - w::retained(z, level)) < .001f);
            assert(a <= before + 1e-6f && a >= .659f && a <= 1);
            before = a;
        }
        assert(cpu(lut, 0, false) == 1 && cpu(lut, 0.2f, false) == 1);
        if (level == 0) assert(cpu(lut, 1, false) == 1);
    }
    assert(cpu(*w::table(16), 1, false) < .661f);
    w::DrawGuard guard;
    assert(!guard.allowed());
    guard.triangle(true); guard.triangle(true); assert(guard.allowed());
    guard.triangle(false); guard.triangle(true); assert(!guard.allowed()); // mixed 2D and 3D must keep guest behaviour
    guard = {}; assert(!guard.allowed()); // every draw/transition resets host state
    const float top_left[4] = {-2, -2, 0, 2}, top_right[4] = {2, -2, 0, 2}, bottom_left[4] = {-2, 2, 0, 2};
    guard.triangle(true); guard.vertex(top_left); guard.vertex(top_right); guard.vertex(bottom_left);
    assert(!guard.allowed()); // a camera-facing fullscreen perspective overlay, at native size too
    guard = {};
    const float small[4] = {.1f, .2f, 0, 2};
    guard.triangle(true); guard.vertex(small); guard.vertex(small); guard.vertex(small);
    assert(guard.allowed()); // a small billboard in the actual field
    guard = {};
    const float far_point[4] = {3, 3, 0, 3};
    guard.triangle(true); guard.vertex(top_left); guard.vertex(top_right); guard.vertex(far_point);
    assert(guard.allowed()); // geometry at varying depth may span the frame

    // Diagnostic bounds match the vertex depth calculation; they do not
    // alter eligibility or the LUT. These depths are synthetic, NOT IE3 data.
    const float near_clip[4] = {0, 0, -.08f, 2}, far_clip[4] = {0, 0, -.08f, 8};
    w::DepthTrace trace;
    trace.vertex(near_clip, 1, 1, false, false);
    trace.vertex(far_clip, 1, 1, false, false);
    assert(trace.samples == 2 && std::fabs(trace.depth_min - .96f) < 1e-5f &&
           std::fabs(trace.depth_max - .99f) < 1e-5f && trace.w_min == 2 && trace.w_max == 8);
    trace = {};
    trace.vertex(near_clip, 1, 1, false, true);
    trace.vertex(far_clip, 1, 1, false, true);
    assert(std::fabs(trace.depth_min - .01f) < 1e-5f && std::fabs(trace.depth_max - .04f) < 1e-5f);
    trace = {};
    trace.vertex(near_clip, 1, 1, true, false);
    trace.vertex(far_clip, 1, 1, true, false);
    assert(trace.depth_min == 1 && trace.depth_max == 1); // W-buffer clamp
    const float outside[4] = {0, 0, 1, 2}, invalid[4] = {0, 0, 0, 0};
    trace.vertex(outside, 1, 1, false, false);
    trace.vertex(invalid, 1, 1, false, false);
    assert(trace.samples == 3 && trace.outside_z == 1 && trace.invalid == 1);

    std::puts("weather: cycle, immutable LUT, CPU/GPU fog parity, original fog and mixed draws passed");
}
