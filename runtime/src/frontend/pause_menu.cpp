#include "pause_menu.h"

#include "achievements.h"
#include "controls_diagram.h"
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
#include <cstdlib>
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

enum class PadFamily { Xbox, PlayStation, Nintendo };
enum class UiFamily { Keyboard, Xbox, PlayStation, Nintendo };
enum class ConfirmModal { None, Restart, Quit };

struct State {
    bool initialized = false;
    bool open = false;
    int page = 0; // 0 Display, 1 Sound, 2 Controls, 3 Achievements, 4 General
    int controls_tab = 0; // 0 Keyboard, 1 Gamepad
    bool controls_tab_chosen = false;
    int diagram_selected = C_A;
    std::string game_title;
    std::string active_renderer;
    int auto_res_scale = 0;
    bool last_was_gamepad = false;
    SDL_GamepadType detected_pad_type = SDL_GAMEPAD_TYPE_STANDARD;
    Callbacks cb;
    FontSet fonts;

    // Interactive binding capture
    bool capturing = false;
    bool capture_gamepad = false;
    bool capture_shortcut = false;
    bool capture_append = false;
    int capture_index = -1;

    // DS-parity gamepad navigation & confirmation modal state
    bool focus_page = false;
    bool just_opened = false;
    bool reset_page_scroll = false;
    ConfirmModal confirm_modal = ConfirmModal::None;
    bool open_confirm_popup = false;

    bool show_bench_modal = false;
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
    col[ImGuiCol_ModalWindowDimBg] = ImVec4(0.012f, 0.027f, 0.078f, 0.65f);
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

PadFamily detected_pad_family() {
    switch (g_st.detected_pad_type) {
    case SDL_GAMEPAD_TYPE_PS3:
    case SDL_GAMEPAD_TYPE_PS4:
    case SDL_GAMEPAD_TYPE_PS5:
        return PadFamily::PlayStation;
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
        return PadFamily::Nintendo;
    default:
        return PadFamily::Xbox;
    }
}

PadFamily active_pad_family() {
    const std::string &icons = settings().button_icons;
    if (icons == "playstation") return PadFamily::PlayStation;
    if (icons == "nintendo") return PadFamily::Nintendo;
    if (icons == "xbox") return PadFamily::Xbox;
    return detected_pad_family();
}

UiFamily active_ui_family() {
    const std::string &icons = settings().button_icons;
    if (icons == "keyboard") return UiFamily::Keyboard;
    if (icons == "xbox") return UiFamily::Xbox;
    if (icons == "playstation") return UiFamily::PlayStation;
    if (icons == "nintendo") return UiFamily::Nintendo;
    if (!g_st.last_was_gamepad) return UiFamily::Keyboard;
    switch (detected_pad_family()) {
    case PadFamily::PlayStation: return UiFamily::PlayStation;
    case PadFamily::Nintendo: return UiFamily::Nintendo;
    default: return UiFamily::Xbox;
    }
}

std::string pad_label_for_family(int code, PadFamily fam) {
    if (code == PAD_NONE) return "-";
    auto pick = [&](const char *xbox, const char *ps, const char *nin) -> std::string {
        return fam == PadFamily::PlayStation ? ps : (fam == PadFamily::Nintendo ? nin : xbox);
    };
    switch (code) {
    case PAD_LEFT_TRIGGER: return pick("LT", "L2", "ZL");
    case PAD_RIGHT_TRIGGER: return pick("RT", "R2", "ZR");
    case PAD_LEFTX_NEG: return std::string("LS ") + ui::L("Left");
    case PAD_LEFTX_POS: return std::string("LS ") + ui::L("Right");
    case PAD_LEFTY_NEG: return std::string("LS ") + ui::L("Up");
    case PAD_LEFTY_POS: return std::string("LS ") + ui::L("Down");
    case PAD_RIGHTX_NEG: return std::string("RS ") + ui::L("Left");
    case PAD_RIGHTX_POS: return std::string("RS ") + ui::L("Right");
    case PAD_RIGHTY_NEG: return std::string("RS ") + ui::L("Up");
    case PAD_RIGHTY_POS: return std::string("RS ") + ui::L("Down");
    case SDL_GAMEPAD_BUTTON_SOUTH:
        return fam == PadFamily::PlayStation ? ui::L("Cross") : (fam == PadFamily::Nintendo ? "B" : "A");
    case SDL_GAMEPAD_BUTTON_EAST:
        return fam == PadFamily::PlayStation ? ui::L("Circle") : (fam == PadFamily::Nintendo ? "A" : "B");
    case SDL_GAMEPAD_BUTTON_WEST:
        return fam == PadFamily::PlayStation ? ui::L("Square") : (fam == PadFamily::Nintendo ? "Y" : "X");
    case SDL_GAMEPAD_BUTTON_NORTH:
        return fam == PadFamily::PlayStation ? ui::L("Triangle") : (fam == PadFamily::Nintendo ? "X" : "Y");
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return pick("LB", "L1", "L");
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return pick("RB", "R1", "R");
    case SDL_GAMEPAD_BUTTON_LEFT_STICK: return pick("LS", "L3", "LS");
    case SDL_GAMEPAD_BUTTON_RIGHT_STICK: return pick("RS", "R3", "RS");
    case SDL_GAMEPAD_BUTTON_START: return pick("Menu", "Options", "+");
    case SDL_GAMEPAD_BUTTON_BACK: return pick("View", "Share", "-");
    case SDL_GAMEPAD_BUTTON_GUIDE: return pick("Xbox", "PS", "Home");
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return ui::L("D-Pad Up");
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return ui::L("D-Pad Down");
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return ui::L("D-Pad Left");
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return ui::L("D-Pad Right");
    default: return pad_name(code);
    }
}

void section_header(const char *label, bool first = false) {
    if (!first) ImGui::Dummy(ImVec2(0, U(10.0f)));
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const ImVec2 ts = text_size(g_st.fonts.label, 11.5f, label);
    text_at(dl, g_st.fonts.label, 11.5f, ImVec2(p.x, p.y + U(2.0f)), kCyan, label);
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + ts.y + U(8.0f)));
    ImGui::Dummy(ImVec2(1, 0));
}

void tip_box(const char *text) {
    if (!text || !*text) return;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float avail = std::max(U(40.0f), ImGui::GetContentRegionAvail().x - U(8.0f));
    ImVec2 p = ImGui::GetCursorScreenPos();
    p.y += U(4.0f);
    const ImVec2 ts = text_size(g_st.fonts.label, 12.5f, text, avail);
    text_at(dl, g_st.fonts.label, 12.5f, p, kYellow, text, avail);
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + ts.y + U(10.0f)));
    ImGui::Dummy(ImVec2(1, 0));
}

void note_box(const char *text) {
    if (!text || !*text) return;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float avail = std::max(U(40.0f), ImGui::GetContentRegionAvail().x - U(8.0f));
    ImVec2 p = ImGui::GetCursorScreenPos();
    p.y += U(4.0f);
    const ImVec2 ts = text_size(g_st.fonts.text, 12.0f, text, avail);
    text_at(dl, g_st.fonts.text, 12.0f, p, kMute, text, avail);
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + ts.y + U(10.0f)));
    ImGui::Dummy(ImVec2(1, 0));
}

// Draws the top divider, option title, and wrapped one-sentence help text within `text_w`.
// Returns the Y screen coordinate directly below the text block.
float draw_row_text(const ImVec2 &start, float avail, float text_w, const char *label, const char *hint,
                    bool disabled = false) {
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddLine(ImVec2(start.x, start.y), ImVec2(start.x + avail, start.y), kLine, 1.0f);
    const float top_y = start.y + U(10.0f);
    const ImU32 title_col = disabled ? faded(kInk, 0.55f) : kInk;
    const ImU32 hint_col = disabled ? faded(kMute, 0.72f) : kMute;
    const float wrap = std::max(U(120.0f), text_w);
    const ImVec2 ls = text_size(g_st.fonts.bold, 14.0f, label, wrap);
    text_at(dl, g_st.fonts.bold, 14.0f, ImVec2(start.x, top_y), title_col, label, wrap);
    float bottom_y = top_y + ls.y;
    if (hint && *hint) {
        const ImVec2 hs = text_size(g_st.fonts.text, 12.0f, hint, wrap);
        text_at(dl, g_st.fonts.text, 12.0f, ImVec2(start.x, bottom_y + U(3.0f)), hint_col, hint, wrap);
        bottom_y += U(3.0f) + hs.y;
    }
    return bottom_y;
}

bool toggle_row(const char *id, const char *label, bool &value, const char *hint = nullptr, bool disabled = false) {
    const float avail = ImGui::GetContentRegionAvail().x;
    const ImVec2 start = ImGui::GetCursorScreenPos();
    const float btn_w = U(112.0f);
    const float btn_h_css = 34.0f;
    const float btn_h = U(btn_h_css);
    const float text_w = avail - btn_w - U(24.0f);
    const float text_bottom = draw_row_text(start, avail, text_w, label, hint, disabled);

    const float ctrl_y = start.y + U(10.0f);
    ImGui::SetCursorScreenPos(ImVec2(start.x + avail - btn_w - U(8.0f), ctrl_y));
    bool changed = false;
    ImGui::BeginDisabled(disabled);
    if (slanted_button(id, value ? ui::L("On") : ui::L("Off"), nullptr, btn_w, btn_h_css,
                       value ? Tone::On : Tone::Glass)) {
        value = !value;
        changed = true;
    }
    ImGui::EndDisabled();
    const float next_y = std::max(text_bottom, ctrl_y + btn_h) + U(10.0f);
    ImGui::SetCursorScreenPos(ImVec2(start.x, next_y));
    ImGui::Dummy(ImVec2(1, 0));
    return changed;
}

bool choice_row(const char *id, const char *label, int &selected, const std::vector<std::string> &options,
                const char *hint = nullptr, bool disabled = false) {
    const float avail = ImGui::GetContentRegionAvail().x;
    const ImVec2 start = ImGui::GetCursorScreenPos();

    const float gap = U(6.0f);
    const float btn_h_css = 32.0f;
    const float btn_h = U(btn_h_css);
    float total_w = 0.0f;
    std::vector<float> widths(options.size());
    for (size_t i = 0; i < options.size(); ++i) {
        ImVec2 ts = text_size(g_st.fonts.label, 12.5f, options[i].c_str());
        widths[i] = std::max(U(58.0f), ts.x + U(24.0f));
        total_w += widths[i] + (i ? gap : 0.0f);
    }

    const bool side_by_side = (avail - total_w - U(24.0f)) >= U(220.0f);
    const float text_w = side_by_side ? (avail - total_w - U(24.0f)) : (avail - U(10.0f));
    const float text_bottom = draw_row_text(start, avail, text_w, label, hint, disabled);

    bool changed = false;
    float x = side_by_side ? (start.x + avail - total_w - U(8.0f)) : (start.x + U(4.0f));
    float y = side_by_side ? (start.y + U(10.0f)) : (text_bottom + U(8.0f));
    const float right_limit = start.x + avail - U(6.0f);

    ImGui::BeginDisabled(disabled);
    for (size_t i = 0; i < options.size(); ++i) {
        if (!side_by_side && i > 0 && x + widths[i] > right_limit) {
            x = start.x + U(4.0f);
            y += btn_h + U(6.0f);
        }
        ImGui::SetCursorScreenPos(ImVec2(x, y));
        std::string bid = std::string(id) + "_" + std::to_string(i);
        if (slanted_button(bid.c_str(), options[i].c_str(), nullptr, widths[i], btn_h_css,
                           int(i) == selected ? Tone::On : Tone::Glass)) {
            if (selected != int(i)) {
                selected = int(i);
                changed = true;
            }
        }
        x += widths[i] + gap;
    }
    ImGui::EndDisabled();
    const float next_y = std::max(text_bottom, y + btn_h) + U(10.0f);
    ImGui::SetCursorScreenPos(ImVec2(start.x, next_y));
    ImGui::Dummy(ImVec2(1, 0));
    return changed;
}

bool slider_row(const char *id, const char *label, int &value, int min_v, int max_v, int step, const char *unit,
                const char *hint = nullptr, bool disabled = false) {
    const float avail = ImGui::GetContentRegionAvail().x;
    const ImVec2 start = ImGui::GetCursorScreenPos();
    const float ctrl_w = U(236.0f);
    const float btn_w = U(36.0f);
    const float bar_w = ctrl_w - btn_w * 2 - U(16.0f);
    const float text_w = avail - ctrl_w - U(24.0f);
    const float text_bottom = draw_row_text(start, avail, text_w, label, hint, disabled);

    bool changed = false;
    const float y = start.y + U(10.0f);
    const float x0 = start.x + avail - ctrl_w - U(8.0f);

    ImGui::BeginDisabled(disabled);
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    ImGui::SetCursorScreenPos(ImVec2(x0, y));
    if (slanted_button((std::string(id) + "_dec").c_str(), "-", nullptr, btn_w, 32.0f, Tone::Glass)) {
        int next = std::clamp(value - step, min_v, max_v);
        if (next != value) value = next, changed = true;
    }
    ImGui::PopItemFlag();

    const ImVec2 bar_lo(x0 + btn_w + U(8.0f), y + U(4.0f));
    const ImVec2 bar_hi(bar_lo.x + bar_w, y + U(28.0f));
    ImGui::SetCursorScreenPos(bar_lo);
    ImGui::InvisibleButton((std::string(id) + "_bar").c_str(), ImVec2(bar_w, U(24.0f)), kNavButton);
    if (!disabled && ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        float t = std::clamp((ImGui::GetIO().MousePos.x - bar_lo.x) / std::max(1.0f, bar_w), 0.0f, 1.0f);
        int raw = min_v + int(std::round(t * float(max_v - min_v) / float(step))) * step;
        raw = std::clamp(raw, min_v, max_v);
        if (raw != value) value = raw, changed = true;
    }
    if (!disabled && ImGui::IsItemFocused()) {
        // Left and right change the value: navigation must not also leave the slider.
        const ImGuiDir dir = GImGui->NavMoveDir;
        if ((GImGui->NavMoveSubmitted || GImGui->NavMoveScoringItems) &&
            (dir == ImGuiDir_Left || dir == ImGuiDir_Right)) {
            ImGui::NavMoveRequestCancel();
        }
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
        fill_slanted(dl, bar_lo, fill_hi, kSkew, disabled ? faded(kOnLeft, 0.45f) : kOnLeft,
                     disabled ? faded(kCyan, 0.45f) : kCyan, -1, U(4));
    }
    outline_slanted(dl, bar_lo, bar_hi, kSkew, rgba(120, 190, 255, 0.35f), U(1.1f), -1, U(4));
    focus_ring(dl, bar_lo, bar_hi, kSkew);

    char val_buf[32];
    std::snprintf(val_buf, sizeof val_buf, "%d%s", value, unit);
    ImVec2 vs = text_size(g_st.fonts.bold, 13.0f, val_buf);
    text_at(dl, g_st.fonts.bold, 13.0f,
            ImVec2(bar_lo.x + (bar_w - vs.x) * 0.5f, (bar_lo.y + bar_hi.y - vs.y) * 0.5f),
            disabled ? faded(IM_COL32_WHITE, 0.55f) : IM_COL32_WHITE, val_buf);

    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    ImGui::SetCursorScreenPos(ImVec2(bar_hi.x + U(8.0f), y));
    if (slanted_button((std::string(id) + "_inc").c_str(), "+", nullptr, btn_w, 32.0f, Tone::Glass)) {
        int next = std::clamp(value + step, min_v, max_v);
        if (next != value) value = next, changed = true;
    }
    ImGui::PopItemFlag();
    ImGui::EndDisabled();

    const float next_y = std::max(text_bottom, y + U(32.0f)) + U(10.0f);
    ImGui::SetCursorScreenPos(ImVec2(start.x, next_y));
    ImGui::Dummy(ImVec2(1, 0));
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
    const PadFamily fam = active_pad_family();
    std::string out;
    for (int code : list) {
        if (!out.empty()) out += ", ";
        out += pad_label_for_family(code, fam);
    }
    return out;
}

