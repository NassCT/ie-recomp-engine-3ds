// Draws an ImGui draw list into an RGBA picture in memory (straight alpha, rows from the top): for the
// pictures given to the renderer as textures, which has no ImGui of its own.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace frontend::control_raster {

// What a draw list of our own needs from ImGui. NewFrame fills it, and none has run while the game had
// nothing of ours to show (no message, no menu): a rounded corner then divided by zero, and the ground of a key was missing.
inline ImDrawListSharedData *draw_list_data() {
    ImDrawListSharedData *data = ImGui::GetDrawListSharedData();
    ImFontAtlas *fonts = ImGui::GetIO().Fonts; // without their white pixel a filled shape is transparent
    data->FontAtlas = fonts, data->TexUvWhitePixel = fonts->TexUvWhitePixel, data->TexUvLines = fonts->TexUvLines;
    data->CurveTessellationTol = ImGui::GetStyle().CurveTessellationTol;
    data->SetCircleTessellationMaxError(ImGui::GetStyle().CircleTessellationMaxError);
    return data;
}

struct Target {
    uint8_t *rgba;
    int w, h;
};
struct Atlas { // the fonts' texture: RGBA or alpha only
    const uint8_t *pixels;
    int w, h, bytes;
};

inline float atlas_alpha(const Atlas &a, float u, float v) {
    const float x = std::clamp(u * float(a.w) - 0.5f, 0.0f, float(a.w - 1)), y = std::clamp(v * float(a.h) - 0.5f, 0.0f, float(a.h - 1));
    const int x0 = int(x), y0 = int(y), x1 = std::min(x0 + 1, a.w - 1), y1 = std::min(y0 + 1, a.h - 1);
    const float fx = x - float(x0), fy = y - float(y0);
    const auto at = [&](int i, int j) { return float(a.pixels[(size_t(j) * size_t(a.w) + size_t(i) + 1) * size_t(a.bytes) - 1]); };
    return ((at(x0, y0) * (1 - fx) + at(x1, y0) * fx) * (1 - fy) + (at(x0, y1) * (1 - fx) + at(x1, y1) * fx) * fy) / 255.0f;
}

inline void blend(uint8_t *p, const float c[4]) { // over, both with straight alpha
    const float a = std::clamp(c[3], 0.0f, 255.0f) / 255.0f, under = float(p[3]) / 255.0f * (1 - a), sum = a + under;
    if (a <= 0 || sum <= 0) return;
    for (int i = 0; i < 3; i++) p[i] = uint8_t(std::clamp((c[i] * a + float(p[i]) * under) / sum + 0.5f, 0.0f, 255.0f));
    p[3] = uint8_t(std::clamp(sum * 255.0f + 0.5f, 0.0f, 255.0f));
}

inline void triangle(const Target &t, const Atlas &atlas, const ImVec4 &clip, const ImDrawVert &a, ImDrawVert b, ImDrawVert c) {
    float area = (b.pos.x - a.pos.x) * (c.pos.y - a.pos.y) - (b.pos.y - a.pos.y) * (c.pos.x - a.pos.x);
    if (area == 0 || !std::isfinite(area)) return;
    if (area < 0) std::swap(b, c), area = -area;
    const int x0 = std::max({0, int(clip.x), int(std::floor(std::min({a.pos.x, b.pos.x, c.pos.x})))});
    const int y0 = std::max({0, int(clip.y), int(std::floor(std::min({a.pos.y, b.pos.y, c.pos.y})))});
    const int x1 = std::min({t.w, int(std::ceil(clip.z)), int(std::ceil(std::max({a.pos.x, b.pos.x, c.pos.x})))});
    const int y1 = std::min({t.h, int(std::ceil(clip.w)), int(std::ceil(std::max({a.pos.y, b.pos.y, c.pos.y})))});
    const ImDrawVert *v[3] = {&a, &b, &c};
    // An edge's side, and whether a pixel centre exactly on it is in: only one of two neighbours has it.
    const auto edge = [](const ImVec2 &p, const ImVec2 &q, float x, float y) { return (q.x - p.x) * (y - p.y) - (q.y - p.y) * (x - p.x); };
    const auto owns = [](const ImVec2 &p, const ImVec2 &q) { return q.y < p.y || (q.y == p.y && q.x > p.x); };
    const bool own[3] = {owns(b.pos, c.pos), owns(c.pos, a.pos), owns(a.pos, b.pos)};
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            const float px = float(x) + 0.5f, py = float(y) + 0.5f;
            const float w[3] = {edge(b.pos, c.pos, px, py), edge(c.pos, a.pos, px, py), edge(a.pos, b.pos, px, py)};
            bool in = true;
            for (int i = 0; i < 3; i++) in &= w[i] > 0 || (w[i] == 0 && own[i]);
            if (!in) continue;
            float col[4] = {}, u = 0, tv = 0;
            for (int i = 0; i < 3; i++) {
                const float k = w[i] / area;
                u += v[i]->uv.x * k, tv += v[i]->uv.y * k;
                for (int n = 0; n < 4; n++) col[n] += float((v[i]->col >> (8 * n)) & 0xFF) * k; // IM_COL32: R in the low byte
            }
            col[3] *= atlas_alpha(atlas, u, tv);
            blend(t.rgba + (size_t(y) * size_t(t.w) + size_t(x)) * 4, col);
        }
}

inline void draw(const Target &t, const Atlas &atlas, const ImDrawList &list) {
    for (const ImDrawCmd &cmd : list.CmdBuffer) {
        if (cmd.UserCallback) continue;
        for (unsigned i = 0; i + 2 < cmd.ElemCount; i += 3) {
            const auto at = [&](unsigned k) -> const ImDrawVert & {
                return list.VtxBuffer[int(cmd.VtxOffset + list.IdxBuffer[int(cmd.IdxOffset + i + k)])];
            };
            triangle(t, atlas, cmd.ClipRect, at(0), at(1), at(2));
        }
    }
}

} // namespace frontend::control_raster
