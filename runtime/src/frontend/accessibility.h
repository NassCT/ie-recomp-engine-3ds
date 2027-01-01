// Accessibility filters applied to the finished 3DS screens (roadmap 7.6; the DS engine's
// runtime/src/accessibility.h, same matrices and steps): colour-vision filters and a flash
// limiter. The GPU renderer runs the same maths as a shader pass (video/post/shaders/
// a11y_color.frag, a11y_luma.frag); this CPU version serves the software renderer's frames when
// the window's renderer has no shader passes, and the tests.
//
// Colour filters (daltonization, Fidaner, Lefevre and Ozkan 2005, with the simulation matrices
// of Machado, Oliveira and Fernandes 2009 at full severity): the colour a protanope,
// deuteranope or tritanope would see is computed, the difference with the real colour (what
// they lose) is moved to the channels they still see, and added back. Folded into one 3x3
// matrix on linear RGB. Greys keep their value (every row of the matrix sums to 1).
//
// Flash limiter: a screen whose mean brightness jumps up by more than a step from one frame to
// the next (the white flashes of the super techniques) is darkened so that it only rises by that
// step per frame; a lasting white screen still arrives, in a few frames.
//
// Header-only, with no SDL: runtime/tests/test_accessibility.cpp tests it alone.
#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace a11y {

enum class ColorFilter { Off, Protanopia, Deuteranopia, Tritanopia };

using Mat3 = std::array<float, 9>;  // row major

inline ColorFilter color_filter_from(const std::string& v) {
    auto is = [&](const char* name) {
        if (v.size() != std::strlen(name)) return false;
        for (size_t i = 0; i < v.size(); i++) {
            if (std::tolower(static_cast<unsigned char>(v[i])) != name[i]) return false;
        }
        return true;
    };
    if (is("protanopia")) return ColorFilter::Protanopia;
    if (is("deuteranopia")) return ColorFilter::Deuteranopia;
    if (is("tritanopia")) return ColorFilter::Tritanopia;
    return ColorFilter::Off;
}

inline constexpr Mat3 kIdentity = {1, 0, 0, 0, 1, 0, 0, 0, 1};

// Machado et al. 2009, severity 1.0, linear RGB.
inline Mat3 simulation(ColorFilter f) {
    switch (f) {
        case ColorFilter::Protanopia:
            return {0.152286f, 1.052583f, -0.204868f, 0.114503f, 0.786281f, 0.099216f, -0.003882f, -0.048116f, 1.051998f};
        case ColorFilter::Deuteranopia:
            return {0.367322f, 0.860646f, -0.227968f, 0.280085f, 0.672501f, 0.047413f, -0.011820f, 0.042940f, 0.968881f};
        case ColorFilter::Tritanopia:
            return {1.255528f, -0.076749f, -0.178779f, -0.078411f, 0.930809f, 0.147602f, 0.004733f, 0.691367f, 0.303900f};
        case ColorFilter::Off: break;
    }
    return kIdentity;
}

inline Mat3 multiply(const Mat3& a, const Mat3& b) {
    Mat3 out{};
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) {
            out[r * 3 + c] = a[r * 3] * b[c] + a[r * 3 + 1] * b[3 + c] + a[r * 3 + 2] * b[6 + c];
        }
    }
    return out;
}

// Where the lost difference goes: for red-green losses, into green and blue; for blue-yellow
// (tritanopia), into the brightness: what loses blue turns darker and what loses yellow lighter,
// so that a blue shirt and a yellow one stay as far apart as they were.
inline Mat3 error_shift(ColorFilter f) {
    if (f == ColorFilter::Tritanopia) return {0, 0, 0.3f, 0, 0, -0.7f, 0, 0, 0};
    return {0, 0, 0, 0.7f, 1, 0, 0.7f, 0, 1};
}

// The correction matrix: I + strength * shift * (I - simulation). strength 0..1.
inline Mat3 correction(ColorFilter f, float strength = 1.0f) {
    if (f == ColorFilter::Off || strength <= 0) return kIdentity;
    const Mat3 sim = simulation(f);
    Mat3 lost{};
    for (int i = 0; i < 9; i++) lost[i] = kIdentity[i] - sim[i];
    const Mat3 moved = multiply(error_shift(f), lost);
    Mat3 out{};
    for (int i = 0; i < 9; i++) out[i] = kIdentity[i] + std::min(strength, 1.0f) * moved[i];
    return out;
}

inline float srgb_to_linear(float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); }
inline float linear_to_srgb(float c) {
    c = std::clamp(c, 0.0f, 1.0f);
    return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1 / 2.4f) - 0.055f;
}

// The same matrix for pixels whose red and blue are stored the other way round (RGBA bytes read
// as ARGB words): rows and columns 0 and 2 swapped.
inline Mat3 swap_red_blue(const Mat3& m) {
    return {m[8], m[7], m[6], m[5], m[4], m[3], m[2], m[1], m[0]};
}

// Applies a matrix to ARGB8888 pixels (alpha kept) through lookup tables: sRGB byte -> linear,
// linear (4096 steps) -> sRGB byte.
class ColorMatrixFilter {
public:
    void set(const Mat3& m) {
        matrix_ = m;
        identity_ = m == kIdentity;
        if (decode_[255] == 0) {
            for (int i = 0; i < 256; i++) decode_[size_t(i)] = srgb_to_linear(float(i) / 255);
            for (int i = 0; i < kSteps; i++) {
                encode_[size_t(i)] = uint8_t(std::lround(linear_to_srgb(float(i) / (kSteps - 1)) * 255));
            }
        }
    }
    bool identity() const { return identity_; }
    const Mat3& matrix() const { return matrix_; }