void draw_display_page() {
    Settings &s = settings();
    bool changed = false;

    section_header(ui::L("SCREENS"), true);

    changed |= toggle_row("disp_fs", ui::L("Fullscreen"), s.fullscreen,
                          ui::L("Play in a window or on the whole screen (F11 switches during the game)."));

    int vs_idx = (s.vsync_mode == "on") ? 1 : (s.vsync_mode == "off" ? 2 : 0);
    if (choice_row("disp_vsync", ui::L("VSync"), vs_idx, {ui::L("Auto"), ui::L("On"), ui::L("Off")},
                   ui::L("Shows each frame in step with the screen, so the picture neither judders nor tears while it scrolls. Auto turns it on for 60 Hz screens, where the game then follows the screen's pace."))) {
        s.vsync_mode = vs_idx == 1 ? "on" : (vs_idx == 2 ? "off" : "auto");
        changed = true;
    }

    int ws_idx = (s.widescreen_mode == "16:10") ? 1
                 : (s.widescreen_mode == "16:9") ? 2
                 : (s.widescreen_mode == "21:9") ? 3
                 : (s.widescreen_mode == "off") ? 4
                                                : 0;
    std::string ws_hint = ui::L("Widens the 3D view; Auto picks 16:10, 16:9, 21:9 or Off from your screen's shape.");
    if (s.widescreen_mode == "auto") {
        const std::string active_shape = (s.widescreen_shape == "off") ? std::string(ui::L("Off")) : s.widescreen_shape;
        ws_hint += std::string(" ") + ui::L("In use: ") + active_shape;
    }
    if (choice_row("disp_ws", ui::L("Widescreen"), ws_idx, {ui::L("Auto"), "16:10", "16:9", "21:9", ui::L("Off")},
                   ws_hint.c_str())) {
        static const char *const kWs[] = {"auto", "16:10", "16:9", "21:9", "off"};
        s.widescreen_mode = kWs[ws_idx];
        changed = true;
    }

    changed |= toggle_row("disp_secwin", ui::L("Second window"), s.second_window,
                          ui::L("Opens the secondary screen in a separate window you can move to another monitor; closing it goes back to one window."));

    int lay_idx = s.second_window ? -1
                  : (s.screen_layout == "stacked") ? 1
                  : (s.screen_layout == "side-by-side") ? 2
                  : (s.screen_layout == "single") ? 3
                                                  : 0;
    if (choice_row("disp_lay", ui::L("Screen layout"), lay_idx,
                   {ui::L("Hybrid"), ui::L("Stacked"), ui::L("Side by side"), ui::L("Single screen")},
                   ui::L("How the two 3DS screens share the window: Hybrid places the large primary screen beside the smaller secondary screen, or choose Stacked, Side by side or Single screen."))) {
        static const char *const kLayouts[] = {"hybrid", "stacked", "side-by-side", "single"};
        s.second_window = false;
        s.screen_layout = kLayouts[lay_idx];
        changed = true;
    }

    changed |= toggle_row("disp_swap", ui::L("Swap screens"), s.swap_screens,
                          ui::L("The top and bottom screens trade places (F4 during the game)."));
    changed |= toggle_row("disp_pip", ui::L("Small screen"), s.picture_in_picture,
                          ui::L("Shows the second screen as a movable inset in Single screen layout."), s.second_window);
    tip_box(ui::L("With the mouse: drag the small screen with the right button to place it, turn the wheel over it to resize it, and double-click it with the right button to put it back at its default place and size."));
    if (s.picture_in_picture && s.screen_layout == "single" && !s.second_window) {
        changed |= slider_row("disp_pip_size", ui::L("Small screen size"), s.pip_size, 10, 60, 2, "%",
                              ui::L("Its height, as a share of the window's height."));
    }

    section_header(ui::L("PICTURE"));

    int res_idx = s.resolution_auto ? 0 : std::clamp(s.resolution, 1, 4);
    const std::string orig_3ds = std::string(ui::L("Original 3DS")) + " (400 × 240)";
    const std::string auto_label =
        (s.resolution_auto && g_st.auto_res_scale >= 1 && g_st.auto_res_scale <= 4)
            ? (std::string(ui::L("Auto")) + " (×" + std::to_string(g_st.auto_res_scale) + ")")
            : std::string(ui::L("Auto"));
    if (choice_row("disp_res", ui::L("3D resolution"), res_idx,
                   {auto_label, orig_3ds, "800 × 480 (×2)", "1200 × 720 (×3)", "1600 × 960 (×4)"},
                   ui::L("Internal 3D resolution: Original 3DS is 400 × 240, higher choices multiply it for a sharper image."))) {
        if (res_idx == 0) {
            s.resolution_auto = true;
        } else {
            s.resolution_auto = false;
            s.resolution = res_idx;
        }
        changed = true;
    }

    if (g_st.cb.benchmark_status) {
        const BenchmarkUi bench = g_st.cb.benchmark_status();
        if (bench.available) {
            const float avail = ImGui::GetContentRegionAvail().x;
            const ImVec2 start = ImGui::GetCursorScreenPos();
            const float btn_h_css = 34.0f;
            const float btn_h = U(btn_h_css);
            auto measure_btn = [&](const char *lbl, bool has_ico) {
                return std::max(U(96.0f), text_size(g_st.fonts.label, 13.0f, lbl).x + U(has_ico ? 52.0f : 30.0f));
            };
            if (bench.running) {
                char desc[256];
                const int pct = int(std::lround(std::clamp(bench.progress, 0.0f, 1.0f) * 100.0f));
                if (bench.in_warmup) {
                    std::snprintf(desc, sizeof desc,
                                  ui::L("Measuring ×%d (%d/%d): warming up (%d%%). Resume the game to continue."),
                                  bench.current_scale, bench.phase_index, bench.total_phases, pct);
                } else {
                    std::snprintf(desc, sizeof desc,
                                  ui::L("Measuring ×%d (%d/%d): %d%%. Resume the game to continue."),
                                  bench.current_scale, bench.phase_index, bench.total_phases, pct);
                }
                const char *stop_lbl = ui::L("Stop");
                const float stop_w = measure_btn(stop_lbl, false);
                const float text_bottom = draw_row_text(start, avail, avail - stop_w - U(24.0f),
                                                        ui::L("Performance benchmark"), desc);
                const float y = start.y + U(10.0f);
                ImGui::SetCursorScreenPos(ImVec2(start.x + avail - stop_w - U(8.0f), y));
                if (slanted_button("disp_bench_stop", stop_lbl, nullptr, stop_w, btn_h_css, Tone::Red) &&
                    g_st.cb.benchmark_stop) {
                    g_st.cb.benchmark_stop();
                }
                ImGui::SetCursorScreenPos(ImVec2(start.x, std::max(text_bottom, y + btn_h) + U(10.0f)));
                ImGui::Dummy(ImVec2(1, 0));
            } else if (bench.completed && bench.recommended_scale >= 1) {
                char desc[320];
                if (bench.limited_3d) {
                    std::snprintf(desc, sizeof desc,
                                  ui::L("Recommended 3D resolution: ×%d (no 3D frames observed: run during a 3D scene for full accuracy)."),
                                  bench.recommended_scale);
                } else {
                    std::snprintf(desc, sizeof desc,
                                  ui::L("Recommended 3D resolution: ×%d (average %.1f ms, p95 %.1f ms)."),
                                  bench.recommended_scale, bench.recommended_mean_ms, bench.recommended_p95_ms);
                }
                char apply_lbl[64];
                std::snprintf(apply_lbl, sizeof apply_lbl, ui::L("Apply ×%d"), bench.recommended_scale);
                const char *rerun_lbl = ui::L("Run again");
                const float apply_w = measure_btn(apply_lbl, true);
                const float rerun_w = measure_btn(rerun_lbl, true);
                const float gap = U(8.0f);
                const float total_w = apply_w + gap + rerun_w;
                const bool side_by_side = (avail - total_w - U(24.0f)) >= U(220.0f);
                const float text_bottom =
                    draw_row_text(start, avail, side_by_side ? (avail - total_w - U(24.0f)) : (avail - U(10.0f)),
                                  ui::L("Performance benchmark"), desc);
                const float x = side_by_side ? (start.x + avail - total_w - U(8.0f)) : (start.x + U(4.0f));
                const float y = side_by_side ? (start.y + U(10.0f)) : (text_bottom + U(8.0f));
                const bool already_applied = (!s.resolution_auto && s.resolution == bench.recommended_scale);
                ImGui::SetCursorScreenPos(ImVec2(x, y));
                if (slanted_button("disp_bench_apply", apply_lbl, "check", apply_w, btn_h_css,
                                   already_applied ? Tone::Glass : Tone::On)) {
                    s.resolution_auto = false;
                    s.resolution = std::clamp(bench.recommended_scale, 1, 4);
                    changed = true;
                    if (g_st.cb.benchmark_applied) g_st.cb.benchmark_applied(s.resolution);
                }
                ImGui::SetCursorScreenPos(ImVec2(x + apply_w + gap, y));
                if (slanted_button("disp_bench_rerun", rerun_lbl, "refresh", rerun_w, btn_h_css, Tone::Glass) &&
                    g_st.cb.benchmark_start) {
                    g_st.show_bench_modal = false;
                    g_st.cb.benchmark_start();
                    g_st.pending_action = Action::Resume;
                }
                ImGui::SetCursorScreenPos(ImVec2(start.x, std::max(text_bottom, y + btn_h) + U(10.0f)));
                ImGui::Dummy(ImVec2(1, 0));
            } else {
                const char *run_lbl = ui::L("Run benchmark");
                const float run_w = measure_btn(run_lbl, true);
                const float text_bottom = draw_row_text(
                    start, avail, avail - run_w - U(24.0f), ui::L("Performance benchmark"),
                    ui::L("Measures 3D resolutions from ×1 to ×4 over about a minute during gameplay and recommends the highest smooth setting for your PC."));
                const float y = start.y + U(10.0f);
                ImGui::SetCursorScreenPos(ImVec2(start.x + avail - run_w - U(8.0f), y));
                if (slanted_button("disp_bench_start", run_lbl, "play", run_w, btn_h_css, Tone::Glass) &&
                    g_st.cb.benchmark_start) {
                    g_st.show_bench_modal = false;
                    g_st.cb.benchmark_start();
                    g_st.pending_action = Action::Resume;
                }
                ImGui::SetCursorScreenPos(ImVec2(start.x, std::max(text_bottom, y + btn_h) + U(10.0f)));
                ImGui::Dummy(ImVec2(1, 0));
            }
        }
    }

    int flt_idx = (s.filter_mode == "linear") ? 1
                  : (s.filter_mode == "sharp") ? 2
                  : (s.filter_mode == "lcd") ? 3
                                             : 0;
    if (choice_row("disp_flt", ui::L("Screen filter"), flt_idx, {ui::L("Pixel"), ui::L("Smooth"), ui::L("Sharp"), "LCD"},
                   ui::L("How the picture is enlarged: Pixel keeps sharp squares, Smooth blurs slightly, Sharp stays crisp at any size, LCD adds a subtle pixel grid."))) {
        static const char *const kFilters[] = {"nearest", "linear", "sharp", "lcd"};
        s.filter_mode = kFilters[flt_idx];
        changed = true;
    }

    changed |= toggle_row("disp_smooth_tex", ui::L("Texture smoothing"), s.smooth_textures,
                          ui::L("Softens 2D sprites and 3D textures with linear filtering. Off keeps every pixel crisp at higher resolutions."));

    int cap_idx = (s.fps_cap == 30) ? 1 : 0;
    if (choice_row("disp_fps", ui::L("Frame rate"), cap_idx, {ui::L("60 fps"), ui::L("30 fps")},
                   ui::L("How many pictures per second the window shows. 30 fps shows every second frame while the game, its sound and its controls keep running at full speed: useful with frame generation tools (such as Lossless Scaling) to double 30 to 60 fps."))) {
        s.fps_cap = (cap_idx == 1) ? 30 : 60;
        changed = true;
    }

    const bool cap_30 = (s.fps_cap == 30);
    changed |= toggle_row("disp_interp", ui::L("3D at 60 fps"), s.frame_interpolation,
                          cap_30 ? ui::L("Not used while Frame rate is set to 30 fps.")
                                 : ui::L("Draws in-between frames on the GPU renderer so 30 fps 3D scenes move at 60 fps."),
                          cap_30);
    changed |= slider_row("disp_hud", ui::L("HUD size"), s.hud_size, 50, 120, 5, "%",
                          ui::L("Size of 2D dialogue boxes and overlays on the top screen in widescreen."));
    changed |= slider_row("disp_zoom", ui::L("Camera zoom"), s.camera_zoom, 60, 120, 5, "%",
                          ui::L("Pulls the 3D camera back in widescreen to show more of the scene."));

    section_header(ui::L("GRAPHICS CARD"));
    struct ApiOption {
        const char *value;
        std::string label;
    };
    std::vector<ApiOption> apis = {{"auto", ui::L("Auto")}};
#ifdef _WIN32
    apis.push_back({"d3d11", "Direct3D 11"});
#endif
#ifdef __APPLE__
    apis.push_back({"metal", "Metal"});
#endif
    apis.push_back({"vulkan", "Vulkan"});
    apis.push_back({"opengl", "OpenGL"});
    int api_idx = 0;
    std::vector<std::string> api_labels;
    for (size_t i = 0; i < apis.size(); ++i) {
        api_labels.push_back(apis[i].label);
        if (s.video_api == apis[i].value) api_idx = int(i);
    }
    std::string api_hint = ui::L("Graphics API used when the game starts; Auto picks Vulkan or Metal when available. Takes effect on restart.");
    if (!g_st.active_renderer.empty()) api_hint += std::string(" ") + ui::L("In use: ") + g_st.active_renderer;
    if (choice_row("disp_api", ui::L("Renderer"), api_idx, api_labels, api_hint.c_str())) {
        s.video_api = apis[size_t(api_idx)].value;
        s.gpu_renderer = (s.video_api != "opengl" && s.video_api != "d3d11");
        changed = true;
    }

    if (changed) {
        if (g_st.cb.on_display_changed) g_st.cb.on_display_changed();
        else s.save();
    }
}

void draw_sound_page() {
    Settings &s = settings();
    bool changed = false;

    section_header(ui::L("SOUND"), true);

    changed |= slider_row("snd_vol", ui::L("Volume"), s.volume, 0, 100, 5, "%",
                          s.mute ? ui::L("The sound is muted.") : ui::L("The game's volume, from 0 (silent) to 100."),
                          s.mute);
    changed |= toggle_row("snd_mute", ui::L("Mute"), s.mute, ui::L("No sound at all; the volume stays as it is."));
    changed |= toggle_row("snd_bg", ui::L("Mute when unfocused"), s.mute_in_background,
                          ui::L("No sound while another window is active."));
    changed |= toggle_row("snd_mono", ui::L("Mono audio"), s.mono,
                          ui::L("Mixes left and right sound channels into mono."));

    int lat_idx = std::clamp(s.audio_latency, 0, 2);
    if (choice_row("snd_lat", ui::L("Audio buffering"), lat_idx, {ui::L("Low"), ui::L("Normal"), ui::L("High")},
                   ui::L("Audio buffer size: choose High if you hear crackles on a busy PC."))) {
        s.audio_latency = lat_idx;
        changed = true;
    }

    if (changed) {
        s.save();
        if (g_st.cb.on_audio_changed) g_st.cb.on_audio_changed();
    }
}

void apply_captured_binding(std::vector<int> &list, int code, bool append) {
    if (!append) {
        list = {code};
        return;
    }
    if (std::find(list.begin(), list.end(), code) == list.end()) list.push_back(code);
}

void draw_binding_row(const char *id, const char *label, bool is_shortcut, int index, bool is_pad,
                      const char *hint = nullptr) {
    Settings &s = settings();
    const float avail = ImGui::GetContentRegionAvail().x;
    const ImVec2 start = ImGui::GetCursorScreenPos();

    const bool waiting = g_st.capturing && g_st.capture_gamepad == is_pad &&
                         g_st.capture_shortcut == is_shortcut && g_st.capture_index == index;
    const std::string text = waiting
                                 ? ui::L("Press a key…")
                                 : (is_pad ? format_pad_list(is_shortcut ? s.shortcut_pad[index] : s.pad_list[index])
                                           : format_key_list(is_shortcut ? s.shortcut_keys[index] : s.key_list[index]));

    const float clear_w = U(82.0f);
    const float add_w = U(34.0f);
    const float bind_w = U(176.0f);
    const float ctrl_total_w = clear_w + add_w + bind_w + U(24.0f);
    const float text_w = avail - ctrl_total_w - U(16.0f);
    const float text_bottom = draw_row_text(start, avail, text_w, label, hint);

    const float y = start.y + U(10.0f);
    const float clear_x = start.x + avail - clear_w - U(8.0f);
    const float add_x = clear_x - add_w - U(8.0f);
    const float bind_x = add_x - bind_w - U(8.0f);

    ImGui::SetCursorScreenPos(ImVec2(bind_x, y));
    if (slanted_button(id, text.c_str(), nullptr, bind_w, 32.0f,
                       (waiting && !g_st.capture_append) ? Tone::On : Tone::Glass)) {
        g_st.capturing = true;
        g_st.capture_gamepad = is_pad;
        g_st.capture_shortcut = is_shortcut;
        g_st.capture_append = false;
        g_st.capture_index = index;
        if (!is_shortcut && index >= 0 && index < CONTROL_COUNT) g_st.diagram_selected = index;
    }

    ImGui::SetCursorScreenPos(ImVec2(add_x, y));
    if (slanted_button((std::string(id) + "_add").c_str(), "+", nullptr, add_w, 32.0f,
                       (waiting && g_st.capture_append) ? Tone::On : Tone::Glass)) {
        g_st.capturing = true;
        g_st.capture_gamepad = is_pad;
        g_st.capture_shortcut = is_shortcut;
        g_st.capture_append = true;
        g_st.capture_index = index;
        if (!is_shortcut && index >= 0 && index < CONTROL_COUNT) g_st.diagram_selected = index;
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

    const float next_y = std::max(text_bottom, y + U(32.0f)) + U(10.0f);
    ImGui::SetCursorScreenPos(ImVec2(start.x, next_y));
    ImGui::Dummy(ImVec2(1, 0));
}

void fill_rect_vgrad(ImDrawList *dl, ImVec2 lo, ImVec2 hi, ImU32 top_col, ImU32 bot_col, float r = 0.0f,
                     ImDrawFlags flags = ImDrawFlags_RoundCornersAll) {
    const int first = dl->VtxBuffer.Size;
    dl->AddRectFilled(lo, hi, top_col, r, flags);
    if (top_col != bot_col && first < dl->VtxBuffer.Size) {
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, lo, ImVec2(lo.x, hi.y),
                                                      top_col, bot_col);
    }
}

void fill_circle_vgrad(ImDrawList *dl, ImVec2 c, float r, ImU32 top_col, ImU32 bot_col, int segs = 28) {
    const int first = dl->VtxBuffer.Size;
    dl->AddCircleFilled(c, r, top_col, segs);
    if (top_col != bot_col && first < dl->VtxBuffer.Size) {
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size,
                                                      ImVec2(c.x, c.y - r), ImVec2(c.x, c.y + r), top_col, bot_col);
    }
}

float diagram_font_px(const ImFont *font, float canonical_px, float scale) {
    return std::max(9.0f, canonical_px * scale) * line_per_em(font);
}

bool has_arrow_utf8(const char *text) { return text && std::strstr(text, "\xE2\x86") != nullptr; }

std::string short_key_label(int scancode) {
    switch (scancode) {
    case SDL_SCANCODE_UP: return "\xE2\x86\x91";    // ↑
    case SDL_SCANCODE_DOWN: return "\xE2\x86\x93";  // ↓
    case SDL_SCANCODE_LEFT: return "\xE2\x86\x90";  // ←
    case SDL_SCANCODE_RIGHT: return "\xE2\x86\x92"; // →
    case SDL_SCANCODE_RETURN:
    case SDL_SCANCODE_KP_ENTER: return "Enter";
    case SDL_SCANCODE_BACKSPACE: return "Bksp";
    case SDL_SCANCODE_LSHIFT: return "LShift";
    case SDL_SCANCODE_RSHIFT: return "RShift";
    case SDL_SCANCODE_LCTRL: return "LCtrl";
    case SDL_SCANCODE_RCTRL: return "RCtrl";
    case SDL_SCANCODE_LALT: return "LAlt";
    case SDL_SCANCODE_RALT: return "RAlt";
    case SDL_SCANCODE_ESCAPE: return "Esc";
    case SDL_SCANCODE_SPACE: return "Space";
    case SDL_SCANCODE_TAB: return "Tab";
    default: return key_display_name(scancode);
    }
}

const char *diagram_badge_label(int control) {
    switch (control) {
    case C_ZL: return "ZL";
    case C_L: return "L";
    case C_ZR: return "ZR";
    case C_R: return "R";
    case C_X: return "X";
    case C_A: return "A";
    case C_B: return "B";
    case C_Y: return "Y";
    case C_START: return ui::L("Start");
    case C_SELECT: return ui::L("Select");
    case C_UP: return ui::L("Up");
    case C_DOWN: return ui::L("Down");
    case C_LEFT: return ui::L("Left");
    case C_RIGHT: return ui::L("Right");
    case C_CIRCLE_UP: return "C \xE2\x86\x91";
    case C_CIRCLE_DOWN: return "C \xE2\x86\x93";
    case C_CIRCLE_LEFT: return "C \xE2\x86\x90";
    case C_CIRCLE_RIGHT: return "C \xE2\x86\x92";
    default: return "";
    }
}

// Truncates a UTF-8 string cleanly so its rendered width fits within `max_w`.
std::string fit_utf8_text(ImFont *font, float px, const std::string &src, float max_w) {
    if (font->CalcTextSizeA(px, FLT_MAX, 0.0f, src.c_str()).x <= max_w) return src;
    static const char *kEllipsis = "\xE2\x80\xA6";
    const float ell_w = font->CalcTextSizeA(px, FLT_MAX, 0.0f, kEllipsis).x;
    if (max_w <= ell_w) return kEllipsis;
    size_t best = 0;
    size_t i = 0;
    while (i < src.size()) {
        const unsigned char c = static_cast<unsigned char>(src[i]);
        size_t adv = (c < 0x80) ? 1 : ((c & 0xE0) == 0xC0 ? 2 : ((c & 0xF0) == 0xE0 ? 3 : 4));
        if (i + adv > src.size()) adv = src.size() - i;
        std::string cand = src.substr(0, i + adv) + kEllipsis;
        if (font->CalcTextSizeA(px, FLT_MAX, 0.0f, cand.c_str()).x > max_w) break;
        i += adv;
        best = i;
    }
    return best > 0 ? (src.substr(0, best) + kEllipsis) : std::string(kEllipsis);
}

