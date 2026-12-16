#include "pause_menu.h"

#include "settings.h"
#include "ui/fonts_embedded.h"
#include "ui/icons_embedded.h"
#include "ui/ui_lang.h"

#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_sdlrenderer3.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace frontend::pause_menu {

namespace {

constexpr ImU32 rgba(int r, int g, int b, float a = 1.0f) { return IM_COL32(r, g, b, int(a * 255.0f + 0.5f)); }

// IE Recomp palette (matching the launcher and DS pause menu)
constexpr ImU32 kInk = rgba(234, 241, 255);
constexpr ImU32 kMute = rgba(159, 180, 220);
constexpr ImU32 kSkInk = rgba(207, 224, 255);
constexpr ImU32 kCyan = rgba(58, 208, 255);
constexpr ImU32 kBlue = rgba(42, 107, 255);
constexpr ImU32 kYellow = rgba(255, 211, 77);
constexpr ImU32 kOnLeft = rgba(31, 95, 232);
constexpr ImU32 kOnRight = rgba(42, 139, 255);
constexpr ImU32 kOnEdge = rgba(159, 211, 255);
constexpr ImU32 kIconBlue = rgba(127, 183, 255);
constexpr ImU32 kLine = rgba(120, 190, 255, 0.14f);

constexpr float kSkew = 0.3249f;
constexpr float kIconSkew = 0.2126f;
constexpr float kFontPixels = 18.0f;

float g_u = 1.0f;
float U(float css) { return css * g_u; }

struct FontSet {
    ImFont *text = nullptr;
    ImFont *bold = nullptr;
    ImFont *heavy = nullptr;
    ImFont *label = nullptr;
};

struct State {
    bool initialized = false;
    bool open = false;
    int page = 0; // 0 Display, 1 Sound, 2 Controls, 3 General
    int controls_tab = 0; // 0 Keyboard, 1 Gamepad
    std::string game_title;
    Callbacks cb;
    FontSet fonts;

    // Interactive binding capture
    bool capturing = false;
    bool capture_gamepad = false;
    bool capture_shortcut = false;
    int capture_index = -1;

    Action pending_action = Action::None;
};

State g_st;

ImU32 faded(ImU32 col, float alpha) {
    const int a = int(((col >> IM_COL32_A_SHIFT) & 0xFF) * alpha);
    return (col & ~IM_COL32_A_MASK) | (ImU32(std::clamp(a, 0, 255)) << IM_COL32_A_SHIFT);
}

float line_per_em(const ImFont *font) {
    return (font == g_st.fonts.heavy || font == g_st.fonts.label) ? 1.495f : 1.2f;
}

float text_px(const ImFont *font, float css) {
    const bool body = font == g_st.fonts.text || font == g_st.fonts.bold;
    const float boost = css < 15.0f ? (body ? 1.15f : 1.08f) : 1.0f;
    const float floor_px = css < 20.0f ? css * (body ? 1.08f : 0.95f) : 0.0f;
    return std::max(U(css) * boost, floor_px) * line_per_em(font);
}

ImVec2 text_size(ImFont *font, float css, const char *text, float wrap = 0.0f) {
    return font->CalcTextSizeA(text_px(font, css), FLT_MAX, wrap, text, nullptr);
}

void text_at(ImDrawList *dl, ImFont *font, float css, ImVec2 pos, ImU32 col, const char *text, float wrap = 0.0f) {
    dl->AddText(font, text_px(font, css), pos, col, text, nullptr, wrap);
}

void load_fonts(float scale) {
    ImGuiIO &io = ImGui::GetIO();
    ImFontConfig embedded;
    embedded.FontDataOwnedByAtlas = false;
    auto from_memory = [&](const unsigned char *data, int size) {
        return io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char *>(data), size, kFontPixels * scale, &embedded);
    };
    g_st.fonts.text = from_memory(kTextFont, int(sizeof kTextFont));
    g_st.fonts.bold = from_memory(kBoldFont, int(sizeof kBoldFont));
    g_st.fonts.heavy = from_memory(kTitleFont, int(sizeof kTitleFont));
    g_st.fonts.label = from_memory(kLabelFont, int(sizeof kLabelFont));
    for (ImFont *target : {g_st.fonts.text, g_st.fonts.bold, g_st.fonts.heavy, g_st.fonts.label}) {
        ImFontConfig merge = embedded;
        merge.MergeMode = true;
        merge.DstFont = target;
        io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char *>(kJapaneseFont), int(sizeof kJapaneseFont),
                                       kFontPixels * scale, &merge);
    }
    static const char *const kSystemFonts[] = {
        "C:/Windows/Fonts/segoeui.ttf",
        "/usr/share/fonts/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    };
    for (const char *candidate : kSystemFonts) {
        std::error_code ec;
        if (!std::filesystem::exists(candidate, ec)) continue;
        for (ImFont *target : {g_st.fonts.text, g_st.fonts.bold, g_st.fonts.heavy, g_st.fonts.label}) {
            ImFontConfig merge;
            merge.MergeMode = true;
            merge.DstFont = target;
            io.Fonts->AddFontFromFileTTF(candidate, kFontPixels * scale, &merge);
        }
        break;
    }
}

