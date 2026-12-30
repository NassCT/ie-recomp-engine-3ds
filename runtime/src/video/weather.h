#pragma once
// First IE3 weather trial. Reuse the PICA's real per-fragment, depth-dependent fog stage,
// with a separate host-generated LUT. No guest fog registers or game assets are changed.
#include "daylight.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <limits>
#include <string_view>

namespace pica::weather {

enum class Mode { Default, Dynamic, Fog };
inline Mode mode_from_name(std::string_view name) {
    return name == "dynamic" ? Mode::Dynamic : name == "fog" ? Mode::Fog : Mode::Default;
}
inline const char *name(Mode mode) { return mode == Mode::Dynamic ? "dynamic" : mode == Mode::Fog ? "fog" : "default"; }
inline constexpr int kStrengths = 16;

// A deliberately limited weather cycle: ten minutes clear, ten minutes fog. The last ten
// emulated seconds of each turn blend to the next. The existing game's weather remains
// unmodified, including its fog wherever it already uses the PICA's fog stage.
inline int strength(Mode mode, uint64_t seconds) {
    if (mode == Mode::Default) return 0;
    if (mode == Mode::Fog) return kStrengths;
    const uint64_t phase = seconds % 1200u;
    if (phase < 590) return 0;
    if (phase < 600) return int((phase - 590) * kStrengths / 10);
    if (phase < 1190) return kStrengths;
    return int((1200 - phase) * kStrengths / 10);
}

// PICA fog sees the normalized depth after z/w buffering. The usual depth tests tell us
// which end is farther, even in a reversed buffer. Ambiguous / disabled tests are excluded.
inline bool ordered_depth(unsigned test) { return test >= 4 && test <= 7; }
inline bool reversed_depth(unsigned test) { return test >= 6 && test <= 7; }
inline float smooth(float t) { const float x = std::clamp(t, 0.0f, 1.0f); return x * x * (3 - 2 * x); }
inline float retained(float far_depth, int level) {
    return 1.0f - .34f * (float(std::clamp(level, 0, kStrengths)) / kStrengths) * smooth((far_depth - .30f) / .70f);
}
using Lut = std::array<uint32_t, 128>;

// Format of the PICA fog table: 11-bit unsigned base, signed 13-bit delta, both scaled
// by 2047, exactly the convention of raster.cpp and gpu.cpp's existing fog-LUT upload.
inline Lut make_lut(int level) {
    Lut out{};
    const auto sample = [&](int i) { return int(std::lround(2047.0f * retained(float(i) / 128, level))); };
    for (int i = 0; i < 128; ++i) {
        const int base = sample(i), delta = sample(i + 1) - base;
        out[i] = uint32_t(base << 13) | (uint32_t(delta) & 0x1FFFu);
    }
    return out;
}
inline const std::shared_ptr<const Lut>& table(int level) {
    static const auto tables = [] {
        std::array<std::shared_ptr<const Lut>, kStrengths + 1> out;
        for (int i = 0; i <= kStrengths; ++i) out[i] = std::make_shared<const Lut>(make_lut(i));
        return out;
    }();
    return tables[size_t(std::clamp(level, 0, kStrengths))];
}

// Host state only. The table is shared so queued draws keep the exact sample; nothing is
// carried across draws except immutable tables. A draw must confirm that every triangle is
// perspective world geometry before this candidate can affect any pixel.
struct Fog {
    int level = 0;
    bool flipped = false;
    std::array<uint8_t, 3> color{};
    bool active() const { return level > 0; }
};
inline Fog choose(Mode mode, uint64_t seconds, unsigned depth_test, bool guest_fog, daylight::Tint light) {
    if (guest_fog || !ordered_depth(depth_test)) return {};
    Fog f;
    f.level = strength(mode, seconds);
    f.flipped = reversed_depth(depth_test);
    // Neutral blue-grey mist, dimmed with the existing time of day rather than glowing at
    // night. The game still provides all geometry, textures, materials and silhouettes.
    f.color = {uint8_t(std::lround(182 * light.r)), uint8_t(std::lround(192 * light.g)), uint8_t(std::lround(206 * light.b))};
    return f;
}

// Diagnostic only. PICA's fog LUT sees the normalized z/w depth, not metres.
// These extrema use the same vertex calculation as raster.cpp::project and
// pica.vert (including W buffering and reversed depth). They are raw geometry
// vertex bounds, not a histogram of visible fragments after clipping/stencil.
// A later real trace can guide calibration; none of this changes the fog table.
struct DepthTrace {
    unsigned samples = 0, outside_z = 0, invalid = 0;
    float depth_min = 1, depth_max = 0;
    float w_min = std::numeric_limits<float>::infinity(), w_max = 0;
    void vertex(const float *clip, float scale, float offset, bool wbuffer, bool flipped) {
        const float z = clip[2], w = clip[3];
        if (!(w > 0) || !std::isfinite(w) || !std::isfinite(z) || !std::isfinite(scale) || !std::isfinite(offset)) {
            ++invalid;
            return;
        }
        // Keep the CPU renderer's operation order. At a vertex the GPU
        // computes the same value as gl_Position.z / w (or v_wdepth).
        float depth = offset + z * (1.0f / w) * scale;
        if (wbuffer) depth *= w;
        if (!std::isfinite(depth)) { ++invalid; return; }
        if (z > 0 || z < -w) ++outside_z;
        depth = std::clamp(depth, 0.0f, 1.0f);
        if (flipped) depth = 1.0f - depth;
        depth_min = std::min(depth_min, depth);
        depth_max = std::max(depth_max, depth);
        w_min = std::min(w_min, w);
        w_max = std::max(w_max, w);
        ++samples;
    }
};

struct DrawGuard {
    bool seen = false, world = true, depth_set = false, same_depth = true;
    float first_w = 0, xlo = 1e9f, xhi = -1e9f, ylo = 1e9f, yhi = -1e9f;
    void triangle(bool is_world) { seen = true; world &= is_world; }
    // Even in the original (not widened) viewport, a camera-facing plane covering the
    // entire LCD is an overlay, not a fogged model. A small billboard in the world may
    // have the same W but cannot cover the screen. A varied-depth mesh is still geometry.
    void vertex(const float *clip) {
        const float w = clip[3];
        if (!(w > 0) || !std::isfinite(w) || !std::isfinite(clip[0]) || !std::isfinite(clip[1])) { same_depth = false; return; }
        if (!depth_set) first_w = w, depth_set = true;
        else if (std::fabs(w - first_w) > .001f * first_w) same_depth = false;
        const float x = clip[0] / w, y = clip[1] / w;
        xlo = std::min(xlo, x); xhi = std::max(xhi, x);
        ylo = std::min(ylo, y); yhi = std::max(yhi, y);
    }
    bool allowed() const {
        const bool plane = depth_set && same_depth && xlo <= -.99f && xhi >= .99f && ylo <= -.99f && yhi >= .99f;
        return seen && world && !plane;
    }
};

} // namespace pica::weather