// Draws centered multi-line text inside a horizontal band [cx - max_w/2, cx + max_w/2].
// Returns total height consumed.
float draw_centered_wrapped(ImDrawList *dl, ImFont *font, float px, float cx, float top_y, float max_w, ImU32 col,
                            const char *text, bool dry_run = false) {
    if (!text || !*text || max_w <= 4.0f) return 0.0f;
    const std::string s(text);
    // Word-wrap on ASCII spaces when available; fall back to ImGui wrap for CJK strings without spaces.
    if (s.find(' ') == std::string::npos) {
        const ImVec2 ts = font->CalcTextSizeA(px, FLT_MAX, max_w, text);
        if (!dry_run) {
            const float x = (ts.x < max_w) ? (cx - ts.x * 0.5f) : (cx - max_w * 0.5f);
            dl->AddText(font, px, ImVec2(x, top_y), col, text, nullptr, max_w);
        }
        return ts.y;
    }
    std::vector<std::string> lines;
    std::string cur;
    size_t pos = 0;
    while (pos < s.size()) {
        size_t sp = s.find(' ', pos);
        if (sp == std::string::npos) sp = s.size();
        std::string word = s.substr(pos, sp - pos);
        std::string cand = cur.empty() ? word : (cur + " " + word);
        if (!cur.empty() && font->CalcTextSizeA(px, FLT_MAX, 0.0f, cand.c_str()).x > max_w) {
            lines.push_back(cur);
            cur = word;
        } else {
            cur = std::move(cand);
        }
        pos = (sp < s.size()) ? (sp + 1) : s.size();
    }
    if (!cur.empty()) lines.push_back(cur);
    const float line_h = font->CalcTextSizeA(px, FLT_MAX, 0.0f, "Ag").y;
    const float step = line_h * 1.08f;
    float y = top_y;
    for (size_t i = 0; i < lines.size(); ++i) {
        const ImVec2 ts = font->CalcTextSizeA(px, FLT_MAX, 0.0f, lines[i].c_str());
        if (!dry_run) {
            dl->AddText(font, px, ImVec2(cx - ts.x * 0.5f, y), col, lines[i].c_str());
        }
        y += (i + 1 < lines.size()) ? step : line_h;
    }
    return y - top_y;
}

// Draws a rounded keyboard keycap centered vertically on `cy` and anchored at left (`right_align=false`)
// or right (`right_align=true`).
void draw_keycap_scaled(ImDrawList *dl, float anchor_x, float cy, float max_w, float h, float scale,
                        const std::string &raw_label, bool right_align) {
    ImFont *font = has_arrow_utf8(raw_label.c_str()) ? g_st.fonts.label : g_st.fonts.bold;
    const float px = diagram_font_px(font, 14.5f, scale);
    const float pad = 9.0f * scale;
    const std::string label = fit_utf8_text(font, px, raw_label, std::max(8.0f, max_w - pad * 2.0f));
    const ImVec2 ts = font->CalcTextSizeA(px, FLT_MAX, 0.0f, label.c_str());
    const float w = std::clamp(ts.x + pad * 2.0f, h * 1.05f, max_w);
    const float x0 = right_align ? (anchor_x - w) : anchor_x;
    const ImVec2 lo(x0, cy - h * 0.5f);
    const ImVec2 hi(x0 + w, cy + h * 0.5f);
    const float r = std::max(2.5f, 4.0f * scale);
    fill_rect_vgrad(dl, lo, hi, rgba(28, 46, 92), rgba(16, 28, 60), r);
    dl->AddRect(lo, hi, rgba(78, 114, 186, 0.72f), r, 0, std::max(1.0f, 1.3f * scale));
    dl->AddLine(ImVec2(lo.x + r * 0.6f, hi.y - 1.0f), ImVec2(hi.x - r * 0.6f, hi.y - 1.0f), rgba(6, 12, 30),
                std::max(1.5f, 2.2f * scale));
    dl->AddText(font, px, ImVec2(lo.x + (w - ts.x) * 0.5f, cy - ts.y * 0.5f - 0.5f * scale), kSkInk, label.c_str());
}

void draw_pad_pill_scaled(ImDrawList *dl, float anchor_x, float cy, float max_w, float h, float scale,
                          const char *text, bool right_align) {
    ImFont *font = g_st.fonts.heavy;
    const float px = diagram_font_px(font, 13.0f, scale);
    const float pad = 8.0f * scale;
    const std::string fitted = fit_utf8_text(font, px, text, std::max(8.0f, max_w - pad * 2.0f));
    const ImVec2 ts = font->CalcTextSizeA(px, FLT_MAX, 0.0f, fitted.c_str());
    const float w = std::clamp(ts.x + pad * 2.0f, h * 1.25f, max_w);
    const float x0 = right_align ? (anchor_x - w) : anchor_x;
    const ImVec2 lo(x0, cy - h * 0.5f);
    const ImVec2 hi(x0 + w, cy + h * 0.5f);
    const float r = std::max(3.0f, 5.0f * scale);
    dl->AddRectFilled(lo, hi, rgba(17, 24, 46), r);
    dl->AddRect(lo, hi, rgba(255, 255, 255, 0.34f), r, 0, std::max(1.0f, 1.3f * scale));
    dl->AddText(font, px, ImVec2(lo.x + (w - ts.x) * 0.5f, cy - ts.y * 0.5f), IM_COL32_WHITE, fitted.c_str());
}

// Draws a colored controller icon matching the launcher's Glyph.tsx (Xbox / PlayStation / Nintendo).
void draw_pad_glyph_scaled(ImDrawList *dl, float anchor_x, float cy, float max_w, float sz, float scale,
                           int code, PadFamily fam, bool right_align) {
    const float cx = right_align ? (anchor_x - sz * 0.5f) : (anchor_x + sz * 0.5f);
    const ImVec2 c(cx, cy);
    const float r = sz * 0.48f;
    const float sw = std::max(1.1f, sz * 0.085f);

    // 1. Face buttons (South / East / West / North)
    int face = -1;
    if (code == SDL_GAMEPAD_BUTTON_SOUTH) face = 0;
    else if (code == SDL_GAMEPAD_BUTTON_EAST) face = 1;
    else if (code == SDL_GAMEPAD_BUTTON_WEST) face = 2;
    else if (code == SDL_GAMEPAD_BUTTON_NORTH) face = 3;
    if (face >= 0) {
        const ImU32 body = (fam == PadFamily::Nintendo) ? rgba(42, 47, 61) : rgba(17, 24, 46);
        dl->AddCircleFilled(c, r, body, 24);
        dl->AddCircle(c, r, rgba(255, 255, 255, 0.26f), 24, std::max(1.0f, sz * 0.055f));
        if (fam == PadFamily::PlayStation) {
            const float a = r * 0.38f;
            if (face == 0) {
                dl->AddLine(ImVec2(c.x - a, c.y - a), ImVec2(c.x + a, c.y + a), rgba(143, 178, 255), sw);
                dl->AddLine(ImVec2(c.x + a, c.y - a), ImVec2(c.x - a, c.y + a), rgba(143, 178, 255), sw);
            } else if (face == 1) {
                dl->AddCircle(c, r * 0.44f, rgba(255, 107, 107), 18, sw);
            } else if (face == 2) {
                dl->AddRect(ImVec2(c.x - a, c.y - a), ImVec2(c.x + a, c.y + a), rgba(242, 143, 208), 1.0f, 0, sw);
            } else {
                dl->AddTriangle(ImVec2(c.x, c.y - r * 0.46f), ImVec2(c.x + r * 0.48f, c.y + r * 0.36f),
                                ImVec2(c.x - r * 0.48f, c.y + r * 0.36f), rgba(79, 209, 165), sw);
            }
            return;
        }
        static const char *const kXboxLetters[4] = {"A", "B", "X", "Y"};
        static const char *const kNinLetters[4] = {"B", "A", "Y", "X"};
        static const ImU32 kXboxCols[4] = {rgba(95, 211, 95), rgba(255, 90, 90), rgba(79, 163, 255), rgba(255, 204, 51)};
        const char *letter = (fam == PadFamily::Nintendo) ? kNinLetters[face] : kXboxLetters[face];
        const ImU32 col = (fam == PadFamily::Nintendo) ? IM_COL32_WHITE : kXboxCols[face];
        const float px = std::max(9.0f, sz * 0.56f) * line_per_em(g_st.fonts.heavy);
        const ImVec2 ts = g_st.fonts.heavy->CalcTextSizeA(px, FLT_MAX, 0.0f, letter);
        dl->AddText(g_st.fonts.heavy, px, ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f), col, letter);
        return;
    }

    // 2. D-Pad directions
    int dpad = -1;
    if (code == SDL_GAMEPAD_BUTTON_DPAD_UP) dpad = 0;
    else if (code == SDL_GAMEPAD_BUTTON_DPAD_DOWN) dpad = 1;
    else if (code == SDL_GAMEPAD_BUTTON_DPAD_LEFT) dpad = 2;
    else if (code == SDL_GAMEPAD_BUTTON_DPAD_RIGHT) dpad = 3;
    if (dpad >= 0) {
        const float k = sz / 22.0f;
        auto p = [&](float x, float y) { return ImVec2(c.x + (x - 11.0f) * k, c.y + (y - 11.0f) * k); };
        const ImVec2 cross[12] = {p(8, 1.5f),  p(14, 1.5f), p(14, 8),    p(20.5f, 8), p(20.5f, 14), p(14, 14),
                                  p(14, 20.5f), p(8, 20.5f), p(8, 14),    p(1.5f, 14), p(1.5f, 8),   p(8, 8)};
        dl->AddConcavePolyFilled(cross, 12, rgba(17, 24, 46));
        if (dpad == 0) dl->AddRectFilled(p(8, 1.5f), p(14, 8), kBlue);
        else if (dpad == 1) dl->AddRectFilled(p(8, 14), p(14, 20.5f), kBlue);
        else if (dpad == 2) dl->AddRectFilled(p(1.5f, 8), p(8, 14), kBlue);
        else dl->AddRectFilled(p(14, 8), p(20.5f, 14), kBlue);
        dl->AddPolyline(cross, 12, rgba(255, 255, 255, 0.34f), ImDrawFlags_Closed, std::max(1.0f, 1.1f * k));
        if (dpad == 0) dl->AddTriangleFilled(p(11, 3.6f), p(13.4f, 6.6f), p(8.6f, 6.6f), IM_COL32_WHITE);
        else if (dpad == 1) dl->AddTriangleFilled(p(11, 18.4f), p(8.6f, 15.4f), p(13.4f, 15.4f), IM_COL32_WHITE);
        else if (dpad == 2) dl->AddTriangleFilled(p(3.6f, 11), p(6.6f, 8.6f), p(6.6f, 13.4f), IM_COL32_WHITE);
        else dl->AddTriangleFilled(p(18.4f, 11), p(15.4f, 13.4f), p(15.4f, 8.6f), IM_COL32_WHITE);
        return;
    }

    // 3. Analog sticks (L/R axes or clicks)
    const char *stick_side = nullptr;
    int stick_dir = -1; // -1 click, 0 up, 1 down, 2 left, 3 right
    if (code == SDL_GAMEPAD_BUTTON_LEFT_STICK) stick_side = "L";
    else if (code == SDL_GAMEPAD_BUTTON_RIGHT_STICK) stick_side = "R";
    else if (code == PAD_LEFTY_NEG) { stick_side = "L"; stick_dir = 0; }
    else if (code == PAD_LEFTY_POS) { stick_side = "L"; stick_dir = 1; }
    else if (code == PAD_LEFTX_NEG) { stick_side = "L"; stick_dir = 2; }
    else if (code == PAD_LEFTX_POS) { stick_side = "L"; stick_dir = 3; }
    else if (code == PAD_RIGHTY_NEG) { stick_side = "R"; stick_dir = 0; }
    else if (code == PAD_RIGHTY_POS) { stick_side = "R"; stick_dir = 1; }
    else if (code == PAD_RIGHTX_NEG) { stick_side = "R"; stick_dir = 2; }
    else if (code == PAD_RIGHTX_POS) { stick_side = "R"; stick_dir = 3; }
    if (stick_side) {
        const float k = sz / 22.0f;
        auto p = [&](float x, float y) { return ImVec2(c.x + (x - 11.0f) * k, c.y + (y - 11.0f) * k); };
        dl->AddCircleFilled(c, r, rgba(17, 24, 46), 24);
        dl->AddCircle(c, r, rgba(255, 255, 255, 0.24f), 24, std::max(1.0f, 1.1f * k));
        dl->AddCircleFilled(c, 5.6f * k, stick_dir < 0 ? kBlue : rgba(29, 38, 64), 20);
        dl->AddCircle(c, 5.6f * k, rgba(255, 255, 255, 0.36f), 20, std::max(1.0f, k));
        const float px = std::max(8.0f, 7.8f * k) * line_per_em(g_st.fonts.heavy);
        const ImVec2 ts = g_st.fonts.heavy->CalcTextSizeA(px, FLT_MAX, 0.0f, stick_side);
        dl->AddText(g_st.fonts.heavy, px, ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f), IM_COL32_WHITE, stick_side);
        if (stick_dir == 0) dl->AddTriangleFilled(p(11, 2.0f), p(13.6f, 5.2f), p(8.4f, 5.2f), kCyan);
        else if (stick_dir == 1) dl->AddTriangleFilled(p(11, 20.0f), p(8.4f, 16.8f), p(13.6f, 16.8f), kCyan);
        else if (stick_dir == 2) dl->AddTriangleFilled(p(2.0f, 11), p(5.2f, 8.4f), p(5.2f, 13.6f), kCyan);
        else if (stick_dir == 3) dl->AddTriangleFilled(p(20.0f, 11), p(16.8f, 13.6f), p(16.8f, 8.4f), kCyan);
        return;
    }

    // 4. Shoulders / Triggers
    auto pick = [&](const char *x, const char *p, const char *n) {
        return fam == PadFamily::PlayStation ? p : (fam == PadFamily::Nintendo ? n : x);
    };
    const float pill_h = sz * 0.86f;
    if (code == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER) {
        draw_pad_pill_scaled(dl, anchor_x, cy, max_w, pill_h, scale, pick("LB", "L1", "L"), right_align);
        return;
    }
    if (code == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER) {
        draw_pad_pill_scaled(dl, anchor_x, cy, max_w, pill_h, scale, pick("RB", "R1", "R"), right_align);
        return;
    }
    if (code == PAD_LEFT_TRIGGER) {
        draw_pad_pill_scaled(dl, anchor_x, cy, max_w, pill_h, scale, pick("LT", "L2", "ZL"), right_align);
        return;
    }
    if (code == PAD_RIGHT_TRIGGER) {
        draw_pad_pill_scaled(dl, anchor_x, cy, max_w, pill_h, scale, pick("RT", "R2", "ZR"), right_align);
        return;
    }

    // 5. System buttons (Start / Back / Guide)
    if (code == SDL_GAMEPAD_BUTTON_START || code == SDL_GAMEPAD_BUTTON_BACK || code == SDL_GAMEPAD_BUTTON_GUIDE) {
        if (fam == PadFamily::PlayStation) {
            const char *lbl = (code == SDL_GAMEPAD_BUTTON_START) ? "OPT" : (code == SDL_GAMEPAD_BUTTON_BACK ? "SHR" : "PS");
            draw_pad_pill_scaled(dl, anchor_x, cy, max_w, pill_h, scale, lbl, right_align);
            return;
        }
        const ImU32 body = (fam == PadFamily::Nintendo) ? rgba(42, 47, 61) : rgba(17, 24, 46);
        dl->AddCircleFilled(c, r, body, 24);
        dl->AddCircle(c, r, rgba(255, 255, 255, 0.26f), 24, std::max(1.0f, sz * 0.055f));
        const float a = r * 0.42f;
        if (fam == PadFamily::Nintendo) {
            if (code == SDL_GAMEPAD_BUTTON_START) {
                dl->AddLine(ImVec2(c.x - a, c.y), ImVec2(c.x + a, c.y), IM_COL32_WHITE, sw);
                dl->AddLine(ImVec2(c.x, c.y - a), ImVec2(c.x, c.y + a), IM_COL32_WHITE, sw);
            } else if (code == SDL_GAMEPAD_BUTTON_BACK) {
                dl->AddLine(ImVec2(c.x - a, c.y), ImVec2(c.x + a, c.y), IM_COL32_WHITE, sw);
            } else {
                dl->AddTriangle(ImVec2(c.x, c.y - a), ImVec2(c.x + a, c.y), ImVec2(c.x - a, c.y), IM_COL32_WHITE, sw * 0.85f);
                dl->AddRect(ImVec2(c.x - a * 0.65f, c.y), ImVec2(c.x + a * 0.65f, c.y + a * 0.85f), IM_COL32_WHITE, 0, 0,
                            sw * 0.85f);
            }
            return;
        }
        // Xbox Menu / View / Guide
        if (code == SDL_GAMEPAD_BUTTON_START) {
            dl->AddLine(ImVec2(c.x - a, c.y - a * 0.65f), ImVec2(c.x + a, c.y - a * 0.65f), IM_COL32_WHITE, sw * 0.85f);
            dl->AddLine(ImVec2(c.x - a, c.y), ImVec2(c.x + a, c.y), IM_COL32_WHITE, sw * 0.85f);
            dl->AddLine(ImVec2(c.x - a, c.y + a * 0.65f), ImVec2(c.x + a, c.y + a * 0.65f), IM_COL32_WHITE, sw * 0.85f);
        } else if (code == SDL_GAMEPAD_BUTTON_BACK) {
            dl->AddRect(ImVec2(c.x - a * 0.95f, c.y - a * 0.95f), ImVec2(c.x + a * 0.25f, c.y + a * 0.25f),
                        IM_COL32_WHITE, 1.0f, 0, sw * 0.8f);
            dl->AddRect(ImVec2(c.x - a * 0.25f, c.y - a * 0.25f), ImVec2(c.x + a * 0.95f, c.y + a * 0.95f),
                        IM_COL32_WHITE, 1.0f, 0, sw * 0.8f);
        } else {
            dl->AddCircle(c, r * 0.46f, rgba(95, 211, 95), 18, sw);
        }
        return;
    }

    draw_pad_pill_scaled(dl, anchor_x, cy, max_w, pill_h, scale, pad_label_for_family(code, fam).c_str(), right_align);
}