void apply_style(float scale) {
    ImGui::StyleColorsDark();
    ImGuiStyle &s = ImGui::GetStyle();
    s.WindowPadding = ImVec2(0, 0);
    s.FramePadding = ImVec2(10, 6);
    s.ItemSpacing = ImVec2(0, 0);
    s.WindowBorderSize = s.PopupBorderSize = s.ChildBorderSize = 0;
    s.WindowRounding = s.PopupRounding = s.ChildRounding = 0;
    s.ScrollbarRounding = 5;
    ImVec4 *col = s.Colors;
    col[ImGuiCol_Text] = ImGui::ColorConvertU32ToFloat4(kInk);
    col[ImGuiCol_TextDisabled] = ImGui::ColorConvertU32ToFloat4(kMute);
    col[ImGuiCol_WindowBg] = ImVec4(0, 0, 0, 0);
    col[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
    col[ImGuiCol_PopupBg] = ImVec4(0.024f, 0.063f, 0.173f, 0.96f);
    col[ImGuiCol_Border] = ImVec4(0.47f, 0.75f, 1.0f, 0.28f);
    col[ImGuiCol_ScrollbarBg] = ImVec4(0.024f, 0.063f, 0.173f, 0.35f);
    col[ImGuiCol_ScrollbarGrab] = ImVec4(0.47f, 0.75f, 1.0f, 0.28f);
    col[ImGuiCol_ScrollbarGrabHovered] = ImGui::ColorConvertU32ToFloat4(kCyan);
    col[ImGuiCol_ScrollbarGrabActive] = ImGui::ColorConvertU32ToFloat4(kBlue);
    col[ImGuiCol_NavCursor] = ImVec4(0, 0, 0, 0);
    s.ScaleAllSizes(scale);
}

ImVec2 slant(float x, float y, float cy, float t) { return ImVec2(x + (cy - y) * t, y); }

void slanted_path(ImDrawList *dl, ImVec2 lo, ImVec2 hi, float t, float cy, float r, ImDrawFlags corners) {
    if (cy < 0) cy = (lo.y + hi.y) * 0.5f;
    dl->PathClear();
    r = std::min(r, std::min(hi.x - lo.x, hi.y - lo.y) * 0.5f);
    if (r < 0.5f || !(corners & ImDrawFlags_RoundCornersAll)) {
        dl->PathRect(lo, hi, 0, ImDrawFlags_RoundCornersNone);
    } else {
        const ImVec2 c[4] = {{lo.x, lo.y}, {hi.x, lo.y}, {hi.x, hi.y}, {lo.x, hi.y}};
        const ImDrawFlags round[4] = {ImDrawFlags_RoundCornersTopLeft, ImDrawFlags_RoundCornersTopRight,
                                      ImDrawFlags_RoundCornersBottomRight, ImDrawFlags_RoundCornersBottomLeft};
        const float sx[4] = {1, -1, -1, 1}, sy[4] = {1, 1, -1, -1};
        for (int k = 0; k < 4; k++) {
            if (!(corners & round[k])) {
                dl->PathLineTo(c[k]);
                continue;
            }
            const ImVec2 center(c[k].x + sx[k] * r, c[k].y + sy[k] * r);
            const float a0 = IM_PI * (1.0f + 0.5f * float(k));
            dl->PathArcTo(center, r, a0, a0 + IM_PI * 0.5f, 8);
        }
    }
    for (ImVec2 &p : dl->_Path) p = slant(p.x, p.y, cy, t);
}

void fill_slanted(ImDrawList *dl, ImVec2 lo, ImVec2 hi, float t, ImU32 left, ImU32 right, float cy = -1, float r = 0,
                  ImDrawFlags corners = ImDrawFlags_RoundCornersAll) {
    slanted_path(dl, lo, hi, t, cy, r, corners);
    const int first = dl->VtxBuffer.Size;
    dl->PathFillConvex(left);
    if (right != left) {
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, ImVec2(lo.x, lo.y),
                                                      ImVec2(hi.x, lo.y), left, right);
    }
}

void stroke_ring(ImDrawList *dl, ImU32 col, float thickness) {
    ImVector<ImVec2> &path = dl->_Path;
    std::vector<ImVec2> p;
    p.reserve(size_t(path.Size));
    for (const ImVec2 &q : path) {
        if (p.empty() || std::fabs(q.x - p.back().x) + std::fabs(q.y - p.back().y) > 1e-3f) p.push_back(q);
    }
    while (p.size() > 1 && std::fabs(p[0].x - p.back().x) + std::fabs(p[0].y - p.back().y) <= 1e-3f) p.pop_back();
    dl->PathClear();
    const int n = int(p.size());
    if (n < 3 || (col & IM_COL32_A_MASK) == 0) return;
    float area = 0;
    for (int i = 0; i < n; i++) {
        const ImVec2 &a = p[i];
        const ImVec2 &b = p[(i + 1) % n];
        area += a.x * b.y - b.x * a.y;
    }
    const float side = area > 0 ? 1.0f : -1.0f;
    std::vector<ImVec2> normal(static_cast<size_t>(n));
    for (int i = 0; i < n; i++) {
        const ImVec2 d(p[(i + 1) % n].x - p[i].x, p[(i + 1) % n].y - p[i].y);
        const float len = std::max(1e-6f, std::sqrt(d.x * d.x + d.y * d.y));
        normal[size_t(i)] = ImVec2(side * d.y / len, -side * d.x / len);
    }
    std::vector<ImVec2> miter(static_cast<size_t>(n));
    for (int i = 0; i < n; i++) {
        const ImVec2 &a = normal[size_t((i + n - 1) % n)];
        const ImVec2 &b = normal[size_t(i)];
        const float k = 1.0f / std::max(0.1f, 1.0f + a.x * b.x + a.y * b.y);
        miter[size_t(i)] = ImVec2((a.x + b.x) * k, (a.y + b.y) * k);
    }
    const bool aa = (dl->Flags & ImDrawListFlags_AntiAliasedLines) != 0;
    const float fringe = aa ? dl->_FringeScale : 0.0f;
    const float half = thickness * 0.5f;
    const float core = std::max(0.0f, half - fringe * 0.5f);
    const float offset[4] = {half + fringe * 0.5f, core, -core, -half - fringe * 0.5f};
    const int first = aa ? 0 : 1, rings = aa ? 4 : 2;
    const ImU32 clear = col & ~IM_COL32_A_MASK;
    const ImVec2 uv = dl->_Data->TexUvWhitePixel;
    dl->PrimReserve(n * (rings - 1) * 6, n * rings);
    const unsigned int base = dl->_VtxCurrentIdx;
    for (int i = 0; i < n; i++) {
        const unsigned int here = base + unsigned(i * rings), next = base + unsigned(((i + 1) % n) * rings);
        for (int r = 0; r + 1 < rings; r++) {
            dl->PrimWriteIdx(ImDrawIdx(here + unsigned(r)));
            dl->PrimWriteIdx(ImDrawIdx(next + unsigned(r)));
            dl->PrimWriteIdx(ImDrawIdx(next + unsigned(r + 1)));
            dl->PrimWriteIdx(ImDrawIdx(here + unsigned(r)));
            dl->PrimWriteIdx(ImDrawIdx(next + unsigned(r + 1)));
            dl->PrimWriteIdx(ImDrawIdx(here + unsigned(r + 1)));
        }
    }
    for (int i = 0; i < n; i++) {
        for (int r = first; r < first + rings; r++) {
            const float w = offset[r];
            const ImVec2 at(p[size_t(i)].x + miter[size_t(i)].x * w, p[size_t(i)].y + miter[size_t(i)].y * w);
            dl->PrimWriteVtx(at, uv, (r == 0 || r == 3) ? clear : col);
        }
    }
}

