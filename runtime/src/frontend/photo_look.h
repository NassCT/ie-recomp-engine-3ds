// Photo mode's looks (roadmap 7.6): contrast, saturation, brightness, vignette and tones over the
// frozen picture, with the same maths as the DS engine's photo_apply_look (runtime/src/
// photo_camera.h of ie-recomp-engine, MIT), here on RGBA bytes (red first, as the screens' frames).
// Also the photo's picture: the top screen and, under it, the touch screen at the same scale.
//
// Header-only, with no SDL: runtime/tests/test_photo_look.cpp tests it alone.
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

namespace photo {

struct Look {
    float contrast = 1;   // 0.5..2, around mid grey
    float saturation = 1; // 0 grey .. 2
    float brightness = 0; // -0.5..0.5
    float vignette = 0;   // 0..1, darkens the corners
    int tone = 0;         // 0 none, 1 black and white, 2 sepia, 3 warm, 4 cold
};

inline bool neutral(const Look &l) {
    return l.contrast == 1 && l.saturation == 1 && l.brightness == 0 && l.vignette == 0 && l.tone == 0;
}

inline uint8_t clamp8(float v) { return uint8_t(std::clamp(v + 0.5f, 0.0f, 255.0f)); }

// `px`: w x h RGBA pixels, changed in place (alpha kept).
inline void apply_look(uint8_t *px, int w, int h, const Look &l) {
    if (neutral(l) || w <= 0 || h <= 0) return;
    const float cx = float(w - 1) * 0.5f, cy = float(h - 1) * 0.5f;
    const float inv_r2 = 1.0f / (cx * cx + cy * cy + 1e-6f);
    for (int y = 0; y < h; y++) {
        const float dy2 = (float(y) - cy) * (float(y) - cy);
        uint8_t *row = px + size_t(y) * size_t(w) * 4;
        for (int x = 0; x < w; x++) {
            uint8_t *p = row + size_t(x) * 4;
            float r = p[0], g = p[1], b = p[2];
            const float lum = 0.299f * r + 0.587f * g + 0.114f * b;
            r = lum + (r - lum) * l.saturation;
            g = lum + (g - lum) * l.saturation;
            b = lum + (b - lum) * l.saturation;
            switch (l.tone) {
            case 1: r = g = b = lum; break;
            case 2:
                r = lum * 1.07f + 20;
                g = lum * 0.95f + 8;
                b = lum * 0.78f;
                break;
            case 3: r *= 1.08f, b *= 0.90f; break;
            case 4: r *= 0.90f, b *= 1.10f; break;
            default: break;
            }
            r = (r - 128) * l.contrast + 128 + l.brightness * 255;
            g = (g - 128) * l.contrast + 128 + l.brightness * 255;
            b = (b - 128) * l.contrast + 128 + l.brightness * 255;
            if (l.vignette > 0) {
                const float d2 = ((float(x) - cx) * (float(x) - cx) + dy2) * inv_r2; // 0 centre .. 1 corner
                const float k = 1.0f - l.vignette * d2 * d2 * 0.85f;
                r *= k, g *= k, b *= k;
            }
            p[0] = clamp8(r), p[1] = clamp8(g), p[2] = clamp8(b);
        }
    }
}

struct Picture {
    std::vector<uint8_t> rgba;
    int w = 0, h = 0;
    bool empty() const { return w <= 0 || h <= 0 || rgba.size() < size_t(w) * size_t(h) * 4; }
};

// `src` scaled to w x h by nearest pixel (the screens are whole multiples of each other).
inline Picture scaled(const Picture &src, int w, int h) {
    Picture out;
    if (src.empty() || w <= 0 || h <= 0) return out;
    out.w = w, out.h = h;
    out.rgba.resize(size_t(w) * size_t(h) * 4);
    for (int y = 0; y < h; y++) {
        const int sy = std::min(src.h - 1, int(int64_t(y) * src.h / h));
        for (int x = 0; x < w; x++) {
            const int sx = std::min(src.w - 1, int(int64_t(x) * src.w / w));
            std::memcpy(&out.rgba[(size_t(y) * size_t(w) + size_t(x)) * 4], &src.rgba[(size_t(sy) * size_t(src.w) + size_t(sx)) * 4], 4);
        }
    }
    return out;
}

// The photo: the top screen, and with `bottom` the touch screen under it, centred, at the top
// screen's scale (its 320 x 240 against the top's 400 x 240), on black.
inline Picture compose(const Picture &top, const Picture *bottom) {
    if (top.empty()) return {};
    if (!bottom || bottom->empty()) return top;
    const int bw = std::max(1, top.w * 320 / 400), bh = top.h;
    const Picture b = scaled(*bottom, bw, bh);
    Picture out;
    out.w = top.w, out.h = top.h + bh;
    out.rgba.assign(size_t(out.w) * size_t(out.h) * 4, 0);
    for (size_t i = 3; i < out.rgba.size(); i += 4) out.rgba[i] = 255;
    std::memcpy(out.rgba.data(), top.rgba.data(), size_t(top.w) * size_t(top.h) * 4);
    const int x0 = (out.w - bw) / 2;
    for (int y = 0; y < bh; y++)
        std::memcpy(&out.rgba[(size_t(top.h + y) * size_t(out.w) + size_t(x0)) * 4], &b.rgba[size_t(y) * size_t(bw) * 4],
                    size_t(bw) * 4);
    return out;
}

} // namespace photo