// Draws the interactive Nintendo 3DS console diagram right above the Controls binding rows.
// Automatically hidden when panel width < U(kDiagramMinWidthCss) so narrow layouts never overflow.
void draw_3ds_diagram(bool is_pad) {
    Settings &s = settings();
    const float avail = ImGui::GetContentRegionAvail().x;
    const ImVec2 start = ImGui::GetCursorScreenPos();
    const DiagramLayout lay = calc_3ds_diagram_layout(start.x, start.y + U(4.0f), avail, g_u);
    if (!lay.visible) return;

    const float sc = lay.scale;
    const PadFamily fam = active_pad_family();
    const double now = ImGui::GetTime();
    const float pulse = 0.55f + 0.45f * float(std::sin(now * 5.0));

    // Step 1: Register interactive hitboxes FIRST so hover/focus/click update with 0-frame lag.
    // Pass 1a: Shell hotspots (mouse hover/click only — excluded from keyboard/gamepad nav so there
    // are no 18 duplicate invisible tab stops on top of the callout badges).
    int hovered_ctrl = -1;
    int focused_badge_ctrl = -1;
    int clicked_ctrl = -1;
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    for (int i = 0; i < CONTROL_COUNT; ++i) {
        const DiagramCallout &c = lay.callouts[i];
        char id_hot[32];
        std::snprintf(id_hot, sizeof id_hot, "##3ds_hot_%d", c.control);
        ImGui::SetCursorScreenPos(ImVec2(c.hotspot.x, c.hotspot.y));
        if (ImGui::InvisibleButton(id_hot, ImVec2(c.hotspot.w, c.hotspot.h))) {
            clicked_ctrl = c.control;
        }
        if (ImGui::IsItemHovered()) hovered_ctrl = c.control;
    }
    ImGui::PopItemFlag();

    // Pass 1b: Callout badges (mouse clickable AND keyboard/gamepad focusable in column order)
    for (int i = 0; i < CONTROL_COUNT; ++i) {
        const DiagramCallout &c = lay.callouts[i];
        char id_lbl[32];
        std::snprintf(id_lbl, sizeof id_lbl, "##3ds_lbl_%d", c.control);
        ImGui::SetCursorScreenPos(ImVec2(c.badge.x, c.badge.y));
        if (ImGui::InvisibleButton(id_lbl, ImVec2(c.badge.w, c.badge.h), kNavButton)) {
            clicked_ctrl = c.control;
        }
        if (ImGui::IsItemHovered()) hovered_ctrl = c.control;
        if (nav_focused()) {
            focused_badge_ctrl = c.control;
            g_st.diagram_selected = c.control;
        }
    }

    if (clicked_ctrl >= 0) {
        g_st.diagram_selected = clicked_ctrl;
        g_st.capturing = true;
        g_st.capture_gamepad = is_pad;
        g_st.capture_shortcut = false;
        g_st.capture_append = false;
        g_st.capture_index = clicked_ctrl;
    }

    const int waiting_ctrl =
        (g_st.capturing && !g_st.capture_shortcut && g_st.capture_gamepad == is_pad &&
         g_st.capture_index >= 0 && g_st.capture_index < CONTROL_COUNT)
            ? g_st.capture_index
            : -1;
    const int selected_ctrl =
        (g_st.diagram_selected >= 0 && g_st.diagram_selected < CONTROL_COUNT) ? g_st.diagram_selected : C_A;

    enum class SpotState { Normal, Hovered, Selected, Waiting };
    auto state_of = [&](int ctrl) -> SpotState {
        if (ctrl == waiting_ctrl) return SpotState::Waiting;
        if (ctrl == hovered_ctrl) return SpotState::Hovered;
        if (ctrl == selected_ctrl) return SpotState::Selected;
        return SpotState::Normal;
    };

    ImDrawList *dl = ImGui::GetWindowDrawList();
    auto v2 = [](const DiagramPoint &p) { return ImVec2(p.x, p.y); };
    auto lo_of = [](const DiagramRect &r) { return ImVec2(r.x, r.y); };
    auto hi_of = [](const DiagramRect &r) { return ImVec2(r.right(), r.bottom()); };

    // Step 2: Console shell (navy glass clamshell matching ds.svg + Binder.tsx)
    auto draw_drop_shadow = [&](const DiagramRect &r, float rad) {
        for (int k = 3; k >= 1; --k) {
            const float exp = float(k) * 3.0f * sc;
            const float dy = float(k) * 3.5f * sc;
            dl->AddRectFilled(ImVec2(r.x - exp * 0.35f, r.y + dy),
                              ImVec2(r.right() + exp * 0.35f, r.bottom() + dy + exp * 0.45f),
                              rgba(0, 0, 0, 0.14f), rad + exp * 0.3f);
        }
    };

    // 2a. Top lid
    const float shell_r = 26.0f * sc;
    draw_drop_shadow(lay.lid, shell_r);
    fill_rect_vgrad(dl, lo_of(lay.lid), hi_of(lay.lid), rgba(44, 55, 84), rgba(17, 24, 41), shell_r);
    // Subtle top gloss sheen clipped to lid
    dl->PushClipRect(lo_of(lay.lid), ImVec2(lay.lid.right(), lay.lid.y + lay.lid.h * 0.36f), true);
    fill_rect_vgrad(dl, lo_of(lay.lid), ImVec2(lay.lid.right(), lay.lid.y + lay.lid.h * 0.36f),
                    rgba(255, 255, 255, 0.13f), rgba(255, 255, 255, 0.0f), shell_r, ImDrawFlags_RoundCornersTop);
    dl->PopClipRect();
    dl->AddRect(lo_of(lay.lid), hi_of(lay.lid), rgba(135, 198, 255, 0.42f), shell_r, 0, std::max(1.0f, 1.5f * sc));

    // Top screen glossy black bezel + webcam + speakers + 3D depth slider accent
    const float bezel_r = 10.0f * sc;
    dl->AddRectFilled(lo_of(lay.top_bezel), hi_of(lay.top_bezel), rgba(7, 11, 22), bezel_r);
    dl->AddRect(lo_of(lay.top_bezel), hi_of(lay.top_bezel), rgba(255, 255, 255, 0.09f), bezel_r, 0, 1.0f);

    // Camera lens centered above top screen
    const ImVec2 cam(lay.top_screen.cx(), (lay.top_bezel.y + lay.top_screen.y) * 0.5f);
    dl->AddCircleFilled(cam, 3.6f * sc, rgba(16, 24, 44), 16);
    dl->AddCircleFilled(cam, 1.8f * sc, rgba(58, 208, 255, 0.35f), 12);

    // Speaker dot clusters (left & right of top bezel, matching ds.svg)
    auto draw_speakers = [&](float center_x) {
        const float cy_spk = lay.lid.cy();
        const float dx = 8.5f * sc, dy = 9.0f * sc, dot_r = 2.1f * sc;
        const ImU32 hole = rgba(7, 11, 22, 0.92f);
        for (int row = -1; row <= 1; ++row) {
            const float y = cy_spk + float(row) * dy;
            if (row == 0) {
                dl->AddCircleFilled(ImVec2(center_x - dx * 0.5f, y), dot_r, hole, 12);
                dl->AddCircleFilled(ImVec2(center_x + dx * 0.5f, y), dot_r, hole, 12);
            } else {
                dl->AddCircleFilled(ImVec2(center_x - dx, y), dot_r, hole, 12);
                dl->AddCircleFilled(ImVec2(center_x, y), dot_r, hole, 12);
                dl->AddCircleFilled(ImVec2(center_x + dx, y), dot_r, hole, 12);
            }
        }
    };
    draw_speakers((lay.lid.x + lay.top_bezel.x) * 0.5f);
    draw_speakers((lay.top_bezel.right() + lay.lid.right()) * 0.5f);

    // Subtle 3D slider accent on right side of top bezel
    const float sl_x = (lay.top_screen.right() + lay.top_bezel.right()) * 0.5f;
    const float sl_y0 = lay.top_screen.cy() - 22.0f * sc;
    const float sl_y1 = lay.top_screen.cy() + 22.0f * sc;
    dl->AddRectFilled(ImVec2(sl_x - 2.0f * sc, sl_y0), ImVec2(sl_x + 2.0f * sc, sl_y1), rgba(24, 34, 58), 2.0f * sc);
    dl->AddRectFilled(ImVec2(sl_x - 3.6f * sc, sl_y0 + 10.0f * sc), ImVec2(sl_x + 3.6f * sc, sl_y0 + 20.0f * sc),
                      rgba(120, 175, 235, 0.55f), 2.0f * sc);

    // 5:3 Top screen surface
    auto draw_screen_surface = [&](const DiagramRect &scr, bool is_top) {
        const ImVec2 slo = lo_of(scr), shi = hi_of(scr);
        const float sr = 2.5f * sc;
        fill_rect_vgrad(dl, slo, shi, rgba(11, 34, 87), rgba(5, 16, 46), sr);
        dl->PushClipRect(slo, shi, true);
        // Subtle cyan center glow
        dl->AddCircleFilled(ImVec2(scr.cx(), scr.y + scr.h * 0.42f), scr.w * 0.52f, rgba(58, 208, 255, 0.09f), 32);
        // Faint diagonal scanlines matching ds.svg
        const float step = std::max(8.0f, 14.0f * sc);
        for (float x = slo.x - scr.h; x < shi.x + scr.h; x += step) {
            dl->AddLine(ImVec2(x, shi.y), ImVec2(x + scr.h * 0.55f, slo.y), rgba(255, 255, 255, 0.032f), 1.5f);
        }
        // Signature IE Recomp accent bar
        if (is_top) {
            const float bar_w = scr.w * 0.56f;
            const float bar_h = std::max(2.0f, 4.5f * sc);
            const ImVec2 bar[4] = {slo, ImVec2(slo.x + bar_w, slo.y), ImVec2(slo.x + bar_w - bar_h * 2.0f, slo.y + bar_h),
                                   ImVec2(slo.x, slo.y + bar_h)};
            dl->AddConvexPolyFilled(bar, 4, rgba(58, 208, 255, 0.62f));
        } else {
            const float bar_w = scr.w * 0.48f;
            const float bar_h = std::max(2.0f, 4.5f * sc);
            const ImVec2 bar[4] = {ImVec2(shi.x - bar_w + bar_h * 2.0f, shi.y - bar_h), ImVec2(shi.x, shi.y - bar_h),
                                   shi, ImVec2(shi.x - bar_w, shi.y)};
            dl->AddConvexPolyFilled(bar, 4, rgba(42, 107, 255, 0.65f));
        }
        dl->PopClipRect();
        dl->AddRect(slo, shi, rgba(120, 190, 255, 0.20f), sr, 0, 1.0f);
    };
    draw_screen_surface(lay.top_screen, true);

    // Top screen content: active device (Keyboard / Controller) + mode subtitle
    {
        const DiagramRect &ts = lay.top_screen;
        dl->PushClipRect(lo_of(ts), hi_of(ts), true);
        const char *dev_title = is_pad ? ui::L("Controller") : ui::L("Keyboard");
        const std::string dev_sub =
            is_pad ? std::string(fam == PadFamily::PlayStation ? "PlayStation" : (fam == PadFamily::Nintendo ? "Nintendo" : "Xbox"))
                   : std::string(s.keys_by_position ? ui::L("Keys by their place") : ui::L("3DS BUTTONS"));
        const float title_px = diagram_font_px(g_st.fonts.heavy, 22.0f, sc);
        const float sub_px = diagram_font_px(g_st.fonts.text, 14.5f, sc);
        const float max_w = ts.w - 22.0f * sc;
        const float h_title = draw_centered_wrapped(dl, g_st.fonts.heavy, title_px, ts.cx(), 0.0f, max_w, IM_COL32_WHITE, dev_title, true);
        const float h_sub = draw_centered_wrapped(dl, g_st.fonts.text, sub_px, ts.cx(), 0.0f, max_w, kSkInk, dev_sub.c_str(), true);
        const float gap = 8.0f * sc;
        const float ico_h = is_pad ? 20.0f * sc : 0.0f;
        const float ico_gap = is_pad ? 8.0f * sc : 0.0f;
        float cur_y = ts.cy() - (ico_h + ico_gap + h_title + gap + h_sub) * 0.5f;
        if (is_pad) {
            draw_icon(dl, "pad", ImVec2(ts.cx(), cur_y + ico_h * 0.5f), ico_h, kCyan, rgba(8, 22, 56));
            cur_y += ico_h + ico_gap;
        }
        draw_centered_wrapped(dl, g_st.fonts.heavy, title_px, ts.cx(), cur_y, max_w, IM_COL32_WHITE, dev_title);
        draw_centered_wrapped(dl, g_st.fonts.text, sub_px, ts.cx(), cur_y + h_title + gap, max_w,
                              rgba(214, 232, 255, 0.80f), dev_sub.c_str());
        dl->PopClipRect();
    }

    // 2b. Shoulder buttons (drawn behind top edge of lower shell, matching ds.svg)
    for (int ctrl : {C_L, C_ZL, C_ZR, C_R}) {
        const DiagramCallout *c = lay.find_callout(ctrl);
        if (!c) continue;
        const SpotState st = state_of(ctrl);
        const ImVec2 slo = lo_of(c->hotspot);
        const ImVec2 shi(c->hotspot.right(), c->hotspot.bottom() + 6.0f * sc);
        const float sr = c->hotspot_radius;
        fill_rect_vgrad(dl, slo, shi, rgba(74, 85, 118), rgba(26, 34, 54), sr, ImDrawFlags_RoundCornersTop);
        dl->AddRect(slo, shi, rgba(0, 0, 0, 0.52f), sr, ImDrawFlags_RoundCornersTop, 1.0f);
        dl->AddLine(ImVec2(slo.x + sr * 0.8f, slo.y + 2.0f * sc), ImVec2(shi.x - sr * 0.8f, slo.y + 2.0f * sc),
                    rgba(255, 255, 255, 0.25f), std::max(1.0f, 1.3f * sc));
        if (st != SpotState::Normal) {
            const ImU32 fill_c = (st == SpotState::Waiting)
                                     ? rgba(255, 211, 77, 0.24f * pulse + 0.10f)
                                     : (st == SpotState::Selected ? rgba(58, 208, 255, 0.24f) : rgba(159, 211, 255, 0.18f));
            const ImU32 rim_c = (st == SpotState::Waiting) ? kYellow : (st == SpotState::Selected ? kCyan : kOnEdge);
            dl->AddRectFilled(lo_of(c->hotspot), hi_of(c->hotspot), fill_c, sr, ImDrawFlags_RoundCornersTop);
            dl->AddRect(lo_of(c->hotspot), hi_of(c->hotspot), rim_c, sr, ImDrawFlags_RoundCornersTop,
                        std::max(1.5f, 2.0f * sc));
        }
        const char *lbl = diagram_badge_label(ctrl);
        const float lpx = diagram_font_px(g_st.fonts.label, 11.2f, sc);
        const ImVec2 lsz = g_st.fonts.label->CalcTextSizeA(lpx, FLT_MAX, 0.0f, lbl);
        const ImU32 lcol = (st == SpotState::Waiting) ? kYellow : (st != SpotState::Normal ? IM_COL32_WHITE : rgba(190, 212, 245, 0.90f));
        const float vis_cy = (c->hotspot.y + lay.base.y) * 0.5f;
        dl->AddText(g_st.fonts.label, lpx, ImVec2(c->hotspot.cx() - lsz.x * 0.5f, vis_cy - lsz.y * 0.5f),
                    lcol, lbl);
    }

    // 2c. Lower half (base)
    draw_drop_shadow(lay.base, shell_r);
    fill_rect_vgrad(dl, lo_of(lay.base), hi_of(lay.base), rgba(38, 48, 75), rgba(15, 21, 37), shell_r);
    dl->PushClipRect(lo_of(lay.base), ImVec2(lay.base.right(), lay.base.y + lay.base.h * 0.22f), true);
    fill_rect_vgrad(dl, lo_of(lay.base), ImVec2(lay.base.right(), lay.base.y + lay.base.h * 0.22f),
                    rgba(255, 255, 255, 0.10f), rgba(255, 255, 255, 0.0f), shell_r, ImDrawFlags_RoundCornersTop);
    dl->PopClipRect();
    dl->AddRect(lo_of(lay.base), hi_of(lay.base), rgba(135, 198, 255, 0.42f), shell_r, 0, std::max(1.0f, 1.5f * sc));

    // Bottom bezel + 4:3 touchscreen surface
    dl->AddRectFilled(lo_of(lay.bottom_bezel), hi_of(lay.bottom_bezel), rgba(7, 11, 22), bezel_r);
    dl->AddRect(lo_of(lay.bottom_bezel), hi_of(lay.bottom_bezel), rgba(255, 255, 255, 0.08f), bezel_r, 0, 1.0f);
    draw_screen_surface(lay.bottom_screen, false);

    // Decorative 3DS base details: HOME pill below bottom screen, power LED bottom-left, stylus slot bottom-right
    {
        const float hx = lay.base.cx();
        const float hy = (lay.bottom_bezel.bottom() + lay.base.bottom()) * 0.5f;
        const ImVec2 hlo(hx - 24.0f * sc, hy - 8.0f * sc);
        const ImVec2 hhi(hx + 24.0f * sc, hy + 8.0f * sc);
        fill_rect_vgrad(dl, hlo, hhi, rgba(46, 56, 84), rgba(20, 27, 46), 7.0f * sc);
        dl->AddRect(hlo, hhi, rgba(255, 255, 255, 0.14f), 7.0f * sc, 0, 1.0f);
        // Tiny house outline inside decorative HOME button
        const float a = 4.0f * sc;
        dl->AddTriangle(ImVec2(hx, hy - a), ImVec2(hx + a * 1.1f, hy), ImVec2(hx - a * 1.1f, hy),
                        rgba(143, 163, 203, 0.6f), 1.0f);
        dl->AddRect(ImVec2(hx - a * 0.65f, hy), ImVec2(hx + a * 0.65f, hy + a * 0.85f), rgba(143, 163, 203, 0.6f), 0, 0, 1.0f);

        // Power LED (bottom-left) & stylus slot (bottom-right)
        const ImVec2 pwr(lay.base.x + 36.0f * sc, lay.base.bottom() - 28.0f * sc);
        dl->AddCircleFilled(pwr, 6.0f * sc, rgba(58, 208, 255, 0.18f), 16);
        dl->AddCircleFilled(pwr, 2.8f * sc, rgba(58, 208, 255, 0.88f), 12);
        const ImVec2 sty_lo(lay.base.right() - 46.0f * sc, lay.base.bottom() - 28.0f * sc);
        const ImVec2 sty_hi(lay.base.right() - 20.0f * sc, lay.base.bottom() - 22.0f * sc);
        dl->AddRectFilled(sty_lo, sty_hi, rgba(5, 8, 15, 0.72f), 3.0f * sc);
    }

    // 2d. Metallic cylindrical hinge bar with mic pinhole & cyan/amber LEDs
    {
        const float hr = 14.0f * sc;
        const ImVec2 hlo = lo_of(lay.hinge), hhi = hi_of(lay.hinge);
        const float hmid = lay.hinge.cy();
        fill_rect_vgrad(dl, hlo, ImVec2(hhi.x, hmid), rgba(14, 19, 34), rgba(74, 85, 118), hr, ImDrawFlags_RoundCornersTop);
        fill_rect_vgrad(dl, ImVec2(hlo.x, hmid), hhi, rgba(64, 75, 108), rgba(10, 15, 28), hr, ImDrawFlags_RoundCornersBottom);
        dl->AddRect(hlo, hhi, rgba(0, 0, 0, 0.55f), hr, 0, 1.0f);
        // Mic hole
        dl->AddCircleFilled(ImVec2(lay.hinge.cx(), hmid), 2.2f * sc, rgba(5, 8, 15), 12);
        // Cyan LED + glow halo
        const ImVec2 led_c(lay.hinge.right() - 34.0f * sc, hmid);
        dl->AddCircleFilled(led_c, 7.5f * sc, rgba(58, 208, 255, 0.22f), 16);
        dl->AddCircleFilled(led_c, 3.0f * sc, kCyan, 14);
        // Amber notification/charge LED
        const ImVec2 led_a(lay.hinge.right() - 18.0f * sc, hmid);
        dl->AddCircleFilled(led_a, 2.8f * sc, rgba(255, 122, 20, 0.65f), 12);
    }

    // Step 3: Interactive controls drawn directly on the 3DS lower shell

    // 3a. Circle Pad (top-left thumbstick)
    {
        const ImVec2 cp = v2(lay.circle_pad_center);
        fill_circle_vgrad(dl, cp, lay.circle_pad_well_r, rgba(10, 15, 28, 0.85f), rgba(30, 39, 64, 0.65f), 32);
        dl->AddCircle(cp, lay.circle_pad_well_r, rgba(255, 255, 255, 0.08f), 32, 1.0f);
        // Thumbstick shadow + matte beveled disc
        dl->AddCircleFilled(ImVec2(cp.x, cp.y + 2.5f * sc), lay.circle_pad_cap_r, rgba(6, 10, 20, 0.75f), 28);
        fill_circle_vgrad(dl, cp, lay.circle_pad_cap_r, rgba(72, 84, 114), rgba(34, 43, 66), 28);
        dl->AddCircle(cp, lay.circle_pad_cap_r, rgba(255, 255, 255, 0.18f), 28, 1.0f);
        dl->AddCircle(cp, lay.circle_pad_cap_r * 0.66f, rgba(10, 15, 28, 0.35f), 24, std::max(1.0f, 1.4f * sc));

        // 4 directional chevrons + active directional hotspot highlights
        const int cdirs[4] = {C_CIRCLE_UP, C_CIRCLE_DOWN, C_CIRCLE_LEFT, C_CIRCLE_RIGHT};
        for (int d = 0; d < 4; ++d) {
            const DiagramCallout *c = lay.find_callout(cdirs[d]);
            if (!c) continue;
            const SpotState st = state_of(cdirs[d]);
            if (st != SpotState::Normal) {
                const ImU32 fill_c = (st == SpotState::Waiting)
                                         ? rgba(255, 211, 77, 0.22f * pulse + 0.08f)
                                         : (st == SpotState::Selected ? rgba(58, 208, 255, 0.22f) : rgba(159, 211, 255, 0.16f));
                const ImU32 rim_c = (st == SpotState::Waiting) ? kYellow : (st == SpotState::Selected ? kCyan : kOnEdge);
                dl->AddRectFilled(lo_of(c->hotspot), hi_of(c->hotspot), fill_c, c->hotspot_radius);
                dl->AddRect(lo_of(c->hotspot), hi_of(c->hotspot), rim_c, c->hotspot_radius, 0, std::max(1.4f, 1.9f * sc));
            }
            const ImU32 tri_c = (st == SpotState::Waiting)
                                    ? kYellow
                                    : (st == SpotState::Selected ? kCyan
                                                                 : (st == SpotState::Hovered ? IM_COL32_WHITE : rgba(143, 163, 203, 0.52f)));
            const float off = lay.circle_pad_cap_r * 1.18f;
            const float sz = 4.2f * sc;
            if (d == 0)
                dl->AddTriangleFilled(ImVec2(cp.x, cp.y - off - sz), ImVec2(cp.x + sz, cp.y - off + sz * 0.5f),
                                      ImVec2(cp.x - sz, cp.y - off + sz * 0.5f), tri_c);
            else if (d == 1)
                dl->AddTriangleFilled(ImVec2(cp.x, cp.y + off + sz), ImVec2(cp.x - sz, cp.y + off - sz * 0.5f),
                                      ImVec2(cp.x + sz, cp.y + off - sz * 0.5f), tri_c);
            else if (d == 2)
                dl->AddTriangleFilled(ImVec2(cp.x - off - sz, cp.y), ImVec2(cp.x - off + sz * 0.5f, cp.y - sz),
                                      ImVec2(cp.x - off + sz * 0.5f, cp.y + sz), tri_c);
            else
                dl->AddTriangleFilled(ImVec2(cp.x + off + sz, cp.y), ImVec2(cp.x + off - sz * 0.5f, cp.y + sz),
                                      ImVec2(cp.x + off - sz * 0.5f, cp.y - sz), tri_c);
        }
    }

    // 3b. D-Pad (lower-left cross)
    {
        const ImVec2 dp = v2(lay.dpad_center);
        const float arm = lay.dpad_arm_len;
        const float hw = lay.dpad_arm_half_w;
        const float cr = 4.0f * sc;
        fill_circle_vgrad(dl, dp, lay.dpad_well_r, rgba(10, 15, 28, 0.72f), rgba(30, 39, 64, 0.45f), 32);
        // Drop shadow cross
        const float sh = 2.0f * sc;
        dl->AddRectFilled(ImVec2(dp.x - hw, dp.y - arm + sh), ImVec2(dp.x + hw, dp.y + arm + sh), rgba(10, 15, 28), cr);
        dl->AddRectFilled(ImVec2(dp.x - arm, dp.y - hw + sh), ImVec2(dp.x + arm, dp.y + hw + sh), rgba(10, 15, 28), cr);
        // Raised slate cross
        fill_rect_vgrad(dl, ImVec2(dp.x - hw, dp.y - arm), ImVec2(dp.x + hw, dp.y + arm), rgba(58, 69, 100), rgba(21, 28, 46), cr);
        fill_rect_vgrad(dl, ImVec2(dp.x - arm, dp.y - hw), ImVec2(dp.x + arm, dp.y + hw), rgba(50, 60, 88), rgba(24, 31, 50), cr);
        const ImVec2 cross_outline[12] = {
            {dp.x - hw, dp.y - arm}, {dp.x + hw, dp.y - arm}, {dp.x + hw, dp.y - hw}, {dp.x + arm, dp.y - hw},
            {dp.x + arm, dp.y + hw}, {dp.x + hw, dp.y + hw},  {dp.x + hw, dp.y + arm}, {dp.x - hw, dp.y + arm},
            {dp.x - hw, dp.y + hw},  {dp.x - arm, dp.y + hw}, {dp.x - arm, dp.y - hw}, {dp.x - hw, dp.y - hw},
        };
        dl->AddPolyline(cross_outline, 12, rgba(255, 255, 255, 0.14f), ImDrawFlags_Closed, 1.0f);
        dl->AddCircleFilled(dp, 5.5f * sc, rgba(0, 0, 0, 0.25f), 16);

        const int ddirs[4] = {C_UP, C_DOWN, C_LEFT, C_RIGHT};
        for (int d = 0; d < 4; ++d) {
            const DiagramCallout *c = lay.find_callout(ddirs[d]);
            if (!c) continue;
            const SpotState st = state_of(ddirs[d]);
            if (st != SpotState::Normal) {
                const ImU32 fill_c = (st == SpotState::Waiting)
                                         ? rgba(255, 211, 77, 0.24f * pulse + 0.10f)
                                         : (st == SpotState::Selected ? rgba(58, 208, 255, 0.24f) : rgba(159, 211, 255, 0.18f));
                const ImU32 rim_c = (st == SpotState::Waiting) ? kYellow : (st == SpotState::Selected ? kCyan : kOnEdge);
                dl->AddRectFilled(lo_of(c->hotspot), hi_of(c->hotspot), fill_c, c->hotspot_radius);
                dl->AddRect(lo_of(c->hotspot), hi_of(c->hotspot), rim_c, c->hotspot_radius, 0, std::max(1.4f, 1.9f * sc));
            }
            const ImU32 tri_c = (st == SpotState::Waiting)
                                    ? kYellow
                                    : (st == SpotState::Selected ? kCyan
                                                                 : (st == SpotState::Hovered ? IM_COL32_WHITE : rgba(143, 163, 203, 0.60f)));
            const float off = arm * 0.72f;
            const float sz = 4.2f * sc;
            if (d == 0)
                dl->AddTriangleFilled(ImVec2(dp.x, dp.y - off - sz * 0.8f), ImVec2(dp.x + sz, dp.y - off + sz * 0.7f),
                                      ImVec2(dp.x - sz, dp.y - off + sz * 0.7f), tri_c);
            else if (d == 1)
                dl->AddTriangleFilled(ImVec2(dp.x, dp.y + off + sz * 0.8f), ImVec2(dp.x - sz, dp.y + off - sz * 0.7f),
                                      ImVec2(dp.x + sz, dp.y + off - sz * 0.7f), tri_c);
            else if (d == 2)
                dl->AddTriangleFilled(ImVec2(dp.x - off - sz * 0.8f, dp.y), ImVec2(dp.x - off + sz * 0.7f, dp.y - sz),
                                      ImVec2(dp.x - off + sz * 0.7f, dp.y + sz), tri_c);
            else
                dl->AddTriangleFilled(ImVec2(dp.x + off + sz * 0.8f, dp.y), ImVec2(dp.x + off - sz * 0.7f, dp.y + sz),
                                      ImVec2(dp.x + off - sz * 0.7f, dp.y - sz), tri_c);
        }
    }

    // 3c. Face buttons X / A / B / Y (right diamond)
    {
        const ImVec2 fc = v2(lay.face_center);
        fill_circle_vgrad(dl, fc, lay.face_well_r, rgba(10, 15, 28, 0.58f), rgba(30, 39, 64, 0.36f), 36);
        const struct {
            int ctrl;
            const char *letter;
        } kFaces[4] = {{C_X, "X"}, {C_A, "A"}, {C_B, "B"}, {C_Y, "Y"}};
        const float fpx = diagram_font_px(g_st.fonts.heavy, 14.5f, sc);
        for (const auto &f : kFaces) {
            const DiagramCallout *c = lay.find_callout(f.ctrl);
            if (!c) continue;
            const SpotState st = state_of(f.ctrl);
            const ImVec2 bc(c->hotspot.cx(), c->hotspot.cy());
            const float br = c->hotspot.w * 0.5f;
            dl->AddCircleFilled(ImVec2(bc.x, bc.y + 2.0f * sc), br, rgba(10, 15, 28), 24);
            fill_circle_vgrad(dl, bc, br, rgba(58, 69, 100), rgba(21, 28, 46), 24);
            dl->AddCircle(bc, br, rgba(255, 255, 255, 0.16f), 24, 1.0f);
            if (st != SpotState::Normal) {
                const ImU32 fill_c = (st == SpotState::Waiting)
                                         ? rgba(255, 211, 77, 0.24f * pulse + 0.08f)
                                         : (st == SpotState::Selected ? rgba(58, 208, 255, 0.22f) : rgba(159, 211, 255, 0.16f));
                const ImU32 rim_c = (st == SpotState::Waiting) ? kYellow : (st == SpotState::Selected ? kCyan : kOnEdge);
                dl->AddCircleFilled(bc, br, fill_c, 24);
                dl->AddCircle(bc, br + 0.8f * sc, rim_c, 24, std::max(1.6f, 2.1f * sc));
            }
            const ImU32 lcol = (st == SpotState::Waiting) ? kYellow : (st != SpotState::Normal ? IM_COL32_WHITE : rgba(155, 178, 218, 0.90f));
            const ImVec2 ts = g_st.fonts.heavy->CalcTextSizeA(fpx, FLT_MAX, 0.0f, f.letter);
            dl->AddText(g_st.fonts.heavy, fpx, ImVec2(bc.x - ts.x * 0.5f, bc.y - ts.y * 0.5f), lcol, f.letter);
        }
    }

    // 3d. Start & Select pills (bottom-right)
    {
        const struct {
            int ctrl;
            const char *tag;
        } kSys[2] = {{C_START, "START"}, {C_SELECT, "SELECT"}};
        const float spx = diagram_font_px(g_st.fonts.label, 8.2f, sc);
        for (const auto &sy : kSys) {
            const DiagramCallout *c = lay.find_callout(sy.ctrl);
            if (!c) continue;
            const SpotState st = state_of(sy.ctrl);
            const ImVec2 plo = lo_of(c->hotspot), phi = hi_of(c->hotspot);
            const float pr = c->hotspot_radius;
            fill_rect_vgrad(dl, plo, phi, rgba(58, 69, 100), rgba(21, 28, 46), pr);
            dl->AddRect(plo, phi, rgba(255, 255, 255, 0.16f), pr, 0, 1.0f);
            if (st != SpotState::Normal) {
                const ImU32 fill_c = (st == SpotState::Waiting)
                                         ? rgba(255, 211, 77, 0.24f * pulse + 0.10f)
                                         : (st == SpotState::Selected ? rgba(58, 208, 255, 0.24f) : rgba(159, 211, 255, 0.18f));
                const ImU32 rim_c = (st == SpotState::Waiting) ? kYellow : (st == SpotState::Selected ? kCyan : kOnEdge);
                dl->AddRectFilled(plo, phi, fill_c, pr);
                dl->AddRect(plo, phi, rim_c, pr, 0, std::max(1.5f, 1.9f * sc));
            }
            const ImVec2 ts = g_st.fonts.label->CalcTextSizeA(spx, FLT_MAX, 0.0f, sy.tag);
            const ImU32 tcol = (st == SpotState::Waiting) ? kYellow : (st != SpotState::Normal ? kInk : rgba(111, 129, 168, 0.85f));
            dl->AddText(g_st.fonts.label, spx, ImVec2(plo.x - ts.x - 5.0f * sc, c->hotspot.cy() - ts.y * 0.5f), tcol, sy.tag);
        }
    }

    // Step 4: Crisp orthogonal leader lines (idle pass first, highlighted pass on top)
    auto draw_leader = [&](const DiagramCallout &c, SpotState st) {
        if (c.line_count < 2) return;
        ImVec2 pts[6];
        for (int p = 0; p < c.line_count; ++p) pts[p] = v2(c.line[p]);
        ImU32 col = rgba(120, 190, 255, 0.30f);
        float thick = std::max(1.0f, 1.3f * sc);
        if (st == SpotState::Hovered) {
            col = rgba(159, 211, 255, 0.78f);
            thick = std::max(1.4f, 1.8f * sc);
        } else if (st == SpotState::Selected) {
            dl->AddPolyline(pts, c.line_count, rgba(58, 208, 255, 0.24f), ImDrawFlags_None, std::max(3.5f, 4.6f * sc));
            col = kCyan;
            thick = std::max(1.6f, 2.0f * sc);
        } else if (st == SpotState::Waiting) {
            dl->AddPolyline(pts, c.line_count, rgba(255, 211, 77, 0.24f * pulse + 0.12f), ImDrawFlags_None,
                            std::max(4.0f, 5.2f * sc));
            col = kYellow;
            thick = std::max(1.8f, 2.2f * sc);
        }
        dl->AddPolyline(pts, c.line_count, col, ImDrawFlags_None, thick);
        dl->AddCircleFilled(pts[c.line_count - 1], std::max(2.0f, 2.8f * sc), col, 12);
    };
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; i < CONTROL_COUNT; ++i) {
            const SpotState st = state_of(lay.callouts[i].control);
            if ((pass == 0) == (st == SpotState::Normal)) draw_leader(lay.callouts[i], st);
        }
    }

    // Step 5: Clickable slanted callout badges (Left & Right columns)
    for (int i = 0; i < CONTROL_COUNT; ++i) {
        const DiagramCallout &c = lay.callouts[i];
        const SpotState st = state_of(c.control);
        const ImVec2 blo = lo_of(c.badge), bhi = hi_of(c.badge);
        const float br = std::max(2.5f, 4.0f * sc);

        ImU32 bg_l = rgba(26, 46, 96, 0.92f);
        ImU32 bg_r = rgba(12, 22, 54, 0.94f);
        ImU32 edge = rgba(120, 190, 255, 0.30f);
        float edge_w = std::max(1.0f, 1.3f * sc);
        if (st == SpotState::Hovered) {
            bg_l = rgba(34, 60, 120, 0.95f);
            bg_r = rgba(18, 34, 76, 0.95f);
            edge = rgba(159, 211, 255, 0.80f);
            edge_w = std::max(1.3f, 1.6f * sc);
        } else if (st == SpotState::Selected) {
            bg_l = rgba(24, 54, 114, 0.95f);
            bg_r = rgba(12, 30, 68, 0.95f);
            edge = kCyan;
            edge_w = std::max(1.5f, 1.9f * sc);
        } else if (st == SpotState::Waiting) {
            bg_l = rgba(70, 56, 12, 0.94f);
            bg_r = rgba(34, 26, 8, 0.94f);
            edge = kYellow;
            edge_w = std::max(1.6f, 2.0f * sc);
        }

        fill_slanted(dl, blo, bhi, kSkew, bg_l, bg_r, -1, br);
        outline_slanted(dl, blo, bhi, kSkew, edge, edge_w, -1, br);
        if (focused_badge_ctrl == c.control) {
            outline_slanted(dl, ImVec2(blo.x - U(2.5f), blo.y - U(2.5f)), ImVec2(bhi.x + U(2.5f), bhi.y + U(2.5f)),
                            kSkew, kYellow, U(2.0f), -1, br + U(1.5f));
        }

        // Badge inner layout:
        // Left column:  [Input glyph/keycap]   [GOLD NAME] (facing leader line on right)
        // Right column: [GOLD NAME] (facing leader line on left)   [Input glyph/keycap]
        const float pad_x = 13.0f * sc;
        const float gap_x = 8.0f * sc;
        const float cy = c.badge.cy();
        const char *name_str = diagram_badge_label(c.control);
        const float name_px = diagram_font_px(g_st.fonts.label, 14.5f, sc);
        const float max_name_w = c.badge.w * 0.48f;
        const std::string fitted_name = fit_utf8_text(g_st.fonts.label, name_px, name_str, max_name_w);
        const ImVec2 nsz = g_st.fonts.label->CalcTextSizeA(name_px, FLT_MAX, 0.0f, fitted_name.c_str());
        const ImU32 name_col = (st == SpotState::Waiting) ? IM_COL32_WHITE : kYellow;

        const float input_max_w = std::max(24.0f * sc, c.badge.w - pad_x * 2.0f - nsz.x - gap_x);
        const bool is_left = (c.side == DiagramSide::Left);
        const float name_x = is_left ? (bhi.x - pad_x - nsz.x) : (blo.x + pad_x);
        dl->AddText(g_st.fonts.label, name_px, ImVec2(name_x, cy - nsz.y * 0.5f), name_col, fitted_name.c_str());

        const float input_anchor_x = is_left ? (blo.x + pad_x) : (bhi.x - pad_x);
        const bool input_right_align = !is_left;
        if (st == SpotState::Waiting) {
            static const char *kDots = "\xE2\x80\xA6";
            const float wpx = diagram_font_px(g_st.fonts.heavy, 18.0f, sc);
            const ImVec2 wsz = g_st.fonts.heavy->CalcTextSizeA(wpx, FLT_MAX, 0.0f, kDots);
            const float wx = input_right_align ? (input_anchor_x - wsz.x) : input_anchor_x;
            dl->AddText(g_st.fonts.heavy, wpx, ImVec2(wx, cy - wsz.y * 0.5f), faded(kYellow, pulse), kDots);
        } else if (is_pad) {
            const std::vector<int> &plist = s.pad_list[c.control];
            if (plist.empty()) {
                static const char *kDash = "\xE2\x80\x94";
                const float dpx = diagram_font_px(g_st.fonts.label, 15.0f, sc);
                const ImVec2 dsz = g_st.fonts.label->CalcTextSizeA(dpx, FLT_MAX, 0.0f, kDash);
                const float dx = input_right_align ? (input_anchor_x - dsz.x) : input_anchor_x;
                dl->AddText(g_st.fonts.label, dpx, ImVec2(dx, cy - dsz.y * 0.5f), kMute, kDash);
            } else {
                const float gsz = std::min(c.badge.h * 0.68f, input_max_w);
                draw_pad_glyph_scaled(dl, input_anchor_x, cy, input_max_w, gsz, sc, plist[0], fam, input_right_align);
            }
        } else {
            const std::vector<int> &klist = s.key_list[c.control];
            if (klist.empty()) {
                static const char *kDash = "\xE2\x80\x94";
                const float dpx = diagram_font_px(g_st.fonts.label, 15.0f, sc);
                const ImVec2 dsz = g_st.fonts.label->CalcTextSizeA(dpx, FLT_MAX, 0.0f, kDash);
                const float dx = input_right_align ? (input_anchor_x - dsz.x) : input_anchor_x;
                dl->AddText(g_st.fonts.label, dpx, ImVec2(dx, cy - dsz.y * 0.5f), kMute, kDash);
            } else {
                const float kh = c.badge.h * 0.68f;
                draw_keycap_scaled(dl, input_anchor_x, cy, input_max_w, kh, sc, short_key_label(klist[0]),
                                   input_right_align);
            }
        }
    }

    // Step 6: Bottom touchscreen interactive status / capture prompt + Cancel button
    {
        const DiagramRect &bs = lay.bottom_screen;
        const float max_w = bs.w - 20.0f * sc;
        if (waiting_ctrl >= 0) {
            dl->AddRectFilled(lo_of(bs), hi_of(bs), rgba(255, 211, 77, 0.09f), 2.5f * sc);
            dl->AddRect(lo_of(bs), hi_of(bs), faded(kYellow, 0.55f + 0.45f * pulse), 2.5f * sc, 0,
                        std::max(1.5f, 2.0f * sc));

            const char *btn_name = ui::L(CONTROLS[waiting_ctrl].label);
            const char *prompt = is_pad ? ui::L("Press a button or move a stick") : ui::L("Press a key…");
            const float title_px = diagram_font_px(g_st.fonts.heavy, 19.0f, sc);
            const float prompt_px = diagram_font_px(g_st.fonts.text, 13.8f, sc);
            const float h_title = draw_centered_wrapped(dl, g_st.fonts.heavy, title_px, bs.cx(), 0.0f, max_w, kYellow, btn_name, true);
            const float h_prompt = draw_centered_wrapped(dl, g_st.fonts.text, prompt_px, bs.cx(), 0.0f, max_w, IM_COL32_WHITE, prompt, true);
            const float cancel_w = std::min(bs.w * 0.58f, 128.0f * sc);
            const float cancel_h = std::clamp(30.0f * sc, 20.0f, bs.h * 0.24f);
            const float gap1 = 7.0f * sc, gap2 = 12.0f * sc;
            const float total_h = h_title + gap1 + h_prompt + gap2 + cancel_h;
            const float top_y = bs.cy() - total_h * 0.5f;

            dl->PushClipRect(lo_of(bs), hi_of(bs), true);
            draw_centered_wrapped(dl, g_st.fonts.heavy, title_px, bs.cx(), top_y, max_w, kYellow, btn_name);
            draw_centered_wrapped(dl, g_st.fonts.text, prompt_px, bs.cx(), top_y + h_title + gap1, max_w,
                                  faded(IM_COL32_WHITE, 0.55f + 0.45f * pulse), prompt);
            dl->PopClipRect();

            // Clickable Cancel button inside the bottom screen
            const ImVec2 clo(bs.cx() - cancel_w * 0.5f, top_y + h_title + gap1 + h_prompt + gap2);
            const ImVec2 chi(clo.x + cancel_w, clo.y + cancel_h);
            ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
            ImGui::SetCursorScreenPos(clo);
            const bool cancel_clicked = ImGui::InvisibleButton("##3ds_cancel_capture", ImVec2(cancel_w, cancel_h));
            const bool hov = ImGui::IsItemHovered();
            ImGui::PopItemFlag();
            fill_slanted(dl, clo, chi, kSkew,
                         rgba(14, 34, 86, hov ? 0.90f : 0.72f), rgba(20, 48, 114, hov ? 0.92f : 0.78f),
                         -1, std::max(2.5f, 4.0f * sc));
            outline_slanted(dl, clo, chi, kSkew, hov ? kCyan : rgba(159, 211, 255, 0.55f),
                            std::max(1.0f, 1.3f * sc), -1, std::max(2.5f, 4.0f * sc));
            focus_ring(dl, clo, chi, kSkew);
            const char *cancel_lbl = ui::L("Cancel");
            const float cpx = diagram_font_px(g_st.fonts.label, 13.5f, sc);
            const ImVec2 csz = g_st.fonts.label->CalcTextSizeA(cpx, FLT_MAX, 0.0f, cancel_lbl);
            dl->AddText(g_st.fonts.label, cpx, ImVec2(bs.cx() - csz.x * 0.5f, (clo.y + chi.y - csz.y) * 0.5f),
                        hov ? IM_COL32_WHITE : kSkInk, cancel_lbl);
            if (cancel_clicked) {
                g_st.capturing = false;
            }
        } else {
            const int active_ctrl = (hovered_ctrl >= 0) ? hovered_ctrl : selected_ctrl;
            const char *btn_name = ui::L(CONTROLS[active_ctrl].label);
            std::string cur_bind = is_pad ? format_pad_list(s.pad_list[active_ctrl])
                                          : format_key_list(s.key_list[active_ctrl]);
            if (is_pad && s.pad_list[active_ctrl].empty() &&
                active_ctrl >= C_CIRCLE_UP && active_ctrl <= C_CIRCLE_RIGHT) {
                cur_bind = ui::L("Left stick");
            }
            const char *hint = ui::L("Click a binding to change it, or Clear to remove it.");
            const float title_px = diagram_font_px(g_st.fonts.heavy, 18.0f, sc);
            const float bind_px = diagram_font_px(g_st.fonts.bold, 14.0f, sc);
            const float hint_px = diagram_font_px(g_st.fonts.text, 12.8f, sc);
            const float h_title = draw_centered_wrapped(dl, g_st.fonts.heavy, title_px, bs.cx(), 0.0f, max_w, kCyan, btn_name, true);
            const float h_bind = draw_centered_wrapped(dl, g_st.fonts.bold, bind_px, bs.cx(), 0.0f, max_w, kInk, cur_bind.c_str(), true);
            const float h_hint = draw_centered_wrapped(dl, g_st.fonts.text, hint_px, bs.cx(), 0.0f, max_w, kMute, hint, true);
            const float gap1 = 5.0f * sc, gap2 = 10.0f * sc;
            const float top_y = bs.cy() - (h_title + gap1 + h_bind + gap2 + h_hint) * 0.5f;

            dl->PushClipRect(lo_of(bs), hi_of(bs), true);
            draw_centered_wrapped(dl, g_st.fonts.heavy, title_px, bs.cx(), top_y, max_w,
                                  hovered_ctrl >= 0 ? IM_COL32_WHITE : kCyan, btn_name);
            draw_centered_wrapped(dl, g_st.fonts.bold, bind_px, bs.cx(), top_y + h_title + gap1, max_w,
                                  kYellow, cur_bind.c_str());
            draw_centered_wrapped(dl, g_st.fonts.text, hint_px, bs.cx(), top_y + h_title + gap1 + h_bind + gap2,
                                  max_w, rgba(214, 232, 255, 0.72f), hint);
            dl->PopClipRect();
        }
    }

    // Advance ImGui cursor cleanly below the diagram stage
    ImGui::SetCursorScreenPos(ImVec2(start.x, lay.stage.bottom() + U(12.0f)));
    ImGui::Dummy(ImVec2(1, 0));
}