void outline_slanted(ImDrawList *dl, ImVec2 lo, ImVec2 hi, float t, ImU32 col, float thickness, float cy = -1,
                     float r = 0) {
    const float px = std::max(1.0f, ImGui::GetIO().DisplayFramebufferScale.x);
    if (thickness * px < 2.0f) {
        col = faded(col, std::max(1.0f, thickness * px) * 0.5f);
        thickness = 2.0f / px;
    }
    slanted_path(dl, lo, hi, t, cy, r, ImDrawFlags_RoundCornersAll);
    stroke_ring(dl, col, thickness);
}

constexpr ImGuiButtonFlags kNavButton = ImGuiButtonFlags_EnableNav;

bool nav_focused() { return ImGui::IsItemFocused() && GImGui->NavCursorVisible; }

void focus_ring(ImDrawList *dl, ImVec2 lo, ImVec2 hi, float t) {
    if (!nav_focused()) return;
    const float px = std::max(1.0f, ImGui::GetIO().DisplayFramebufferScale.x);
    const float width = std::max(2.0f, std::round(U(2.0f) * px)) / px;
    const float reach = U(3.0f) + ((hi.y - lo.y) * 0.5f + U(3.0f)) * std::fabs(t) + width + 1.0f;
    const ImVec4 clip = dl->_ClipRectStack.back();
    dl->PushClipRect(ImVec2(clip.x - reach, clip.y), ImVec2(clip.z + reach, clip.w), false);
    outline_slanted(dl, ImVec2(lo.x - U(3), lo.y - U(3)), ImVec2(hi.x + U(3), hi.y + U(3)), t, kYellow, width, -1,
                    U(5));
    dl->PopClipRect();
}

void draw_icon(ImDrawList *dl, const char *name, ImVec2 center, float size, ImU32 main, ImU32 cut,
               float t = kIconSkew) {
    if (!name || !*name) return;
    const ntr::ui::icons::Icon *found = nullptr;
    for (const ntr::ui::icons::Icon &candidate : ntr::ui::icons::kAll) {
        if (std::strcmp(name, candidate.name) == 0) {
            found = &candidate;
            break;
        }
    }
    if (!found) return;
    const float k = size / 24.0f;
    std::vector<ImVec2> points;
    for (int p = 0; p < found->count; p++) {
        const ntr::ui::icons::Poly &poly = found->polys[p];
        points.clear();
        for (int i = 0; i < poly.count; i++) {
            const float x = poly.points[2 * i] - 12.0f, y = poly.points[2 * i + 1] - 12.0f;
            points.push_back(ImVec2(center.x + (x - y * t) * k, center.y + y * k));
        }
        const ImU32 col = poly.layer == 0 ? main
                                          : poly.layer == 1 ? cut
                                                            : faded(IM_COL32_WHITE, 0.35f * ((main >> 24) / 255.0f));
        dl->AddConcavePolyFilled(points.data(), int(points.size()), col);
    }
}

enum class Tone { Glass, On, Red };