    uint32_t apply(uint32_t argb) const {
        const float r = decode_[(argb >> 16) & 0xFF], g = decode_[(argb >> 8) & 0xFF], b = decode_[argb & 0xFF];
        const Mat3& m = matrix_;
        return (argb & 0xFF000000u) | (uint32_t(encode(m[0] * r + m[1] * g + m[2] * b)) << 16) |
               (uint32_t(encode(m[3] * r + m[4] * g + m[5] * b)) << 8) | uint32_t(encode(m[6] * r + m[7] * g + m[8] * b));
    }
    void apply(const uint32_t* in, uint32_t* out, size_t count) const {
        for (size_t i = 0; i < count; i++) out[i] = apply(in[i]);
    }

private:
    static constexpr int kSteps = 4096;
    uint8_t encode(float v) const {
        const int i = int(std::clamp(v, 0.0f, 1.0f) * (kSteps - 1) + 0.5f);
        return encode_[size_t(i)];
    }
    Mat3 matrix_ = kIdentity;
    bool identity_ = true;
    std::array<float, 256> decode_{};
    std::array<uint8_t, kSteps> encode_{};
};

// Mean brightness (0..1, Rec. 709 weights on the sRGB bytes) of ARGB pixels, from one pixel in
// `step` (a sample is enough to see a full-screen flash).
// `rgba`: the pixels are RGBA bytes (SDL_PIXELFORMAT_RGBA32, the 3DS frames): red in the low
// byte of each little-endian word instead of the third.
inline float mean_luma(const uint32_t* px, size_t count, size_t step = 7, bool rgba = false) {
    if (!px || count == 0) return 0;
    const double wr = rgba ? 0.0722 : 0.2126, wb = rgba ? 0.2126 : 0.0722;
    double sum = 0;
    size_t n = 0;
    for (size_t i = 0; i < count; i += step, n++) {
        const uint32_t p = px[i];
        sum += wr * ((p >> 16) & 0xFF) + 0.7152 * ((p >> 8) & 0xFF) + wb * (p & 0xFF);
    }
    return float(sum / (double(n) * 255));
}

// One screen's flash limiter. feed() gets each new frame's mean brightness and returns the
// factor to multiply its colours by (1 = unchanged).
class FlashLimiter {
public:
    // A rise of more than `max_step` in one frame (of the mean brightness, 0..1) is a flash.
    FlashLimiter() = default;
    explicit FlashLimiter(float max_step) : max_step_(max_step) {}
    void reset() { shown_ = -1; }

    float feed(float luma) {
        if (shown_ < 0 || luma <= shown_ + max_step_) {
            shown_ = luma;
            return 1.0f;
        }
        const float target = shown_ + max_step_;
        shown_ = target;
        return luma > 0 ? target / luma : 1.0f;
    }
    float shown() const { return shown_; }

private:
    float max_step_ = 0.06f;
    float shown_ = -1;
};

inline uint32_t scale_argb(uint32_t p, uint32_t factor256) {
    const uint32_t r = (((p >> 16) & 0xFF) * factor256) >> 8, g = (((p >> 8) & 0xFF) * factor256) >> 8,
                   b = ((p & 0xFF) * factor256) >> 8;
    return (p & 0xFF000000u) | (r << 16) | (g << 8) | b;
}

// Both filters for the two screens (and the copy shown in the second window). process() gives
// back `px` itself when nothing is on, else a buffer of its own valid until the next call for
// that screen.
class ScreenFilters {
public:
    // `rgba`: the pixels are RGBA bytes (the 3DS frames) rather than ARGB words.
    void configure(ColorFilter filter, float strength, bool limit_flashes, bool rgba = false) {
        filter_ = filter;
        rgba_ = rgba;
        color_.set(rgba ? swap_red_blue(correction(filter, strength)) : correction(filter, strength));
        if (limit_flashes != flashes_) {
            for (FlashLimiter& f : limiter_) f.reset();
        }
        flashes_ = limit_flashes;
    }
    bool active() const { return flashes_ || !color_.identity(); }
    ColorFilter filter() const { return filter_; }

    const uint32_t* process(int screen, const uint32_t* px, int w, int h) {
        if (!active() || !px || w <= 0 || h <= 0 || screen < 0 || screen > 1) return px;
        const size_t count = size_t(w) * size_t(h);
        std::vector<uint32_t>& out = buffer_[size_t(screen)];
        out.resize(count);
        uint32_t factor = 256;
        if (flashes_) factor = uint32_t(std::lround(limiter_[size_t(screen)].feed(mean_luma(px, count, 7, rgba_)) * 256));
        if (color_.identity()) {
            if (factor >= 256) return px;
            for (size_t i = 0; i < count; i++) out[i] = scale_argb(px[i], factor);
        } else if (factor >= 256) {
            color_.apply(px, out.data(), count);
        } else {
            for (size_t i = 0; i < count; i++) out[i] = color_.apply(scale_argb(px[i], factor));
        }
        return out.data();
    }

private:
    ColorFilter filter_ = ColorFilter::Off;
    ColorMatrixFilter color_;
    bool flashes_ = false;
    bool rgba_ = false;
    std::array<FlashLimiter, 2> limiter_{};
    std::array<std::vector<uint32_t>, 2> buffer_{};
};

}  // namespace a11y