void draw_controls_page() {
    Settings &s = settings();

    if (!g_st.controls_tab_chosen) {
        g_st.controls_tab = (active_ui_family() != UiFamily::Keyboard) ? 1 : 0;
    }

    section_header(ui::L("DEVICE"), true);

    int icons_idx = (s.button_icons == "xbox") ? 1
                    : (s.button_icons == "playstation") ? 2
                    : (s.button_icons == "nintendo") ? 3
                    : (s.button_icons == "keyboard") ? 4
                                                     : 0;
    if (choice_row("ctrl_icons", ui::L("Button icons"), icons_idx,
                   {ui::L("Auto"), "Xbox", "PlayStation", "Nintendo", ui::L("Keyboard")},
                   ui::L("The buttons shown in the menus: the same choice as in the launcher's Settings."))) {
        static const char *const kIcons[] = {"auto", "xbox", "playstation", "nintendo", "keyboard"};
        s.button_icons = kIcons[icons_idx];
        s.save();
    }

    // Sub-tabs: Keyboard / Controller + Reset button
    const float avail = ImGui::GetContentRegionAvail().x;
    const ImVec2 tab_start = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos(ImVec2(tab_start.x + U(4), tab_start.y + U(8)));
    if (slanted_button("ctrl_kb_tab", ui::L("Keyboard"), nullptr, U(132), 34.0f,
                       g_st.controls_tab == 0 ? Tone::On : Tone::Glass)) {
        g_st.controls_tab = 0;
        g_st.controls_tab_chosen = true;
        g_st.capturing = false;
    }
    ImGui::SetCursorScreenPos(ImVec2(tab_start.x + U(144), tab_start.y + U(8)));
    if (slanted_button("ctrl_gp_tab", ui::L("Controller"), "pad", U(140), 34.0f,
                       g_st.controls_tab == 1 ? Tone::On : Tone::Glass)) {
        g_st.controls_tab = 1;
        g_st.controls_tab_chosen = true;
        g_st.capturing = false;
    }
    ImGui::SetCursorScreenPos(ImVec2(tab_start.x + avail - U(204), tab_start.y + U(8)));
    if (slanted_button("ctrl_reset", ui::L("Reset controls"), "refresh", U(196), 34.0f, Tone::Glass)) {
        g_st.capturing = false;
        if (s.ie_ini_active) s.reset_ie_controls();
        else s.reset_controls();
        s.save();
    }
    ImGui::SetCursorScreenPos(ImVec2(tab_start.x, tab_start.y + U(52)));
    ImGui::Dummy(ImVec2(1, 0));

    if (g_st.controls_tab == 0) {
        if (toggle_row("ctrl_by_pos", ui::L("Keys by their place"), s.keys_by_position,
                       ui::L("On: a key keeps its place whatever the keyboard layout (W A S D are Z Q S D on AZERTY). Off: the letter printed on it."))) {
            s.save();
        }
    }

    const bool is_pad = g_st.controls_tab == 1;
    section_header(ui::L("3DS BUTTONS"));
    draw_3ds_diagram(is_pad);

    if (g_st.capturing) {
        tip_box(g_st.capture_gamepad ? ui::L("Press a button or Esc to cancel…")
                                     : ui::L("Press a key or Esc to cancel…"));
    } else {
        note_box(ui::L("Click a binding to change it, or Clear to remove it."));
    }

    for (int i = 0; i < CONTROL_COUNT; ++i) {
        std::string bid = std::string("bind_c_") + std::to_string(i);
        draw_binding_row(bid.c_str(), ui::L(CONTROLS[i].label), false, i, is_pad);
    }

    section_header(ui::L("SHORTCUTS"));
    static const char *const kShortcutLabels[SHORTCUT_COUNT] = {
        "Pause menu",
        "Fullscreen",
        "Screenshot",
        "Swap screens",
        "Fast-forward (hold)",
        "Fast-forward (toggle)",
    };
    static const char *const kShortcutHints[SHORTCUT_COUNT] = {
        "Opens or closes the pause menu.",
        "Switches between windowed mode and fullscreen.",
        "Saves a PNG screenshot of the game window.",
        "The top and bottom screens trade places.",
        "Runs the game several times faster while held (the speed is on the General page).",
        "Switches fast-forward on or off.",
    };
    for (int i = 0; i < SHORTCUT_COUNT; ++i) {
        std::string bid = std::string("bind_s_") + std::to_string(i);
        draw_binding_row(bid.c_str(), ui::L(kShortcutLabels[i]), true, i, is_pad, ui::L(kShortcutHints[i]));
    }
}