bool slanted_button(const char *id, const char *label, const char *ico, float width, float height_css,
                    Tone tone, bool left_align = false) {
    const float h = U(height_css);
    const ImVec2 lo = ImGui::GetCursorScreenPos();
    const ImVec2 hi(lo.x + width, lo.y + h);
    const bool pressed = ImGui::InvisibleButton(id, ImVec2(width, h), kNavButton);
    const bool hov = ImGui::IsItemHovered();
    const bool act = ImGui::IsItemActive();
    ImDrawList *dl = ImGui::GetWindowDrawList();

    ImU32 bg_l, bg_r, edge, fg;
    if (tone == Tone::On) {
        bg_l = kOnLeft;
        bg_r = kOnRight;
        edge = kOnEdge;
        fg = IM_COL32_WHITE;
    } else if (tone == Tone::Red) {
        bg_l = rgba(120, 26, 40, hov ? 0.85f : 0.65f);
        bg_r = rgba(165, 36, 52, hov ? 0.9f : 0.72f);
        edge = rgba(255, 130, 145, hov ? 0.75f : 0.42f);
        fg = rgba(255, 224, 228);
    } else {
        bg_l = rgba(12, 32, 82, hov ? 0.82f : 0.62f);
        bg_r = rgba(16, 44, 108, hov ? 0.86f : 0.68f);
        edge = hov ? rgba(58, 208, 255, 0.7f) : rgba(120, 190, 255, 0.28f);
        fg = hov ? IM_COL32_WHITE : kSkInk;
    }
    if (act) {
        bg_l = faded(bg_l, 0.9f);
        bg_r = faded(bg_r, 0.9f);
    }

    fill_slanted(dl, lo, hi, kSkew, bg_l, bg_r, -1, U(5));
    outline_slanted(dl, lo, hi, kSkew, edge, U(1.2f), -1, U(5));
    focus_ring(dl, lo, hi, kSkew);

    const float font_css = height_css >= 40.0f ? 14.0f : 13.0f;
    const ImVec2 ts = text_size(g_st.fonts.label, font_css, label);
    const float ico_sz = ico && *ico ? U(15.0f) : 0.0f;
    const float ico_gap = ico && *ico ? U(8.0f) : 0.0f;
    const float content_w = ico_sz + ico_gap + ts.x;
    float x = left_align ? (lo.x + U(16.0f)) : (lo.x + (width - content_w) * 0.5f);
    const float cy = (lo.y + hi.y) * 0.5f;
    if (ico && *ico) {
        const ImU32 ic = (tone == Tone::On) ? IM_COL32_WHITE : (tone == Tone::Red ? fg : kIconBlue);
        draw_icon(dl, ico, ImVec2(x + ico_sz * 0.5f, cy), ico_sz, ic, rgba(10, 24, 62));
        x += ico_sz + ico_gap;
    }
    text_at(dl, g_st.fonts.label, font_css, ImVec2(x, cy - ts.y * 0.5f), fg, label);
    return pressed;
}

void row_begin(const char *label, const char *hint = nullptr) {
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float avail = ImGui::GetContentRegionAvail().x;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    dl->AddLine(ImVec2(p.x, p.y), ImVec2(p.x + avail, p.y), kLine, 1.0f);
    ImGui::Dummy(ImVec2(0, U(10)));

    const ImVec2 tp = ImGui::GetCursorScreenPos();
    text_at(dl, g_st.fonts.bold, 14.0f, tp, kInk, label);
    if (hint && *hint) {
        const ImVec2 ls = text_size(g_st.fonts.bold, 14.0f, label);
        text_at(dl, g_st.fonts.text, 12.0f, ImVec2(tp.x, tp.y + ls.y + U(2)), kMute, hint);
    }
}

bool toggle_row(const char *id, const char *label, bool &value, const char *hint = nullptr) {
    const float avail = ImGui::GetContentRegionAvail().x;
    const ImVec2 start = ImGui::GetCursorScreenPos();
    row_begin(label, hint);

    const float btn_w = U(110.0f);
    const float btn_h = 34.0f;
    ImGui::SetCursorScreenPos(ImVec2(start.x + avail - btn_w - U(8), start.y + U(10)));
    bool changed = false;
    if (slanted_button(id, value ? ui::L("On") : ui::L("Off"), nullptr, btn_w, btn_h,
                       value ? Tone::On : Tone::Glass)) {
        value = !value;
        changed = true;
    }
    ImGui::SetCursorScreenPos(ImVec2(start.x, start.y + U(hint ? 58.0f : 52.0f)));
    return changed;
}

bool choice_row(const char *id, const char *label, int &selected, const std::vector<std::string> &options,
                const char *hint = nullptr) {
    const float avail = ImGui::GetContentRegionAvail().x;
    const ImVec2 start = ImGui::GetCursorScreenPos();
    row_begin(label, hint);

    bool changed = false;
    const float gap = U(6.0f);
    const float btn_h = 32.0f;
    float total_w = 0.0f;
    std::vector<float> widths(options.size());
    for (size_t i = 0; i < options.size(); ++i) {
        ImVec2 ts = text_size(g_st.fonts.label, 12.5f, options[i].c_str());
        widths[i] = std::max(U(64.0f), ts.x + U(26.0f));
        total_w += widths[i] + (i ? gap : 0.0f);
    }

    float x = start.x + std::max(U(210.0f), avail - total_w - U(8.0f));
    float y = start.y + U(10.0f);
    if (x + total_w > start.x + avail - U(6.0f)) {
        x = start.x + U(6.0f);
        y = start.y + U(hint ? 52.0f : 38.0f);
    }
    for (size_t i = 0; i < options.size(); ++i) {
        ImGui::SetCursorScreenPos(ImVec2(x, y));
        std::string bid = std::string(id) + "_" + std::to_string(i);
        if (slanted_button(bid.c_str(), options[i].c_str(), nullptr, widths[i], btn_h,
                           int(i) == selected ? Tone::On : Tone::Glass)) {
            if (selected != int(i)) {
                selected = int(i);
                changed = true;
            }
        }
        x += widths[i] + gap;
    }
    const float next_y = (y > start.y + U(20.0f)) ? (y + U(btn_h + 10.0f)) : (start.y + U(hint ? 58.0f : 52.0f));
    ImGui::SetCursorScreenPos(ImVec2(start.x, next_y));
    return changed;
}