void draw_achievement_badge(ImDrawList *dl, ImVec2 lo, float size, bool unlocked, bool secret_locked,
                            float alpha = 1.0f) {
    const ImVec2 hi(lo.x + size, lo.y + size);
    const float r = U(7.0f);
    if (unlocked) {
        fill_rect_vgrad(dl, lo, hi, faded(rgba(22, 54, 128), 0.92f * alpha), faded(rgba(10, 26, 68), 0.95f * alpha), r);
        dl->AddRect(lo, hi, faded(rgba(58, 208, 255), 0.65f * alpha), r, 0, U(1.3f));
        draw_icon(dl, "trophy", ImVec2(lo.x + size * 0.5f, lo.y + size * 0.5f), size * 0.56f, faded(kYellow, alpha),
                  faded(rgba(10, 24, 62), alpha));
    } else {
        fill_rect_vgrad(dl, lo, hi, faded(rgba(12, 24, 58), 0.72f * alpha), faded(rgba(8, 16, 42), 0.80f * alpha), r);
        dl->AddRect(lo, hi, faded(rgba(120, 190, 255), 0.22f * alpha), r, 0, U(1.0f));
        draw_icon(dl, secret_locked ? "lock" : "trophy", ImVec2(lo.x + size * 0.5f, lo.y + size * 0.5f), size * 0.52f,
                  faded(kMute, 0.52f * alpha), faded(rgba(8, 16, 42), alpha));
    }
}

void draw_achievements_page() {
    const achievements::AchievementsManager &mgr = achievements::manager();
    const std::vector<achievements::AchievementView> items =
        mgr.snapshot(ui::language_code(), ui::L("Secret achievement"), ui::L("Keep playing to find out."));
    if (items.empty()) {
        note_box(ui::L("No achievements found (achievements/achievements.json next to the game)."));
        return;
    }

    ImDrawList *dl = ImGui::GetWindowDrawList();
    const int unlocked = mgr.unlocked_count();
    const int total = int(items.size());
    {
        char count[32], of[64];
        std::snprintf(count, sizeof count, "%d", unlocked);
        std::snprintf(of, sizeof of, ui::L("/ %d unlocked"), total);
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float avail = std::max(U(120.0f), ImGui::GetContentRegionAvail().x - U(8.0f));
        const ImVec2 cs = text_size(g_st.fonts.heavy, 26.0f, count);
        const ImVec2 os = text_size(g_st.fonts.label, 13.0f, of);
        text_at(dl, g_st.fonts.heavy, 26.0f, at, kYellow, count);
        text_at(dl, g_st.fonts.label, 13.0f, ImVec2(at.x + cs.x + U(8.0f), at.y + cs.y - os.y - U(5.0f)), kMute, of);

        const float bar_x = at.x + cs.x + U(8.0f) + os.x + U(18.0f);
        const float bar_w = avail - (bar_x - at.x);
        if (bar_w >= U(40.0f)) {
            const float bar_h = U(9.0f);
            const ImVec2 blo(bar_x, at.y + (cs.y - bar_h) * 0.5f);
            const ImVec2 bhi(bar_x + bar_w, blo.y + bar_h);
            fill_slanted(dl, blo, bhi, kSkew, rgba(10, 26, 66, 0.85f), rgba(14, 34, 84, 0.85f), -1, U(3.5f));
            const float frac = total > 0 ? float(unlocked) / float(total) : 0.0f;
            if (frac > 0.005f) {
                fill_slanted(dl, blo, ImVec2(blo.x + std::max(U(6.0f), bar_w * frac), bhi.y), kSkew, kOnLeft, kCyan, -1,
                             U(3.5f));
            }
            outline_slanted(dl, blo, bhi, kSkew, rgba(120, 190, 255, 0.35f), U(1.0f), -1, U(3.5f));
        }

        ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + cs.y + U(10.0f)));
        ImGui::Dummy(ImVec2(avail, 0));
    }

    const float badge_sz = U(44.0f);
    const float pad = U(9.0f);
    for (size_t idx = 0; idx < items.size(); ++idx) {
        const achievements::AchievementView &item = items[idx];
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float avail = std::max(U(120.0f), ImGui::GetContentRegionAvail().x - U(8.0f));
        const bool secret_locked = item.secret && !item.unlocked;

        const std::string when = item.unlocked ? achievements::short_date(item.unlocked_at) : std::string();
        char pts_buf[24] = {};
        if (!secret_locked && item.points > 0) std::snprintf(pts_buf, sizeof pts_buf, "+%d", item.points);
        const float when_w = when.empty() ? 0.0f : text_size(g_st.fonts.label, 12.0f, when.c_str()).x;
        const float pts_w = pts_buf[0] ? text_size(g_st.fonts.bold, 12.0f, pts_buf).x : 0.0f;
        const float right_w = std::max(when_w, pts_w) + ((when_w > 0.0f || pts_w > 0.0f) ? U(16.0f) : 0.0f);

        const float text_x = p.x + badge_sz + U(14.0f);
        const float text_w = std::max(U(80.0f), avail - (text_x - p.x) - right_w);
        const ImVec2 ns = text_size(g_st.fonts.label, 14.5f, item.name.c_str(), text_w);
        const ImVec2 ds = text_size(g_st.fonts.text, 12.0f, item.description.c_str(), text_w);
        const float row_h = std::max(badge_sz, ns.y + ds.y + U(2.0f)) + pad * 2.0f;

        // Focusable row hit area so gamepad D-Pad Up/Down scrolls smoothly through the list.
        char row_id[32];
        std::snprintf(row_id, sizeof row_id, "##ach_row_%zu", idx);
        ImGui::SetCursorScreenPos(p);
        ImGui::InvisibleButton(row_id, ImVec2(avail, row_h), kNavButton);
        const bool row_focused = nav_focused();

        dl->AddLine(ImVec2(p.x, p.y), ImVec2(p.x + avail, p.y), kLine, 1.0f);
        if (row_focused) {
            dl->AddRectFilled(ImVec2(p.x + U(2.0f), p.y + U(2.0f)),
                              ImVec2(p.x + avail - U(2.0f), p.y + row_h - U(2.0f)), rgba(28, 64, 142, 0.34f), U(6.0f));
        }
        draw_achievement_badge(dl, ImVec2(p.x + U(4.0f), p.y + (row_h - badge_sz) * 0.5f), badge_sz, item.unlocked,
                               secret_locked);

        const float ty = p.y + (row_h - ns.y - ds.y - U(2.0f)) * 0.5f;
        const float fade = item.unlocked ? 1.0f : (row_focused ? 0.85f : 0.62f);
        text_at(dl, g_st.fonts.label, 14.5f, ImVec2(text_x + U(4.0f), ty), faded(kInk, fade), item.name.c_str(),
                text_w - U(4.0f));
        text_at(dl, g_st.fonts.text, 12.0f, ImVec2(text_x + U(4.0f), ty + ns.y + U(2.0f)), faded(kMute, fade),
                item.description.c_str(), text_w - U(4.0f));

        const float right_edge = p.x + avail - U(6.0f);
        if (!when.empty() && pts_buf[0]) {
            const ImVec2 ws = text_size(g_st.fonts.label, 12.0f, when.c_str());
            const ImVec2 ps = text_size(g_st.fonts.bold, 12.0f, pts_buf);
            const float ry = p.y + (row_h - ws.y - ps.y - U(2.0f)) * 0.5f;
            text_at(dl, g_st.fonts.label, 12.0f, ImVec2(right_edge - ws.x, ry), kYellow, when.c_str());
            text_at(dl, g_st.fonts.bold, 12.0f, ImVec2(right_edge - ps.x, ry + ws.y + U(2.0f)), kCyan, pts_buf);
        } else if (!when.empty()) {
            const ImVec2 ws = text_size(g_st.fonts.label, 12.0f, when.c_str());
            text_at(dl, g_st.fonts.label, 12.0f, ImVec2(right_edge - ws.x, p.y + (row_h - ws.y) * 0.5f), kYellow,
                    when.c_str());
        } else if (pts_buf[0]) {
            const ImVec2 ps = text_size(g_st.fonts.bold, 12.0f, pts_buf);
            text_at(dl, g_st.fonts.bold, 12.0f, ImVec2(right_edge - ps.x, p.y + (row_h - ps.y) * 0.5f),
                    faded(kMute, 0.72f), pts_buf);
        }

        if (row_focused) {
            outline_slanted(dl, ImVec2(p.x + U(2.0f), p.y + U(2.0f)),
                            ImVec2(p.x + avail - U(2.0f), p.y + row_h - U(2.0f)), 0.0f, kYellow, U(1.8f), -1, U(6.0f));
        }

        ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + row_h));
        ImGui::Dummy(ImVec2(avail, 0));
    }
}

void draw_general_page() {
    Settings &s = settings();
    bool changed = false;

    section_header(ui::L("PORT FEATURES"), true);

    static constexpr int kFfSpeeds[] = {2, 3, 4, 6, 8, 10};
    int ff_idx = 2; // default x4
    int best_diff = 999;
    for (int i = 0; i < int(std::size(kFfSpeeds)); ++i) {
        int diff = std::abs(s.fast_forward_speed - kFfSpeeds[i]);
        if (diff < best_diff) {
            best_diff = diff;
            ff_idx = i;
        }
    }
    if (choice_row("gen_ff_speed", ui::L("Fast-forward speed"), ff_idx,
                   {"×2", "×3", "×4", "×6", "×8", "×10"},
                   ui::L("How many times faster the game runs while fast-forward is held or switched on."))) {
        s.fast_forward_speed = kFfSpeeds[ff_idx];
        changed = true;
    }

    section_header(ui::L("INTERFACE"));

    int ui_idx = (s.ui_language == "fr") ? 1
                 : (s.ui_language == "it") ? 2
                 : (s.ui_language == "ja") ? 3
                 : (s.ui_language == "es") ? 4
                 : (s.ui_language == "de") ? 5
                                           : 0;
    if (choice_row("gen_ui_lang", ui::L("Interface language"), ui_idx,
                   {"English", "Français", "Italiano", "日本語", "Español", "Deutsch"},
                   ui::L("The pause menu's language; the game's own text stays in the cartridge's language."))) {
        static const char *const kLangs[] = {"en", "fr", "it", "ja", "es", "de"};
        s.ui_language = kLangs[ui_idx];
        ui::set_language_code(s.ui_language);
        s.language = ie_language_to_ctr(s.game_language, s.ui_language);
        changed = true;
    }

    int ctr_idx = (s.game_language == "en") ? 1
                  : (s.game_language == "fr") ? 2
                  : (s.game_language == "de") ? 3
                  : (s.game_language == "it") ? 4
                  : (s.game_language == "es") ? 5
                                              : 0;
    if (choice_row("gen_ctr_lang", ui::L("Console language"), ctr_idx,
                   {ui::L("Auto"), "EN", "FR", "DE", "IT", "ES"},
                   ui::L("Language reported to European 3DS cartridges. Takes effect on restart."))) {
        static const char *const kCtr[] = {"auto", "en", "fr", "de", "it", "es"};
        s.game_language = kCtr[ctr_idx];
        s.language = ie_language_to_ctr(s.game_language, s.ui_language);
        changed = true;
    }

    changed |= toggle_row("gen_ach", ui::L("Achievement notifications"), s.achievement_popups,
                          ui::L("A notice in the corner of the screen when you unlock an achievement."));

    // Discord Rich Presence is always on with no option to disable it.
    if (changed) {
        s.save();
        if (g_st.cb.on_language_changed) g_st.cb.on_language_changed();
    }
}

std::string build_footer_hint() {
    const UiFamily fam = active_ui_family();
    const std::string sep = " · ";
    switch (fam) {
    case UiFamily::Xbox:
        return std::string(ui::L("D-Pad")) + ": " + ui::L("Navigate") + sep + "LB/RB: " + ui::L("Pages") + sep +
               "A: " + ui::L("Confirm") + sep + "B: " + ui::L("Back") + sep + "Xbox: " + ui::L("Resume");
    case UiFamily::PlayStation:
        return std::string(ui::L("D-Pad")) + ": " + ui::L("Navigate") + sep + "L1/R1: " + ui::L("Pages") + sep +
               ui::L("Cross") + ": " + ui::L("Confirm") + sep + ui::L("Circle") + ": " + ui::L("Back") + sep +
               "PS: " + ui::L("Resume");
    case UiFamily::Nintendo:
        return std::string(ui::L("D-Pad")) + ": " + ui::L("Navigate") + sep + "L/R: " + ui::L("Pages") + sep +
               "B: " + ui::L("Confirm") + sep + "A: " + ui::L("Back") + sep + "Home: " + ui::L("Resume");
    case UiFamily::Keyboard:
    default:
        return std::string(ui::L("Arrows")) + ": " + ui::L("Navigate") + sep + ui::L("Enter") + ": " +
               ui::L("Confirm") + sep + "Esc: " + ui::L("Resume");
    }
}