bool slider_row(const char *id, const char *label, int &value, int min_v, int max_v, int step, const char *unit) {
    const float avail = ImGui::GetContentRegionAvail().x;
    const ImVec2 start = ImGui::GetCursorScreenPos();
    row_begin(label);

    bool changed = false;
    const float ctrl_w = U(250.0f);
    const float btn_w = U(38.0f);
    const float bar_w = ctrl_w - btn_w * 2 - U(16.0f);
    const float y = start.y + U(10.0f);
    const float x0 = start.x + avail - ctrl_w - U(8.0f);

    ImGui::SetCursorScreenPos(ImVec2(x0, y));
    if (slanted_button((std::string(id) + "_dec").c_str(), "-", nullptr, btn_w, 32.0f, Tone::Glass)) {
        int next = std::clamp(value - step, min_v, max_v);
        if (next != value) value = next, changed = true;
    }

    const ImVec2 bar_lo(x0 + btn_w + U(8.0f), y + U(4.0f));
    const ImVec2 bar_hi(bar_lo.x + bar_w, y + U(28.0f));
    ImGui::SetCursorScreenPos(bar_lo);
    ImGui::InvisibleButton((std::string(id) + "_bar").c_str(), ImVec2(bar_w, U(24.0f)), kNavButton);
    if (ImGui::IsItemActive()) {
        float t = std::clamp((ImGui::GetIO().MousePos.x - bar_lo.x) / std::max(1.0f, bar_w), 0.0f, 1.0f);
        int raw = min_v + int(std::round(t * float(max_v - min_v) / float(step))) * step;
        raw = std::clamp(raw, min_v, max_v);
        if (raw != value) value = raw, changed = true;
    }
    if (nav_focused()) {
        if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow) || ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft)) {
            int next = std::clamp(value - step, min_v, max_v);
            if (next != value) value = next, changed = true;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_RightArrow) || ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight)) {
            int next = std::clamp(value + step, min_v, max_v);
            if (next != value) value = next, changed = true;
        }
    }

    ImDrawList *dl = ImGui::GetWindowDrawList();
    fill_slanted(dl, bar_lo, bar_hi, kSkew, rgba(10, 26, 66, 0.8f), rgba(14, 34, 84, 0.8f), -1, U(4));
    float frac = (max_v > min_v) ? float(value - min_v) / float(max_v - min_v) : 0.0f;
    if (frac > 0.01f) {
        ImVec2 fill_hi(bar_lo.x + bar_w * frac, bar_hi.y);
        fill_slanted(dl, bar_lo, fill_hi, kSkew, kOnLeft, kCyan, -1, U(4));
    }
    outline_slanted(dl, bar_lo, bar_hi, kSkew, rgba(120, 190, 255, 0.35f), U(1.1f), -1, U(4));
    focus_ring(dl, bar_lo, bar_hi, kSkew);

    char val_buf[32];
    std::snprintf(val_buf, sizeof val_buf, "%d%s", value, unit);
    ImVec2 vs = text_size(g_st.fonts.bold, 13.0f, val_buf);
    text_at(dl, g_st.fonts.bold, 13.0f,
            ImVec2(bar_lo.x + (bar_w - vs.x) * 0.5f, (bar_lo.y + bar_hi.y - vs.y) * 0.5f), IM_COL32_WHITE, val_buf);

    ImGui::SetCursorScreenPos(ImVec2(bar_hi.x + U(8.0f), y));
    if (slanted_button((std::string(id) + "_inc").c_str(), "+", nullptr, btn_w, 32.0f, Tone::Glass)) {
        int next = std::clamp(value + step, min_v, max_v);
        if (next != value) value = next, changed = true;
    }

    ImGui::SetCursorScreenPos(ImVec2(start.x, start.y + U(52.0f)));
    return changed;
}

std::string format_key_list(const std::vector<int> &list) {
    if (list.empty()) return "-";
    std::string out;
    for (int sc : list) {
        if (!out.empty()) out += ", ";
        out += key_display_name(sc);
    }
    return out;
}

std::string format_pad_list(const std::vector<int> &list) {
    if (list.empty()) return "-";
    std::string out;
    for (int code : list) {
        if (!out.empty()) out += ", ";
        out += pad_name(code);
    }
    return out;
}

void draw_display_page() {
    Settings &s = settings();
    bool changed = false;

    changed |= toggle_row("disp_fs", ui::L("Fullscreen"), s.fullscreen);

    int vs_idx = (s.vsync_mode == "on") ? 1 : (s.vsync_mode == "off" ? 2 : 0);
    if (choice_row("disp_vsync", ui::L("VSync"), vs_idx, {ui::L("Auto"), ui::L("On"), ui::L("Off")})) {
        s.vsync_mode = vs_idx == 1 ? "on" : (vs_idx == 2 ? "off" : "auto");
        changed = true;
    }

    int ws_idx = (s.widescreen_mode == "16:9") ? 1
                 : (s.widescreen_mode == "21:9") ? 2
                 : (s.widescreen_mode == "off") ? 3
                                                : 0;
    if (choice_row("disp_ws", ui::L("Widescreen"), ws_idx, {ui::L("Auto"), "16:9", "21:9", ui::L("Off")})) {
        static const char *const kWs[] = {"auto", "16:9", "21:9", "off"};
        s.widescreen_mode = kWs[ws_idx];
        changed = true;
    }

    int lay_idx = (s.screen_layout == "stacked") ? 1
                  : (s.screen_layout == "side-by-side") ? 2
                  : (s.screen_layout == "single") ? 3
                                                   : 0;
    if (choice_row("disp_lay", ui::L("Screen layout"), lay_idx,
                   {ui::L("Hybrid"), ui::L("Stacked"), ui::L("Side by side"), ui::L("Single screen")})) {
        static const char *const kLayouts[] = {"hybrid", "stacked", "side-by-side", "single"};
        s.screen_layout = kLayouts[lay_idx];
        s.smart_layout = (lay_idx == 0);
        changed = true;
    }

    changed |= toggle_row("disp_swap", ui::L("Swap screens"), s.swap_screens);
    changed |= toggle_row("disp_pip", ui::L("Small screen"), s.picture_in_picture);

    int res_idx = s.resolution_auto ? 0 : std::clamp(s.resolution, 1, 4);
    if (choice_row("disp_res", ui::L("3D resolution"), res_idx,
                   {ui::L("Auto"), ui::L("Native 3DS (400x240)"), "800x480 (2x)", "1200x720 (3x)", "1600x960 (4x)"})) {
        if (res_idx == 0) {
            s.resolution_auto = true;
            s.resolution = 2;
        } else {
            s.resolution_auto = false;
            s.resolution = res_idx;
        }
        changed = true;
    }

    int flt_idx = (s.filter_mode == "linear") ? 1 : (s.filter_mode == "sharp" ? 2 : 0);
    if (choice_row("disp_flt", ui::L("Screen filter"), flt_idx, {ui::L("Pixel"), ui::L("Smooth"), ui::L("Sharp")})) {
        static const char *const kFilters[] = {"nearest", "linear", "sharp"};
        s.filter_mode = kFilters[flt_idx];
        changed = true;
    }

    changed |= toggle_row("disp_interp", ui::L("60 FPS interpolation"), s.frame_interpolation);
    changed |= slider_row("disp_hud", ui::L("HUD size"), s.hud_size, 50, 120, 5, "%");
    changed |= slider_row("disp_zoom", ui::L("Camera zoom"), s.camera_zoom, 60, 120, 5, "%");

    if (changed) {
        if (g_st.cb.on_display_changed) g_st.cb.on_display_changed();
        else s.save();
    }
}