void draw_confirm_modal(const ImVec2 &screen) {
    if (g_st.open_confirm_popup) {
        ImGui::OpenPopup("##ie_confirm_modal");
        g_st.open_confirm_popup = false;
    }

    ImGui::SetNextWindowPos(ImVec2(screen.x * 0.5f, screen.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(std::min(U(470.0f), screen.x * 0.9f), 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(U(26.0f), U(22.0f)));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImVec4(0, 0, 0, 0));
    const bool open = ImGui::BeginPopupModal(
        "##ie_confirm_modal", nullptr,
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_AlwaysAutoResize |
            ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    if (!open) {
        if (!g_st.open_confirm_popup) g_st.confirm_modal = ConfirmModal::None;
        return;
    }
    if (g_st.confirm_modal == ConfirmModal::None) {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }

    const bool is_restart = (g_st.confirm_modal == ConfirmModal::Restart);
    const char *title = is_restart ? ui::L("Restart") : ui::L("Quit the game");
    const char *question =
        is_restart ? ui::L("Go back to the title screen? Progress since the last save will be lost.")
                   : ui::L("Close the game? Progress since the last save will be lost.");
    const char *yes_lbl = is_restart ? ui::L("Restart") : ui::L("Quit");
    const char *cancel_lbl = ui::L("Cancel");

    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->ChannelsSplit(2);
    dl->ChannelsSetCurrent(1);

    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float wrap = std::max(U(120.0f), ImGui::GetContentRegionAvail().x);
    const ImVec2 ts = text_size(g_st.fonts.heavy, 22.0f, title, wrap);
    text_at(dl, g_st.fonts.heavy, 22.0f, at, kInk, title, wrap);
    const ImVec2 qs = text_size(g_st.fonts.text, 14.0f, question, wrap);
    text_at(dl, g_st.fonts.text, 14.0f, ImVec2(at.x, at.y + ts.y + U(8.0f)), kSkInk, question, wrap);

    const float row_y = at.y + ts.y + U(8.0f) + qs.y + U(22.0f);
    auto measure_btn = [&](const char *lbl) {
        return std::max(U(104.0f), text_size(g_st.fonts.label, 13.0f, lbl).x + U(34.0f));
    };
    const float w_cancel = measure_btn(cancel_lbl);
    const float w_yes = measure_btn(yes_lbl);
    const float gap = U(12.0f);

    ImGui::SetCursorScreenPos(ImVec2(at.x + wrap - w_yes - gap - w_cancel - U(6.0f), row_y));
    if (slanted_button("modal_confirm_cancel", cancel_lbl, nullptr, w_cancel, 36.0f, Tone::Glass)) {
        g_st.confirm_modal = ConfirmModal::None;
        ImGui::CloseCurrentPopup();
    }
    ImGui::SetCursorScreenPos(ImVec2(at.x + wrap - w_yes - U(6.0f), row_y));
    if (slanted_button("modal_confirm_yes", yes_lbl, nullptr, w_yes, 36.0f, Tone::Red)) {
        g_st.pending_action = is_restart ? Action::Restart : Action::Quit;
        g_st.confirm_modal = ConfirmModal::None;
        ImGui::CloseCurrentPopup();
    }
    ImGui::SetItemDefaultFocus();

    if (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        g_st.confirm_modal = ConfirmModal::None;
        ImGui::CloseCurrentPopup();
    }

    dl->ChannelsSetCurrent(0);
    const ImVec2 wlo = ImGui::GetWindowPos();
    const ImVec2 whi(wlo.x + ImGui::GetWindowWidth(), wlo.y + ImGui::GetWindowHeight());
    fill_rect_vgrad(dl, wlo, whi, rgba(10, 26, 66, 0.98f), rgba(6, 15, 42, 0.99f), U(10.0f));
    const float strip_end = wlo.x + (whi.x - wlo.x) * 0.62f;
    const ImVec2 strip[4] = {ImVec2(wlo.x + U(4.0f), wlo.y), ImVec2(strip_end, wlo.y),
                             ImVec2(strip_end - U(6.0f), wlo.y + U(3.5f)), ImVec2(wlo.x + U(4.0f), wlo.y + U(3.5f))};
    const int first = dl->VtxBuffer.Size;
    dl->AddConvexPolyFilled(strip, 4, kCyan);
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, strip[0], strip[1], kCyan, kBlue);
    dl->AddRect(wlo, whi, rgba(58, 208, 255, 0.55f), U(10.0f), 0, U(1.5f));
    dl->ChannelsMerge();
    ImGui::EndPopup();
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
    io.ConfigNavEscapeClearFocusItem = false;
    io.ConfigNavEscapeClearFocusWindow = false;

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

void set_active_renderer(const std::string &name) { g_st.active_renderer = name; }
void set_auto_resolution_scale(int scale) { g_st.auto_res_scale = (scale >= 1 && scale <= 4) ? scale : 0; }

void open_benchmark_results() {
    g_st.page = 0;
    g_st.show_bench_modal = true;
}

bool is_modal_open() { return g_st.open && (g_st.show_bench_modal || g_st.confirm_modal != ConfirmModal::None); }

void dismiss_modal() {
    g_st.show_bench_modal = false;
    g_st.confirm_modal = ConfirmModal::None;
    g_st.open_confirm_popup = false;
}

void track_input_device(const SDL_Event &e) {
    if (e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
        g_st.last_was_gamepad = false;
    } else if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
        g_st.last_was_gamepad = true;
        SDL_GamepadType t = SDL_GetGamepadTypeForID(e.gbutton.which);
        if (t != SDL_GAMEPAD_TYPE_UNKNOWN) g_st.detected_pad_type = t;
    } else if (e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION && std::abs(e.gaxis.value) > 16000) {
        g_st.last_was_gamepad = true;
        SDL_GamepadType t = SDL_GetGamepadTypeForID(e.gaxis.which);
        if (t != SDL_GAMEPAD_TYPE_UNKNOWN) g_st.detected_pad_type = t;
    }
}

void set_connected_gamepad_type(SDL_GamepadType type) {
    if (type != SDL_GAMEPAD_TYPE_UNKNOWN) g_st.detected_pad_type = type;
}

bool is_open() { return g_st.open; }

void set_open(bool open) {
    const bool opening = open && !g_st.open;
    g_st.open = open;
    if (opening) {
        g_st.controls_tab_chosen = false;
        g_st.just_opened = true;
        g_st.focus_page = false;
        g_st.reset_page_scroll = false;
        if (const char *env_page = std::getenv("NTR_UI_PAGE"); env_page && *env_page) {
            if (std::strcmp(env_page, "display") == 0) g_st.page = 0;
            else if (std::strcmp(env_page, "sound") == 0) g_st.page = 1;
            else if (std::strcmp(env_page, "controls") == 0) {
                g_st.page = 2;
                g_st.controls_tab = 0;
                g_st.controls_tab_chosen = true;
            } else if (std::strcmp(env_page, "controls-pad") == 0) {
                g_st.page = 2;
                g_st.controls_tab = 1;
                g_st.controls_tab_chosen = true;
            } else if (std::strcmp(env_page, "achievements") == 0) g_st.page = 3;
            else if (std::strcmp(env_page, "general") == 0) g_st.page = 4;
            else if (std::strcmp(env_page, "restart") == 0) {
                g_st.confirm_modal = ConfirmModal::Restart;
                g_st.open_confirm_popup = true;
            } else if (std::strcmp(env_page, "quit") == 0) {
                g_st.confirm_modal = ConfirmModal::Quit;
                g_st.open_confirm_popup = true;
            }
        }
    } else if (!open) {
        g_st.capturing = false;
        g_st.show_bench_modal = false;
        g_st.confirm_modal = ConfirmModal::None;
        g_st.open_confirm_popup = false;
        g_st.just_opened = false;
        g_st.focus_page = false;
        g_st.reset_page_scroll = false;
        g_st.pending_action = Action::None;
    }
}

bool is_capturing_binding() { return g_st.open && g_st.capturing; }

bool handle_event(const SDL_Event &e) {
    if (!g_st.initialized || !g_st.open) return false;

    if (g_st.capturing) {
        if (e.type == SDL_EVENT_MOUSE_MOTION || e.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
            e.type == SDL_EVENT_MOUSE_BUTTON_UP || e.type == SDL_EVENT_MOUSE_WHEEL) {
            ImGui_ImplSDL3_ProcessEvent(&e);
            return true;
        }
        if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) {
            if (e.key.scancode == SDL_SCANCODE_ESCAPE) {
                g_st.capturing = false;
                return true;
            }
            if (!g_st.capture_gamepad) {
                Settings &s = settings();
                int sc = int(e.key.scancode);
                if (g_st.capture_shortcut) {
                    apply_captured_binding(s.shortcut_keys[g_st.capture_index], sc, g_st.capture_append);
                } else {
                    apply_captured_binding(s.key_list[g_st.capture_index], sc, g_st.capture_append);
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
                apply_captured_binding(s.shortcut_pad[g_st.capture_index], code, g_st.capture_append);
            } else {
                apply_captured_binding(s.pad_list[g_st.capture_index], code, g_st.capture_append);
                s.sync_primary_bindings();
            }
            s.save();
            g_st.capturing = false;
            return true;
        }
        if (g_st.capture_gamepad && e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION && std::abs(e.gaxis.value) > 20000) {
            int code = PAD_NONE;
            if (e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER && e.gaxis.value > 20000) code = PAD_LEFT_TRIGGER;
            else if (e.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER && e.gaxis.value > 20000) code = PAD_RIGHT_TRIGGER;
            else if (e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTX)
                code = e.gaxis.value < 0 ? PAD_LEFTX_NEG : PAD_LEFTX_POS;
            else if (e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTY)
                code = e.gaxis.value < 0 ? PAD_LEFTY_NEG : PAD_LEFTY_POS;
            else if (e.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHTX)
                code = e.gaxis.value < 0 ? PAD_RIGHTX_NEG : PAD_RIGHTX_POS;
            else if (e.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHTY)
                code = e.gaxis.value < 0 ? PAD_RIGHTY_NEG : PAD_RIGHTY_POS;
            if (code != PAD_NONE) {
                Settings &s = settings();
                if (g_st.capture_shortcut) {
                    apply_captured_binding(s.shortcut_pad[g_st.capture_index], code, g_st.capture_append);
                } else {
                    apply_captured_binding(s.pad_list[g_st.capture_index], code, g_st.capture_append);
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
    static constexpr TabDef kTabs[5] = {
        {"tab_display", "Display", "monitor"},
        {"tab_sound", "Sound", "speaker"},
        {"tab_controls", "Controls", "pad"},
        {"tab_achievements", "Achievements", "trophy"},
        {"tab_general", "General", "globe"},
    };

    // DS-parity column navigation:
    // - Up/Down stay inside the focused column (sidebar vs right page).
    // - Right from the sidebar enters the first widget of the right page.
    // - Left at the leftmost widget of a row inside the right page returns to the active sidebar tab.
    // - LB / RB switch pages and focus the new page's first item.
    // - Gamepad B / Circle steps back one level: right page -> active sidebar tab -> Resume.
    if (g_st.just_opened || ImGui::IsWindowAppearing()) g_st.focus_page = false;
    ImGuiContext &g = *GImGui;
    const bool popup_open = g_st.show_bench_modal || g_st.confirm_modal != ConfirmModal::None ||
                            g_st.open_confirm_popup ||
                            ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
    const float split_x = card_lo.x + side_w + U(8.0f);
    bool nav_in_left = true;
    ImRect cur_nav_rect;
    if (g.NavWindow && g.NavId != 0) {
        const ImRect &r = g.NavWindow->NavRectRel[ImGuiNavLayer_Main];
        if (r.Min.x <= r.Max.x && r.Min.y <= r.Max.y) {
            cur_nav_rect = ImGui::WindowRectRelToAbs(g.NavWindow, r);
            nav_in_left = (cur_nav_rect.Min.x + cur_nav_rect.Max.x) * 0.5f < split_x;
        }
    }

    bool focus_tab_now = false;
    if (!g_st.capturing && !popup_open) {
        const bool prev = ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false);
        const bool next = ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false);
        if (prev || next) {
            g_st.page = (g_st.page + (next ? 1 : 4)) % 5;
            g_st.capturing = false;
            g_st.focus_page = true;
            g_st.reset_page_scroll = true;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) {
            if (!nav_in_left) {
                focus_tab_now = true;
                if (g.NavMoveScoringItems) ImGui::NavMoveRequestCancel();
            } else {
                g_st.pending_action = Action::Resume;
            }
        }
    }

    auto nav_best_result = [&]() -> const ImGuiNavItemData * {
        const ImGuiNavItemData *res = g.NavMoveResultLocal.ID   ? &g.NavMoveResultLocal
                                      : g.NavMoveResultOther.ID ? &g.NavMoveResultOther
                                                                : nullptr;
        if (res != &g.NavMoveResultOther && g.NavMoveResultOther.ID != 0 && g.NavMoveResultOther.Window &&
            g.NavMoveResultOther.Window->ParentWindow == g.NavWindow) {
            if (g.NavMoveResultOther.DistBox < res->DistBox ||
                (g.NavMoveResultOther.DistBox == res->DistBox && g.NavMoveResultOther.DistCenter < res->DistCenter)) {
                res = &g.NavMoveResultOther;
            }
        }
        return res;
    };
    auto same_row = [](const ImGuiNavItemData *res, const ImRect &ref) -> bool {
        if (!res || !res->Window) return false;
        const ImRect rr = ImGui::WindowRectRelToAbs(res->Window, res->RectRel);
        return rr.Min.y < ref.Max.y && rr.Max.y > ref.Min.y;
    };

    bool lock_left = false;
    bool lock_page = false;
    bool check_right_enter = false;
    bool check_left_exit = false;
    if (g.NavMoveScoringItems && g.NavWindow && !popup_open && !focus_tab_now && !g_st.focus_page) {
        if (g.NavMoveDir == ImGuiDir_Up || g.NavMoveDir == ImGuiDir_Down) {
            lock_left = !nav_in_left;
            lock_page = nav_in_left;
        } else if (g.NavMoveDir == ImGuiDir_Right && nav_in_left && g.NavId != 0) {
            lock_page = true;
            check_right_enter = true;
        } else if (g.NavMoveDir == ImGuiDir_Left && !nav_in_left && g.NavId != 0) {
            lock_left = true;
            check_left_exit = true;
        }
    }

    struct TabRef {
        ImGuiWindow *window = nullptr;
        ImGuiID id = 0;
        ImGuiID scope = 0;
        ImRect rect_rel;
    } current_tab;
    auto focus_ref = [](const TabRef &ref, bool show_cursor) {
        if (!ref.window || ref.id == 0) return;
        ImGui::ClearActiveID();
        ImGui::SetNavWindow(ref.window);
        ImGui::SetNavID(ref.id, ImGuiNavLayer_Main, ref.scope, ref.rect_rel);
        ImGui::SetNavCursorVisible(show_cursor);
    };
    auto focus_current_tab = [&] { focus_ref(current_tab, true); };

    float sy = body_y;
    const float sx = card_lo.x + U(20.0f);
    const float bw = side_w - U(24.0f);

    ImGui::BeginDisabled(popup_open);
    ImGui::SetCursorScreenPos(ImVec2(card_lo.x, body_y - U(6.0f)));
    ImGui::BeginChild("##ie_pause_nav", ImVec2(side_w + U(8.0f), body_h + std::ceil(U(14.0f))),
                      ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, lock_left);

    ImGui::SetCursorScreenPos(ImVec2(sx, sy));
    if (slanted_button("act_resume", ui::L("Resume"), "play", bw, 40.0f, Tone::On, true)) {
        g_st.pending_action = Action::Resume;
    }
    if (g_st.just_opened || ImGui::IsWindowAppearing()) {
        ImGui::SetItemDefaultFocus();
        if (g_st.just_opened && !popup_open) {
            ImGuiWindow *w = ImGui::GetCurrentWindow();
            const TabRef resume_ref{w, g.LastItemData.ID, g.CurrentFocusScopeId,
                                    ImGui::WindowRectAbsToRel(w, g.LastItemData.NavRect)};
            focus_ref(resume_ref, g_st.last_was_gamepad);
        }
        g_st.just_opened = false;
    }
    sy += U(52.0f);

    for (int i = 0; i < 5; ++i) {
        ImGui::SetCursorScreenPos(ImVec2(sx, sy));
        if (slanted_button(kTabs[i].id, ui::L(kTabs[i].label), kTabs[i].icon, bw, 36.0f,
                           g_st.page == i ? Tone::On : Tone::Glass, true)) {
            if (g_st.page != i) g_st.reset_page_scroll = true;
            g_st.page = i;
            g_st.capturing = false;
        }
        if (g_st.page == i) {
            ImGuiWindow *w = ImGui::GetCurrentWindow();
            current_tab = {w, g.LastItemData.ID, g.CurrentFocusScopeId,
                           ImGui::WindowRectAbsToRel(w, g.LastItemData.NavRect)};
            if (focus_tab_now) {
                focus_tab_now = false;
                focus_current_tab();
            }
        }
        sy += U(44.0f);
    }

    const float act_y = card_hi.y - footer_h - U(96.0f);
    ImGui::SetCursorScreenPos(ImVec2(sx, act_y));
    if (slanted_button("act_restart", ui::L("Restart"), "refresh", bw, 36.0f, Tone::Glass, true)) {
        g_st.confirm_modal = ConfirmModal::Restart;
        g_st.open_confirm_popup = true;
        g_st.capturing = false;
    }
    ImGui::SetCursorScreenPos(ImVec2(sx, act_y + U(44.0f)));
    if (slanted_button("act_quit", ui::L("Quit"), nullptr, bw, 36.0f, Tone::Red, true)) {
        g_st.confirm_modal = ConfirmModal::Quit;
        g_st.open_confirm_popup = true;
        g_st.capturing = false;
    }

    ImGui::PopItemFlag();
    ImGui::EndChild();
    if (check_right_enter && g.NavMoveScoringItems && !same_row(nav_best_result(), cur_nav_rect)) {
        ImGui::NavMoveRequestCancel();
        g_st.focus_page = true;
        lock_page = false;
    }

    // Vertical divider
    dl->AddLine(ImVec2(split_x, body_y), ImVec2(split_x, body_y + body_h), kLine, 1.0f);

    // Right page content (scrollable)
    ImGui::SetCursorScreenPos(ImVec2(card_lo.x + side_w + U(22.0f), body_y));
    ImGui::BeginChild("##ie_pause_page", ImVec2(card_w - side_w - U(42.0f), body_h), ImGuiChildFlags_NavFlattened);
    if (g_st.reset_page_scroll) {
        ImGui::SetScrollY(0.0f);
        g_st.reset_page_scroll = false;
    }
    const bool focusing_page = g_st.focus_page;
    if (g_st.focus_page) {
        g_st.focus_page = false;
        ImGui::SetKeyboardFocusHere();
        ImGui::SetNavCursorVisible(true);
    }
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, lock_page);
    switch (g_st.page) {
    case 0: draw_display_page(); break;
    case 1: draw_sound_page(); break;
    case 2: draw_controls_page(); break;
    case 3: draw_achievements_page(); break;
    default: draw_general_page(); break;
    }
    ImGui::PopItemFlag();
    ImGui::Dummy(ImVec2(1.0f, U(12.0f)));
    if (const char *scroll = std::getenv("NTR_UI_SCROLL"); scroll && *scroll) {
        ImGui::SetScrollY(ImGui::GetScrollMaxY() * float(std::atoi(scroll)) / 100.0f);
    }
    ImGui::EndChild();

    // Entering an empty page, or pressing Left when already at the leftmost item on a row,
    // returns focus directly to the active sidebar tab.
    if (focusing_page && g.NavMoveScoringItems) {
        ImGui::NavMoveRequestCancel();
        focus_current_tab();
    } else if (check_left_exit && g.NavMoveScoringItems && !same_row(nav_best_result(), cur_nav_rect)) {
        ImGui::NavMoveRequestCancel();
        focus_current_tab();
    }

    ImGui::EndDisabled();

    // Restart / Quit confirmation modal (DS parity)
    draw_confirm_modal(screen);

    // Footer hint bar (follows [ui] button_icons)
    const float fy = card_hi.y - footer_h;
    dl->AddLine(ImVec2(card_lo.x + U(16), fy), ImVec2(card_hi.x - U(16), fy), kLine, 1.0f);
    const std::string footer = build_footer_hint();
    text_at(dl, g_st.fonts.text, 12.0f, ImVec2(card_lo.x + U(24), fy + U(11)), kMute, footer.c_str());

    ImGui::End();

    // Benchmark result modal overlay (opened automatically on menu benchmark completion)
    if (g_st.show_bench_modal && g_st.cb.benchmark_status) {
        const BenchmarkUi bench = g_st.cb.benchmark_status();
        if (!bench.completed || bench.scales.empty()) {
            g_st.show_bench_modal = false;
        } else {
            ImGui::SetNextWindowPos(ImVec2(0, 0));
            ImGui::SetNextWindowSize(screen);
            constexpr ImGuiWindowFlags kModalFlags =
                ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings;
            ImGui::Begin("##ie_bench_modal", nullptr, kModalFlags);
            ImDrawList *mdl = ImGui::GetWindowDrawList();
            mdl->AddRectFilled(ImVec2(0, 0), screen, rgba(2, 6, 18, 0.72f));

            const float mw = std::min(screen.x - U(64.0f), U(640.0f));
            const float row_h = U(34.0f);
            const float mh = std::min(screen.y - U(64.0f), U(246.0f) + float(bench.scales.size()) * row_h);
            const ImVec2 mlo((screen.x - mw) * 0.5f, (screen.y - mh) * 0.5f);
            const ImVec2 mhi(mlo.x + mw, mlo.y + mh);
            mdl->AddRectFilled(mlo, mhi, rgba(9, 24, 62, 0.98f), U(12.0f));
            mdl->AddRect(mlo, mhi, rgba(58, 208, 255, 0.55f), U(12.0f), 0, U(1.6f));

            const float pad = U(24.0f);
            float y = mlo.y + U(20.0f);
            text_at(mdl, g_st.fonts.heavy, 19.0f, ImVec2(mlo.x + pad, y), IM_COL32_WHITE,
                    ui::L("Performance benchmark"));
            y += U(34.0f);

            char summary[320];
            if (bench.limited_3d) {
                std::snprintf(summary, sizeof summary,
                              ui::L("Recommended 3D resolution: ×%d (no 3D frames observed: run during a 3D scene for full accuracy)."),
                              bench.recommended_scale);
            } else {
                std::snprintf(summary, sizeof summary,
                              ui::L("Recommended 3D resolution: ×%d (average %.1f ms, p95 %.1f ms)."),
                              bench.recommended_scale, bench.recommended_mean_ms, bench.recommended_p95_ms);
            }
            const ImVec2 sum_sz = text_size(g_st.fonts.text, 13.0f, summary, mw - pad * 2.0f);
            text_at(mdl, g_st.fonts.text, 13.0f, ImVec2(mlo.x + pad, y), kCyan, summary, mw - pad * 2.0f);
            y += sum_sz.y + U(16.0f);

            // Column headers
            const float col_x[5] = {mlo.x + pad + U(10.0f), mlo.x + pad + U(96.0f), mlo.x + pad + U(210.0f),
                                    mlo.x + pad + U(324.0f), mlo.x + pad + U(438.0f)};
            char budget_hdr[32];
            std::snprintf(budget_hdr, sizeof budget_hdr, "<= %.1f ms", bench.target_budget_ms);
            text_at(mdl, g_st.fonts.label, 11.5f, ImVec2(col_x[0], y), kMute, "3D");
            text_at(mdl, g_st.fonts.label, 11.5f, ImVec2(col_x[1], y), kMute, "p50");
            text_at(mdl, g_st.fonts.label, 11.5f, ImVec2(col_x[2], y), kMute, "p95");
            text_at(mdl, g_st.fonts.label, 11.5f, ImVec2(col_x[3], y), kMute, "p99");
            text_at(mdl, g_st.fonts.label, 11.5f, ImVec2(col_x[4], y), kMute, budget_hdr);
            y += U(22.0f);
            mdl->AddLine(ImVec2(mlo.x + pad, y), ImVec2(mhi.x - pad, y), kLine, 1.0f);
            y += U(6.0f);

            for (const BenchmarkUiScale &row : bench.scales) {
                const bool is_rec = (row.scale == bench.recommended_scale);
                if (is_rec) {
                    mdl->AddRectFilled(ImVec2(mlo.x + pad, y), ImVec2(mhi.x - pad, y + row_h - U(4.0f)),
                                       rgba(42, 107, 255, 0.28f), U(6.0f));
                    mdl->AddRect(ImVec2(mlo.x + pad, y), ImVec2(mhi.x - pad, y + row_h - U(4.0f)),
                                 rgba(58, 208, 255, 0.50f), U(6.0f), 0, U(1.1f));
                }
                const ImU32 col = is_rec ? IM_COL32_WHITE : (row.sustainable ? kInk : kMute);
                char c0[24], c1[24], c2[24], c3[24], c4[24];
                std::snprintf(c0, sizeof c0, "\xC3\x97%d", row.scale);
                std::snprintf(c1, sizeof c1, "%.1f ms", row.p50_ms);
                std::snprintf(c2, sizeof c2, "%.1f ms", row.p95_ms);
                std::snprintf(c3, sizeof c3, "%.1f ms", row.p99_ms);
                std::snprintf(c4, sizeof c4, "%.1f%%", row.within_budget_pct);
                const float ty = y + U(6.0f);
                text_at(mdl, is_rec ? g_st.fonts.bold : g_st.fonts.text, 13.0f, ImVec2(col_x[0], ty),
                        is_rec ? kYellow : col, c0);
                text_at(mdl, g_st.fonts.text, 13.0f, ImVec2(col_x[1], ty), col, c1);
                text_at(mdl, g_st.fonts.text, 13.0f, ImVec2(col_x[2], ty), col, c2);
                text_at(mdl, g_st.fonts.text, 13.0f, ImVec2(col_x[3], ty), col, c3);
                text_at(mdl, g_st.fonts.text, 13.0f, ImVec2(col_x[4], ty), col, c4);
                y += row_h;
            }

            char apply_lbl[64];
            std::snprintf(apply_lbl, sizeof apply_lbl, ui::L("Apply ×%d"), bench.recommended_scale);
            const char *rerun_lbl = ui::L("Run again");
            const char *cancel_lbl = ui::L("Cancel");
            auto measure_btn = [&](const char *lbl, bool has_ico) {
                return std::max(U(104.0f), text_size(g_st.fonts.label, 13.0f, lbl).x + U(has_ico ? 52.0f : 32.0f));
            };
            const float apply_w = measure_btn(apply_lbl, true);
            const float rerun_w = measure_btn(rerun_lbl, true);
            const float cancel_w = measure_btn(cancel_lbl, false);
            const float gap = U(10.0f);
            const float by = mhi.y - U(54.0f);
            float bx = mhi.x - pad - cancel_w;
            ImGui::SetCursorScreenPos(ImVec2(bx, by));
            if (slanted_button("modal_bench_cancel", cancel_lbl, nullptr, cancel_w, 36.0f, Tone::Glass)) {
                g_st.show_bench_modal = false;
            }
            bx -= gap + rerun_w;
            ImGui::SetCursorScreenPos(ImVec2(bx, by));
            if (slanted_button("modal_bench_rerun", rerun_lbl, "refresh", rerun_w, 36.0f, Tone::Glass) &&
                g_st.cb.benchmark_start) {
                g_st.show_bench_modal = false;
                g_st.cb.benchmark_start();
                g_st.pending_action = Action::Resume;
            }
            bx -= gap + apply_w;
            ImGui::SetCursorScreenPos(ImVec2(bx, by));
            if (slanted_button("modal_bench_apply", apply_lbl, "check", apply_w, 36.0f, Tone::On)) {
                Settings &s = settings();
                s.resolution_auto = false;
                s.resolution = std::clamp(bench.recommended_scale, 1, 4);
                if (g_st.cb.on_display_changed) g_st.cb.on_display_changed();
                else s.save();
                if (g_st.cb.benchmark_applied) g_st.cb.benchmark_applied(s.resolution);
                g_st.show_bench_modal = false;
            }
            if (ImGui::IsWindowAppearing()) ImGui::SetItemDefaultFocus();
            if (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
                g_st.show_bench_modal = false;
            }
            ImGui::End();
        }
    }

    ImGui::Render();
    ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
    return g_st.pending_action;
}

void render_hud_overlay(SDL_Window *window, SDL_Renderer *renderer, const std::string &toast, const std::string &badge,
                        const AchievementToast *achievement) {
    const bool show_ach = achievement != nullptr && achievement->shown > 0.001f && !achievement->title.empty();
    if (!g_st.initialized || g_st.open || (toast.empty() && badge.empty() && !show_ach)) return;

    int win_w = 1280, win_h = 720;
    SDL_GetWindowSize(window, &win_w, &win_h);
    g_u = std::clamp(std::min(float(win_w) / 1180.0f, float(win_h) / 680.0f), 0.72f, 1.45f);

    ImGui_ImplSDLRenderer3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();

    const ImVec2 screen{float(win_w), float(win_h)};
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(screen);
    constexpr ImGuiWindowFlags kHudFlags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoInputs |
        ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoFocusOnAppearing;
    ImGui::Begin("##ie_hud_overlay", nullptr, kHudFlags);
    ImDrawList *dl = ImGui::GetWindowDrawList();

    float top_right_y = U(14.0f);
    if (!badge.empty()) {
        const ImVec2 ts = text_size(g_st.fonts.label, 13.0f, badge.c_str());
        const float px = U(14.0f), py = U(6.0f);
        const float bw = ts.x + px * 2.0f;
        const float bh = ts.y + py * 2.0f;
        const ImVec2 lo(screen.x - bw - U(18.0f), top_right_y);
        const ImVec2 hi(lo.x + bw, lo.y + bh);
        fill_slanted(dl, lo, hi, kSkew, rgba(8, 22, 56, 0.84f), rgba(16, 44, 108, 0.88f), -1, U(5));
        outline_slanted(dl, lo, hi, kSkew, rgba(58, 208, 255, 0.65f), U(1.2f), -1, U(5));
        text_at(dl, g_st.fonts.label, 13.0f, ImVec2(lo.x + px, lo.y + py), kYellow, badge.c_str());
        top_right_y = hi.y + U(10.0f);
    }

    if (show_ach) {
        const float shown = std::clamp(achievement->shown, 0.0f, 1.0f);
        const float pad = U(12.0f), icon_sz = U(42.0f);
        const char *hdr = ui::L("ACHIEVEMENT UNLOCKED");
        const ImVec2 t1 = text_size(g_st.fonts.heavy, 11.0f, hdr);
        const ImVec2 t2 = text_size(g_st.fonts.label, 14.5f, achievement->title.c_str());
        char pts_buf[24] = {};
        if (achievement->points > 0) std::snprintf(pts_buf, sizeof pts_buf, "+%d", achievement->points);
        const float pts_w = pts_buf[0] ? (text_size(g_st.fonts.bold, 12.0f, pts_buf).x + U(12.0f)) : 0.0f;
        const float text_w = std::max(t1.x, t2.x + pts_w);
        const float width = std::min(icon_sz + text_w + pad * 3.0f, std::max(U(180.0f), screen.x - pad * 2.0f));
        const float height = icon_sz + pad * 2.0f;
        const float y = top_right_y - (1.0f - shown) * (height + top_right_y);
        const ImVec2 lo(screen.x - width - U(16.0f), y);
        const ImVec2 hi(lo.x + width, lo.y + height);
        dl->AddRectFilledMultiColor(lo, hi, faded(rgba(10, 24, 62), 0.95f * shown),
                                    faded(rgba(10, 24, 62), 0.95f * shown), faded(rgba(6, 14, 40), 0.97f * shown),
                                    faded(rgba(6, 14, 40), 0.97f * shown));
        dl->AddRect(lo, hi, faded(rgba(120, 190, 255, 0.35f), shown), U(6.0f), 0, U(1.2f));
        const ImVec2 strip[4] = {lo, ImVec2(lo.x + width * 0.62f, lo.y),
                                 ImVec2(lo.x + width * 0.62f - U(6.0f), lo.y + U(3.0f)), ImVec2(lo.x, lo.y + U(3.0f))};
        const int first = dl->VtxBuffer.Size;
        dl->AddConvexPolyFilled(strip, 4, faded(kCyan, shown));
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, lo, strip[1], faded(kCyan, shown),
                                                      faded(kBlue, shown));
        draw_achievement_badge(dl, ImVec2(lo.x + pad, lo.y + pad), icon_sz, true, false, shown);
        const float text_x = lo.x + pad * 2.0f + icon_sz;
        const float text_y = lo.y + (height - t1.y - t2.y) * 0.5f;
        dl->PushClipRect(lo, ImVec2(hi.x - pad, hi.y), true);
        text_at(dl, g_st.fonts.heavy, 11.0f, ImVec2(text_x, text_y), faded(kYellow, shown), hdr);
        text_at(dl, g_st.fonts.label, 14.5f, ImVec2(text_x, text_y + t1.y), faded(IM_COL32_WHITE, shown),
                achievement->title.c_str());
        if (pts_buf[0]) {
            const ImVec2 ps = text_size(g_st.fonts.bold, 12.0f, pts_buf);
            text_at(dl, g_st.fonts.bold, 12.0f, ImVec2(hi.x - pad - ps.x, text_y + t1.y + (t2.y - ps.y) * 0.5f),
                    faded(kCyan, shown), pts_buf);
        }
        dl->PopClipRect();
    }

    if (!toast.empty()) {
        const float max_w = std::max(U(180.0f), screen.x - U(80.0f));
        const ImVec2 ts = text_size(g_st.fonts.bold, 13.5f, toast.c_str(), max_w);
        const float px = U(18.0f), py = U(8.0f);
        const float bw = std::min(max_w + px * 2.0f, ts.x + px * 2.0f);
        const float bh = ts.y + py * 2.0f;
        const ImVec2 lo((screen.x - bw) * 0.5f, screen.y - bh - U(20.0f));
        const ImVec2 hi(lo.x + bw, lo.y + bh);
        fill_slanted(dl, lo, hi, kSkew, rgba(8, 20, 52, 0.88f), rgba(14, 38, 92, 0.92f), -1, U(6));
        outline_slanted(dl, lo, hi, kSkew, rgba(58, 208, 255, 0.60f), U(1.2f), -1, U(6));
        text_at(dl, g_st.fonts.bold, 13.5f, ImVec2(lo.x + px, lo.y + py), IM_COL32_WHITE, toast.c_str(), max_w);
    }

    ImGui::End();
    ImGui::Render();
    ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
}

} // namespace frontend::pause_menu