void draw_sound_page() {
    Settings &s = settings();
    bool changed = false;

    changed |= slider_row("snd_vol", ui::L("Volume"), s.volume, 0, 100, 5, "%");
    changed |= toggle_row("snd_mute", ui::L("Mute"), s.mute);
    changed |= toggle_row("snd_bg", ui::L("Mute in background"), s.mute_in_background);
    changed |= toggle_row("snd_mono", ui::L("Mono audio"), s.mono);

    int lat_idx = std::clamp(s.audio_latency, 0, 2);
    if (choice_row("snd_lat", ui::L("Audio buffering"), lat_idx, {ui::L("Low"), ui::L("Normal"), ui::L("High")},
                   ui::L("Takes effect on restart"))) {
        s.audio_latency = lat_idx;
        changed = true;
    }

    if (changed) {
        s.save();
        if (g_st.cb.on_audio_changed) g_st.cb.on_audio_changed();
    }
}

void draw_binding_row(const char *id, const char *label, bool is_shortcut, int index, bool is_pad) {
    Settings &s = settings();
    const float avail = ImGui::GetContentRegionAvail().x;
    const ImVec2 start = ImGui::GetCursorScreenPos();
    row_begin(label);

    const bool waiting = g_st.capturing && g_st.capture_gamepad == is_pad &&
                         g_st.capture_shortcut == is_shortcut && g_st.capture_index == index;
    const std::string text = waiting
                                 ? "..."
                                 : (is_pad ? format_pad_list(is_shortcut ? s.shortcut_pad[index] : s.pad_list[index])
                                           : format_key_list(is_shortcut ? s.shortcut_keys[index] : s.key_list[index]));

    const float clear_w = U(76.0f);
    const float bind_w = U(180.0f);
    const float y = start.y + U(10.0f);
    const float clear_x = start.x + avail - clear_w - U(8.0f);
    const float bind_x = clear_x - bind_w - U(8.0f);

    ImGui::SetCursorScreenPos(ImVec2(bind_x, y));
    if (slanted_button(id, text.c_str(), nullptr, bind_w, 32.0f, waiting ? Tone::On : Tone::Glass)) {
        g_st.capturing = true;
        g_st.capture_gamepad = is_pad;
        g_st.capture_shortcut = is_shortcut;
        g_st.capture_index = index;
    }

    ImGui::SetCursorScreenPos(ImVec2(clear_x, y));
    if (slanted_button((std::string(id) + "_clr").c_str(), ui::L("Clear"), nullptr, clear_w, 32.0f, Tone::Glass)) {
        if (is_shortcut) {
            if (is_pad) s.shortcut_pad[index].clear();
            else s.shortcut_keys[index].clear();
        } else {
            if (is_pad) s.pad_list[index].clear();
            else s.key_list[index].clear();
            s.sync_primary_bindings();
        }
        s.save();
    }

    ImGui::SetCursorScreenPos(ImVec2(start.x, start.y + U(50.0f)));
}

void draw_controls_page() {
    Settings &s = settings();

    int icons_idx = (s.button_icons == "xbox") ? 1
                    : (s.button_icons == "playstation") ? 2
                    : (s.button_icons == "nintendo") ? 3
                    : (s.button_icons == "keyboard") ? 4
                                                     : 0;
    if (choice_row("ctrl_icons", ui::L("Button icons"), icons_idx,
                   {ui::L("Auto"), "Xbox", "PlayStation", "Nintendo", ui::L("Keyboard")})) {
        static const char *const kIcons[] = {"auto", "xbox", "playstation", "nintendo", "keyboard"};
        s.button_icons = kIcons[icons_idx];
        s.save();
    }

    // Sub-tabs: Keyboard / Gamepad + Reset button
    const float avail = ImGui::GetContentRegionAvail().x;
    const ImVec2 tab_start = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos(ImVec2(tab_start.x + U(4), tab_start.y + U(8)));
    if (slanted_button("ctrl_kb_tab", ui::L("Keyboard"), nullptr, U(130), 34.0f,
                       g_st.controls_tab == 0 ? Tone::On : Tone::Glass)) {
        g_st.controls_tab = 0;
        g_st.capturing = false;
    }
    ImGui::SetCursorScreenPos(ImVec2(tab_start.x + U(142), tab_start.y + U(8)));
    if (slanted_button("ctrl_gp_tab", ui::L("Gamepad"), "pad", U(136), 34.0f,
                       g_st.controls_tab == 1 ? Tone::On : Tone::Glass)) {
        g_st.controls_tab = 1;
        g_st.capturing = false;
    }
    ImGui::SetCursorScreenPos(ImVec2(tab_start.x + avail - U(198), tab_start.y + U(8)));
    if (slanted_button("ctrl_reset", ui::L("Reset controls"), "refresh", U(190), 34.0f, Tone::Glass)) {
        if (s.ie_ini_active) s.reset_ie_controls();
        else s.reset_controls();
        s.save();
    }
    ImGui::SetCursorScreenPos(ImVec2(tab_start.x, tab_start.y + U(52)));

    if (g_st.capturing) {
        ImDrawList *dl = ImGui::GetWindowDrawList();
        const ImVec2 p = ImGui::GetCursorScreenPos();
        text_at(dl, g_st.fonts.bold, 13.5f, ImVec2(p.x + U(6), p.y), kYellow,
                g_st.capture_gamepad ? ui::L("Press a button or Esc to cancel...")
                                     : ui::L("Press a key or Esc to cancel..."));
        ImGui::Dummy(ImVec2(0, U(28)));
    }

    const bool is_pad = g_st.controls_tab == 1;
    for (int i = 0; i < CONTROL_COUNT; ++i) {
        std::string bid = std::string("bind_c_") + std::to_string(i);
        draw_binding_row(bid.c_str(), ui::L(CONTROLS[i].label), false, i, is_pad);
    }

    static const char *const kShortcutLabels[SHORTCUT_COUNT] = {
        "Pause menu", "Fullscreen", "Screenshot", "Swap screens",
    };
    for (int i = 0; i < SHORTCUT_COUNT; ++i) {
        std::string bid = std::string("bind_s_") + std::to_string(i);
        draw_binding_row(bid.c_str(), ui::L(kShortcutLabels[i]), true, i, is_pad);
    }
}

void draw_general_page() {
    Settings &s = settings();
    bool changed = false;

    int ui_idx = (s.ui_language == "fr") ? 1 : (s.ui_language == "it" ? 2 : (s.ui_language == "ja" ? 3 : 0));
    if (choice_row("gen_ui_lang", ui::L("Interface language"), ui_idx,
                   {"English", "Français", "Italiano", "日本語"})) {
        static const char *const kLangs[] = {"en", "fr", "it", "ja"};
        s.ui_language = kLangs[ui_idx];
        ui::set_language_code(s.ui_language);
        changed = true;
    }

    int ctr_idx = (s.game_language == "en") ? 1
                  : (s.game_language == "fr") ? 2
                  : (s.game_language == "de") ? 3
                  : (s.game_language == "it") ? 4
                  : (s.game_language == "es") ? 5
                                              : 0;
    if (choice_row("gen_ctr_lang", ui::L("Console language"), ctr_idx,
                   {ui::L("Auto"), "EN", "FR", "DE", "IT", "ES"}, ui::L("Takes effect on restart"))) {
        static const char *const kCtr[] = {"auto", "en", "fr", "de", "it", "es"};
        s.game_language = kCtr[ctr_idx];
        s.language = ie_language_to_ctr(s.game_language, s.ui_language);
        changed = true;
    }

    if (changed) {
        s.save();
        if (g_st.cb.on_language_changed) g_st.cb.on_language_changed();
    }
}

} // namespace

void init(SDL_Window *window, SDL_Renderer *renderer, const std::string &game_title, const Callbacks &callbacks) {
    if (g_st.initialized) return;
    g_st.game_title = game_title;
    g_st.cb = callbacks;

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;

    float scale = SDL_GetWindowDisplayScale(window);
    if (scale <= 0.0f) scale = 1.0f;
    load_fonts(scale);
    apply_style(scale);

    ImGui_ImplSDL3_InitForSDLRenderer(window, renderer);
    ImGui_ImplSDLRenderer3_Init(renderer);
    g_st.initialized = true;
}

void shutdown() {
    if (!g_st.initialized) return;
    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    g_st = State{};
}

bool is_open() { return g_st.open; }

void set_open(bool open) {
    g_st.open = open;
    if (!open) {
        g_st.capturing = false;
        g_st.pending_action = Action::None;
    }
}

bool is_capturing_binding() { return g_st.open && g_st.capturing; }

bool handle_event(const SDL_Event &e) {
    if (!g_st.initialized || !g_st.open) return false;

    if (g_st.capturing) {
        if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) {
            if (e.key.scancode == SDL_SCANCODE_ESCAPE) {
                g_st.capturing = false;
                return true;
            }
            if (!g_st.capture_gamepad) {
                Settings &s = settings();
                int sc = int(e.key.scancode);
                if (g_st.capture_shortcut) {
                    s.shortcut_keys[g_st.capture_index] = {sc};
                } else {
                    s.key_list[g_st.capture_index] = {sc};
                    s.sync_primary_bindings();
                }
                s.save();
                g_st.capturing = false;
                return true;
            }
        }
        if (g_st.capture_gamepad && e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
            Settings &s = settings();
            int code = int(e.gbutton.button);
            if (g_st.capture_shortcut) {
                s.shortcut_pad[g_st.capture_index] = {code};
            } else {
                s.pad_list[g_st.capture_index] = {code};
                s.sync_primary_bindings();
            }
            s.save();
            g_st.capturing = false;
            return true;
        }
        if (g_st.capture_gamepad && e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION && std::abs(e.gaxis.value) > 20000) {
            int code = PAD_NONE;
            if (e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER) code = PAD_LEFT_TRIGGER;
            else if (e.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) code = PAD_RIGHT_TRIGGER;
            if (code != PAD_NONE) {
                Settings &s = settings();
                if (g_st.capture_shortcut) {
                    s.shortcut_pad[g_st.capture_index] = {code};
                } else {
                    s.pad_list[g_st.capture_index] = {code};
                    s.sync_primary_bindings();
                }
                s.save();
                g_st.capturing = false;
                return true;
            }
        }
        return true;
    }

    ImGui_ImplSDL3_ProcessEvent(&e);
    return true;
}

Action render(SDL_Window *window, SDL_Renderer *renderer) {
    if (!g_st.initialized || !g_st.open) return Action::None;

    int win_w = 1280, win_h = 720;
    SDL_GetWindowSize(window, &win_w, &win_h);
    g_u = std::clamp(std::min(float(win_w) / 1180.0f, float(win_h) / 680.0f), 0.72f, 1.45f);

    g_st.pending_action = Action::None;

    ImGui_ImplSDLRenderer3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();

    const ImVec2 screen{float(win_w), float(win_h)};
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(screen);
    constexpr ImGuiWindowFlags kRootFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus;
    ImGui::Begin("##ie_pause_root", nullptr, kRootFlags);
    ImDrawList *dl = ImGui::GetWindowDrawList();

    // Translucent dark navy backdrop matching IE Recomp
    dl->AddRectFilledMultiColor(ImVec2(0, 0), screen, rgba(4, 10, 28, 0.86f), rgba(8, 22, 56, 0.86f),
                                rgba(6, 16, 44, 0.90f), rgba(4, 10, 28, 0.90f));

    // Centered card
    const float card_w = std::min(screen.x - U(48.0f), U(960.0f));
    const float card_h = std::min(screen.y - U(48.0f), U(620.0f));
    const ImVec2 card_lo((screen.x - card_w) * 0.5f, (screen.y - card_h) * 0.5f);
    const ImVec2 card_hi(card_lo.x + card_w, card_lo.y + card_h);

    dl->AddRectFilled(card_lo, card_hi, rgba(8, 20, 52, 0.94f), U(12.0f));
    dl->AddRect(card_lo, card_hi, rgba(58, 208, 255, 0.32f), U(12.0f), 0, U(1.5f));

    // Header
    const float header_h = U(62.0f);
    dl->AddLine(ImVec2(card_lo.x + U(16), card_lo.y + header_h), ImVec2(card_hi.x - U(16), card_lo.y + header_h),
                kLine, 1.0f);
    const std::string title = g_st.game_title.empty() ? "Inazuma Eleven 3" : g_st.game_title;
    text_at(dl, g_st.fonts.heavy, 22.0f, ImVec2(card_lo.x + U(24), card_lo.y + U(14)), IM_COL32_WHITE, title.c_str());
    const ImVec2 paused_sz = text_size(g_st.fonts.label, 14.0f, ui::L("Paused"));
    text_at(dl, g_st.fonts.label, 14.0f, ImVec2(card_hi.x - paused_sz.x - U(26), card_lo.y + U(22)), kCyan,
            ui::L("Paused"));

    // Sidebar (left column)
    const float side_w = U(216.0f);
    const float body_y = card_lo.y + header_h + U(14.0f);
    const float footer_h = U(40.0f);
    const float body_h = card_h - header_h - footer_h - U(24.0f);

    struct TabDef {
        const char *id;
        const char *label;
        const char *icon;
    };
    static constexpr TabDef kTabs[4] = {
        {"tab_display", "Display", "monitor"},
        {"tab_sound", "Sound", "speaker"},
        {"tab_controls", "Controls", "pad"},
        {"tab_general", "General", "globe"},
    };

    float sy = body_y;
    const float sx = card_lo.x + U(20.0f);
    const float bw = side_w - U(24.0f);

    if (slanted_button("act_resume", ui::L("Resume"), "play", bw, 40.0f, Tone::On, true)) {
        g_st.pending_action = Action::Resume;
    }
    sy += U(52.0f);

    for (int i = 0; i < 4; ++i) {
        ImGui::SetCursorScreenPos(ImVec2(sx, sy));
        if (slanted_button(kTabs[i].id, ui::L(kTabs[i].label), kTabs[i].icon, bw, 36.0f,
                           g_st.page == i ? Tone::On : Tone::Glass, true)) {
            g_st.page = i;
            g_st.capturing = false;
        }
        sy += U(44.0f);
    }

    const float act_y = card_hi.y - footer_h - U(96.0f);
    ImGui::SetCursorScreenPos(ImVec2(sx, act_y));
    if (slanted_button("act_restart", ui::L("Restart"), "refresh", bw, 36.0f, Tone::Glass, true)) {
        g_st.pending_action = Action::Restart;
    }
    ImGui::SetCursorScreenPos(ImVec2(sx, act_y + U(44.0f)));
    if (slanted_button("act_quit", ui::L("Quit"), nullptr, bw, 36.0f, Tone::Red, true)) {
        g_st.pending_action = Action::Quit;
    }

    // Vertical divider
    dl->AddLine(ImVec2(card_lo.x + side_w + U(8), body_y), ImVec2(card_lo.x + side_w + U(8), body_y + body_h), kLine,
                1.0f);

    // Right page content (scrollable)
    ImGui::SetCursorScreenPos(ImVec2(card_lo.x + side_w + U(22.0f), body_y));
    ImGui::BeginChild("##ie_pause_page", ImVec2(card_w - side_w - U(42.0f), body_h), ImGuiChildFlags_None);
    switch (g_st.page) {
    case 0: draw_display_page(); break;
    case 1: draw_sound_page(); break;
    case 2: draw_controls_page(); break;
    default: draw_general_page(); break;
    }
    ImGui::EndChild();

    // Footer hint bar
    const float fy = card_hi.y - footer_h;
    dl->AddLine(ImVec2(card_lo.x + U(16), fy), ImVec2(card_hi.x - U(16), fy), kLine, 1.0f);
    std::string footer = std::string(ui::L("Navigate")) + " · " + ui::L("Select") + " · Esc: " + ui::L("Resume");
    text_at(dl, g_st.fonts.text, 12.0f, ImVec2(card_lo.x + U(24), fy + U(11)), kMute, footer.c_str());

    ImGui::End();

    ImGui::Render();
    ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
    return g_st.pending_action;
}

} // namespace frontend::pause_menu
