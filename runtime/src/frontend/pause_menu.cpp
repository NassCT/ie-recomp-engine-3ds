#include "pause_menu.h"
#include "pause_menu_kit.h"
#include "phone_controls.h"
#include "android_haptic.h"
#include "rumble.h"

#include "achievements.h"
#include "controls_diagram.h"
#include "display_preview.h"
#include "game/game_settings.h"
#include "goal_replay.h"
#include "hle/fs.h"
#include "video/daylight.h"
#include "video/letters.h"
#include "video/pica.h"
#include "video/weather.h"
#include "mods.h"
#include "nav_ring.h"
#include "savestate.h"
#include "settings.h"
#include "speedrun_game.h"
#include "ui/fonts_embedded.h"
#include "ui/icons_embedded.h"
#include "ui/text_lines.h"
#include "ui/ui_lang.h"
#include "ui/ui_text.h"

#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_sdlrenderer3.h>
#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <sstream>
#include <span>
#include <string>
#include <utility>
#include <vector>

// Dear ImGui lays out in window points: on a Retina screen the renderer has two pixels for each.
static void render_ui(SDL_Renderer *renderer) {
    const ImVec2 scale = ImGui::GetIO().DisplayFramebufferScale;
    SDL_SetRenderScale(renderer, scale.x, scale.y);
    ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
    SDL_SetRenderScale(renderer, 1, 1);
}

namespace frontend::pause_menu {

namespace {

constexpr ImU32 rgba(int r, int g, int b, float a = 1.0f) { return IM_COL32(r, g, b, int(a * 255.0f + 0.5f)); }

// IE Recomp palette (matching the launcher and DS pause menu)
// kInk, kMute, kSkInk and kLine change with the high-contrast theme ([accessibility], as on DS)
ImU32 kInk = rgba(234, 241, 255);
ImU32 kMute = rgba(159, 180, 220);
ImU32 kSkInk = rgba(207, 224, 255);
constexpr ImU32 kCyan = rgba(58, 208, 255);
constexpr ImU32 kBlue = rgba(42, 107, 255);
constexpr ImU32 kYellow = rgba(255, 211, 77);
constexpr ImU32 kOrange = rgba(255, 122, 20);
constexpr ImU32 kOnLeft = rgba(31, 95, 232);
constexpr ImU32 kOnRight = rgba(42, 139, 255);
constexpr ImU32 kOnEdge = rgba(159, 211, 255);
constexpr ImU32 kIconBlue = rgba(127, 183, 255);
ImU32 kLine = rgba(120, 190, 255, 0.1f);

constexpr float kSkew = 0.3249f;
constexpr float kIconSkew = 0.2126f;
constexpr float kFontPixels = 18.0f;

float g_u = 1.0f;
float U(float css) { return css * g_u; }

// [accessibility] of the settings (as on the DS games): size of the pause menu and of the
// notices (0.75 to 2), and the high-contrast theme (opaque frame, brighter secondary text,
// thicker focus outline).
float g_ui_scale = 1.0f;
bool g_phone_mode = false;
bool g_high_contrast = false;

void sync_accessibility() {
    const Settings &s = settings();
    g_ui_scale = std::clamp(float(s.ui_scale) / 100.0f, 0.75f, 2.0f);
    if (s.high_contrast == g_high_contrast) return;
    g_high_contrast = s.high_contrast;
    kInk = g_high_contrast ? rgba(255, 255, 255) : rgba(234, 241, 255);
    kMute = g_high_contrast ? rgba(226, 233, 246) : rgba(159, 180, 220);
    kSkInk = g_high_contrast ? rgba(255, 255, 255) : rgba(207, 224, 255);
    kLine = g_high_contrast ? rgba(255, 255, 255, 0.4f) : rgba(120, 190, 255, 0.1f);
    if (ImGui::GetCurrentContext()) {
        ImGuiStyle &style = ImGui::GetStyle();
        style.Colors[ImGuiCol_Text] = ImGui::ColorConvertU32ToFloat4(kInk);
        style.Colors[ImGuiCol_TextDisabled] = ImGui::ColorConvertU32ToFloat4(kMute);
        style.Colors[ImGuiCol_PopupBg] = g_high_contrast ? ImVec4(0, 0, 0, 1) : ImVec4(0.024f, 0.063f, 0.173f, 0.96f);
    }
}

struct FontSet {
    ImFont *text = nullptr;
    ImFont *bold = nullptr;
    ImFont *heavy = nullptr;
    ImFont *label = nullptr;
    ImFont *game = nullptr; // the nearest to the game's own letters: only for the arcade theme, once it was shown
};

enum class PadFamily { Xbox, PlayStation, Nintendo };
enum class UiFamily { Keyboard, Xbox, PlayStation, Nintendo };
enum class ConfirmModal { None, Restart, Quit, Restore };

// The pages, in the side menu's order: GAME (Quick saves), SETTINGS (Game, Display, Sound,
// Controls, Accessibility), then EXTRAS (Achievements, Mods, and when shown Match, Speedrun, Photo).
enum Page : int {
    kPageStates, kPageGame, kPageDisplay, kPageSound, kPageControls, kPageAccessibility,
    kPageAchievements, kPageMods, kPageMatch, kPageSpeedrun, kPagePhoto, kPageCount
};

struct State {
    bool initialized = false;
    bool open = false;
    int page = kPageStates;
    int controls_tab = 0; // 0 Keyboard, 1 Gamepad
    bool controls_tab_chosen = false;
    int diagram_selected = C_A;
    std::string game_title;
    std::string active_renderer;
    bool card_refused = false; // it was to draw the 3D and could not
    int auto_res_scale = 0;
    bool last_was_gamepad = false;
    SDL_JoystickID last_pad = 0;
    bool pad_gone = false; // said by the menu until something is pressed
    bool last_was_stylus = false; // the mouse or a finger, on the game
    SDL_GamepadType detected_pad_type = SDL_GAMEPAD_TYPE_STANDARD;
    Callbacks cb;
    FontSet fonts;

    // Interactive binding capture
    bool capturing = false;
    bool capture_gamepad = false;
    bool capture_shortcut = false;
    int capture_slot = -1; // the input replaced in its list; -1 adds one
    int capture_index = -1;

    // DS-parity gamepad navigation & confirmation modal state
    bool focus_page = false;
    bool just_opened = false;
    bool reset_page_scroll = false;
    ConfirmModal confirm_modal = ConfirmModal::None;
    bool open_confirm_popup = false;
    bool ask_open = false, ask_dismiss = false; // ask_dialog: shown in the last frame, to close in the next one

    bool show_bench_modal = false;
    // The PC did not keep up with the 3D resolution (sdl.cpp, perf_warning.h): asked once.
    int lower_from = 0, lower_to = 0;
    std::function<void(bool)> lower_answer;
    bool lower_asked = false;
    // the slowdown notice over the game (render_hud_overlay)
    int notice_from = 0, notice_to = 0;
    float notice_shown = 0;
    // the goal replay's notice at the top centre (GOAL! / REPLAY)
    std::string replay_title, replay_body;
    float replay_shown = 0;
    phone::NoticeHit replay_rect;
    // what the buttons do in a match (render_hud_overlay)
    std::vector<std::pair<int, const char *>> button_hints;
    ImVec2 hints_at{}, hints_size{};
    std::vector<TouchWord> touch_words;
    match_hud::Scene match; // our own display of a match (render_hud_overlay)
    Action pending_action = Action::None;

    // Quick saves
    SDL_Renderer *renderer = nullptr;
    int state_slot = 1;        // the one the shortcuts use
    int chosen_slot = 1;       // the one of the last SaveState / LoadState / DeleteState
    bool slots_stale = true;   // read the slots again before drawing them
    std::vector<savestate::SlotInfo> slots;
    std::map<std::string, std::pair<std::filesystem::file_time_type, SDL_Texture *>> pictures;

    // Mods: the mod whose options the page shows ("": the list)
    std::string mod;
};

State g_st;

ImU32 faded(ImU32 col, float alpha) {
    const int a = int(((col >> IM_COL32_A_SHIFT) & 0xFF) * alpha);
    return (col & ~IM_COL32_A_MASK) | (ImU32(std::clamp(a, 0, 255)) << IM_COL32_A_SHIFT);
}

struct ThemeLook;                  // pause_look.h
const ThemeLook *g_look = nullptr; // the pause menu's theme while it draws itself; null: its own look
bool g_look_letters = false;       // its names are in the game's letters

// How a text is drawn: a theme of the pause menu has no slanted font, and the arcade one writes its names in the game's
// letters when these have all of them.
ImFont *hand(ImFont *font, float css, const char *text) {
    if (!g_look || (font != g_st.fonts.heavy && font != g_st.fonts.label) || std::strstr(text, "\xE2\x86")) return font; // the arrows are Kanit's
    if (!g_look_letters || css < 13 || !g_st.fonts.game) return g_st.fonts.bold;
    for (const char *p = text; *p;) {
        unsigned c = 0;
        p += std::max(1, ImTextCharFromUtf8(&c, p, nullptr));
        if (!g_st.fonts.game->IsGlyphInFont(ImWchar(c))) return g_st.fonts.bold;
    }
    return g_st.fonts.game;
}

float line_per_em(const ImFont *font) {
    return (font == g_st.fonts.heavy || font == g_st.fonts.label) ? 1.495f : 1.2f;
}

float g_small_text = 1; // how much smaller than its least size a small text may be: a sheet of themes.h shrinks as a whole

float text_px(const ImFont *font, float css) {
    const bool body = font == g_st.fonts.text || font == g_st.fonts.bold;
    const float boost = css < 15.0f ? (body ? 1.15f : 1.08f) : 1.0f;
    const float floor_px = css < 20.0f ? css * (body ? 1.08f : 0.95f) * g_small_text : 0.0f;
    return std::max(U(css) * boost, floor_px) * line_per_em(font);
}

std::string in_lines(ImFont *font, float px, const char *text, float wrap) {
    return text_lines::wrapped(text, wrap,
                               [&](const char *a, const char *b) { return font->CalcTextSizeA(px, FLT_MAX, 0.0f, a, b).x; });
}

ImVec2 text_size(ImFont *font, float css, const char *text, float wrap = 0.0f) {
    font = hand(font, css, text);
    const float px = text_px(font, css);
    return font->CalcTextSizeA(px, FLT_MAX, 0.0f, wrap > 0.0f ? in_lines(font, px, text, wrap).c_str() : text);
}

void text_at(ImDrawList *dl, ImFont *font, float css, ImVec2 pos, ImU32 col, const char *text, float wrap = 0.0f) {
    font = hand(font, css, text);
    const float px = text_px(font, css);
    dl->AddText(font, px, pos, col, wrap > 0.0f ? in_lines(font, px, text, wrap).c_str() : text);
}

void load_fonts(float scale) {
    ImGuiIO &io = ImGui::GetIO();
    static const char *const kSystemFonts[] = {
        "C:/Windows/Fonts/segoeui.ttf",
        "/usr/share/fonts/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    };
    const char *system = nullptr;
    for (const char *candidate : kSystemFonts) {
        std::error_code ec;
        if (!std::filesystem::exists(candidate, ec)) continue;
        system = candidate;
        break;
    }
    // Each font, then the ones that complete it: ImGui 1.92.2 merges only into the last font added (it asserts).
    auto font = [&](const unsigned char *data, int size) {
        ImFontConfig embedded;
        embedded.FontDataOwnedByAtlas = false;
        ImFont *out = io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char *>(data), size, kFontPixels * scale, &embedded);
        embedded.MergeMode = true;
        io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char *>(kJapaneseFont), int(sizeof kJapaneseFont),
                                       kFontPixels * scale, &embedded);
        ImFontConfig merge;
        merge.MergeMode = true;
        if (system) io.Fonts->AddFontFromFileTTF(system, kFontPixels * scale, &merge);
        return out;
    };
    g_st.fonts.text = font(kTextFont, int(sizeof kTextFont));
    g_st.fonts.bold = font(kBoldFont, int(sizeof kBoldFont));
    g_st.fonts.heavy = font(kTitleFont, int(sizeof kTitleFont));
    g_st.fonts.label = font(kLabelFont, int(sizeof kLabelFont));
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

// see nav_ring.h; a menu opened with Esc has no frame, one opened with a gamepad has it
bool g_nav_ring = false;
bool nav_focused() { return ImGui::IsItemFocused() && GImGui->NavCursorVisible && g_nav_ring; }
// ImGui moves the cursor to another window at a press of X / Square (Alt on a keyboard), its own window switch, and
// so back to the top of the menu: those keys are held in our name, which leaves IsKeyPressed as it is.
void keep_window_keys() {
    for (const ImGuiKey key : {ImGuiKey_NavGamepadMenu, ImGuiKey_LeftAlt, ImGuiKey_RightAlt})
        if (!ImGui::GetKeyData(key)->Down) ImGui::SetKeyOwner(key, ImHashStr("window keys"));
}
// The button just given to a binding does nothing else until it is released: A asked again, B went back.
void lock_gamepad_keys() {
    for (int key = ImGuiKey_Gamepad_BEGIN; key < ImGuiKey_Gamepad_END; key++)
        ImGui::SetKeyOwner(ImGuiKey(key), ImHashStr("binding"), ImGuiInputFlags_LockUntilRelease);
}

void draw_focus_ring(ImDrawList *dl, ImVec2 lo, ImVec2 hi, float t, ImU32 col) {
    const float px = std::max(1.0f, ImGui::GetIO().DisplayFramebufferScale.x);
    const float width = std::max(g_high_contrast ? 3.0f : 2.0f, std::round(U(g_high_contrast ? 3.5f : 2.0f) * px)) / px;
    const float reach = U(3.0f) + ((hi.y - lo.y) * 0.5f + U(3.0f)) * std::fabs(t) + width + 1.0f;
    const ImVec4 clip = dl->_ClipRectStack.back();
    dl->PushClipRect(ImVec2(clip.x - reach, clip.y), ImVec2(clip.z + reach, clip.w), false);
    outline_slanted(dl, ImVec2(lo.x - U(3), lo.y - U(3)), ImVec2(hi.x + U(3), hi.y + U(3)), t, col, width, -1, U(5));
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

// A soft shadow under a shape, as the launcher's box-shadow draws it: the shape moved down by
// `dy` and blurred by a Gaussian of sigma blur/2. Drawn as stacked layers whose opacities add
// up to that curve. Not clipped to the window, like the launcher's shadows.
void glow(ImDrawList *dl, ImVec2 lo, ImVec2 hi, float t, ImU32 col, float blur, float dy, float r = -1) {
    if (blur <= 0) return;
    if (r < 0) r = U(4);
    const float strength = ((col >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f;
    const float sigma = blur / 2;
    const int layers = std::clamp(int(blur / std::max(U(2), 2.0f)), 6, 16);
    const float step = 2 * blur / float(layers);
    const float limit = std::min(hi.x - lo.x, hi.y - lo.y) / 2 - 1;
    auto level = [&](float e) { return strength * 0.5f * std::erfc(e / (sigma * 1.41421356f)); };
    dl->PushClipRectFullScreen();
    float below = 0;
    for (int i = 0; i < layers; i++) {
        const float e = blur - step * (float(i) + 0.5f);
        if (e < -limit) break;
        const float want = level(e);
        const float alpha = below >= 1 ? 0 : 1 - (1 - want) / (1 - below);
        below = want;
        if (alpha <= 0.002f) continue;
        const ImU32 c = faded(col, alpha / strength);
        fill_slanted(dl, ImVec2(lo.x - e, lo.y + dy - e), ImVec2(hi.x + e, hi.y + dy + e), t, c, c, -1,
                     std::max(0.0f, r + e));
    }
    dl->PopClipRect();
}

} // namespace
} // namespace frontend::pause_menu

#include "pause_look.h"

namespace frontend::pause_menu {
namespace {

void focus_ring(ImDrawList *dl, ImVec2 lo, ImVec2 hi, float t) {
    if (!nav_focused()) return;
    if (g_look) t = 0; // no slant
    draw_focus_ring(dl, lo, hi, t, g_look ? g_look->focus : kYellow);
}

bool item_disabled() { return (GImGui->CurrentItemFlags & ImGuiItemFlags_Disabled) != 0; }

// ===========================================================================================
// Widgets (the launcher's app.css: .sk, .act, .toggle, .seg, .slider, .key, .glyph), as in the
// DS engine's pause menu
// ===========================================================================================

enum class SkSize { Sm, Md, Lg, Side };
struct SkMetrics {
    float height, pad, font;
};
float g_side_font = 13.5f; // larger in a theme, when the names fit
SkMetrics metrics(SkSize size) {
    switch (size) {
    case SkSize::Sm: return {30, 14, 12.5f};
    case SkSize::Lg: return {46, 18, 13.5f};
    case SkSize::Side: return {38, 18, g_side_font};
    default: return {36, 18, 13.5f};
    }
}

enum class Tone { Glass, On, Red };

// A label may carry a small note after kSubLabel ("800 × 480" kSubLabel "×2"): the note is drawn
// smaller and fainter beside the label (the 3D resolution's multiple).
constexpr char kSubLabel = '\x1f';

// The small screen's mouse help: the owner's reference text (2026-12-21), the same in the DS
// games, IE3, the launcher, the site and the guides, in the six languages.
constexpr const char *kSmallScreenHint =
    "In widescreen mode, hold the right click to place the small screen where you want, use the wheel over it to change "
    "its size, and double right-click to put it back at its default place and size.";

float label_width(const char *label, float font) {
    const char *sub = std::strchr(label, kSubLabel);
    if (!sub) return text_size(g_st.fonts.label, font, label).x;
    const std::string main(label, sub);
    return text_size(g_st.fonts.label, font, main.c_str()).x + U(4) + text_size(g_st.fonts.text, font * 0.8f, sub + 1).x;
}

float sk_width(const char *label, const char *icon_name, SkSize size) {
    const SkMetrics m = metrics(size);
    float w = U(m.pad * 2);
    if (label && *label) w += label_width(label, m.font);
    if (icon_name) w += U(16) + (label && *label ? U(10) : 0);
    return w;
}

// A label with its small note, from x, centred on y.
void draw_label(ImDrawList *dl, float x, float y, float font, ImU32 ink, const char *label) {
    const char *sub = std::strchr(label, kSubLabel);
    const std::string main_text = sub ? std::string(label, sub) : std::string(label);
    const ImVec2 ts = text_size(g_st.fonts.label, font, main_text.c_str());
    text_at(dl, g_st.fonts.label, font, ImVec2(x, y - ts.y / 2), ink, main_text.c_str());
    if (!sub) return;
    const float small = font * 0.8f;
    const ImVec2 ss = text_size(g_st.fonts.text, small, sub + 1);
    text_at(dl, g_st.fonts.text, small, ImVec2(x + ts.x + U(4), y - ss.y / 2 + U(1)), faded(ink, 0.65f), sub + 1);
}

// The same in a room that it must not leave: a label the game's letters are too wide for is written in the font.
void draw_label_in(ImDrawList *dl, float x, float y, float font, float room, ImU32 ink, const char *label) {
    const bool letters = g_look_letters;
    if (letters && label_width(label, font) > room + 1) g_look_letters = false;
    draw_label(dl, x, y, font, ink, label);
    g_look_letters = letters;
}

// The launcher's .sk: a slanted glass shape (Tone::Glass), the chosen one in blue with its
// yellow notch (Tone::On) or the red one. `width` 0 fits the content, a negative one takes the
// rest of the line; the content is centred or, with `left`, starts at the padding.
bool sk_custom(const char *label, const char *icon_name, Tone tone, SkMetrics m, float width, bool left,
               const char *id, bool row = false) {
    float natural = U(m.pad * 2);
    if (label && *label) natural += label_width(label, m.font);
    if (icon_name) natural += U(16) + (label && *label ? U(10) : 0);
    if (width == 0) width = natural;
    if (width < 0) width = ImGui::GetContentRegionAvail().x;
    const float height = U(m.height);
    const ImVec2 lo = ImGui::GetCursorScreenPos(), hi(lo.x + width, lo.y + height);
    const bool disabled = item_disabled();
    const bool pressed = ImGui::InvisibleButton(id ? id : label, ImVec2(width, height), kNavButton);
    const bool hovered = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float alpha = disabled ? 0.45f : 1;

    ImU32 ink = kSkInk, main = kIconBlue, cut = rgba(10, 26, 66);
    if (g_look) { // `row`: a line of the menu on the left
        const bool lit = (hovered || held) && !disabled, dark = orange_look();
        if (row) look_row(dl, lo, hi, tone == Tone::On, lit);
        else look_pill(dl, lo, hi, tone == Tone::On ? Pill::On : tone == Tone::Red ? Pill::Red : Pill::Rest, lit, alpha);
        ink = main = dark || tone == Tone::On ? IM_COL32_WHITE : tone == Tone::Red ? g_look->red : g_look->ink;
        if (!dark && tone == Tone::Glass) main = g_look->title;
        cut = dark ? row ? tone == Tone::On || lit ? kDsChosen : kDsRow : rgba(57, 57, 57) : tone == Tone::On ? g_look->on : g_look->paper;
    } else if (tone == Tone::On) {
        fill_slanted(dl, lo, hi, kSkew, faded(kOnLeft, alpha), faded(kOnRight, alpha), -1, U(3));
        const float cy = (lo.y + hi.y) / 2;
        // The notch: a yellow band against the left edge, then a dark blue line.
        fill_slanted(dl, lo, ImVec2(lo.x + U(5), hi.y), kSkew, faded(kYellow, alpha), faded(kYellow, alpha), cy, U(3),
                     ImDrawFlags_RoundCornersLeft);
        fill_slanted(dl, ImVec2(lo.x + U(5), lo.y), ImVec2(lo.x + U(6), hi.y), kSkew, rgba(13, 63, 174), rgba(13, 63, 174), cy);
        fill_slanted(dl, ImVec2(lo.x + U(6), lo.y + U(1)), ImVec2(hi.x - U(1), lo.y + U(3)), kSkew,
                     faded(IM_COL32_WHITE, 0.35f), faded(IM_COL32_WHITE, 0.35f), cy);
        outline_slanted(dl, lo, hi, kSkew, faded(kOnEdge, alpha), U(1), -1, U(3));
        ink = IM_COL32_WHITE;
        main = IM_COL32_WHITE;
        cut = rgba(34, 113, 242);
    } else if (tone == Tone::Red) {
        const ImU32 bg = rgba(160, 30, 40, held ? 0.75f : 0.55f);
        fill_slanted(dl, lo, hi, kSkew, bg, bg, -1, U(3));
        outline_slanted(dl, lo, hi, kSkew, hovered ? rgba(255, 150, 150, 0.8f) : rgba(255, 120, 120, 0.45f), U(1), -1, U(3));
        ink = main = rgba(255, 208, 208);
        cut = rgba(110, 20, 30);
    } else {
        const ImU32 bg = rgba(6, 16, 44, held ? 0.9f : 0.72f);
        fill_slanted(dl, lo, hi, kSkew, bg, bg, -1, U(3));
        outline_slanted(dl, lo, hi, kSkew,
                        hovered && !disabled ? rgba(159, 211, 255, 0.6f) : rgba(120, 190, 255, 0.28f), U(1), -1, U(3));
    }
    focus_ring(dl, lo, hi, kSkew);

    // Content: [icon] [label], centred or from the padding (2 px further when chosen). A label
    // too long for the button first takes the padding and a tighter icon gap, then is drawn
    // smaller, so it never runs over the edge.
    float content = natural - U(m.pad * 2);
    float font = m.font, gap = U(10);
    const float edge = U(m.height) * kSkew / 2 + U(3);
    const float room = width - 2 * edge - (tone == Tone::On ? U(5) : 0);
    if (content > width - U(m.pad * 2) && label && *label) {
        if (icon_name) {
            content -= gap - U(6);
            gap = U(6);
        }
        if (content > room) {
            const float label_w = content - (icon_name ? U(16) + gap : 0);
            const float fit = label_w > 0 ? (label_w - (content - room)) / label_w : 1;
            font = m.font * std::max(0.7f, fit);
            content -= label_w * (1 - font / m.font);
        }
    }
    float x = left ? lo.x + U(m.pad) + (tone == Tone::On ? U(2) : 0) : lo.x + (width - content) / 2;
    const float cy = (lo.y + hi.y) / 2;
    if (icon_name) {
        draw_icon(dl, icon_name, ImVec2(x + U(8), cy), U(g_look ? 19 : 16), faded(main, alpha), cut, g_look ? 0 : kIconSkew);
        x += U(16) + (label && *label ? gap : 0);
    }
    if (label && *label) {
        draw_label_in(dl, x, cy, font, hi.x - edge - x, faded(ink, alpha), label);
    }
    return pressed && !disabled;
}

bool sk(const char *label, const char *icon_name, Tone tone, SkSize size, float width = 0, bool left = false,
        const char *id = nullptr) {
    return sk_custom(label, icon_name, tone, metrics(size), width, left, id, size == SkSize::Side || size == SkSize::Lg);
}

// A .sk of any height (the benchmark dialog's buttons).
bool slanted_button(const char *id, const char *label, const char *ico, float width, float height_css, Tone tone,
                    bool left_align = false) {
    SkMetrics m = metrics(SkSize::Md);
    m.height = height_css;
    return sk_custom(label, ico && *ico ? ico : nullptr, tone, m, width, left_align, id);
}

// The main action, in orange (.act): a white box with the play icon, the label in the title
// font, and stripes on the right.
bool act(const char *label, float width, float height_css = 52) {
    const float height = U(height_css);
    const ImVec2 lo = ImGui::GetCursorScreenPos(), hi(lo.x + width, lo.y + height);
    const bool pressed = ImGui::InvisibleButton(label, ImVec2(width, height), kNavButton);
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float cy = (lo.y + hi.y) / 2;
    if (g_look) {
        look_pill(dl, lo, hi, Pill::Main, hovered, 1);
        focus_ring(dl, lo, hi, 0);
        const float side = U(26 * height_css / 52);
        float css = 22 * height_css / 52;
        const float room = width - side - U(10) - 2 * U(12), wide = text_size(g_st.fonts.label, css, label).x;
        if (wide > room) css *= std::max(0.6f, room / wide);
        const ImU32 ink = orange_look() ? IM_COL32_WHITE : kNight;
        if (label[0] == '#') { // the narrow column: the icon alone
            draw_icon(dl, "play", ImVec2((lo.x + hi.x) / 2, cy), side, ink, ink, 0);
            return pressed;
        }
        const ImVec2 ts = text_size(g_st.fonts.label, css, label);
        const float x = lo.x + std::max(U(8), (width - side - U(10) - ts.x) / 2);
        draw_icon(dl, "play", ImVec2(x + side / 2, cy), side, ink, ink, 0);
        text_at(dl, g_st.fonts.label, css, ImVec2(x + side + U(10), cy - ts.y / 2), ink, label);
        return pressed;
    }
    glow(dl, lo, hi, kSkew, rgba(255, 120, 20, 0.45f), U(30), U(10));
    fill_slanted(dl, lo, hi, kSkew, hovered ? rgba(255, 134, 40) : kOrange, hovered ? rgba(255, 214, 98) : rgba(255, 201, 77),
                 -1, U(4));
    fill_slanted(dl, ImVec2(lo.x + U(2), lo.y + U(2)), ImVec2(hi.x - U(2), lo.y + U(5)), kSkew, faded(IM_COL32_WHITE, 0.4f),
                 faded(IM_COL32_WHITE, 0.4f), cy);
    // Stripes, fading in from the left (the launcher's mask).
    const float s_hi = hi.x - U(16), s_lo = s_hi - U(70);
    for (float x = s_lo; x + U(3) <= s_hi; x += U(9)) {
        const float a = 0.28f * (x - s_lo) / (s_hi - s_lo);
        fill_slanted(dl, ImVec2(x, lo.y + U(6)), ImVec2(x + U(3), hi.y - U(6)), kSkew, faded(IM_COL32_WHITE, a),
                     faded(IM_COL32_WHITE, a), cy);
    }
    outline_slanted(dl, lo, hi, kSkew, rgba(255, 233, 168), U(2), -1, U(4));
    focus_ring(dl, lo, hi, kSkew);
    // The box: white, its ring, a light orange bottom edge, the play icon.
    const float box_w = U(58 * height_css / 52), box_h = U(38 * height_css / 52);
    const ImVec2 b_lo(lo.x + U(10), cy - box_h / 2), b_hi(b_lo.x + box_w, b_lo.y + box_h);
    outline_slanted(dl, ImVec2(b_lo.x - U(1.5f), b_lo.y - U(1.5f)), ImVec2(b_hi.x + U(1.5f), b_hi.y + U(1.5f)), kSkew,
                    faded(IM_COL32_WHITE, 0.3f), U(3), cy, U(4.5f));
    fill_slanted(dl, b_lo, b_hi, kSkew, IM_COL32_WHITE, IM_COL32_WHITE, cy, U(3));
    fill_slanted(dl, ImVec2(b_lo.x, b_hi.y - U(3)), b_hi, kSkew, rgba(255, 217, 168), rgba(255, 217, 168), cy, U(3),
                 ImDrawFlags_RoundCornersBottom);
    draw_icon(dl, "play", ImVec2((b_lo.x + b_hi.x) / 2 + U(1), cy - U(1)), U(24 * height_css / 52), kOrange, IM_COL32_WHITE);
    const float font = 24 * height_css / 52;
    const ImVec2 ts = text_size(g_st.fonts.heavy, font, label);
    const ImVec2 at(b_hi.x + U(14), cy - ts.y / 2);
    text_at(dl, g_st.fonts.heavy, font, ImVec2(at.x, at.y + U(2)), rgba(140, 50, 0, 0.55f), label);
    text_at(dl, g_st.fonts.heavy, font, at, IM_COL32_WHITE, label);
    return pressed;
}

// The slanted on / off switch (.toggle). True when it was flipped.
constexpr float kToggleW = 48, kToggleH = 24;
bool toggle(const char *id, bool &on) {
    const ImVec2 lo = ImGui::GetCursorScreenPos(), hi(lo.x + U(kToggleW), lo.y + U(kToggleH));
    const bool disabled = item_disabled();
    const bool pressed = ImGui::InvisibleButton(id, ImVec2(U(kToggleW), U(kToggleH)), kNavButton) && !disabled;
    if (pressed) on = !on;
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float a = disabled ? 0.45f : 1, cy = (lo.y + hi.y) / 2;
    if (g_look) {
        const float side = hi.y - lo.y, r = orange_look() ? 0 : side / 2, in = U(orange_look() ? 5 : 3);
        look_field(dl, lo, hi, on, hovered && !disabled, a, r);
        const float kx = on ? hi.x - side : lo.x;
        const ImVec2 k_lo(kx + in, lo.y + in), k_hi(kx + side - in, hi.y - in);
        dl->AddRectFilled(k_lo, k_hi, faded(on || !orange_look() ? IM_COL32_WHITE : g_look->field_edge, a), r);
        if (!orange_look() && !on) dl->AddRect(k_lo, k_hi, faded(g_look->field_edge, a), r, 0, dot_px(1));
        focus_ring(dl, lo, hi, 0);
        return pressed;
    }
    if (on) {
        fill_slanted(dl, lo, hi, kSkew, faded(kOnLeft, a), faded(kOnRight, a), -1, U(3));
        outline_slanted(dl, lo, hi, kSkew, faded(kOnEdge, a), U(1), -1, U(3));
    } else {
        fill_slanted(dl, lo, hi, kSkew, rgba(255, 255, 255, 0.08f), rgba(255, 255, 255, 0.08f), -1, U(3));
        outline_slanted(dl, lo, hi, kSkew, hovered ? rgba(159, 211, 255, 0.6f) : rgba(120, 190, 255, 0.3f), U(1), -1, U(3));
    }
    const float knob_x = lo.x + U(on ? 25 : 3);
    const ImU32 knob = faded(on ? IM_COL32_WHITE : rgba(127, 147, 187), a);
    fill_slanted(dl, ImVec2(knob_x, lo.y + U(4)), ImVec2(knob_x + U(18), lo.y + U(20)), kSkew, knob, knob, cy, U(2));
    focus_ring(dl, lo, hi, kSkew);
    return pressed;
}

// A row of small .sk (.seg), one of them chosen.
float seg_width(const std::vector<std::string> &items) {
    float w = 0;
    for (const std::string &item : items) w += sk_width(item.c_str(), nullptr, SkSize::Sm);
    return w + U(4) * float(items.size() - 1);
}
// The rows a seg takes when it may be at most `max_w` wide.
int seg_rows(const std::vector<std::string> &items, float max_w) {
    int rows = 1;
    float x = 0;
    for (const std::string &item : items) {
        const float w = sk_width(item.c_str(), nullptr, SkSize::Sm);
        if (x > 0 && x + w > max_w) {
            rows++;
            x = 0;
        }
        x += w + U(4);
    }
    return rows;
}
// The size opt() gives a seg: its natural width, or, too wide for its line, the whole line
// (opt then puts it under the text) and the rows it wraps to there.
ImVec2 seg_box(const std::vector<std::string> &items) {
    const float room = ImGui::GetContentRegionAvail().x - U(6);
    const int rows = seg_rows(items, room);
    return ImVec2(rows > 1 ? room : seg_width(items), U(30) * float(rows) + U(4) * float(rows - 1));
}
// Choices side by side, wrapped to the space left on the line. Returns the index pressed, or -1.
int seg(const char *id, const std::vector<std::string> &items, int chosen) {
    int pressed = -1;
    ImGui::PushID(id);
    const ImVec2 start = ImGui::GetCursorScreenPos();
    const float max_w = ImGui::GetContentRegionAvail().x;
    float x = start.x, y = start.y;
    for (size_t i = 0; i < items.size(); i++) {
        const float w = sk_width(items[i].c_str(), nullptr, SkSize::Sm);
        if (x > start.x && x + w > start.x + max_w) {
            x = start.x;
            y += U(30) + U(4);
        }
        ImGui::SetCursorScreenPos(ImVec2(x, y));
        ImGui::PushID(int(i));
        if (sk(items[i].c_str(), nullptr, int(i) == chosen ? Tone::On : Tone::Glass, SkSize::Sm, 0, false, "##item")) {
            pressed = int(i);
        }
        ImGui::PopID();
        x += w + U(4);
    }
    ImGui::PopID();
    return pressed;
}

// A list to choose from, closed: the choice in use and an arrow. Pressed, it opens under it (over it when there is no
// room) with every choice; A, Enter or a click takes one, B, Escape or a click beside closes it.
struct OpenList {
    int frame = -1;      // the last one that drew an open list
    bool close = false;  // asked from outside: the key of the menu
};
OpenList g_open_list;
bool list_open() { return g_open_list.frame >= 0 && g_open_list.frame == ImGui::GetFrameCount(); }
constexpr float kListFont = 13, kListPad = 14, kListArrow = 24, kListIcon = 26;

float list_width(const std::vector<std::string> &items) {
    float w = U(150);
    for (const std::string &item : items) w = std::max(w, label_width(item.c_str(), kListFont) + U(kListPad * 2 + kListArrow));
    return std::min(w, (ImGui::GetContentRegionAvail().x - U(6)));
}

// Returns the choice pressed, or -1. `other`: what the closed list says when none of them is chosen. `mark`: an icon
// before the choice, the list wider by kListIcon.
int list_box(const char *id, const std::vector<std::string> &items, int chosen, const char *other = "", const char *mark = nullptr) {
    ImGui::PushID(id);
    const bool disabled = item_disabled();
    const float marked = mark ? U(kListIcon) : 0, width = list_width(items) + marked;
    const ImVec2 lo = ImGui::GetCursorScreenPos(), hi(lo.x + width, lo.y + U(30));
    if (ImGui::InvisibleButton("##list", ImVec2(width, U(30)), kNavButton) && !disabled) ImGui::OpenPopup("##choices");
    const bool open = ImGui::IsPopupOpen("##choices"), lit = open || (ImGui::IsItemHovered() && !disabled);
    ImDrawList*dl = ImGui::GetWindowDrawList();
    const float a = disabled ? 0.45f : 1, cy = (lo.y + hi.y) / 2;
    const ImU32 sign = !g_look ? kIconBlue : orange_look() ? kDsTitle : g_look->title;
    if (g_look) {
        look_field(dl, lo, hi, false, lit, a, U(6));
    } else {
        fill_slanted(dl, lo, hi, kSkew, rgba(6, 16, 44, open ? 0.9f : 0.72f), rgba(6, 16, 44, open ? 0.9f : 0.72f), -1, U(3));
        outline_slanted(dl, lo, hi, kSkew, lit ? rgba(159, 211, 255, 0.6f) : rgba(120, 190, 255, 0.28f), U(1), -1, U(3));
    }
    // A long choice is drawn smaller rather than over the arrow.
    const auto choice = [&](ImDrawList*on, float x, float y, float room, ImU32 ink, const char*text) {
        const float w = label_width(text, kListFont);
        draw_label_in(on, x, y, kListFont * (w > room ? std::max(0.7f, room / w) : 1), room, ink, text);
    };
    if (mark) draw_icon(dl, mark, ImVec2(lo.x + U(kListPad + 9), cy), U(18), sign, !g_look ? rgba(6, 16, 44) : g_look->field, 0);
    choice(dl, lo.x + U(kListPad) + marked, cy, width - marked - U(kListPad * 2 + kListArrow), faded(kInk, a), chosen >= 0 ? items[size_t(chosen)].c_str() : other);
    const ImVec2 c(hi.x - U(18), cy);
    const float r = U(4.5f), up = open ? -1.0f : 1.0f;
    const ImVec2 arrow[3] = {ImVec2(c.x - r, c.y - r * 0.5f * up), ImVec2(c.x, c.y + r * 0.6f * up), ImVec2(c.x + r, c.y - r * 0.5f * up)};
    dl->AddPolyline(arrow, 3, faded(sign, a), 0, U(2));
    focus_ring(dl, lo, hi, kSkew);

    int pressed = -1;
    if (open) {
        const float row = U(32), pad = U(5), edge = U(8);
        const ImGuiViewport *vp = ImGui::GetMainViewport();
        const float under = vp->Pos.y + vp->Size.y - hi.y - U(3) - edge, over = lo.y - vp->Pos.y - U(3) - edge;
        const float wanted = row * float(items.size()) + 2 * pad;
        const bool below = under >= wanted || under >= over;
        const float height = std::min(wanted, below ? under : over);
        ImGui::SetNextWindowPos(ImVec2(lo.x, below ? hi.y + U(3) : lo.y - U(3) - height));
        ImGui::SetNextWindowSize(ImVec2(width, height));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad, pad));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, orange_look() ? 0 : U(4));
        ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1);
        ImGui::PushStyleColor(ImGuiCol_PopupBg, g_look ? g_look->popup : g_high_contrast ? rgba(0, 0, 0) : rgba(9, 21, 54, 0.98f));
        ImGui::PushStyleColor(ImGuiCol_Border, g_look ? g_look->popup_edge : g_high_contrast ? rgba(255, 255, 255, 0.85f) : rgba(120, 190, 255, 0.5f));
        if (ImGui::BeginPopupEx(ImGui::GetID("##choices"), ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings)) {
            if (ImGui::IsWindowAppearing()) g_open_list.close = false; // asked of the list before
            g_open_list.frame = ImGui::GetFrameCount();
            ImDrawList*pl = ImGui::GetWindowDrawList();
            const float room = ImGui::GetContentRegionAvail().x;
            for (size_t i = 0; i < items.size(); i++) {
                const ImVec2 at = ImGui::GetCursorScreenPos(), end(at.x + room, at.y + row);
                const bool now = int(i) == chosen;
                ImGui::PushID(int(i));
                if (ImGui::InvisibleButton("##choice", ImVec2(room, row), kNavButton)) pressed = int(i);
                ImGui::PopID();
                if (ImGui::IsWindowAppearing() && (now || (chosen < 0 && i == 0))) {
                    ImGui::SetItemDefaultFocus();
                    ImGui::SetScrollHereY();
                }
                if (now && g_look) pl->AddRectFilled(at, end, g_look->on, orange_look() ? 0 : U(4));
                else if (now) pl->AddRectFilledMultiColor(at, end, kOnLeft, kOnRight, kOnRight, kOnLeft);
                else if (ImGui::IsItemHovered()) pl->AddRectFilled(at, end, g_look ? g_look->hover : rgba(120, 190, 255, 0.16f), U(3));
                if (nav_focused()) pl->AddRect(ImVec2(at.x + U(1), at.y + U(1)), ImVec2(end.x - U(1), end.y - U(1)), g_look ? g_look->focus : kYellow, U(3), 0, U(2));
                choice(pl, at.x + U(kListPad) - pad, (at.y + end.y) / 2, room - U(kListPad), now ? IM_COL32_WHITE : kSkInk, items[i].c_str());
            }
            if (pressed >= 0 || g_open_list.close) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        g_open_list.close = false;
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar(4);
    }
    ImGui::PopID();
    return pressed;
}

// The launcher's bar (.bar): slanted at its right end, the filled part orange to yellow.
void bar(ImDrawList *dl, ImVec2 lo, float width, float height, float part) {
    if (g_look) {
        const float r = orange_look() ? 0 : height / 2;
        look_field(dl, lo, ImVec2(lo.x + width, lo.y + height), false, false, 1, r);
        const float done = std::floor(width * std::clamp(part, 0.0f, 1.0f));
        if (done >= height) dl->AddRectFilled(lo, ImVec2(lo.x + done, lo.y + height), orange_look() ? kDsChosen : g_look->on, r);
        return;
    }
    const ImVec2 track[4] = {lo, ImVec2(lo.x + width, lo.y), ImVec2(lo.x + width - U(6), lo.y + height),
                             ImVec2(lo.x, lo.y + height)};
    dl->AddConvexPolyFilled(track, 4, rgba(255, 255, 255, 0.08f));
    const float w = width * std::clamp(part, 0.0f, 1.0f);
    if (w < U(1)) return;
    const ImVec2 done[4] = {lo, ImVec2(lo.x + w, lo.y), ImVec2(lo.x + std::max(0.0f, w - U(6)), lo.y + height),
                            ImVec2(lo.x, lo.y + height)};
    const int first = dl->VtxBuffer.Size;
    dl->AddConvexPolyFilled(done, 4, kOrange);
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, lo, ImVec2(lo.x + w, lo.y), kOrange, kYellow);
}

// A slider over lo..hi (.slider): the bar, its knob and the value. The value is stored only
// when released (or at each arrow press).
constexpr float kSliderW = 250;
struct HeldSlider {
    ImGuiID id = 0;
    int value = 0;
};
HeldSlider g_held;

bool slider(const char *id, int &value, int lo_value, int hi_value, int step, const char *suffix) {
    const ImVec2 start = ImGui::GetCursorScreenPos();
    const std::string widest = std::to_string(std::max(std::abs(lo_value), std::abs(hi_value))) + suffix;
    const float value_w = std::max(U(44), text_size(g_st.fonts.heavy, 15, widest.c_str()).x), gap = U(14);
    const float bar_w = U(kSliderW) - value_w - gap;
    const ImGuiID item = ImGui::GetID(id);
    int shown = g_held.id == item ? g_held.value : value;
    ImGui::InvisibleButton(id, ImVec2(bar_w, U(20)), kNavButton);
    const bool disabled = item_disabled();
    bool commit = false;
    if (!disabled && ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        const float f = (ImGui::GetIO().MousePos.x - start.x) / bar_w;
        shown = std::clamp(int(std::lround(lo_value + f * (hi_value - lo_value))), lo_value, hi_value);
        shown = lo_value + (shown - lo_value + step / 2) / step * step;
        shown = std::clamp(shown, lo_value, hi_value);
        g_held = {item, shown};
    } else if (g_held.id == item) {
        g_held.id = 0;
        commit = shown != value;
    }
    if (!disabled && ImGui::IsItemFocused()) {
        // Left and right change the value: the navigation must not also leave the slider.
        const ImGuiDir dir = GImGui->NavMoveDir;
        if ((GImGui->NavMoveSubmitted || GImGui->NavMoveScoringItems) && (dir == ImGuiDir_Left || dir == ImGuiDir_Right))
            ImGui::NavMoveRequestCancel();
        const bool left = ImGui::IsKeyPressed(ImGuiKey_LeftArrow) || ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft);
        const bool right = ImGui::IsKeyPressed(ImGuiKey_RightArrow) || ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight);
        if (left || right) {
            shown = std::clamp(value + (right ? step : -step), lo_value, hi_value);
            commit = shown != value;
        }
    }
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float a = disabled ? 0.45f : 1;
    const float part = float(shown - lo_value) / float(hi_value - lo_value);
    bar(dl, ImVec2(start.x, start.y + U(6)), bar_w, U(8), part);
    const float kx = start.x + (bar_w - U(6)) * part, ky = start.y + U(10);
    const ImVec2 k_lo(kx - U(5), ky - U(8)), k_hi(kx + U(5), ky + U(8));
    if (g_look) {
        const float r = orange_look() ? 0 : U(3), out = dot_px(1.5f);
        dl->AddRectFilled(ImVec2(k_lo.x - out, k_lo.y - out), ImVec2(k_hi.x + out, k_hi.y + out),
                          disabled ? g_look->field_edge : orange_look() ? kDsBlack : g_look->on, r);
        dl->AddRectFilled(k_lo, k_hi, disabled ? g_look->field : IM_COL32_WHITE, r);
    } else {
        glow(dl, k_lo, k_hi, kSkew, rgba(255, 200, 60, 0.45f * a), U(8), 0, U(3));
        fill_slanted(dl, k_lo, k_hi, kSkew, faded(IM_COL32_WHITE, a), faded(IM_COL32_WHITE, a), -1, U(3));
        outline_slanted(dl, k_lo, k_hi, kSkew, faded(kYellow, a), U(1), -1, U(3));
    }
    focus_ring(dl, ImVec2(start.x, start.y + U(2)), ImVec2(start.x + bar_w, start.y + U(18)), kSkew);
    const std::string text = std::to_string(shown) + suffix;
    const ImVec2 ts = text_size(g_st.fonts.heavy, 15, text.c_str());
    text_at(dl, g_st.fonts.heavy, 15, ImVec2(start.x + U(kSliderW) - ts.x, start.y + U(10) - ts.y / 2), faded(kInk, a),
            text.c_str());
    ImGui::SetCursorScreenPos(ImVec2(start.x, start.y + U(20)));
    ImGui::Dummy(ImVec2(U(kSliderW), 0));
    if (commit) value = shown;
    return commit;
}

// A key cap (.key): its width in screen pixels, and drawing it with its left edge at x,
// centred on the line cy. Arrows come from Kanit, which has them (Barlow has not).
bool has_arrow(const char *text) { return std::strstr(text, "\xE2\x86") != nullptr; }
float key_width(const char *text) {
    return std::max(U(22), text_size(has_arrow(text) ? g_st.fonts.label : g_st.fonts.bold, 11, text).x + U(12));
}
float draw_key(ImDrawList *dl, float x, float cy, const char *text) {
    const float w = key_width(text), h = U(20);
    const ImVec2 lo(x, cy - h / 2), hi(x + w, cy + h / 2);
    // Not blue in the two themes that have no blue ground.
    const bool arcade = orange_look(), dark = g_look && g_look->theme == MenuTheme::VictoryDark;
    dl->AddRectFilled(lo, hi, arcade ? rgba(40, 16, 12) : dark ? rgba(32, 60, 128) : rgba(22, 36, 74), U(3));
    dl->AddRect(lo, hi, arcade ? rgba(168, 84, 40) : dark ? rgba(82, 116, 190) : rgba(44, 63, 112), U(3), 0, U(1));
    dl->AddLine(ImVec2(lo.x + U(2), hi.y - U(1)), ImVec2(hi.x - U(2), hi.y - U(1)), arcade ? rgba(18, 7, 6) : dark ? rgba(20, 38, 86) : rgba(8, 15, 36), U(2));
    ImFont *font = has_arrow(text) ? g_st.fonts.label : g_st.fonts.bold;
    const ImVec2 ts = text_size(font, 11, text);
    text_at(dl, font, 11, ImVec2(x + (w - ts.x) / 2, cy - ts.y / 2 - U(0.5f)), g_look ? IM_COL32_WHITE : kSkInk, text);
    return w;
}

// A gamepad pill (.glyph-sh): LB, RT, Menu...
float pill_width(const char *text) { return std::max(U(26), text_size(g_st.fonts.heavy, 10, text).x + U(10)); }
float draw_pill(ImDrawList *dl, float x, float cy, const char *text) {
    const float w = pill_width(text), h = U(18);
    const ImVec2 lo(x, cy - h / 2), hi(x + w, cy + h / 2);
    dl->AddRectFilled(lo, hi, rgba(17, 24, 46), U(3));
    dl->AddRect(lo, hi, rgba(255, 255, 255, 0.3f), U(3), 0, U(1));
    const ImVec2 ts = text_size(g_st.fonts.heavy, 10, text);
    text_at(dl, g_st.fonts.heavy, 10, ImVec2(x + (w - ts.x) / 2, cy - ts.y / 2), IM_COL32_WHITE, text);
    return w;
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

// A face button by position (0 south, 1 east, 2 west, 3 north), drawn like the launcher's
// Glyph.tsx in a 22 px circle centred at c.
void draw_face(ImDrawList *dl, ImVec2 c, PadFamily family, int position) {
    const float r = U(10);
    const ImU32 body = family == PadFamily::Nintendo ? rgba(42, 47, 61) : rgba(17, 24, 46);
    dl->AddCircleFilled(c, r, body, 24);
    dl->AddCircle(c, r, rgba(255, 255, 255, 0.22f), 24, U(1.2f));
    if (family == PadFamily::PlayStation) {
        const float w = U(1.9f);
        switch (position) {
        case 0:
            dl->AddLine(ImVec2(c.x - U(3.8f), c.y - U(3.8f)), ImVec2(c.x + U(3.8f), c.y + U(3.8f)), rgba(143, 178, 255), w);
            dl->AddLine(ImVec2(c.x + U(3.8f), c.y - U(3.8f)), ImVec2(c.x - U(3.8f), c.y + U(3.8f)), rgba(143, 178, 255), w);
            break;
        case 1: dl->AddCircle(c, U(4.4f), rgba(255, 107, 107), 16, w); break;
        case 2:
            dl->AddRect(ImVec2(c.x - U(4), c.y - U(4)), ImVec2(c.x + U(4), c.y + U(4)), rgba(242, 143, 208), U(0.6f), 0, w);
            break;
        default:
            dl->AddTriangle(ImVec2(c.x, c.y - U(4.6f)), ImVec2(c.x + U(4.8f), c.y + U(3.6f)),
                            ImVec2(c.x - U(4.8f), c.y + U(3.6f)), rgba(79, 209, 165), w);
            break;
        }
        return;
    }
    static const char *const kXbox[] = {"A", "B", "X", "Y"};
    static const char *const kNintendo[] = {"B", "A", "Y", "X"};
    static const ImU32 kXboxColours[] = {rgba(95, 211, 95), rgba(255, 90, 90), rgba(79, 163, 255), rgba(255, 204, 51)};
    const char *letter = family == PadFamily::Nintendo ? kNintendo[position] : kXbox[position];
    const ImU32 col = family == PadFamily::Nintendo ? IM_COL32_WHITE : kXboxColours[position];
    const ImVec2 ts = text_size(g_st.fonts.heavy, 12, letter);
    text_at(dl, g_st.fonts.heavy, 12, ImVec2(c.x - ts.x / 2, c.y - ts.y / 2), col, letter);
}

// The d-pad (Glyph.tsx's dpad) with its up and down arrows, as in the footer.
void draw_dpad_glyph(ImDrawList *dl, ImVec2 c) {
    const float k = U(1);
    auto p = [&](float x, float y) { return ImVec2(c.x + (x - 11) * k, c.y + (y - 11) * k); };
    const ImVec2 cross[12] = {p(8, 1.5f), p(14, 1.5f), p(14, 8),     p(20.5f, 8), p(20.5f, 14), p(14, 14),
                              p(14, 20.5f), p(8, 20.5f), p(8, 14), p(1.5f, 14), p(1.5f, 8),  p(8, 8)};
    dl->AddConcavePolyFilled(cross, 12, rgba(17, 24, 46));
    dl->AddPolyline(cross, 12, rgba(255, 255, 255, 0.3f), ImDrawFlags_Closed, U(1.1f));
    dl->AddTriangleFilled(p(11, 3.6f), p(13.4f, 6.6f), p(8.6f, 6.6f), IM_COL32_WHITE);
    dl->AddTriangleFilled(p(11, 18.4f), p(8.6f, 15.4f), p(13.4f, 15.4f), IM_COL32_WHITE);
}

// ===========================================================================================
// The panel and its rows (.vp, .vt, .opt), as in the DS engine's pause menu
// ===========================================================================================

// The launcher's panel: a navy gradient, a cyan-to-blue strip on the top left and a faint
// hexagon pattern.
void panel_back(ImDrawList *dl, ImVec2 lo, ImVec2 hi) {
    if (g_look) return look_panel(dl, lo, hi);
    {
        const int first = dl->VtxBuffer.Size;
        dl->AddRectFilled(lo, hi, rgba(10, 24, 62, 0.97f), U(4));
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, lo, ImVec2(lo.x, hi.y),
                                                      rgba(10, 24, 62, 0.97f), rgba(6, 14, 40, 0.98f));
    }
    dl->PushClipRect(ImVec2(lo.x + U(2), lo.y + U(2)), ImVec2(hi.x - U(2), hi.y - U(2)), true);
    const float cw = U(30), ch = U(52), k = cw / 41.57f;
    const ImU32 hex = rgba(255, 255, 255, 0.06f);
    for (float y = lo.y; y < hi.y; y += ch) {
        for (float x = lo.x; x < hi.x; x += cw) {
            auto p = [&](float px, float py) { return ImVec2(x + px * k, y + py * k); };
            const ImVec2 h[6] = {p(20.78f, 0), p(41.57f, 12), p(41.57f, 36), p(20.78f, 48), p(0, 36), p(0, 12)};
            dl->AddPolyline(h, 6, hex, ImDrawFlags_Closed, 1.0f);
            dl->AddLine(p(20.78f, 48), p(20.78f, 72), hex, 1.0f);
        }
    }
    dl->PopClipRect();
    dl->AddRect(lo, hi, rgba(120, 190, 255, 0.12f), U(4), 0, 1.0f);
    const float strip_end = lo.x + (hi.x - lo.x) * 0.62f;
    const ImVec2 strip[4] = {lo, ImVec2(strip_end, lo.y), ImVec2(strip_end - U(6), lo.y + U(3)), ImVec2(lo.x, lo.y + U(3))};
    const int first = dl->VtxBuffer.Size;
    dl->AddConvexPolyFilled(strip, 4, kCyan);
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, lo, ImVec2(strip_end, lo.y), kCyan, kBlue);
}

ImU32 title_ink() { return g_look ? g_look->title : kYellow; }
ImU32 bright_ink() { return g_look ? kInk : IM_COL32_WHITE; } // a figure that stands out

// The ground of a question over the menu.
void dialog_back(ImDrawList *dl, ImVec2 lo, ImVec2 hi) {
    if (g_look) return look_panel(dl, ImVec2(lo.x + U(5), lo.y + U(5)), ImVec2(hi.x - U(5), hi.y - U(6))); // its own edge stays inside the window
    glow(dl, lo, hi, 0, rgba(0, 0, 0, 0.5f), U(24), U(8));
    panel_back(dl, lo, hi);
}

// A section title inside the panel (.vt): yellow, in the title font.
void section_header(const char *title, bool first = false) {
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImVec2 at = ImGui::GetCursorScreenPos();
    if (!first) at.y += U(16);
    const ImVec2 ts = text_size(g_st.fonts.heavy, 12.5f, title);
    text_at(dl, g_st.fonts.heavy, 12.5f, at, title_ink(), title);
    ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + ts.y + U(2)));
    ImGui::Dummy(ImVec2(1, 0));
}

// A section that opens and closes with a press on its title.
bool fold(const char *title, bool &open) {
    const ImVec2 lo(ImGui::GetCursorScreenPos().x, ImGui::GetCursorScreenPos().y + U(12));
    const ImVec2 ts = text_size(g_st.fonts.heavy, 12.5f, title), hi(lo.x + ts.x + U(34), lo.y + ts.y + U(10));
    ImGui::SetCursorScreenPos(lo);
    if (ImGui::InvisibleButton(title, ImVec2(hi.x - lo.x, hi.y - lo.y), kNavButton)) open = !open;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImU32 ink = ImGui::IsItemHovered() ? kInk : title_ink();
    text_at(dl, g_st.fonts.heavy, 12.5f, ImVec2(lo.x, lo.y + U(5)), ink, title);
    const ImVec2 c(lo.x + ts.x + U(18), (lo.y + hi.y) / 2);
    const float r = U(4.5f), up = open ? -1.0f : 1.0f;
    const ImVec2 arrow[3] = {ImVec2(c.x - r, c.y - r * 0.5f * up), ImVec2(c.x, c.y + r * 0.6f * up), ImVec2(c.x + r, c.y - r * 0.5f * up)};
    dl->AddPolyline(arrow, 3, ink, 0, U(2));
    focus_ring(dl, lo, hi, 0);
    ImGui::SetCursorScreenPos(ImVec2(lo.x, hi.y));
    ImGui::Dummy(ImVec2(1, 0));
    return open;
}

// A light remark (.opt-note).
void note_box(const char *text) {
    if (!text || !*text) return;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImVec2 at = ImGui::GetCursorScreenPos();
    at.y += U(10);
    const float wrap = std::max(U(40), ImGui::GetContentRegionAvail().x);
    const ImVec2 ts = text_size(g_st.fonts.text, 12, text, wrap);
    text_at(dl, g_st.fonts.text, 12, at, kMute, text, wrap);
    ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + ts.y));
    ImGui::Dummy(ImVec2(1, 0));
}

// A remark that must be seen (how to use a setting): yellow, a little larger than a note.
void tip_box(const char *text) {
    if (!text || !*text) return;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImVec2 at = ImGui::GetCursorScreenPos();
    at.y += U(8);
    const float wrap = std::max(U(40), ImGui::GetContentRegionAvail().x);
    const ImVec2 ts = text_size(g_st.fonts.label, 13.5f, text, wrap);
    text_at(dl, g_st.fonts.label, 13.5f, at, title_ink(), text, wrap);
    ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + ts.y + U(8)));
    ImGui::Dummy(ImVec2(1, 0));
}

// A setting (.opt): its name and description on the left, its control on the right (under them
// on a narrow panel), and a faint line below. `control` draws a control of cw x ch screen
// pixels from the cursor.
void opt(const char *name, const char *desc, float cw, float ch, const std::function<void()> &control, bool dim = false) {
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    constexpr float name_css = 14.5f, desc_css = 12.0f;
    const float width = ImGui::GetContentRegionAvail().x;
    bool stacked = cw > width * 0.6f;
    float text_w = 0, text_h = 0;
    ImVec2 ns, ds;
    auto measure = [&] {
        text_w = std::max(U(40), stacked ? width : width - cw - U(24));
        ns = text_size(g_st.fonts.label, name_css, name, text_w);
        ds = desc && *desc ? text_size(g_st.fonts.text, desc_css, desc, text_w) : ImVec2(0, 0);
        text_h = ns.y + ds.y;
    };
    measure();
    // Too wide to have the whole text beside it, it still goes on the line of the name when that is short.
    const auto headed = [&] { return stacked && text_size(g_st.fonts.label, name_css, name).x + U(24) + cw <= width; };
    const auto stacked_h = [&] { return headed() ? std::max(ns.y, ch) + U(4) + ds.y : text_h + U(8) + ch; };
    if (!stacked && text_h > ch) {
        const float beside = text_h;
        stacked = true;
        measure();
        if (stacked_h() >= beside) {
            stacked = false;
            measure();
        }
    }
    const float pad = U(8);
    const float height = stacked ? pad + stacked_h() + pad : pad + std::max(text_h, ch) + pad;
    const float a = dim ? 0.55f : 1;
    const bool on_line = headed();
    const float line = std::max(ns.y, ch);  // the name's and the control's, when they share it
    const float text_y = on_line ? p.y + pad + (line - ns.y) / 2 : stacked ? p.y + pad : p.y + (height - text_h) / 2;
    const float desc_y = on_line ? p.y + pad + line + U(4) : text_y + ns.y;
    text_at(dl, g_st.fonts.label, name_css, ImVec2(p.x, text_y), faded(kInk, a), name, text_w);
    if (ds.y > 0) text_at(dl, g_st.fonts.text, desc_css, ImVec2(p.x, desc_y), faded(kMute, a), desc, text_w);
    const ImVec2 at = on_line ? ImVec2(p.x + width - cw - U(4), p.y + pad + (line - ch) / 2) : stacked ? ImVec2(p.x + U(6), p.y + pad + text_h + U(8)) : ImVec2(p.x + width - cw - U(4), p.y + (height - ch) / 2);
    ImGui::SetCursorScreenPos(at);
    control();
    dl->AddLine(ImVec2(p.x, p.y + height - 0.5f), ImVec2(p.x + width, p.y + height - 0.5f), kLine, 1);
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + height));
    ImGui::Dummy(ImVec2(width, 0));
}

// A switch for a true / false setting; `disabled` dims it when it would have no effect.
bool toggle_row(const char *id, const char *label, bool &value, const char *hint = nullptr, bool disabled = false) {
    bool changed = false;
    opt(label, hint, U(kToggleW), U(kToggleH), [&] {
        ImGui::BeginDisabled(disabled);
        changed = toggle(id, value);
        ImGui::EndDisabled();
    }, disabled);
    return changed;
}

// A row with a list over a setting's values (`selected` -1 chooses none).
bool choice_row(const char *id, const char *label, int &selected, const std::vector<std::string> &options,
                const char *hint = nullptr, bool disabled = false) {
    int pressed = -1;
    opt(label, hint, list_width(options), U(30), [&] {
        ImGui::BeginDisabled(disabled);
        pressed = list_box(id, options, selected);
        ImGui::EndDisabled();
    }, disabled);
    if (pressed < 0 || pressed == selected) return false;
    selected = pressed;
    return true;
}

// A setting the other games have: shown for the day IE3 has it too (owner, 2026-12-26).
void missing_row(const char *name, const char *value) {
    int only = 0;
    choice_row(name, name, only, {value}, ui::L("Not in this game yet."), true);
}

// Inazuma Eleven GO has none of what sits on IE3's own code: the matches' levels, the text's speed, the buttons' matches.
bool g_ie3_rows = true;

// A slider row; `unit` follows the value after a space ("35 %").
bool slider_row(const char *id, const char *label, int &value, int min_v, int max_v, int step, const char *unit,
                const char *hint = nullptr, bool disabled = false) {
    bool changed = false;
    const std::string suffix = unit && *unit ? std::string(" ") + unit : std::string();
    opt(label, hint, U(kSliderW), U(20), [&] {
        ImGui::BeginDisabled(disabled);
        changed = slider((std::string("##") + id).c_str(), value, min_v, max_v, step, suffix.c_str());
        ImGui::EndDisabled();
    }, disabled);
    return changed;
}

// A key as the menu names it, in its language (the DS engine's key_label).
std::string key_label(int scancode) {
    const std::string name = key_display_name(scancode);
    static const std::pair<const char *, const char *> kNames[] = {
        {"Up", "\xE2\x86\x91"}, {"Down", "\xE2\x86\x93"}, {"Left", "\xE2\x86\x90"}, {"Right", "\xE2\x86\x92"},
        {"Left Alt", "Alt"}, {"Right Alt", "Alt Gr"}, {"Return", "Enter"}, {"Escape", "Esc"},
        {"PageUp", "Page Up"}, {"PageDown", "Page Down"}, {"CapsLock", "Caps Lock"}};
    for (const auto &[sdl, ours] : kNames)
        if (name == sdl) return ui::L(ours);
    if (name.rfind("Keypad ", 0) == 0) return ui::L("Num ") + name.substr(7);
    for (const char *same : {"Space", "Backspace", "Left Shift", "Right Shift", "Left Ctrl", "Right Ctrl", "Delete", "Insert", "Home", "End"})
        if (name == same) return ui::L(same);
    return name;
}

std::string format_key_list(const std::vector<int> &list) {
    if (list.empty()) return "-";
    std::string out;
    for (int sc : list) {
        if (!out.empty()) out += ", ";
        out += key_label(sc);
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

const char *times(int n) {
    static const char *const kTimes[] = {"", "×1", "×2", "×3", "×4", "×5", "×6", "×7", "×8", "×9", "×10"};
    return n >= 1 && n <= 10 ? kTimes[n] : "";
}

// The 3D resolution's choices, named by the size they draw the top screen at (a whole multiple
// of the 3DS's 400 x 240), with the multiple in small text (kSubLabel), as on the DS menu.
// Auto first, with the scale it has chosen in small when it is the one in use.
std::vector<std::string> resolution_names(int auto_scale, const std::vector<int> &steps) {
    auto named = [](const std::string &name, int n) { return name + kSubLabel + times(n); };
    auto size = [](int n) { return std::to_string(400 * n) + " × " + std::to_string(240 * n); };
    std::vector<std::string> out{auto_scale > 0 ? named(ui::L("Auto"), auto_scale) : std::string(ui::L("Auto")),
                                 named(ui::L("Original 3DS"), 1)};
    for (int n : steps)
        if (n > 1) out.push_back(named(size(n), n));
    return out;
}

// The Display page has the DS games' parts (ui.cpp), in their order and with their words. What a player changes first comes first, the rest is under ADVANCED: nothing is
// left out to make the page shorter (owner, 2026-12-25). Whose screens the game shows has no row: NTR_INTERFACE=native.

// How well the picture is drawn.
// Whether the renderer chosen lets the graphics card draw the 3D.
bool card_api(const Settings &s) { return s.video_api != "opengl" && s.video_api != "d3d11"; }

bool quality_rows() {
    Settings &s = settings();
    bool changed = false;
    section_header(ui::L("QUALITY"));

    // The same sizes as the DS games, and the one in use (5 and 7 only come from the file).
    std::vector<int> steps;
    for (int n = 1; n <= pica::kMaxResolutionScale; n++)
        if ((n != 5 && n != 7) || (!s.resolution_auto && s.resolution == n)) steps.push_back(n);
    int res_idx = 0;
    for (size_t i = 0; i < steps.size(); i++)
        if (!s.resolution_auto && steps[i] == s.resolution) res_idx = int(i) + 1;
    if (choice_row("disp_res", ui::L("3D resolution"), res_idx, resolution_names(s.resolution_auto ? g_st.auto_res_scale : 0, steps),
                   ui::L("How sharp the 3D is. A larger size asks more of your PC; Auto takes the largest one it keeps at full speed."))) {
        s.resolution_auto = res_idx == 0;
        if (res_idx > 0) s.resolution = steps[size_t(res_idx) - 1];
        changed = true;
    }

    // A shader pass on the finished picture: it needs the renderer to run on SDL_GPU this session.
    const bool on_gpu = g_st.active_renderer.rfind("SDL_GPU", 0) == 0;
    const char *needs_card = s.processor_3d && card_api(s) ? ui::L("Needs the graphics card: choose it in 3D drawn by, then start the game again.")
                                            : ui::L("Needs Vulkan or Metal: choose one in Renderer, then start the game again.");
    int smoothing = on_gpu && s.post_aa == "smaa" ? 1 : 0;
    if (choice_row("disp_aa", ui::L("Edge smoothing"), smoothing, {ui::L("Off"), "SMAA"},
                   on_gpu ? ui::L("Softens the jagged edges of the 3D.")
                          : needs_card, !on_gpu)) {
        s.post_aa = smoothing == 1 ? "smaa" : "off";
        changed = true;
    }

    changed |= toggle_row("disp_smooth_tex", ui::L("Texture smoothing"), s.smooth_textures,
                          ui::L("As on the 3DS: blends the pixels of the grounds and buildings. The characters stay sharp."));

    changed |= toggle_row("disp_hd_textures", ui::L("HD textures"), s.hd_textures,
                          on_gpu ? ui::L("Draws the game's 2D pictures again, larger and with smooth outlines. Off keeps their own pixels.")
                                 : needs_card, !on_gpu);
    return changed;
}

// What it shows.
bool picture_rows() {
    Settings &s = settings();
    bool changed = false;
    section_header(ui::L("PICTURE"));
    changed |= slider_row("disp_zoom", ui::L("Camera zoom"), s.camera_zoom, 60, 120, 5, "%",
                          ui::L("In the towns, with Widescreen on: under 100 shows more of the place, over 100 comes closer. 100 is the game's own view."));
    static const char *const kFonts[] = {"ds", "game_hd", "sharp"};
    int font = s.text_font == "ds" ? 0 : s.text_font == "sharp" ? 2 : 1;
    if (choice_row("disp_text_font", ui::L("Game font"), font, {ui::L("Original"), ui::L("Original, sharp"), "Barlow"},
                   ui::L("Original: the 3DS's letters, pixel for pixel. Original, sharp: the same ones, sharp at your screen's resolution. Barlow: this menu's font.")))
        s.text_font = kFonts[std::clamp(font, 0, 2)], changed = true;
    int flt_idx = s.filter_mode == "lcd" ? 1 : 0;
    if (choice_row("disp_flt", ui::L("Screen filter"), flt_idx, {ui::L("Pixels"), ui::L("3DS grid")},
                   ui::L("Pixels shows the 3DS's own, 3DS grid adds the lines of its screen."))) {
        s.filter_mode = flt_idx == 1 ? "lcd" : "nearest";
        changed = true;
    }

    return changed;
}

bool smoothness_rows() {
    Settings &s = settings();
    bool changed = false;
    section_header(ui::L("SMOOTHNESS"));
    // One list over interpolate_3d (the graphics card renderer alone makes in-between frames) and fps_cap. The game itself
    // draws one picture for two of the console's 60 refreshes; fps_cap = 30 stays in the file, for tools such as Lossless Scaling.
    std::vector<std::string> rates{std::string(ui::L("Original 3DS")) + " (30 FPS)"};
    if (s.gpu_renderer) rates.push_back("60 FPS"), rates.push_back(ui::L("Unlimited"));
    int rate = s.fps_cap == 30 || !s.gpu_renderer || !s.frame_interpolation ? 0 : s.fps_cap == 0 ? 2 : 1;
    if (choice_row("disp_rate", ui::L("Frame rate limit"), rate, rates,
                   ui::L("Original 3DS: 30 pictures a second, as on the console. 60 FPS and Unlimited draw others in between, for a smoother picture; Unlimited makes your PC work harder."))) {
        s.fps_cap = rate == 2 ? 0 : 60; // 0: unlimited
        s.frame_interpolation = rate != 0;
        changed = true;
    }
    int vs_idx = (s.vsync_mode == "on") ? 1 : (s.vsync_mode == "off" ? 2 : 0);
    if (choice_row("disp_vsync", ui::L("Vsync"), vs_idx, {ui::L("Auto"), ui::L("On"), ui::L("Off")},
                   ui::L("Shows each frame in step with the screen, so the picture neither judders nor tears while it scrolls. Auto turns it on for 60 Hz screens, where the game then follows the screen's pace."))) {
        s.vsync_mode = vs_idx == 1 ? "on" : (vs_idx == 2 ? "off" : "auto");
        changed = true;
    }

    changed |= toggle_row("disp_show_fps", ui::L("Show the FPS"), s.show_fps,
                          ui::L("The pictures per second, in the top left corner while you play."));

    return changed;
}

// Which screens, where and how large.
bool screens_rows() {
    Settings &s = settings();
    bool changed = false;
    section_header(ui::L("WINDOW"), true);

    if (g_phone_mode) {
        bool fullscreen = true;
        toggle_row("disp_fs", ui::L("Fullscreen"), fullscreen, ui::L("Always fullscreen on a phone."), true);
    } else {
        changed |= toggle_row("disp_fs", ui::L("Fullscreen"), s.fullscreen,
                              ui::L("Off: the game is in a window. F11 switches during the game."));
    }

    int ws_idx = (s.widescreen_mode == "16:10") ? 1
                 : (s.widescreen_mode == "16:9") ? 2
                 : (s.widescreen_mode == "21:9") ? 3
                 : (s.widescreen_mode == "off") ? 4
                                                : 0;
    const bool wide = s.widescreen_shape != "off";
    std::string ws_hint = g_phone_mode || s.both_screens ? ui::L("Widens the 3D without hiding the touch screen. Auto follows your screen's shape.")
                                      : ui::L("One screen large with the other small over it and the 3D widened to the screen's shape; Auto picks 16:10, 16:9, 21:9 or Off from your screen's shape.");
    if (s.widescreen_mode == "auto") ws_hint += std::string(" ") + ui::L("In use: ") + (wide ? s.widescreen_shape : std::string(ui::L("Off")));
    if (choice_row("disp_ws", ui::L("Widescreen"), ws_idx, {ui::L("Auto"), "16:10", "16:9", "21:9", ui::L("Off")},
                   ws_hint.c_str())) {
        static const char *const kWs[] = {"auto", "16:10", "16:9", "21:9", "off"};
        s.widescreen_mode = kWs[ws_idx];
        changed = true;
    }
    if (g_phone_mode) {
        bool unavailable = false;
        toggle_row("disp_secwin", ui::L("Second window"), unavailable, ui::L("Not available on this device."), true);
        int lay_idx = s.phone_screens == "stacked" ? 1 : s.phone_screens == "side-by-side" ? 2 : 0;
        if (choice_row("disp_lay", ui::L("Screen layout"), lay_idx,
                       {ui::L("Auto"), ui::L("Stacked (3DS)"), ui::L("Side by side")},
                       ui::L("Auto keeps the touch controls below the screens in portrait, beside them in landscape."))) {
            static const char *const kLayouts[] = {"auto", "stacked", "side-by-side"};
            s.phone_screens = kLayouts[lay_idx];
            changed = true;
        }
        changed |= toggle_row("disp_swap", ui::L("Swap the screens"), s.swap_screens,
                              ui::L("The top and bottom screens trade places."));
        int size = 0;
        choice_row("disp_winsize", ui::L("Window size"), size, {ui::L("Auto")}, ui::L("Not available on this device."), true);
        toggle_row("disp_integer", ui::L("Pixel-perfect scaling"), unavailable, ui::L("Not available on this device."), true);
        int touch_idx = s.touch_controls == "on" ? 1 : s.touch_controls == "off" ? 2 : 0;
        if (choice_row("disp_touch", ui::L("Touch controls"), touch_idx, {ui::L("Auto"), ui::L("On"), ui::L("Off")},
                       ui::L("Auto hides the controls when a gamepad is connected."))) {
            static const char *const modes[] = {"auto", "on", "off"};
            s.touch_controls = modes[touch_idx];
            changed = true;
        }
        tip_box(ui::L("<<: rewind (hold) · A*: Auto-A · >>: fast-forward."));
        const bool touch_disabled = s.touch_controls == "off";
        changed |= slider_row("disp_touch_alpha", ui::L("Opacity"), s.touch_opacity, 10, 100, 5, "%", nullptr, touch_disabled);
        changed |= slider_row("disp_touch_size", ui::L("Size"), s.touch_size, 50, 200, 5, "%", nullptr, touch_disabled);
        changed |= slider_row("disp_touch_hide", ui::L("Hide after"), s.touch_autohide, 0, 60, 1, "s",
                              ui::L("0 keeps the controls visible."), touch_disabled);
        if (trials_shown())
            changed |= toggle_row("disp_touch_left_handed", ui::L("Left-handed controls"), s.touch_left_handed,
                                  ui::L("Moves movement controls to the right and action buttons to the left. Screens and stylus stay unchanged."),
                                  touch_disabled);
        if (trials_shown() && android_haptic::available())
            changed |= toggle_row("disp_touch_haptic", ui::L("Haptic feedback"), s.touch_haptic,
                                  ui::L("A short system vibration for a touch control press. None for the stylus or a held control."), touch_disabled);
    } else {
        // The small screen has no setting: the player puts it where they want with the mouse in the game (sdl.cpp,
        // remembered in pip_spot, pip_x, pip_y and pip_size). The owner's reference text.
        if (wide && !s.second_window && !s.both_screens) tip_box(ui::L(kSmallScreenHint));

        changed |= toggle_row("disp_secwin", ui::L("Second window"), s.second_window,
                              ui::L("Opens the top screen in a separate window you can move to another monitor; closing it goes back to one window."));

        // With Widescreen on, one screen is large with the other small over it, whatever the layout (Settings::layout_in_use).
        if (!s.second_window && s.both_screens) {
            int lay_idx = s.screen_layout == "side-by-side";
            if (choice_row("disp_lay", ui::L("Screen layout"), lay_idx, {ui::L("Stacked (3DS)"), ui::L("Side by side")})) {
                s.screen_layout = lay_idx ? "side-by-side" : "stacked";
                changed = true;
            }
        } else if (!s.second_window && !wide) {
            int lay_idx = (s.screen_layout == "side-by-side") ? 1
                          : (s.screen_layout == "single") ? 2
                          : (s.screen_layout == "hybrid") ? 3
                                                          : 0;
            if (choice_row("disp_lay", ui::L("Screen layout"), lay_idx,
                           {ui::L("Stacked (3DS)"), ui::L("Side by side"), ui::L("Single screen"), ui::L("Hybrid")},
                           ui::L("How the two 3DS screens share the window when Widescreen is off: Stacked as on the 3DS, Hybrid with one screen large beside the other small one."))) {
                static const char *const kLayouts[] = {"stacked", "side-by-side", "single", "hybrid"};
                s.screen_layout = kLayouts[lay_idx];
                changed = true;
            }
        }
        changed |= toggle_row("disp_swap", ui::L("Swap the screens"), s.swap_screens,
                              ui::L("The top and bottom screens trade places (F4 during the game)."));
        // Stacked and side by side keep the 3DS screens' shape: the window can be sized in whole
        // multiples of them, and the picture enlarged by whole multiples only.
        const std::string layout = s.layout_in_use();
        const bool scaled = !s.second_window && (layout == "stacked" || layout == "side-by-side");
        if (scaled) {
            int win_idx = std::clamp(s.window_scale, 1, 4) - 1;
            if (choice_row("disp_winsize", ui::L("Window size"), win_idx, {times(1), times(2), times(3), times(4)},
                           ui::L("The window's size in multiples of the 3DS screens: ×2 is twice their size."))) {
                s.window_scale = win_idx + 1;
                changed = true;
            }
        }
        if (scaled || s.second_window) {
            changed |= toggle_row("disp_integer", ui::L("Pixel-perfect scaling"), s.integer_scale,
                                  ui::L("Enlarges only by whole multiples so every pixel has the same size; black bands fill the rest."));
        }
    }
    return changed;
}

// The benchmark of the 3D resolutions, as on the DS games; an achievement asks for it.
bool benchmark_row() {
    Settings &s = settings();
    bool changed = false;
    if (g_st.cb.benchmark_status) {
        const BenchmarkUi bench = g_st.cb.benchmark_status();
        if (bench.available) {
            if (bench.running) {
                char desc[256];
                const int pct = int(std::lround(std::clamp(bench.progress, 0.0f, 1.0f) * 100.0f));
                if (bench.in_warmup) {
                    std::snprintf(desc, sizeof desc,
                                  ui::L("Measuring ×%d (%d/%d): warming up (%d%%). Resume the game to continue."),
                                  bench.current_scale, bench.phase_index, bench.total_phases, pct);
                } else {
                    std::snprintf(desc, sizeof desc, ui::L("Measuring ×%d (%d/%d): %d%%. Resume the game to continue."),
                                  bench.current_scale, bench.phase_index, bench.total_phases, pct);
                }
                const char *stop_label = ui::L("Stop");
                opt(ui::L("Performance benchmark"), desc, sk_width(stop_label, nullptr, SkSize::Sm), U(30), [&] {
                    if (sk(stop_label, nullptr, Tone::Red, SkSize::Sm, 0, false, "##bench_stop") && g_st.cb.benchmark_stop)
                        g_st.cb.benchmark_stop();
                });
            } else if (bench.completed && bench.recommended_scale >= 1) {
                char desc[320];
                if (bench.limited_3d) {
                    std::snprintf(desc, sizeof desc,
                                  ui::L("Recommended 3D resolution: ×%d (no 3D frames observed: run during a 3D scene for full accuracy)."),
                                  bench.recommended_scale);
                } else {
                    std::snprintf(desc, sizeof desc, ui::L("Recommended 3D resolution: ×%d (average %.1f ms, p95 %.1f ms)."),
                                  bench.recommended_scale, bench.recommended_mean_ms, bench.recommended_p95_ms);
                }
                char apply_label[64];
                std::snprintf(apply_label, sizeof apply_label, ui::L("Apply ×%d"), bench.recommended_scale);
                const char *rerun_label = ui::L("Run again");
                const float apply_w = sk_width(apply_label, "check", SkSize::Sm);
                const float rerun_w = sk_width(rerun_label, "refresh", SkSize::Sm);
                const float gap = U(8);
                const bool already_applied = (!s.resolution_auto && s.resolution == bench.recommended_scale);
                opt(ui::L("Performance benchmark"), desc, apply_w + gap + rerun_w, U(30), [&] {
                    const ImVec2 pos = ImGui::GetCursorScreenPos();
                    if (sk(apply_label, "check", already_applied ? Tone::Glass : Tone::On, SkSize::Sm, 0, false,
                           "##bench_apply")) {
                        s.resolution_auto = false;
                        s.resolution = std::clamp(bench.recommended_scale, 1, pica::kMaxResolutionScale);
                        changed = true;
                        if (g_st.cb.benchmark_applied) g_st.cb.benchmark_applied(s.resolution);
                    }
                    ImGui::SetCursorScreenPos(ImVec2(pos.x + apply_w + gap, pos.y));
                    if (sk(rerun_label, "refresh", Tone::Glass, SkSize::Sm, 0, false, "##bench_rerun") &&
                        g_st.cb.benchmark_start) {
                        g_st.show_bench_modal = false;
                        g_st.cb.benchmark_start();
                        g_st.pending_action = Action::Resume;
                    }
                });
            } else {
                const char *run_label = ui::L("Run benchmark");
                opt(ui::L("Performance benchmark"),
                    ui::L("Measures 3D resolutions from ×1 to ×4 over about a minute during gameplay and recommends the highest smooth setting for your PC."),
                    sk_width(run_label, "play", SkSize::Sm), U(30), [&] {
                        if (sk(run_label, "play", Tone::Glass, SkSize::Sm, 0, false, "##bench_start") && g_st.cb.benchmark_start) {
                            g_st.show_bench_modal = false;
                            g_st.cb.benchmark_start();
                            g_st.pending_action = Action::Resume;
                        }
                    });
            }
        }
    }
    return changed;
}

// What most players never need.
bool advanced_rows() {
    Settings &s = settings();
    bool changed = false;
    static bool open = std::getenv("NTR_UI_ADVANCED") != nullptr; // for the captures
    if (!fold(ui::L("ADVANCED"), open)) return false;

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
    std::string api_hint = ui::L("How the game shows its picture through your graphics card; Auto picks Vulkan or Metal when it can. Used when the game starts.");
    if (!g_st.active_renderer.empty()) api_hint += std::string(" ") + ui::L("In use: ") + g_st.active_renderer;
    if (choice_row("disp_api", ui::L("Renderer"), api_idx, api_labels, api_hint.c_str())) {
        s.video_api = apis[size_t(api_idx)].value;
        changed = true;
    }
    // What draws the 3D. The other backends leave it to the processor.
    const bool can = card_api(s);
    int drawn = can && !s.processor_3d ? 1 : 0;
    const bool refused = drawn && g_st.card_refused;
    if (choice_row("disp_3d_by", ui::L("3D drawn by"), drawn, {ui::L("Processor"), ui::L("Graphics card")},
                   !can      ? ui::L("Needs Vulkan or Metal: choose one in Renderer, then start the game again.")
                   : refused ? ui::L("Your graphics card or its driver could not do it: the processor draws the 3D. The game's log says why.")
                             : ui::L("The graphics card keeps the large sizes smooth; the processor works on every PC. Used when the game starts."),
                   !can)) {
        s.processor_3d = drawn == 0;
        changed = true;
    }
    s.gpu_renderer = can && !s.processor_3d;
    changed |= benchmark_row();
    missing_row(ui::L("3D test"), ui::L("Run benchmark")); // the DS games compare their two ways of drawing the 3D
    return changed;
}

// [video] theme: the look of the launcher and of this menu. Inazuma at the start.
bool theme_row() {
    if (!g_ie3_rows) return missing_row(ui::L("Theme"), "Inazuma"), false; // Inazuma Eleven GO has none
    static const char *const kThemes[] = {"inazuma", "arcade", "victory_dark", "victory_light"}; // the launcher's names, in its order
    Settings &s = settings();
    int theme = 0;
    for (int i = 0; i < 4; i++)
        if (s.theme == kThemes[i]) theme = i;
    if (!choice_row("disp_theme", ui::L("Theme"), theme, {"Inazuma", "Arcade", "Victory Dark", "Victory Light"},
                    ui::L("The look of the launcher, of this menu and of the modern menus.")))
        return false;
    s.theme = kThemes[theme];
    return true;
}

// [video] game_menus: the console's screens, or the menus and the dialogues in the theme.
bool game_menus_row() {
    if (!g_ie3_rows) return missing_row(ui::L("Game menus"), ui::L("Original 3DS")), false; // Inazuma Eleven GO has none
    Settings &s = settings();
    int modern = s.modern_menus;
    if (!choice_row("disp_game_menus", ui::L("Game menus"), modern, {ui::L("Original 3DS"), ui::L("Modern menus")},
                    ui::L("Original 3DS: the console's own screens. Modern: the menus, their pages and the dialogues, in your theme.")))
        return false;
    s.modern_menus = modern;
    use_themed_menus(s.modern_menus);
    return true;
}

void draw_display_page() {
    bool changed = screens_rows();
    changed |= quality_rows();
    changed |= picture_rows();
    changed |= smoothness_rows();
    section_header(ui::L("APPEARANCE"));
    changed |= theme_row();
    changed |= game_menus_row();
    changed |= advanced_rows();
    if (!changed) return;
    if (g_st.cb.on_display_changed) g_st.cb.on_display_changed();
    else settings().save();
}

// The volume, with the button that cuts the sound beside it.
bool volume_row() {
    Settings &s = settings();
    bool changed = false;
    const float button = U(38), gap = U(12);
    opt(ui::L("Main volume"), s.mute ? ui::L("The sound is muted.") : ui::L("The game's volume, from 0 (silent) to 100."),
        button + gap + U(kSliderW), U(30), [&] {
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const bool muted = s.mute;
            if (sk("", "speaker", muted ? Tone::Red : Tone::Glass, SkSize::Sm, button, false, "##mute")) s.mute = !muted, changed = true;
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", muted ? ui::L("Turn the sound back on") : ui::L("Mute"));
            if (muted) { // struck out
                const ImVec2 c(at.x + button / 2, at.y + U(15));
                ImGui::GetWindowDrawList()->AddLine(ImVec2(c.x - U(9), c.y - U(9)), ImVec2(c.x + U(9), c.y + U(9)), bright_ink(), U(2));
            }
            ImGui::SetCursorScreenPos(ImVec2(at.x + button + gap, at.y + U(5)));
            ImGui::BeginDisabled(muted);
            changed |= slider("##snd_vol", s.volume, 0, 100, 5, " %");
            ImGui::EndDisabled();
        });
    return changed;
}

// The game's own settings, which its menu has in "Paramètres": one side changes the other. They are in its save, whose values are
// left as they are. A goal watched again is another state of the game.
bool game_setting_row(const char *id, const char *name, const char *hint, bool game::GameSettings::*value, const char *off, const char *on) {
    game::GameSettings now = game::game_settings::now();
    if (!now.known || goal_replay::active()) return false;
    int chosen = now.*value ? 1 : 0;
    if (!choice_row(id, name, chosen, {off, on}, hint)) return false;
    now.*value = chosen == 1;
    game::game_settings::change(now);
    return true;
}

// A level of its own under the main volume (the DS engine's level_row, same texts). The game's own screen changes it too,
// and writes what it holds as it closes: not both at once.
bool level_row(const char *id, const char *name, const char *desc, int &level) {
    if (!slider_row(id, name, level, 0, 100, 5, "%", desc, settings().mute || game::game_settings::own_screen())) return false;
    settings().game_levels_read = true; // chosen: no save's own takes its place
    return true;
}

void hold_b_row() {
    game_setting_row("game_b", ui::L("Hold B to"), ui::L("Without B, you do the other one. The game's own setting, the same as in its menu."),
                     &game::GameSettings::b_walks, ui::L("Run"), ui::L("Walk"));
}

void draw_sound_page() {
    Settings &s = settings();
    bool changed = false;

    section_header(ui::L("SOUND"), true);

    changed |= volume_row();
    changed |= level_row("snd_music", ui::L("Music volume"), ui::L("The music alone, under the main volume. 100 is as the game plays it."), s.music_volume);
    changed |= level_row("snd_effects", ui::L("Sound effects"), ui::L("The effects and the voices, under the main volume. 100 is as the game plays them."), s.effects_volume);
    game_setting_row("game_listen", ui::L("Audio output"), ui::L("The game's own setting, the same as in its menu. Kept when you save in the game."),
                     &game::GameSettings::headphones, ui::L("Speakers"), ui::L("Headphones"));
    missing_row(ui::L("Sound quality"), ui::L("Original 3DS"));
    changed |= toggle_row("snd_bg", ui::L("Mute in the background"), s.mute_in_background,
                          ui::L("No sound while another window is active."), s.mute);
    // [audio] mono has no row (owner, 2026-12-25): the file alone has it. Nor the buffer's size, but in trials.
    int buffering = std::clamp(s.audio_latency, 0, 2);
    if (trials_shown() && choice_row("snd_lat", ui::L("Audio buffering"), buffering, {ui::L("Low"), ui::L("Normal"), ui::L("High")},
                   ui::L("Audio buffer size: choose High if you hear crackles on a busy PC."))) {
        s.audio_latency = buffering;
        changed = true;
    }

    if (changed) {
        s.save();
        if (g_st.cb.on_audio_changed) g_st.cb.on_audio_changed();
    }
}

// Puts slot `slot` of a binding list to `code` (-1 adds it); an input already listed is not repeated.
void apply_captured_binding(std::vector<int> &list, int code, int slot) {
    if (slot >= 0 && slot < int(list.size())) {
        list[size_t(slot)] = code;
        for (size_t i = 0; i < list.size(); ++i) {
            if (int(i) != slot && list[i] == code) {
                list.erase(list.begin() + long(i));
                break;
            }
        }
        return;
    }
    if (std::find(list.begin(), list.end(), code) == list.end()) list.push_back(code);
}

// An input of a controller in its chip, as on the DS menu: the button or the direction drawn, else its name in a pill,
// with what the stick does in words (a click, a direction).
struct PadView {
    bool drawn = false;
    std::string pill, caption;
};
PadView pad_view(int code, PadFamily fam) {
    PadView v;
    switch (code) {
    case SDL_GAMEPAD_BUTTON_SOUTH: case SDL_GAMEPAD_BUTTON_EAST: case SDL_GAMEPAD_BUTTON_WEST: case SDL_GAMEPAD_BUTTON_NORTH:
    case SDL_GAMEPAD_BUTTON_DPAD_UP: case SDL_GAMEPAD_BUTTON_DPAD_DOWN: case SDL_GAMEPAD_BUTTON_DPAD_LEFT: case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
        v.drawn = true;
        return v;
    case SDL_GAMEPAD_BUTTON_LEFT_STICK: case SDL_GAMEPAD_BUTTON_RIGHT_STICK: v.caption = ui::L("click"); break;
    case PAD_LEFTX_NEG: v.pill = "LS", v.caption = "\xE2\x86\x90"; return v;
    case PAD_LEFTX_POS: v.pill = "LS", v.caption = "\xE2\x86\x92"; return v;
    case PAD_LEFTY_NEG: v.pill = "LS", v.caption = "\xE2\x86\x91"; return v;
    case PAD_LEFTY_POS: v.pill = "LS", v.caption = "\xE2\x86\x93"; return v;
    case PAD_RIGHTX_NEG: v.pill = "RS", v.caption = "\xE2\x86\x90"; return v;
    case PAD_RIGHTX_POS: v.pill = "RS", v.caption = "\xE2\x86\x92"; return v;
    case PAD_RIGHTY_NEG: v.pill = "RS", v.caption = "\xE2\x86\x91"; return v;
    case PAD_RIGHTY_POS: v.pill = "RS", v.caption = "\xE2\x86\x93"; return v;
    default: break;
    }
    v.pill = pad_label_for_family(code, fam);
    return v;
}
float pad_view_width(const PadView &v) {
    if (v.drawn) return U(22);
    return pill_width(v.pill.c_str()) + (v.caption.empty() ? 0 : U(6) + text_size(g_st.fonts.label, 12.5f, v.caption.c_str()).x);
}
void draw_pad_glyph_scaled(ImDrawList *dl, float anchor_x, float cy, float max_w, float sz, float scale, int code, PadFamily fam, bool right_align);

// The chips of one binding (as on the DS menu): each input (pressing it waits for a new one in
// its place; Delete, the gamepad's X/Square or a right click removes it), then "+" to add one.
// With `draw` false it only measures; returns the width.
float binding_chips(const char *id, bool is_shortcut, int index, bool is_pad, bool draw) {
    Settings &s = settings();
    std::vector<int> &list = is_pad ? (is_shortcut ? s.shortcut_pad[index] : s.pad_list[index])
                                    : (is_shortcut ? s.shortcut_keys[index] : s.key_list[index]);
    const bool waiting = g_st.capturing && g_st.capture_gamepad == is_pad && g_st.capture_shortcut == is_shortcut &&
                         g_st.capture_index == index;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImVec2 start = ImGui::GetCursorScreenPos();
    float x = start.x;
    const float h = U(30), pad = U(12), cy = start.y + h / 2;
    const char *wait_text = ui::L("Press a key…");
    const PadFamily fam = active_pad_family();
    // 0 nothing, 1 pressed, 2 removal asked
    auto chip = [&](const char *chip_id, float content_w, bool faint, bool yellow,
                    const std::function<void(float)> &inside) -> int {
        const float w = content_w + pad * 2;
        int result = 0;
        if (draw) {
            ImGui::SetCursorScreenPos(ImVec2(x, start.y));
            const bool pressed = ImGui::InvisibleButton(
                chip_id, ImVec2(w, h), kNavButton | ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
            const bool hovered = ImGui::IsItemHovered();
            const ImVec2 lo(x, start.y), hi(x + w, start.y + h);
            if (g_look) {
                look_field(dl, lo, hi, false, yellow || hovered, faint && !hovered ? 0.55f : 1, U(6));
            } else {
                const ImU32 bg = yellow ? rgba(255, 211, 77, 0.1f) : faint ? rgba(255, 255, 255, 0.03f) : rgba(6, 16, 44, 0.72f);
                fill_slanted(dl, lo, hi, kSkew, bg, bg, -1, U(3));
                const ImU32 edge = yellow ? kYellow : hovered ? rgba(159, 211, 255, 0.6f) : rgba(120, 190, 255, faint ? 0.2f : 0.28f);
                outline_slanted(dl, lo, hi, kSkew, edge, U(1), -1, U(3));
            }
            focus_ring(dl, lo, hi, kSkew);
            inside(x + pad);
            if (pressed) result = ImGui::IsMouseReleased(ImGuiMouseButton_Right) ? 2 : 1;
            if (ImGui::IsItemFocused() &&
                (ImGui::IsKeyPressed(ImGuiKey_Delete, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceLeft, false))) {
                result = 2;
            }
        }
        x += w + U(8);
        return result;
    };
    auto start_capture = [&](int slot) {
        g_st.capturing = true;
        g_st.capture_gamepad = is_pad;
        g_st.capture_shortcut = is_shortcut;
        g_st.capture_index = index;
        g_st.capture_slot = slot;
        if (!is_shortcut && index >= 0 && index < CONTROL_COUNT) g_st.diagram_selected = index;
    };
    ImGui::PushID(id);
    int remove = -1;
    for (size_t i = 0; i < list.size(); i++) {
        const bool this_one = waiting && g_st.capture_slot == int(i);
        const std::string name = is_pad ? pad_label_for_family(list[i], fam) : key_label(list[i]);
        const char *shown = this_one ? wait_text : name.c_str();
        const bool as_pad = is_pad && !this_one;
        const PadView view = as_pad ? pad_view(list[i], fam) : PadView();
        const float cw = as_pad ? pad_view_width(view) : text_size(g_st.fonts.label, 12.5f, shown).x;
        ImGui::PushID(int(i));
        const int r = chip("##chip", cw, false, this_one, [&](float cx) {
            if (as_pad && view.drawn) return draw_pad_glyph_scaled(dl, cx, cy, U(22), U(22), U(1), list[i], fam, false);
            if (as_pad) {
                cx += draw_pill(dl, cx, cy, view.pill.c_str()) + U(6);
                const ImVec2 ts = text_size(g_st.fonts.label, 12.5f, view.caption.c_str());
                return text_at(dl, g_st.fonts.label, 12.5f, ImVec2(cx, cy - ts.y / 2), kSkInk, view.caption.c_str());
            }
            const ImVec2 ts = text_size(g_st.fonts.label, 12.5f, shown);
            text_at(dl, g_st.fonts.label, 12.5f, ImVec2(cx, cy - ts.y / 2), this_one ? title_ink() : kSkInk, shown);
        });
        ImGui::PopID();
        if (r == 1) start_capture(int(i));
        if (r == 2) remove = int(i);
    }
    const bool adding = waiting && g_st.capture_slot < 0;
    const char *add_text = adding ? wait_text : "+";
    ImFont *add_font = adding ? g_st.fonts.label : g_st.fonts.heavy;
    const float add_size = adding ? 12.5f : 17;
    const float add_w = text_size(add_font, add_size, add_text).x;
    if (chip("##add", add_w, true, adding, [&](float cx) {
            const ImVec2 ts = text_size(add_font, add_size, add_text);
            text_at(dl, add_font, add_size, ImVec2(cx, cy - ts.y / 2), adding ? title_ink() : kMute, add_text);
        }) == 1) {
        start_capture(-1);
    }
    ImGui::PopID();
    if (remove >= 0) {
        list.erase(list.begin() + remove);
        if (!is_shortcut) s.sync_primary_bindings();
        s.save();
    }
    return x - start.x - U(8);
}

void draw_binding_row(const char *id, const char *label, bool is_shortcut, int index, bool is_pad,
                      const char *hint = nullptr) {
    const float w = binding_chips(id, is_shortcut, index, is_pad, false);
    opt(label, hint, w, U(30), [&] { binding_chips(id, is_shortcut, index, is_pad, true); });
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
    case SDL_SCANCODE_KP_ENTER: return ui::L("Enter");
    case SDL_SCANCODE_BACKSPACE: return "Bksp";
    case SDL_SCANCODE_LSHIFT: return "LShift";
    case SDL_SCANCODE_RSHIFT: return "RShift";
    case SDL_SCANCODE_LCTRL: return "LCtrl";
    case SDL_SCANCODE_RCTRL: return "RCtrl";
    case SDL_SCANCODE_LALT: return "LAlt";
    case SDL_SCANCODE_RALT: return "RAlt";
    case SDL_SCANCODE_ESCAPE: return ui::L("Esc");
    case SDL_SCANCODE_SPACE: return ui::L("Space");
    case SDL_SCANCODE_TAB: return "Tab";
    default: return key_label(scancode);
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
    std::vector<std::string> lines;
    std::istringstream cut(in_lines(font, px, text, max_w));
    for (std::string line; std::getline(cut, line);) lines.push_back(line);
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
    dl->AddText(font, px, ImVec2(lo.x + (w - ts.x) * 0.5f, cy - ts.y * 0.5f - 0.5f * scale), g_look ? IM_COL32_WHITE : kSkInk, label.c_str());
}

void draw_pad_pill_scaled(ImDrawList *dl, float anchor_x, float cy, float max_w, float h, float scale,
                          const char *text, bool right_align) {
    ImFont *font = g_look ? g_st.fonts.bold : g_st.fonts.heavy;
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

    // The console is dark in every theme, and a theme does not slant.
    ImFont *const strong = g_look ? g_st.fonts.bold : g_st.fonts.heavy, *const plain = g_look ? g_st.fonts.bold : g_st.fonts.label;
    const float lean = g_look ? 0 : kSkew;
    const ImU32 pale = g_look ? rgba(234, 241, 255) : kInk, soft = g_look ? rgba(159, 180, 220) : kMute, pale_blue = g_look ? rgba(207, 224, 255) : kSkInk;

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
    // Up and Down stay in their column, as on DS: rows that overlap a little across the two
    // columns made Down go from one side of the drawing to the other.
    static int focused_side = 0; // -1 left, 1 right, 0 none (the last frame's)
    const ImGuiContext &nav = *GImGui;
    const int keep_side =
        nav.NavMoveScoringItems && (nav.NavMoveDir == ImGuiDir_Up || nav.NavMoveDir == ImGuiDir_Down) ? focused_side : 0;
    focused_side = 0;
    float left = lay.callouts[0].badge.cx(), right = left;
    for (const DiagramCallout &c : lay.callouts) {
        left = std::min(left, c.badge.cx());
        right = std::max(right, c.badge.cx());
    }
    for (int i = 0; i < CONTROL_COUNT; ++i) {
        const DiagramCallout &c = lay.callouts[i];
        const int side = c.badge.cx() < (left + right) / 2 ? -1 : 1;
        char id_lbl[32];
        std::snprintf(id_lbl, sizeof id_lbl, "##3ds_lbl_%d", c.control);
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, keep_side != 0 && side != keep_side);
        ImGui::SetCursorScreenPos(ImVec2(c.badge.x, c.badge.y));
        if (ImGui::InvisibleButton(id_lbl, ImVec2(c.badge.w, c.badge.h), kNavButton)) {
            clicked_ctrl = c.control;
        }
        ImGui::PopItemFlag();
        if (ImGui::IsItemHovered()) hovered_ctrl = c.control;
        if (ImGui::IsItemFocused()) focused_side = side;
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
        g_st.capture_slot = 0;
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
        const float title_px = diagram_font_px(strong, 22.0f, sc);
        const float sub_px = diagram_font_px(g_st.fonts.text, 14.5f, sc);
        const float max_w = ts.w - 22.0f * sc;
        const float h_title = draw_centered_wrapped(dl, strong, title_px, ts.cx(), 0.0f, max_w, IM_COL32_WHITE, dev_title, true);
        const float h_sub = draw_centered_wrapped(dl, g_st.fonts.text, sub_px, ts.cx(), 0.0f, max_w, pale_blue, dev_sub.c_str(), true);
        const float gap = 8.0f * sc;
        const float ico_h = is_pad ? 20.0f * sc : 0.0f;
        const float ico_gap = is_pad ? 8.0f * sc : 0.0f;
        float cur_y = ts.cy() - (ico_h + ico_gap + h_title + gap + h_sub) * 0.5f;
        if (is_pad) {
            draw_icon(dl, "pad", ImVec2(ts.cx(), cur_y + ico_h * 0.5f), ico_h, kCyan, rgba(8, 22, 56));
            cur_y += ico_h + ico_gap;
        }
        draw_centered_wrapped(dl, strong, title_px, ts.cx(), cur_y, max_w, IM_COL32_WHITE, dev_title);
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
        const float lpx = diagram_font_px(plain, 11.2f, sc);
        const ImVec2 lsz = plain->CalcTextSizeA(lpx, FLT_MAX, 0.0f, lbl);
        const ImU32 lcol = (st == SpotState::Waiting) ? kYellow : (st != SpotState::Normal ? IM_COL32_WHITE : rgba(190, 212, 245, 0.90f));
        const float vis_cy = (c->hotspot.y + lay.base.y) * 0.5f;
        dl->AddText(plain, lpx, ImVec2(c->hotspot.cx() - lsz.x * 0.5f, vis_cy - lsz.y * 0.5f),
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
        const float fpx = diagram_font_px(strong, 14.5f, sc);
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
            const ImVec2 ts = strong->CalcTextSizeA(fpx, FLT_MAX, 0.0f, f.letter);
            dl->AddText(strong, fpx, ImVec2(bc.x - ts.x * 0.5f, bc.y - ts.y * 0.5f), lcol, f.letter);
        }
    }

    // 3d. Start & Select pills (bottom-right)
    {
        const struct {
            int ctrl;
            const char *tag;
        } kSys[2] = {{C_START, "START"}, {C_SELECT, "SELECT"}};
        const float spx = diagram_font_px(plain, 8.2f, sc);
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
            const ImVec2 ts = plain->CalcTextSizeA(spx, FLT_MAX, 0.0f, sy.tag);
            const ImU32 tcol = (st == SpotState::Waiting) ? kYellow : (st != SpotState::Normal ? pale : rgba(111, 129, 168, 0.85f));
            dl->AddText(plain, spx, ImVec2(plo.x - ts.x - 5.0f * sc, c->hotspot.cy() - ts.y * 0.5f), tcol, sy.tag);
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

        fill_slanted(dl, blo, bhi, lean, bg_l, bg_r, -1, br);
        outline_slanted(dl, blo, bhi, lean, edge, edge_w, -1, br);
        if (focused_badge_ctrl == c.control) {
            outline_slanted(dl, ImVec2(blo.x - U(2.5f), blo.y - U(2.5f)), ImVec2(bhi.x + U(2.5f), bhi.y + U(2.5f)),
                            lean, kYellow, U(2.0f), -1, br + U(1.5f));
        }

        // Badge inner layout:
        // Left column:  [Input glyph/keycap]   [GOLD NAME] (facing leader line on right)
        // Right column: [GOLD NAME] (facing leader line on left)   [Input glyph/keycap]
        const float pad_x = 13.0f * sc;
        const float gap_x = 8.0f * sc;
        const float cy = c.badge.cy();
        const char *name_str = diagram_badge_label(c.control);
        const float name_px = diagram_font_px(plain, 14.5f, sc);
        const float max_name_w = c.badge.w * 0.48f;
        const std::string fitted_name = fit_utf8_text(plain, name_px, name_str, max_name_w);
        const ImVec2 nsz = plain->CalcTextSizeA(name_px, FLT_MAX, 0.0f, fitted_name.c_str());
        const ImU32 name_col = (st == SpotState::Waiting) ? IM_COL32_WHITE : kYellow;

        const float input_max_w = std::max(24.0f * sc, c.badge.w - pad_x * 2.0f - nsz.x - gap_x);
        const bool is_left = (c.side == DiagramSide::Left);
        const float name_x = is_left ? (bhi.x - pad_x - nsz.x) : (blo.x + pad_x);
        dl->AddText(plain, name_px, ImVec2(name_x, cy - nsz.y * 0.5f), name_col, fitted_name.c_str());

        const float input_anchor_x = is_left ? (blo.x + pad_x) : (bhi.x - pad_x);
        const bool input_right_align = !is_left;
        if (st == SpotState::Waiting) {
            static const char *kDots = "\xE2\x80\xA6";
            const float wpx = diagram_font_px(strong, 18.0f, sc);
            const ImVec2 wsz = strong->CalcTextSizeA(wpx, FLT_MAX, 0.0f, kDots);
            const float wx = input_right_align ? (input_anchor_x - wsz.x) : input_anchor_x;
            dl->AddText(strong, wpx, ImVec2(wx, cy - wsz.y * 0.5f), faded(kYellow, pulse), kDots);
        } else if (is_pad) {
            const std::vector<int> &plist = s.pad_list[c.control];
            if (plist.empty()) {
                static const char *kDash = "\xE2\x80\x94";
                const float dpx = diagram_font_px(plain, 15.0f, sc);
                const ImVec2 dsz = plain->CalcTextSizeA(dpx, FLT_MAX, 0.0f, kDash);
                const float dx = input_right_align ? (input_anchor_x - dsz.x) : input_anchor_x;
                dl->AddText(plain, dpx, ImVec2(dx, cy - dsz.y * 0.5f), soft, kDash);
            } else {
                const float gsz = std::min(c.badge.h * 0.68f, input_max_w);
                draw_pad_glyph_scaled(dl, input_anchor_x, cy, input_max_w, gsz, sc, plist[0], fam, input_right_align);
            }
        } else {
            const std::vector<int> &klist = s.key_list[c.control];
            if (klist.empty()) {
                static const char *kDash = "\xE2\x80\x94";
                const float dpx = diagram_font_px(plain, 15.0f, sc);
                const ImVec2 dsz = plain->CalcTextSizeA(dpx, FLT_MAX, 0.0f, kDash);
                const float dx = input_right_align ? (input_anchor_x - dsz.x) : input_anchor_x;
                dl->AddText(plain, dpx, ImVec2(dx, cy - dsz.y * 0.5f), soft, kDash);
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
            const float title_px = diagram_font_px(strong, 19.0f, sc);
            const float prompt_px = diagram_font_px(g_st.fonts.text, 13.8f, sc);
            const float h_title = draw_centered_wrapped(dl, strong, title_px, bs.cx(), 0.0f, max_w, kYellow, btn_name, true);
            const float h_prompt = draw_centered_wrapped(dl, g_st.fonts.text, prompt_px, bs.cx(), 0.0f, max_w, IM_COL32_WHITE, prompt, true);
            const float cancel_w = std::min(bs.w * 0.58f, 128.0f * sc);
            const float cancel_h = std::clamp(30.0f * sc, 20.0f, bs.h * 0.24f);
            const float gap1 = 7.0f * sc, gap2 = 12.0f * sc;
            const float total_h = h_title + gap1 + h_prompt + gap2 + cancel_h;
            const float top_y = bs.cy() - total_h * 0.5f;

            dl->PushClipRect(lo_of(bs), hi_of(bs), true);
            draw_centered_wrapped(dl, strong, title_px, bs.cx(), top_y, max_w, kYellow, btn_name);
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
            fill_slanted(dl, clo, chi, lean,
                         rgba(14, 34, 86, hov ? 0.90f : 0.72f), rgba(20, 48, 114, hov ? 0.92f : 0.78f),
                         -1, std::max(2.5f, 4.0f * sc));
            outline_slanted(dl, clo, chi, lean, hov ? kCyan : rgba(159, 211, 255, 0.55f),
                            std::max(1.0f, 1.3f * sc), -1, std::max(2.5f, 4.0f * sc));
            focus_ring(dl, clo, chi, lean);
            const char *cancel_lbl = ui::L("Cancel");
            const float cpx = diagram_font_px(plain, 13.5f, sc);
            const ImVec2 csz = plain->CalcTextSizeA(cpx, FLT_MAX, 0.0f, cancel_lbl);
            dl->AddText(plain, cpx, ImVec2(bs.cx() - csz.x * 0.5f, (clo.y + chi.y - csz.y) * 0.5f),
                        hov ? IM_COL32_WHITE : pale_blue, cancel_lbl);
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
            const char *hint = ui::L("Choose a button to change it.");
            const float title_px = diagram_font_px(strong, 18.0f, sc);
            const float bind_px = diagram_font_px(g_st.fonts.bold, 14.0f, sc);
            const float hint_px = diagram_font_px(g_st.fonts.text, 12.8f, sc);
            const float h_title = draw_centered_wrapped(dl, strong, title_px, bs.cx(), 0.0f, max_w, kCyan, btn_name, true);
            const float h_bind = draw_centered_wrapped(dl, g_st.fonts.bold, bind_px, bs.cx(), 0.0f, max_w, pale, cur_bind.c_str(), true);
            const float h_hint = draw_centered_wrapped(dl, g_st.fonts.text, hint_px, bs.cx(), 0.0f, max_w, soft, hint, true);
            const float gap1 = 5.0f * sc, gap2 = 10.0f * sc;
            const float top_y = bs.cy() - (h_title + gap1 + h_bind + gap2 + h_hint) * 0.5f;

            dl->PushClipRect(lo_of(bs), hi_of(bs), true);
            draw_centered_wrapped(dl, strong, title_px, bs.cx(), top_y, max_w,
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

    const bool hold_b = game::game_settings::now().known && !goal_replay::active();
    if (hold_b) {
        section_header(ui::L("MOVEMENT"), true);
        hold_b_row();
    }
    section_header(ui::L("KEYS"), !hold_b);

    // The device whose inputs are listed below, with the controller found (as on the DS menu).
    std::string pad_name;
    {
        int count = 0;
        SDL_JoystickID *pads = SDL_GetGamepads(&count);
        if (pads && count > 0) {
            const char *n = SDL_GetGamepadNameForID(pads[0]);
            pad_name = n ? n : "";
        }
        SDL_free(pads);
    }
    const std::string device_desc =
        pad_name.empty() ? std::string(ui::L("No controller connected")) : std::string(ui::L("Controller detected: ")) + pad_name;
    if (choice_row("ctrl_device", ui::L("Device to set up"), g_st.controls_tab, {ui::L("Keyboard"), ui::L("Controller")}, device_desc.c_str())) {
        g_st.controls_tab_chosen = true;
        g_st.capturing = false;
    }

    if (trials_shown() && !g_ie3_rows) missing_row(ui::L("Play with the buttons"), ui::L("Off"));
    else if (trials_shown() && toggle_row("ctrl_button_play", ui::L("Play with the buttons"), s.button_play,
                   ui::L("On: the buttons do what the stylus does, matches included (move, pass, shoot). Off: as on the 3DS, a match is played with the stylus or the mouse.")))
        s.save();
    if (trials_shown() && g_ie3_rows && s.button_play) {
        int way = s.button_style == "first" ? 1 : 0;
        if (choice_row("ctrl_button_style", ui::L("Match with the buttons"), way, {ui::L("New (trial)"), ui::L("Before")},
                       ui::L("New: our player is picked and stops by himself, a white arrow shows who gets the pass, and L stops the match to draw the runs. Before: the older way."))) {
            s.button_style = way ? "first" : "second";
            s.save();
        }
    }

    const bool is_pad = g_st.controls_tab == 1;
    if (trials_shown() && is_pad && !g_ie3_rows) missing_row(ui::L("Vibrations (trial)"), ui::L("Off"));
    else if (trials_shown() && is_pad) {
        static const char *const kStrengths[] = {"off", "light", "medium", "strong"};
        int strength = int(std::find(std::begin(kStrengths), std::end(kStrengths), s.rumble) - std::begin(kStrengths)) % 4;
        if (choice_row("ctrl_rumble", ui::L("Vibrations (trial)"), strength, {ui::L("Off"), ui::L("Light"), ui::L("Medium"), ui::L("Strong")},
                       ui::L("Short vibrations of the controller in the matches: shots, techniques, saves, duels and goals."))) {
            s.rumble = kStrengths[strength];
            s.save();
            // felt at once, at the strength chosen
            RumbleMotors::Order order;
            if (RumbleMotors().play(MatchRumble::kShot, rumble_strength(s.rumble), 0, order))
                if (SDL_Gamepad *pad = SDL_GetGamepadFromID(held_gamepad())) SDL_RumbleGamepad(pad, order.low, order.high, order.ms);
        }
    }
    section_header(ui::L("3DS BUTTONS"));
    draw_3ds_diagram(is_pad);

    for (int i = 0; i < CONTROL_COUNT; ++i) {
        std::string bid = std::string("bind_c_") + std::to_string(i);
        draw_binding_row(bid.c_str(), ui::L(CONTROLS[i].label), false, i, is_pad);
    }

    // The touch screen without a mouse, as on the DS games: a stick moves a cursor over it,
    // Touch (held) and Tap put the stylus down there.
    section_header(ui::L("TOUCH SCREEN"));
    if (is_pad) {
        int stick_idx = s.cursor_stick == "left" ? 1 : s.cursor_stick == "off" ? 2 : 0;
        if (choice_row("ctrl_cursor_stick", ui::L("Stylus cursor"), stick_idx,
                       {ui::L("Right stick"), ui::L("Left stick"), ui::L("Off")},
                       ui::L("The stick that moves a cursor over the bottom screen, to play without a mouse."))) {
            static const char *const kSticks[] = {"right", "left", "off"};
            s.cursor_stick = kSticks[stick_idx];
            s.save();
        }
        const bool cursor_off = s.cursor_stick == "off";
        if (slider_row("ctrl_cursor_speed", ui::L("Cursor speed"), s.cursor_speed, 1, 10, 1, "",
                       ui::L("How fast the cursor crosses the screen."), cursor_off))
            s.save();
        if (toggle_row("ctrl_cursor_accel", ui::L("Cursor acceleration"), s.cursor_acceleration,
                       ui::L("Slower near the middle of the stick for aiming, faster when it stays pushed all the way."),
                       cursor_off))
            s.save();
    }
    for (int i : {int(SC_TOUCH), int(SC_TOUCH_TAP)}) {
        std::string bid = std::string("bind_s_") + std::to_string(i);
        draw_binding_row(bid.c_str(), ui::L(i == SC_TOUCH ? "Touch (hold)" : "Tap"), true, i, is_pad, nullptr);
    }
    note_box(is_pad ? ui::L("Touch: the stylus stays down at the cursor while held; moving the cursor meanwhile draws a line (passes, runs, shots in a match). Tap: a short touch at the cursor.")
                    : ui::L("Touch and Tap act at the controller's cursor; the mouse's left button is the stylus too."));

    static const char *const kShortcutLabels[SHORTCUT_COUNT] = {
        "Pause menu",
        "Fullscreen",
        "Screenshot",
        "Swap screens",
        "Fast-forward (hold)",
        "Fast-forward (toggle)",
        "Rewind (hold)",
        "Quick save",
        "Quick load",
        "Previous slot",
        "Next slot",
        "Touch (hold)",
        "Tap",
        "Auto-A (hold)",
        "Auto-A (toggle)",
        "Pause",
        "Report a problem",
        "Photo mode",
        "Watch the last goal again",
    };
    static const char *const kShortcutHints[SHORTCUT_COUNT] = {
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        "Runs the game several times faster while held (the speed is on the Game page).",
        "Switches fast-forward on or off.",
        "Goes back in time while held, a few seconds at most.",
        "Keeps the game exactly as it is in the chosen slot; the game's own save is not touched.",
        "Brings back the game kept in the chosen slot.",
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        "Presses A over and over while held, to go through dialogue quickly.",
        "Switches Auto-A on or off.",
        "Freezes the game without opening the menu.",
        "Writes a report of the game's state, to join to a bug report.",
        "Stops the game: move the camera around the 3D scene and save the picture.",
        "In a match, plays the last goal again in slow motion, then goes back to the match.",
    };
    const auto shortcuts = [&](const char *title, std::initializer_list<int> list) {
        section_header(title);
        for (int i : list) {
            std::string bid = std::string("bind_s_") + std::to_string(i);
            const char *hint = kShortcutHints[i] ? ui::L(kShortcutHints[i]) : nullptr;
            char together[200];
            if (is_pad && i == SC_MENU) { // Steam keeps the Xbox / PS / Home button (pad_holds.h)
                std::snprintf(together, sizeof together, ui::L("%s and %s pressed together open this menu too."),
                              kit_pad_label(SDL_GAMEPAD_BUTTON_BACK).c_str(), kit_pad_label(SDL_GAMEPAD_BUTTON_START).c_str());
                hint = together;
            }
            draw_binding_row(bid.c_str(), ui::L(kShortcutLabels[i]), true, i, is_pad, hint);
        }
    };
    // the DS engine's groups, in its order
    shortcuts(ui::L("SHORTCUTS"), {SC_MENU, SC_PAUSE, SC_FAST_FORWARD, SC_FAST_FORWARD_TOGGLE, SC_TURBO, SC_TURBO_TOGGLE, SC_REWIND});
    shortcuts(ui::L("QUICK SAVES"), {SC_SAVE_STATE, SC_LOAD_STATE, SC_STATE_SLOT_PREV, SC_STATE_SLOT_NEXT});
    shortcuts(ui::L("SCREEN AND PICTURES"), {SC_FULLSCREEN, SC_SWAP_SCREENS, SC_SCREENSHOT, SC_DEBUG_DUMP});
    if (goal_replay::switched_on()) shortcuts(ui::L("PHOTO MODE"), {SC_PHOTO_MODE, SC_GOAL_REPLAY});
    note_box(ui::L("Click an input to change it, + to add one. Right click, Delete or the controller's X removes the chosen one."));
    section_header(ui::L("OPTIONS"));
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

    if (g_st.controls_tab == 0) {
        if (toggle_row("ctrl_by_pos", ui::L("Keep the place of the keys"), s.keys_by_position,
                       ui::L("On: a key keeps its place whatever the keyboard layout (W A S D are Z Q S D on AZERTY). Off: the letter printed on it."))) {
            s.save();
        }
    }
}

void draw_achievement_badge(ImDrawList *dl, ImVec2 lo, float size, bool unlocked, bool secret_locked,
                            float alpha = 1.0f) {
    const ImVec2 hi(lo.x + size, lo.y + size);
    const float r = U(7.0f);
    if (g_look) {
        const float round = orange_look() ? 0 : r;
        dl->AddRectFilled(lo, hi, faded(g_look->card, alpha), round);
        dl->AddRect(lo, hi, faded(unlocked ? g_look->on : g_look->field_edge, unlocked ? alpha : 0.5f * alpha), round, 0, dot_px(unlocked ? 2 : 1));
        const ImU32 gold = g_look->theme == MenuTheme::VictoryLight ? rgba(224, 146, 0) : kYellow;
        draw_icon(dl, secret_locked ? "lock" : "trophy", ImVec2(lo.x + size * 0.5f, lo.y + size * 0.5f), size * (unlocked ? 0.56f : 0.52f),
                  faded(unlocked ? gold : g_look->mute, unlocked ? alpha : 0.6f * alpha), faded(g_look->card, alpha), 0);
    } else if (unlocked) {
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
    std::vector<achievements::AchievementView> items =
        mgr.snapshot(ui::language_code(), ui::L("Secret achievement"), ui::L("Keep playing to find out."));
    for (achievements::AchievementView &item : items) {
        item.name = ui::L_file(item.name.c_str());
        item.description = ui::L_file(item.description.c_str());
    }
    if (items.empty()) {
        note_box(ui::L("No achievements found (achievements/achievements.json next to the game)."));
        return;
    }

    if (toggle_row("gen_ach", ui::L("Achievement notifications"), settings().achievement_popups,
                   ui::L("A notice in the corner of the screen when you unlock an achievement.")))
        settings().save();
    ImGui::Dummy(ImVec2(1, U(8)));

    ImDrawList *dl = ImGui::GetWindowDrawList();
    const int unlocked = mgr.unlocked_count();
    const int total = int(items.size());
    {
        char count[32], of[64];
        std::snprintf(count, sizeof count, "%d", unlocked);
        std::snprintf(of, sizeof of, ui::L("/ %d unlocked"), total);
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float avail = std::max(U(120.0f), ImGui::GetContentRegionAvail().x);
        const ImVec2 cs = text_size(g_st.fonts.heavy, 26.0f, count);
        const ImVec2 os = text_size(g_st.fonts.label, 13.0f, of);
        text_at(dl, g_st.fonts.heavy, 26.0f, at, title_ink(), count);
        text_at(dl, g_st.fonts.label, 13.0f, ImVec2(at.x + cs.x + U(8.0f), at.y + cs.y - os.y - U(5.0f)), kMute, of);

        const float bar_x = at.x + cs.x + U(8.0f) + os.x + U(18.0f);
        bar(dl, ImVec2(bar_x, at.y + cs.y / 2 - U(4)), avail - (bar_x - at.x), U(8),
            total > 0 ? float(unlocked) / float(total) : 0.0f);
        ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + cs.y + U(8.0f)));
        ImGui::Dummy(ImVec2(avail, 0));
    }

    const float badge_sz = U(44.0f);
    const float pad = U(9.0f);
    for (size_t idx = 0; idx < items.size(); ++idx) {
        const achievements::AchievementView &item = items[idx];
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float avail = std::max(U(120.0f), ImGui::GetContentRegionAvail().x);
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

        dl->AddLine(ImVec2(p.x, p.y + row_h - 0.5f), ImVec2(p.x + avail, p.y + row_h - 0.5f), kLine, 1.0f);
        if (row_focused) {
            dl->AddRectFilled(ImVec2(p.x + U(2.0f), p.y + U(2.0f)),
                              ImVec2(p.x + avail - U(2.0f), p.y + row_h - U(2.0f)), g_look ? g_look->hover : rgba(28, 64, 142, 0.34f), U(6.0f));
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
            text_at(dl, g_st.fonts.label, 12.0f, ImVec2(right_edge - ws.x, ry), title_ink(), when.c_str());
            text_at(dl, g_st.fonts.bold, 12.0f, ImVec2(right_edge - ps.x, ry + ws.y + U(2.0f)), g_look ? kInk : kCyan, pts_buf);
        } else if (!when.empty()) {
            const ImVec2 ws = text_size(g_st.fonts.label, 12.0f, when.c_str());
            text_at(dl, g_st.fonts.label, 12.0f, ImVec2(right_edge - ws.x, p.y + (row_h - ws.y) * 0.5f), title_ink(),
                    when.c_str());
        } else if (pts_buf[0]) {
            const ImVec2 ps = text_size(g_st.fonts.bold, 12.0f, pts_buf);
            text_at(dl, g_st.fonts.bold, 12.0f, ImVec2(right_edge - ps.x, p.y + (row_h - ps.y) * 0.5f),
                    faded(kMute, 0.72f), pts_buf);
        }

        if (row_focused) {
            outline_slanted(dl, ImVec2(p.x + U(2.0f), p.y + U(2.0f)),
                            ImVec2(p.x + avail - U(2.0f), p.y + row_h - U(2.0f)), 0.0f, g_look ? g_look->focus : kYellow, U(1.8f), -1, U(6.0f));
        }

        ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + row_h));
        ImGui::Dummy(ImVec2(avail, 0));
    }
}

// [accessibility] (as on the DS games, same rows and texts): colour-vision filters, menu size and
// contrast, flashes, and presses instead of held keys. True when a value changed.
void draw_accessibility_page() {
    Settings &s = settings();
    bool changed = false;
    section_header(ui::L("MENUS"), true);
    static constexpr int kScales[] = {75, 100, 125, 150, 175, 200};
    int scale_idx = 1;
    for (int i = 0; i < 6; i++)
        if (std::abs(s.ui_scale - kScales[i]) < std::abs(s.ui_scale - kScales[scale_idx])) scale_idx = i;
    if (choice_row("a11y_scale", ui::L("Menu size"), scale_idx, {"75 %", "100 %", "125 %", "150 %", "175 %", "200 %"},
                   ui::L("Size of this menu and of the notices; larger than normal, the menu takes the whole window."))) {
        s.ui_scale = kScales[scale_idx];
        changed = true;
    }
    changed |= toggle_row("a11y_contrast", ui::L("High contrast"), s.high_contrast,
                          ui::L("This menu on a plain black frame, with brighter text and a thicker outline. On phones, touch controls use white symbols and stronger outlines."));
    if (trials_shown() && g_ie3_rows)
        changed |= toggle_row("a11y_match_markers",ui::L("Distinct match markers"),s.match_markers,
                              ui::L("A white chevron marks the controlled player; a hollow diamond marks the pass target. Only for the existing button-play indicators."));
    section_header(ui::L("COLOURS AND FLASHES"));
    static const char *const kFilters[] = {"off", "protanopia", "deuteranopia", "tritanopia"};
    int filter_idx = 0;
    for (int i = 0; i < 4; i++)
        if (s.color_filter == kFilters[i]) filter_idx = i;
    if (choice_row("a11y_filter", ui::L("Colour filter"), filter_idx,
                   {ui::L("Off"), ui::L("Protanopia"), ui::L("Deuteranopia"), ui::L("Tritanopia")},
                   ui::L("Recolours the picture so that the colours this colour vision mixes up are easier to tell apart."))) {
        s.color_filter = kFilters[filter_idx];
        changed = true;
    }
    if (s.color_filter != "off") {
        static constexpr int kStrengths[] = {25, 50, 75, 100};
        int str_idx = 3;
        for (int i = 0; i < 4; i++)
            if (std::abs(s.color_strength - kStrengths[i]) < std::abs(s.color_strength - kStrengths[str_idx])) str_idx = i;
        if (choice_row("a11y_strength", ui::L("Filter strength"), str_idx, {"25 %", "50 %", "75 %", "100 %"},
                       ui::L("How much the colours are moved."))) {
            s.color_strength = kStrengths[str_idx];
            changed = true;
        }
    }
    changed |= toggle_row("a11y_flashes", ui::L("Reduce flashes"), s.reduce_flashes,
                          ui::L("Softens the white flashes of the whole screen (super techniques): the brightness rises a little at a time."));
    section_header(ui::L("KEYS"));
    changed |= toggle_row("a11y_hold", ui::L("Press instead of hold"), s.hold_toggles,
                          ui::L("The fast-forward and Auto-A keys switch on and off with a press: no key to keep held."));
    if (!changed) return;
    s.save();
    if (g_st.cb.on_language_changed) g_st.cb.on_language_changed();
}

// --- speedrun timer and match statistics (the DS engine's ui.cpp, same texts) -----------------

// LiveSplit's colours for a split (speedrun.h SplitColour), on the menu's dark glass.
bool on_white() { return g_look && g_look->theme == MenuTheme::VictoryLight; }
ImU32 split_ink(speedrun::SplitColour c) {
    if (on_white()) { // darker
        switch (c) {
        case speedrun::SplitColour::Gold: return rgba(176, 122, 0);
        case speedrun::SplitColour::AheadGaining:
        case speedrun::SplitColour::AheadLosing: return rgba(18, 136, 62);
        case speedrun::SplitColour::BehindGaining:
        case speedrun::SplitColour::BehindLosing: return rgba(200, 40, 40);
        case speedrun::SplitColour::None: return kInk;
        }
    }
    switch (c) {
    case speedrun::SplitColour::Gold: return kYellow;
    case speedrun::SplitColour::AheadGaining: return rgba(41, 214, 96);
    case speedrun::SplitColour::AheadLosing: return rgba(122, 214, 150);
    case speedrun::SplitColour::BehindGaining: return rgba(230, 120, 120);
    case speedrun::SplitColour::BehindLosing: return rgba(255, 70, 70);
    case speedrun::SplitColour::None: break;
    }
    return kSkInk;
}

// The time of the run: green ahead of the personal best, red behind, white without one.
ImU32 live_ink(const speedrun::Timer &t) {
    int64_t d = 0;
    if (!t.running()) return kMute;
    if (!t.live_delta(d)) return bright_ink();
    if (on_white()) return split_ink(d < 0 ? speedrun::SplitColour::AheadGaining : speedrun::SplitColour::BehindGaining);
    return d < 0 ? rgba(41, 214, 96) : rgba(255, 90, 90);
}

constexpr ImU32 kAssistInk = rgba(255, 160, 70);
constexpr ImU32 kHomeInk = rgba(58, 160, 255); // the player's team: the launcher's blue
constexpr ImU32 kAwayInk = rgba(255, 96, 86);  // the rival: red, as on the game's score box
ImU32 assist_ink() { return on_white() ? rgba(190, 88, 0) : kAssistInk; }
ImU32 home_ink() { return on_white() ? rgba(10, 95, 226) : kHomeInk; }
ImU32 away_ink() { return on_white() ? rgba(204, 48, 40) : kAwayInk; }

// What made a run assisted (the reasons speedrun_game.cpp records), translated.
const char *assist_reason_text(const std::string &reason) {
    if (reason == "rewind") return ui::L("rewind");
    if (reason == "fast_forward") return ui::L("fast forward");
    if (reason == "save_state") return ui::L("quick saves");
    if (reason == "debug") return ui::L("memory cheats"); // a memory poke (the control folder's "poke")
    return reason.c_str();
}

// The Game page's SPEEDRUN section: Solo only, off by default.
bool speedrun_section() {
    Settings &s = settings();
    bool changed = false;
    section_header(ui::L("SPEEDRUN"));
    changed |= toggle_row("gen_speedrun", ui::L("Speedrun timer"), s.speedrun_timer,
                          ui::L("In-game time in a corner of the screen, with splits at each chapter and each match won, and your personal best."));
    if (s.speedrun_timer) {
        static const char *const kCorners[] = {"top_left", "top_right", "bottom_left", "bottom_right"};
        int corner = 0;
        for (int i = 0; i < 4; ++i)
            if (s.speedrun_corner == kCorners[i]) corner = i;
        if (choice_row("gen_speedrun_corner", ui::L("Timer corner"), corner,
                       {ui::L("Top left"), ui::L("Top right"), ui::L("Bottom left"), ui::L("Bottom right")},
                       ui::L("Where the timer sits on the screen."))) {
            s.speedrun_corner = kCorners[corner];
            changed = true;
        }
        note_box(ui::L("Hold L + R + Select for one second to start a new run. Rewind, fast forward, quick saves and cheats mark the run as assisted."));
    }
    return changed;
}

void draw_speedrun_page() {
    const speedrun::Timer &timer = speedrun::timer();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float width = std::max(U(120), ImGui::GetContentRegionAvail().x);
    {
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const std::string time = speedrun::format(timer.frames());
        const ImVec2 ts = text_size(g_st.fonts.heavy, 30, time.c_str());
        text_at(dl, g_st.fonts.heavy, 30, at, live_ink(timer), time.c_str());
        char sub[160];
        std::snprintf(sub, sizeof sub, ui::L("Attempts: %d"), timer.attempts());
        const char *state = timer.assisted() ? ui::L("Assisted run: it will not be recorded")
                            : timer.running() ? ui::L("Run in progress")
                                              : ui::L("No run in progress");
        text_at(dl, g_st.fonts.label, 13, ImVec2(at.x + ts.x + U(16), at.y + U(4)), timer.assisted() ? assist_ink() : kSkInk,
                state);
        text_at(dl, g_st.fonts.label, 12, ImVec2(at.x + ts.x + U(16), at.y + U(22)), kMute, sub);
        ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + ts.y + U(8)));
        ImGui::Dummy(ImVec2(width, 0));
    }
    if (sk(ui::L("New run"), "refresh", Tone::Glass, SkSize::Sm)) speedrun::restart();
    ImGui::Dummy(ImVec2(0, U(6)));

    section_header(ui::L("SPLITS"));
    const auto &run = timer.splits();
    const auto &pb = timer.personal_best();
    const size_t rows = std::max(run.size(), pb.size());
    if (rows == 0) note_box(ui::L("No split yet: they come by themselves, at each chapter and each match won."));
    for (size_t i = 0; i < rows; ++i) {
        const bool done = i < run.size();
        const speedrun::Split &sp = done ? run[i] : pb[i];
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float h = U(26);
        const std::string time = speedrun::format(sp.frames);
        std::string delta;
        ImU32 ink = kSkInk;
        int64_t d = 0;
        if (done && timer.delta(i, d)) {
            delta = speedrun::format(d, true);
            ink = split_ink(timer.colour(i));
        } else if (done && timer.colour(i) == speedrun::SplitColour::Gold) {
            ink = split_ink(speedrun::SplitColour::Gold);
        }
        const ImU32 name_ink = done ? kInk : faded(kMute, 0.8f);
        const ImVec2 tsz = text_size(g_st.fonts.label, 13, time.c_str());
        const float time_x = p.x + width - tsz.x;
        const float delta_x = time_x - U(90);
        dl->PushClipRect(p, ImVec2(delta_x - U(8), p.y + h), true);
        text_at(dl, g_st.fonts.label, 13, ImVec2(p.x, p.y + U(4)), name_ink, sp.name.c_str());
        dl->PopClipRect();
        if (!delta.empty()) text_at(dl, g_st.fonts.heavy, 12.5f, ImVec2(delta_x, p.y + U(4)), ink, delta.c_str());
        text_at(dl, g_st.fonts.label, 13, ImVec2(time_x, p.y + U(4)), done ? bright_ink() : kMute, time.c_str());
        dl->AddLine(ImVec2(p.x, p.y + h - 0.5f), ImVec2(p.x + width, p.y + h - 0.5f), kLine, 1);
        ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + h));
        ImGui::Dummy(ImVec2(width, 0));
    }
    if (timer.assisted()) {
        std::string why = ui::L("Used during this run:");
        const char *sep = " ";
        for (const std::string &r : timer.assist_reasons()) {
            why += sep;
            why += assist_reason_text(r);
            sep = ", ";
        }
        tip_box(why.c_str());
    }
    section_header(ui::L("RULES"));
    note_box(ui::L("In-game time: the game's own frames, loadings included; the pause menu is not counted. The run starts when you leave the title screen."));
    note_box(ui::L("Rewind, fast forward, quick saves and memory cheats mark the run as assisted: it is shown in orange and never becomes your personal best."));
    note_box(ui::L("Hold L + R + Select for one second during play to start a new run."));
    if (!speedrun::file().empty())
        note_box((std::string(ui::L("Splits file (LiveSplit .lss next to it):")) + " " + speedrun::file().string()).c_str());
}

// One line of the statistics: the label in the middle, a value on each side and a bar that splits
// between the two teams.
void stat_row(ImDrawList *dl, ImVec2 p, float width, float scale, const char *label, int home, int away,
              const char *suffix = "") {
    char a[24], b[24];
    if (home < 0) std::snprintf(a, sizeof a, "—");
    else std::snprintf(a, sizeof a, "%d%s", home, suffix);
    if (away < 0) std::snprintf(b, sizeof b, "—");
    else std::snprintf(b, sizeof b, "%d%s", away, suffix);
    const float font = 14 * scale;
    const ImVec2 as = text_size(g_st.fonts.heavy, font, a), bs = text_size(g_st.fonts.heavy, font, b);
    const ImVec2 ls = text_size(g_st.fonts.label, 12.5f * scale, label);
    text_at(dl, g_st.fonts.heavy, font, p, home > away ? bright_ink() : g_look ? kMute : kSkInk, a);
    text_at(dl, g_st.fonts.heavy, font, ImVec2(p.x + width - bs.x, p.y), away > home ? bright_ink() : g_look ? kMute : kSkInk, b);
    text_at(dl, g_st.fonts.label, 12.5f * scale, ImVec2(p.x + (width - ls.x) / 2, p.y + (as.y - ls.y) / 2), kMute, label);
    const float by = p.y + as.y + U(2) * scale, bh = U(4) * scale;
    const int total = home >= 0 && away >= 0 ? home + away : 0;
    const float part = total > 0 ? float(home) / float(total) : 0.5f;
    const float mid = p.x + width * part;
    dl->AddRectFilled(ImVec2(p.x, by), ImVec2(mid - U(1), by + bh), faded(home_ink(), total ? 0.9f : 0.25f));
    dl->AddRectFilled(ImVec2(mid + U(1), by), ImVec2(p.x + width, by + bh), faded(away_ink(), total ? 0.9f : 0.25f));
}

// The statistics' lines, from `p` over `width`; returns the height used.
float stats_rows(ImDrawList *dl, ImVec2 p, float width, float scale, const speedrun::MatchView &v) {
    const MatchStatsTracker &st = *v.stats;
    const TeamMatchStats &h = st.team(0), &a = st.team(1);
    const float step = U(34) * scale;
    float y = p.y;
    stat_row(dl, ImVec2(p.x, y), width, scale, ui::L("Goals"), h.goals, a.goals);
    y += step;
    if (!v.detailed) return y - p.y;
    stat_row(dl, ImVec2(p.x, y), width, scale, ui::L("Possession"), st.possession_percent(0), st.possession_percent(1), "%");
    y += step;
    stat_row(dl, ImVec2(p.x, y), width, scale, ui::L("Shots"), h.shots, a.shots);
    y += step;
    stat_row(dl, ImVec2(p.x, y), width, scale, ui::L("Saves"), h.saves, a.saves);
    y += step;
    stat_row(dl, ImVec2(p.x, y), width, scale, ui::L("Passes"), h.passes, a.passes);
    y += step;
    stat_row(dl, ImVec2(p.x, y), width, scale, ui::L("Balls won"), h.balls_won, a.balls_won);
    y += step;
    stat_row(dl, ImVec2(p.x, y), width, scale, ui::L("Techniques"), h.techniques, a.techniques);
    y += step;
    stat_row(dl, ImVec2(p.x, y), width, scale, ui::L("TP spent"), h.tp_spent, a.tp_spent);
    y += step;
    return y - p.y;
}

void team_heads(ImDrawList *dl, ImVec2 p, float width, float scale, const speedrun::MatchView &v) {
    const char *home = v.home.empty() ? ui::L("Your team") : v.home.c_str();
    const char *away = v.away.empty() ? ui::L("Rival") : v.away.c_str();
    const ImVec2 as = text_size(g_st.fonts.heavy, 15 * scale, away);
    dl->PushClipRect(p, ImVec2(p.x + width / 2 - U(6), p.y + U(40)), true);
    text_at(dl, g_st.fonts.heavy, 15 * scale, p, home_ink(), home);
    dl->PopClipRect();
    dl->PushClipRect(ImVec2(p.x + width / 2 + U(6), p.y), ImVec2(p.x + width, p.y + U(40)), true);
    text_at(dl, g_st.fonts.heavy, 15 * scale, ImVec2(p.x + width - as.x, p.y), away_ink(), away);
    dl->PopClipRect();
}

void draw_match_page() {
    speedrun::MatchView v;
    if (!speedrun::match_view(v) || !v.stats) {
        note_box(ui::L("No match played since the game started. The statistics of the match in progress, or of the last one, are shown here."));
        return;
    }
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float width = std::min(ImGui::GetContentRegionAvail().x, U(560));
    const ImVec2 p = ImGui::GetCursorScreenPos();
    text_at(dl, g_st.fonts.heavy, 12.5f, p, title_ink(), v.live ? ui::L("MATCH IN PROGRESS") : ui::L("LAST MATCH"));
    team_heads(dl, ImVec2(p.x, p.y + U(22)), width, 1, v);
    const float used = stats_rows(dl, ImVec2(p.x, p.y + U(52)), width, 1, v);
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + U(56) + used));
    ImGui::Dummy(ImVec2(width, 0));
    if (!v.detailed) note_box(ui::L("Only the goals are known on this cartridge for now: its match memory is not mapped yet."));
    else note_box(ui::L("Measured from the game's memory while you play: possession counts the time each team holds the ball, a shot is a kick that reaches the rival's goal area, a technique is a player spending TP."));
    if (!v.detailed || !trials_shown()) return;
    section_header(ui::L("TRAINING TARGETS"));
    if (v.training_interrupted) { note_box(ui::L("Timeline changed. Targets restart in the next match.")); return; }
    const MatchTrainingProgress training = v.stats->training();
    if (!training.measured) { note_box(ui::L("Waiting for match data.")); return; }
    note_box(ui::L("Optional practice. Measured from the first observed frame; no rewards or changes to your save."));
    auto progress = [&](const char* label, int now, int target, bool reached) {
        const std::string text = std::string(label) + "  " + std::to_string(now) + " / " + std::to_string(target);
        if (reached) tip_box((text + "  ·  " + ui::L("Target reached")).c_str());
        else note_box(text.c_str());
    };
    progress(ui::L("Score two goals"), training.goals, MatchTrainingProgress::kGoals, training.goals_reached());
    progress(ui::L("Use three techniques"), training.techniques, MatchTrainingProgress::kTechniques, training.techniques_reached());
    const std::string economy = std::string(ui::L("Score a goal within 40 TP")) + "  " + std::to_string(training.goals) +
        " / 1  ·  " + std::to_string(training.tp_spent) + " / " + std::to_string(MatchTrainingProgress::kBudget);
    if (training.budget_reached()) tip_box((economy + "  ·  " + ui::L("Target reached")).c_str());
    else if (training.tp_spent > MatchTrainingProgress::kBudget) note_box((economy + "  ·  " + ui::L("Budget exceeded")).c_str());
    else note_box(economy.c_str());
}

bool ask_dialog(const char *id, const char *title, const char *question, const char *yes, bool danger,
                const char *no = nullptr, bool *declined = nullptr);

const char *const kGameLanguageHint = "The language of the game's text. Auto takes the menu's language when the cartridge has it, otherwise English. Used when the game starts.";

// Saves the menu's language, the game's, or both (null: unchanged).
void choose_languages(const char *menu, const char *game) {
    Settings &s = settings();
    if (menu) s.ui_language = menu, ui::set_language_code(s.ui_language);
    if (game) s.game_language = game;
    s.language = ie_language_to_ctr(s.game_language, s.ui_language);
    s.save();
    if (g_st.cb.on_language_changed) g_st.cb.on_language_changed();
}

// The menu's languages (the DS engine's language_row), each named in its own words. The one in use is shown, even when
// the file has another way to say it ("pt"). Returns the code of the one just chosen, or null.
const char *language_row() {
    std::vector<std::string> names;
    std::vector<const char *> codes;
    int now = -1;
    for (const ntr::UiLanguage &l : ui::languages()) {
        if (std::strcmp(l.code, ui::language_code()) == 0) now = int(codes.size());
        names.emplace_back(l.name);
        codes.push_back(l.code);
    }
    return choice_row("language", ui::L("Menu language"), now, names, ui::L("Also at the top of every page."))
               ? codes[size_t(now)] : nullptr;
}

// The DS games' page of that name.
void draw_game_page() {
    Settings &s = settings();
    bool changed = false;

    section_header(ui::L("MATCH"), true);
    static const char *const kDifficulties[] = {"normal", "hard", "expert"};
    int difficulty = s.match_difficulty == "hard" ? 1 : s.match_difficulty == "expert" || s.match_difficulty == "legend" ? 2 : 0;
    if (!g_ie3_rows) missing_row(ui::L("Match difficulty"), ui::L("Normal"));
    else if (choice_row("gen_match_difficulty", ui::L("Match difficulty"), difficulty,
                   {ui::L("Normal"), ui::L("Hard"), ui::L("Expert")},
                   ui::L("Normal is the original game. Hard and Expert: the rival team presses, marks and makes runs, and its players are stronger."))) {
        s.match_difficulty = kDifficulties[difficulty];
        changed = true;
    }

    if (trials_shown() && g_ie3_rows) changed |= toggle_row("gen_match_stats", ui::L("Match statistics"), s.match_stats,
                          ui::L("A card with the match's statistics after the final whistle; they are also in this menu during a match."));

    section_header(ui::L("COMFORT"));
    static const char *const kTextSpeeds[] = {"game", "fast", "instant"};
    int text_speed = s.text_speed == "fast" ? 1 : s.text_speed == "instant" ? 2 : 0;
    if (!g_ie3_rows) missing_row(ui::L("Text speed"), ui::L("As in the game"));
    else if (choice_row("gen_text_speed", ui::L("Text speed"), text_speed,
                   {ui::L("As in the game"), ui::L("Fast"), ui::L("Instant")},
                   ui::L("How fast the letters of a dialogue appear. Instant shows each page at once."))) {
        s.text_speed = kTextSpeeds[text_speed];
        changed = true;
    }
    static constexpr int kFfSpeeds[] = {2, 3, 4, 6, 8, 10};
    int ff_idx = 1; // default x3
    int best_diff = 999;
    for (int i = 0; i < int(std::size(kFfSpeeds)); ++i) {
        int diff = std::abs(s.fast_forward_speed - kFfSpeeds[i]);
        if (diff < best_diff) {
            best_diff = diff;
            ff_idx = i;
        }
    }
    if (!s.both_screens && choice_row("gen_ff_speed", ui::L("Fast-forward speed"), ff_idx,
                   {"×2", "×3", "×4", "×6", "×8", "×10"},
                   ui::L("How many times faster the game runs while fast-forward is held or switched on."))) {
        s.fast_forward_speed = kFfSpeeds[ff_idx];
        changed = true;
    }
    { // one list over [game] rewind and rewind_seconds
        static constexpr int kRewindLengths[] = {10, 30, 60, 120};
        int len_idx = 1;
        for (int i = 0; i < int(std::size(kRewindLengths)); ++i)
            if (std::abs(s.rewind_seconds - kRewindLengths[i]) < std::abs(s.rewind_seconds - kRewindLengths[len_idx]))
                len_idx = i;
        int back = s.rewind ? len_idx + 1 : 0;
        if (choice_row("gen_rewind", ui::L("Rewind"), back, {ui::L("Off"), "10 s", "30 s", "60 s", "120 s"},
                       ui::L("Hold the rewind key to go back in time, by as much as this; uses a little processor and memory."))) {
            s.rewind = back > 0;
            if (back > 0) s.rewind_seconds = kRewindLengths[back - 1];
            savestate::rewind_configure(s.rewind, s.rewind_seconds, savestate::REWIND_EVERY);
            changed = true;
        }
    }

    section_header(ui::L("ATMOSPHERE"));
    if (pica::daylight_supported()) {
        namespace day = pica::daylight;
        namespace air = pica::weather;
        // In the lists' order; the names are the file's.
        static constexpr day::Mode kHours[] = {day::Mode::Default, day::Mode::Dynamic, day::Mode::Dawn, day::Mode::Sunset, day::Mode::Night, day::Mode::Clock};
        static constexpr air::Mode kWeathers[] = {air::Mode::Default, air::Mode::Dynamic, air::Mode::Petals, air::Mode::Leaves, air::Mode::Clouds,
                                                  air::Mode::Snow, air::Mode::Blizzard, air::Mode::Rain, air::Mode::Storm, air::Mode::Fog};
        int hour = int(std::find(std::begin(kHours), std::end(kHours), day::mode_from_name(s.sky_time)) - std::begin(kHours));
        if (choice_row("game_sky_time", ui::L("Time of day"), hour,
                       {ui::L("Default"), ui::L("Dynamic"), ui::L("Dawn"), ui::L("Sunset"), ui::L("Night"), ui::L("Your PC's clock")},
                       ui::L("In the outdoor places whose light is known. Default: the game's own hour, nothing changes. Dynamic: a whole day goes by in 24 minutes."))) {
            s.sky_time = day::name(kHours[hour]);
            pica::set_daylight_mode(s.sky_time);
            changed = true;
        }
        int weather = int(std::find(std::begin(kWeathers), std::end(kWeathers), air::mode_from_name(s.sky_weather)) - std::begin(kWeathers));
        if (choice_row("game_sky_weather", ui::L("Weather"), weather,
                       {ui::L("Default"), ui::L("Dynamic"), ui::L("Cherry blossom"), ui::L("Autumn leaves"), ui::L("Passing clouds"), ui::L("Snow"), ui::L("Blizzard"), ui::L("Rain"), ui::L("Storm"), ui::L("Fog")},
                       ui::L("In the same outdoor places. Those with a weather of their own keep it. Default: the game's own weather, nothing changes. Dynamic: another one every ten minutes."))) {
            s.sky_weather = air::name(kWeathers[weather]);
            pica::set_weather_mode(s.sky_weather);
            changed = true;
        }
        if (toggle_row("game_sky_seasons", ui::L("Follow the season"), s.sky_seasons,
                       ui::L("For the dynamic weather: snow in winter only, cherry blossom in spring only, falling leaves in autumn only. Off: all of them, all year."),
                       air::mode_from_name(s.sky_weather) != air::Mode::Dynamic)) {
            pica::set_sky_seasons(s.sky_seasons);
            changed = true;
        }
    } else {
        missing_row(ui::L("Time of day"), ui::L("Default"));
        missing_row(ui::L("Weather"), ui::L("Default"));
        missing_row(ui::L("Follow the season"), ui::L("Off"));
    }
    if (trials_shown() && g_ie3_rows)
        changed |= toggle_row("gen_ground_marks", ui::L("Marks on the pitch"), s.ground_marks,
                              ui::L("The special techniques burn, freeze or tear the pitch for half a minute. The match does not change."));
    if (trials_shown() && pica::daylight_supported()) {
        int light = s.sunlight ? 2 : s.soft_shadows ? 1 : 0;
        if (choice_row("game_lighting", ui::L("Lighting"), light, {ui::L("As in the game"), ui::L("Soft shadows"), ui::L("Shadows and sun")},
                       ui::L("Soft shadows where things touch, and the sun on the walls outdoors and in the matches."))) {
            s.soft_shadows = light > 0, s.sunlight = light > 1;
            changed = true;
        }
    } else if (trials_shown()) {
        changed |= toggle_row("gen_soft_shadows", ui::L("Soft shadows"), s.soft_shadows,
                              ui::L("Less light under an arm, behind the ball, at the foot of a wall. In the 3D scenes and the towns."));
        s.sunlight = s.sunlight && s.soft_shadows; // the sun goes with them
    }

    if (trials_shown() && g_ie3_rows) changed |= speedrun_section(); // Solo only: IE3 has no online play

    // Discord Rich Presence is always on with no option to disable it.
    section_header(ui::L("LANGUAGE"));
    if (const char *language = language_row()) choose_languages(language, nullptr);

    // in the Language row's order
    int ctr_idx = (s.game_language == "en") ? 1
                  : (s.game_language == "fr") ? 2
                  : (s.game_language == "it") ? 3
                  : (s.game_language == "es") ? 4
                  : (s.game_language == "de") ? 5
                                              : 0;
    if (choice_row("gen_ctr_lang", ui::L("Game language"), ctr_idx,
                   {ui::L("Auto"), "English", "Français", "Italiano", "Español", "Deutsch"},
                   ui::L(kGameLanguageHint))) {
        static const char *const kCtr[] = {"auto", "en", "fr", "it", "es", "de"};
        choose_languages(nullptr, kCtr[ctr_idx]);
    }
    if (changed) {
        s.save();
        if (g_st.cb.on_language_changed) g_st.cb.on_language_changed();
    }
}

// --- Photo & replays (the DS engine's Photo page): photo mode and the last goal's replay, with
// their settings ([photo] of the .ini file); sdl.cpp runs them once the menu is closed.
std::string g_replay_unavailable; // why the replay cannot start now ("" when it can)

void draw_photo_page() {
    Settings &s = settings();
    bool changed = false;
    section_header(ui::L("PHOTO MODE"), true);
    tip_box(ui::L("The game stops on the picture on screen: change its look, then save it."));
    if (act(ui::L("Open photo mode"), std::min(U(360), ImGui::GetContentRegionAvail().x - U(8)), 44))
        g_st.pending_action = Action::PhotoMode;
    int size_idx = std::clamp(s.photo_size, 1, 4) - 1;
    if (choice_row("photo_size", ui::L("Photo size"), size_idx, {"×1", "×2", "×3", "×4"},
                   ui::L("Times the 3D resolution of the Display page."))) {
        s.photo_size = size_idx + 1;
        changed = true;
    }
    note_box(ui::L("Photos go to the screenshots folder, shown in the launcher's gallery."));

    section_header(ui::L("GOAL REPLAY"));
    tip_box(ui::L("After a goal in a match, watch the last seconds again in slow motion; then the match goes on exactly where it was."));
    const bool can = g_replay_unavailable.empty();
    ImGui::BeginDisabled(!can);
    if (act(ui::L("Watch the last goal again"), std::min(U(360), ImGui::GetContentRegionAvail().x - U(8)), 44) && can)
        g_st.pending_action = Action::GoalReplay;
    ImGui::EndDisabled();
    if (!can) note_box(g_replay_unavailable.c_str());
    changed |= toggle_row("photo_offer", ui::L("Offer the replay after each goal"), s.replay_offer,
                          ui::L("A notice for 5 seconds: press the replay shortcut to watch it."));
    int speed_idx = s.replay_speed >= 100 ? 0 : s.replay_speed >= 50 ? 1 : 2;
    if (choice_row("photo_speed", ui::L("Replay speed"), speed_idx, {"100 %", "50 %", "25 %"},
                   ui::L("Replays are silent."))) {
        static constexpr int kSpeeds[] = {100, 50, 25};
        s.replay_speed = kSpeeds[speed_idx];
        changed = true;
    }
    int sec_idx = s.replay_seconds <= 6 ? 0 : s.replay_seconds <= 10 ? 1 : 2;
    if (choice_row("photo_seconds", ui::L("Start before the goal"), sec_idx, {"6 s", "10 s", "15 s"},
                   ui::L("Seconds; the replay needs rewind (Game page)."))) {
        static constexpr int kSeconds[] = {6, 10, 15};
        s.replay_seconds = kSeconds[sec_idx];
        changed = true;
    }
    if (changed) s.save();
}

// --- Quick saves (the DS engine's Savestates page) -------------------------------------------

// A yes/no question over the menu (the DS engine's ask_dialog): true when confirmed. `yes` null: nothing to
// confirm, only `no`.
bool ask_dialog(const char *id, const char *title, const char *question, const char *yes, bool danger,
                const char *no, bool *declined) {
    const ImGuiViewport *vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(std::min(U(460), vp->WorkSize.x * 0.9f), 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(U(26), U(22)));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImVec4(0, 0, 0, 0));
    const bool open = ImGui::BeginPopupModal(id, nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove |
                                                              ImGuiWindowFlags_AlwaysAutoResize |
                                                              ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    if (!open) return false;
    g_st.ask_open = true;
    bool confirmed = false;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->ChannelsSplit(2);
    dl->ChannelsSetCurrent(1);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float wrap = std::max(U(40), ImGui::GetContentRegionAvail().x);
    const ImVec2 ts = text_size(g_st.fonts.heavy, 22, title);
    text_at(dl, g_st.fonts.heavy, 22, at, kInk, title);
    const ImVec2 qs = text_size(g_st.fonts.text, 14, question, wrap);
    text_at(dl, g_st.fonts.text, 14, ImVec2(at.x, at.y + ts.y + U(6)), kSkInk, question, wrap);
    const float row_y = at.y + ts.y + U(6) + qs.y + U(22);
    const char *cancel = no ? no : ui::L("Cancel");
    const float w_cancel = sk_width(cancel, nullptr, SkSize::Md);
    const float w_yes = yes ? sk_width(yes, nullptr, SkSize::Md) + U(10) : 0;
    bool closed = false;
    ImGui::SetCursorScreenPos(ImVec2(at.x + wrap - w_yes - w_cancel - U(6), row_y));
    if (sk(cancel, nullptr, Tone::Glass, SkSize::Md, 0, false, "##ask_cancel")) closed = true;
    if (yes) {
        ImGui::SetCursorScreenPos(ImVec2(at.x + wrap - w_yes + U(4), row_y));
        if (sk(yes, nullptr, danger ? Tone::Red : Tone::On, SkSize::Md, 0, false, "##ask_yes")) {
            confirmed = true;
            ImGui::CloseCurrentPopup();
        }
    }
    ImGui::SetItemDefaultFocus();
    // Escape is also the menu's shortcut: the window then calls dismiss_modal
    if (g_st.ask_dismiss || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false) ||
        ImGui::IsKeyPressed(ImGuiKey_Escape, false))
        closed = true;
    g_st.ask_dismiss = false;
    if (closed && !confirmed) {
        ImGui::CloseCurrentPopup();
        if (declined) *declined = true;
    }
    dl->ChannelsSetCurrent(0);
    const ImVec2 wlo = ImGui::GetWindowPos(), whi(wlo.x + ImGui::GetWindowWidth(), wlo.y + ImGui::GetWindowHeight());
    dialog_back(dl, wlo, whi);
    dl->ChannelsMerge();
    ImGui::EndPopup();
    return confirmed;
}

ImTextureRef as_texture_ref(SDL_Texture *texture) { return ImTextureRef(ImTextureID(intptr_t(texture))); }

// The Display page's preview (as on the DS games): a part of the game's main screen as the window shows it, pixel for
// pixel, with the settings of the moment; those of when the page was opened while C, Y / Triangle or the button is held.
// Drag it, push the right stick or use I J K L to look elsewhere. It takes no part in the menu's navigation.
preview::Point g_preview_at;

void preview_panel(ImDrawList *dl, ImVec2 lo, ImVec2 hi, const Preview &p, bool keys) {
    panel_back(dl, lo, hi);
    const float pad = U(16), inner = hi.x - lo.x - 2 * pad;
    const char *title = ui::L("PREVIEW");
    const ImVec2 ts = text_size(g_st.fonts.heavy, 12.5f, title);
    text_at(dl, g_st.fonts.heavy, 12.5f, ImVec2(lo.x + pad, lo.y + U(12)), title_ink(), title);

    // Under the picture: what to know about it, then how to compare.
    const bool pad_used = active_ui_family() != UiFamily::Keyboard;
    const char *remark = p.now && !p.has_3d ? ui::L("No 3D in this scene: open this page in a town to judge the 3D.")
                         : pad_used ? ui::L("Your game, at its real size. The right stick shows another part.")
                                    : ui::L("Your game, at its real size. Drag the picture to see another part.");
    const ImVec2 rs = text_size(g_st.fonts.text, 12, remark, inner);
    const float bottom = hi.y - pad - rs.y;
    text_at(dl, g_st.fonts.text, 12, ImVec2(lo.x + pad, bottom), kMute, remark, inner);
    const float hold_y = bottom - U(8) - U(30);

    const ImVec2 box(std::floor(lo.x + pad), std::floor(lo.y + U(12) + ts.y + U(8)));
    // the picture is in pixels, the menu in points (more than one pixel each on some displays)
    const float px = std::max(1.0f, ImGui::GetIO().DisplayFramebufferScale.x);
    const int view_w = std::max(1, int(inner * px)), view_h = std::max(1, int((hold_y - U(10) - box.y) * px));
    const preview::Box part = preview::part(p.w, p.h, view_w, view_h, g_preview_at);
    const ImVec2 shown(float(part.w) / px, float(part.h) / px);
    const ImVec2 at(box.x + float((view_w - part.w) / 2) / px, box.y + float((view_h - part.h) / 2) / px);
    const ImVec2 end(at.x + shown.x, at.y + shown.y);

    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    const char *hold = ui::L("Hold to compare with before");
    const bool touch_only = g_phone_mode && !pad_used;
    const float key_w = touch_only ? 0.0f : pad_used ? U(22) : key_width("C");
    const float button_w = std::min(inner - key_w - U(8), sk_width(hold, nullptr, SkSize::Sm));
    ImGui::SetCursorScreenPos(ImVec2(lo.x + pad, hold_y));
    ImGui::BeginDisabled(!p.before);
    sk(hold, nullptr, Tone::Glass, SkSize::Sm, button_w, false, "##compare");
    bool compare = ImGui::IsItemActive();
    ImGui::EndDisabled();
    const float key_x = lo.x + pad + button_w + U(8), key_y = hold_y + U(15);
    if (pad_used) draw_face(dl, ImVec2(key_x + U(11), key_y), active_pad_family(), 3);
    else if (!touch_only) draw_key(dl, key_x, key_y, "C");
    if (keys) compare |= ImGui::IsKeyDown(ImGuiKey_C) || ImGui::IsKeyDown(ImGuiKey_GamepadFaceUp);
    compare = compare && p.before;

    if (p.now && part.w > 0 && part.h > 0) {
        const ImVec2 uv0(float(part.x) / float(p.w), float(part.y) / float(p.h));
        const ImVec2 uv1(float(part.x + part.w) / float(p.w), float(part.y + part.h) / float(p.h));
        dl->AddImage(as_texture_ref(compare ? p.before : p.now), at, end, uv0, uv1);
        ImGui::SetCursorScreenPos(at);
        ImGui::InvisibleButton("##preview", shown);
        ImVec2 move(0, 0);
        if (ImGui::IsItemActive()) move = ImVec2(-ImGui::GetIO().MouseDelta.x, -ImGui::GetIO().MouseDelta.y);
        if (keys) {
            const float step = U(700) * ImGui::GetIO().DeltaTime;
            auto held = [](ImGuiKey stick, ImGuiKey key) {
                return ImGui::IsKeyDown(key) ? 1.0f : ImGui::GetKeyData(stick)->AnalogValue;
            };
            move.x += step * (held(ImGuiKey_GamepadRStickRight, ImGuiKey_L) - held(ImGuiKey_GamepadRStickLeft, ImGuiKey_J));
            move.y += step * (held(ImGuiKey_GamepadRStickDown, ImGuiKey_K) - held(ImGuiKey_GamepadRStickUp, ImGuiKey_I));
        }
        if (move.x != 0 || move.y != 0) g_preview_at = preview::moved(p.w, p.h, part.w, part.h, g_preview_at, move.x * px, move.y * px);
        if (p.before) {
            const char *tag = compare ? ui::L("Before") : ui::L("Now");
            const ImVec2 size = text_size(g_st.fonts.label, 12.5f, tag);
            const ImVec2 t_lo(at.x + U(6), at.y + U(6)), t_hi(t_lo.x + size.x + U(14), t_lo.y + size.y + U(6));
            dl->AddRectFilled(t_lo, t_hi, rgba(6, 14, 40, 0.85f), U(3));
            text_at(dl, g_st.fonts.label, 12.5f, ImVec2(t_lo.x + U(7), t_lo.y + U(3)), compare ? kYellow : g_look ? IM_COL32_WHITE : kInk, tag);
        }
    }
    dl->AddRect(ImVec2(at.x - 1, at.y - 1), ImVec2(end.x + 1, end.y + 1), rgba(120, 190, 255, 0.35f));
    ImGui::PopItemFlag();
}

// A picture that may be written again while the game runs: loaded again when its file changes.
SDL_Texture *fresh_texture(const std::string &path) {
    if (!g_st.renderer) return nullptr;
    std::error_code ec;
    const std::filesystem::path file(std::u8string(path.begin(), path.end()));
    const auto when = std::filesystem::last_write_time(file, ec);
    if (ec) return nullptr;
    auto &entry = g_st.pictures[path];
    if (entry.second && entry.first == when) return entry.second;
    if (entry.second) SDL_DestroyTexture(entry.second);
    entry = {when, nullptr};
    if (SDL_Surface *surface = SDL_LoadPNG(path.c_str())) {
        entry.second = SDL_CreateTextureFromSurface(g_st.renderer, surface);
        SDL_DestroySurface(surface);
        if (entry.second) SDL_SetTextureScaleMode(entry.second, SDL_SCALEMODE_LINEAR);
    }
    return entry.second;
}

// The names of the keys bound to a shortcut, joined by " / " ("" when none).
std::string bound_keys(int shortcut) {
    std::string out;
    for (int sc : settings().shortcut_keys[shortcut]) {
        const std::string name = format_key_list({sc});
        if (!name.empty()) out += (out.empty() ? "" : " / ") + name;
    }
    return out;
}

// For tests (NTR_UI_PAGE=states-load / states-delete): the confirmation of loading or erasing the
// first slot with a state is open.
int g_test_ask = 0; // 1 load, 2 erase

// A card per slot (its picture, where and when, Save and Load, and a bin to erase it). Saving
// over a slot, loading one (the game since then is lost) and erasing one ask first.
void draw_states_page() {
    if (g_st.slots_stale) {
        g_st.slots.clear();
        for (int i = 1; i <= savestate::SLOTS; i++) g_st.slots.push_back(savestate::describe(i));
        g_st.slots_stale = false;
    }
    const std::vector<savestate::SlotInfo> &slots = g_st.slots;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImU32 empty[2] = {!g_look ? rgba(27, 47, 94) : orange_look() ? kEmberDeep : g_look->empty[0],
                            !g_look ? rgba(13, 24, 56) : orange_look() ? kEmberList : g_look->empty[1]};
    const float width = ImGui::GetContentRegionAvail().x;
    // On a small screen the letters stop shrinking before the cards do: wider cards, taller words.
    const bool tight = text_px(g_st.fonts.text, 12) > U(12) * 1.15f * 1.25f * line_per_em(g_st.fonts.text);
    SkMetrics press = metrics(SkSize::Sm);
    if (tight) press.height = 44; // a finger
    const float buttons = sk_width(ui::L("Save"), "save", SkSize::Sm) + sk_width(ui::L("Load"), "refresh", SkSize::Sm) + U(32);
    int columns = width < U(520) ? 2 : 3;
    while (tight && columns > 1 && (width - U(14) * float(columns - 1)) / float(columns) < buttons) columns--;
    const float sub_y = std::max(U(28), U(8) + text_size(g_st.fonts.label, 14, "Ag").y);
    const float words_h = std::max(U(52), sub_y + text_size(g_st.fonts.text, 12, "Ag").y + U(4));
    const float gap = U(14), card_w = (width - gap * float(columns - 1)) / float(columns);
    const float thumb_h = std::floor(card_w * (columns > 1 ? 0.5f : 0.3f)), card_h = thumb_h + words_h + U(14) + U(press.height);
    static int asked = 0; // the slot whose replacement, loading or erasing is being confirmed
    enum Ask { kNone, kReplace, kLoad, kDelete };
    Ask ask_now = kNone;
    if (g_test_ask) {
        for (size_t i = 0; i < slots.size() && !ask_now; i++) {
            if (!slots[i].text.empty()) {
                asked = int(i) + 1;
                ask_now = g_test_ask == 1 ? kLoad : kDelete;
            }
        }
        g_test_ask = 0;
    }
    auto choose = [](Action a, int slot) {
        g_st.pending_action = a;
        g_st.chosen_slot = slot;
    };
    for (size_t i = 0; i < slots.size(); i++) {
        const savestate::SlotInfo &st = slots[i];
        const int number = int(i) + 1;
        const bool chosen = number == g_st.state_slot;
        const int col = int(i) % columns, row = int(i) / columns;
        const ImVec2 lo(origin.x + float(col) * (card_w + gap), origin.y + float(row) * (card_h + gap));
        const ImVec2 hi(lo.x + card_w, lo.y + card_h);
        // slightly rounded corners (owner, 2026-12-11), the frame of the chosen card included
        const float round = orange_look() ? 0 : U(g_look ? 8 : 3.5f);
        const ImU32 ground = g_look ? g_look->card : rgba(6, 16, 44, 0.72f);
        dl->AddRectFilled(lo, hi, ground, round);
        // the picture, cropped to the card ("cover")
        const ImVec2 t_lo(lo.x, lo.y), t_hi(hi.x, lo.y + thumb_h);
        SDL_Texture *picture = st.thumbnail.empty() ? nullptr : fresh_texture(st.thumbnail);
        if (picture) {
            float tw = 0, th = 0;
            SDL_GetTextureSize(picture, &tw, &th);
            const float shown = ((t_hi.x - t_lo.x) / (t_hi.y - t_lo.y)) / (tw / th); // fraction of the height
            const float v0 = (1 - std::min(1.0f, shown)) / 2;
            dl->AddImageRounded(as_texture_ref(picture), t_lo, t_hi, ImVec2(0, v0), ImVec2(1, 1 - v0), IM_COL32_WHITE,
                                round, ImDrawFlags_RoundCornersTop);
        } else {
            const int first = dl->VtxBuffer.Size;
            dl->AddRectFilled(t_lo, t_hi, empty[0], round, ImDrawFlags_RoundCornersTop);
            ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, t_lo, ImVec2(t_hi.x, t_lo.y), empty[0], empty[1]);
            draw_icon(dl, "save", ImVec2((t_lo.x + t_hi.x) / 2, (t_lo.y + t_hi.y) / 2), U(28),
                      g_look ? faded(g_look->mute, 0.6f) : rgba(90, 111, 154, 0.6f), g_look ? empty[0] : rgba(20, 34, 72), g_look ? 0 : kIconSkew);
        }
        const ImU32 fog = g_look ? ground : rgba(6, 16, 44, 0.8f);
        dl->AddRectFilledMultiColor(ImVec2(t_lo.x, t_hi.y - U(26)), t_hi, faded(ground, 0), faded(ground, 0), fog, fog);
        // its number, in a slanted tag (yellow for the slot the shortcuts use)
        const std::string num = std::to_string(number);
        const ImVec2 ns = text_size(g_st.fonts.heavy, 13, num.c_str());
        const ImVec2 n_lo(lo.x + U(10), lo.y + U(8)), n_hi(n_lo.x + ns.x + U(16), n_lo.y + U(22));
        const ImU32 tag = chosen ? kYellow : orange_look() ? kEmberLine : rgba(6, 16, 44, 0.85f);
        fill_slanted(dl, n_lo, n_hi, g_look ? 0 : kSkew, tag, tag, -1, U(3));
        text_at(dl, g_st.fonts.heavy, 13, ImVec2(n_lo.x + U(8), (n_lo.y + n_hi.y - ns.y) / 2),
                chosen ? rgba(10, 20, 50) : IM_COL32_WHITE, num.c_str());
        // where, then when
        char numbered[64];
        std::snprintf(numbered, sizeof numbered, ui::L("Quick save %d"), number);
        const std::string title = !st.place.empty() ? st.place : st.text.empty() ? std::string(ui::L("Empty")) : std::string(numbered);
        const std::string sub = st.text.empty() ? ui::L("Nothing saved here yet") : st.text;
        dl->PushClipRect(lo, ImVec2(hi.x - U(10), hi.y), true);
        text_at(dl, g_st.fonts.label, 14, ImVec2(lo.x + U(12), lo.y + thumb_h + U(8)), st.text.empty() ? kMute : kInk,
                title.c_str());
        // a long translation is drawn smaller rather than cut
        const float sub_px = text_px(g_st.fonts.text, 12), sub_w = text_size(g_st.fonts.text, 12, sub.c_str()).x;
        dl->AddText(g_st.fonts.text, sub_px * std::clamp((card_w - U(24)) / std::max(sub_w, 1.0f), 0.75f, 1.0f),
                    ImVec2(lo.x + U(12), lo.y + thumb_h + sub_y), kMute, sub.c_str());
        dl->PopClipRect();
        // the buttons, sharing the width by the length of their labels (between 40 and 60 %)
        ImGui::PushID(number);
        const float pair = card_w - U(24) - U(8), by = hi.y - U(12) - U(press.height);
        const float ws = sk_width(ui::L("Save"), "save", SkSize::Sm), wl = sk_width(ui::L("Load"), "refresh", SkSize::Sm);
        const float bw = pair * std::clamp(ws / (ws + wl), 0.4f, 0.6f), lw = pair - bw;
        ImGui::SetCursorScreenPos(ImVec2(lo.x + U(14), by));
        if (sk_custom(ui::L("Save"), "save", chosen ? Tone::On : Tone::Glass, press, bw, false, "##save")) {
            if (st.text.empty()) {
                choose(Action::SaveState, number);
            } else {
                asked = number;
                ask_now = kReplace;
            }
        }
        ImGui::SetCursorScreenPos(ImVec2(lo.x + U(14) + bw + U(8), by));
        ImGui::BeginDisabled(!st.loadable);
        if (sk_custom(ui::L("Load"), "refresh", Tone::Glass, press, lw, false, "##load")) {
            asked = number;
            ask_now = kLoad;
        }
        ImGui::EndDisabled();
        // the bin, in the picture's top-right corner, on a slot that holds something
        if (!st.text.empty()) {
            const float side = U(26);
            const ImVec2 b_lo(hi.x - U(8) - side, lo.y + U(8)), b_hi(hi.x - U(8), lo.y + U(8) + side);
            ImGui::SetCursorScreenPos(b_lo);
            if (ImGui::InvisibleButton("##delete", ImVec2(side, side), kNavButton)) {
                asked = number;
                ask_now = kDelete;
            }
            const bool hovered = ImGui::IsItemHovered() || ImGui::IsItemFocused();
            dl->AddRectFilled(b_lo, b_hi, hovered ? rgba(200, 50, 60, 0.9f) : rgba(6, 16, 44, 0.85f), U(3));
            dl->AddRect(b_lo, b_hi, hovered ? rgba(255, 140, 150, 0.8f) : rgba(120, 190, 255, 0.3f), U(3), 0, U(1));
            draw_icon(dl, "trash", ImVec2((b_lo.x + b_hi.x) / 2, (b_lo.y + b_hi.y) / 2), U(15), IM_COL32_WHITE,
                      hovered ? rgba(200, 50, 60) : rgba(6, 16, 44));
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", ui::L("Erase this quick save"));
        }
        ImGui::PopID();
        if (g_look) dl->AddRect(lo, hi, !chosen ? g_look->field_edge : orange_look() ? kDsChosen : g_look->on, round, 0, U(chosen ? 2 : 1));
        else dl->AddRect(lo, hi, chosen ? rgba(255, 211, 77, 0.6f) : rgba(120, 190, 255, 0.22f), round, 0, U(1));
    }
    const int rows = (int(slots.size()) + columns - 1) / columns;
    ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + float(rows) * (card_h + gap) - gap));
    ImGui::Dummy(ImVec2(width, 0));
    std::string remark = ui::L("A quick save keeps the game exactly as it is. It does not replace the game's own save.");
    const std::string save_keys = bound_keys(SC_SAVE_STATE), load_keys = bound_keys(SC_LOAD_STATE);
    if (!g_phone_mode && !save_keys.empty() && !load_keys.empty()) {
        remark += std::string(" ") + ui::L("During the game: ") + save_keys + " " + ui::L("saves") + ", " + load_keys + " " +
                  ui::L("loads (the yellow slot).");
    }
    note_box(remark.c_str());

    if (ask_now == kReplace) ImGui::OpenPopup("##replace");
    if (ask_now == kLoad) ImGui::OpenPopup("##load");
    if (ask_now == kDelete) ImGui::OpenPopup("##delete");
    char question[240];
    std::snprintf(question, sizeof question, ui::L("Replace the quick save in slot %d?"), asked);
    if (ask_dialog("##replace", ui::L("Replace"), question, ui::L("Replace"), false)) choose(Action::SaveState, asked);
    std::snprintf(question, sizeof question,
                  ui::L("Load the quick save in slot %d? Where you are now in the game is lost unless you saved it."), asked);
    if (ask_dialog("##load", ui::L("Load"), question, ui::L("Load"), true)) choose(Action::LoadState, asked);
    std::snprintf(question, sizeof question,
                  ui::L("Erase the quick save in slot %d? This cannot be undone. The game's own save is not touched."), asked);
    if (ask_dialog("##delete", ui::L("Erase"), question, ui::L("Erase"), true)) choose(Action::DeleteState, asked);
}

// --- Mods: the options of the mods in use (settings.json, mods.h), as on the DS engine ---------

const mods::ModInfo *shown_mod() {
    if (g_st.mod.empty()) return nullptr;
    for (const mods::ModInfo &m : mods::in_use())
        if (m.name == g_st.mod && !m.options.empty()) return &m;
    return nullptr;
}

void draw_mods_page() {
    const std::string language = ui::language_code();
    if (const mods::ModInfo *mod = shown_mod()) {
        Settings &s = settings();
        section_header(ui::L("OPTIONS"), true);
        for (const mods::Option &o : mod->options) {
            std::vector<std::string> labels;
            int chosen = -1;
            const std::string current = mods::option_choice(s.ie_ini, mod->name, o);
            for (size_t i = 0; i < o.choices.size(); i++) {
                labels.push_back(ui::L_file(o.choices[i].label.get(language).c_str()));
                if (o.choices[i].id == current) chosen = int(i);
            }
            ImGui::PushID(o.id.c_str());
            if (choice_row("##choice", ui::L_file(o.label.get(language).c_str()), chosen, labels,
                           ui::L_file(o.hint.get(language).c_str()))) {
                mods::set_option_choice(s.ie_ini, mod->name, o.id, o.choices[size_t(chosen)].id);
                s.save();
            }
            ImGui::PopID();
        }
        // The 3DS engine applies mods when the game starts (the DS one changes its HD font at once).
        note_box(ui::L("A changed option applies when the game starts again (Restart)."));
        return;
    }
    g_st.mod.clear();
    section_header(ui::L("MODS IN USE"), true);
    int listed = 0;
    const char *open_label = ui::L("Options"), *no_options = ui::L("No options");
    for (const mods::ModInfo &mod : mods::in_use()) {
        listed++;
        // Like the DS menu's rows (the launcher's .mod-row): the mods icon on a light tile, the name
        // and its version, the description below, then Options.
        char count[64];
        if (mod.options.size() == 1) std::snprintf(count, sizeof count, "%s", ui::L("1 option"));
        else std::snprintf(count, sizeof count, ui::L("%d options"), int(mod.options.size()));
        const bool none = mod.options.empty();
        const std::string desc = mod.description.empty() && !none ? std::string(count) : mod.description;
        ImGui::PushID(mod.name.c_str());
        ImDrawList *dl = ImGui::GetWindowDrawList();
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float width = ImGui::GetContentRegionAvail().x;
        const float button_w = none ? text_size(g_st.fonts.text, 12, no_options).x + U(8) : sk_width(open_label, "sliders", SkSize::Sm);
        const float tile = U(40), text_x = p.x + tile + U(14), text_w = std::max(U(40), width - (text_x - p.x) - button_w - U(24));
        const ImVec2 ns = text_size(g_st.fonts.label, 15, mod.name.c_str());
        const ImVec2 ds = desc.empty() ? ImVec2(0, 0) : text_size(g_st.fonts.text, 12, desc.c_str(), text_w);
        const float height = std::max(U(62), ns.y + ds.y + U(16));
        const float cy = p.y + height / 2;
        const ImU32 back = g_look ? g_look->card : rgba(58, 208, 255, 0.1f);
        fill_slanted(dl, ImVec2(p.x + U(2), cy - tile / 2), ImVec2(p.x + U(2) + tile, cy + tile / 2), g_look ? 0 : kIconSkew, back, back, -1,
                     orange_look() ? 0 : U(3));
        draw_icon(dl, "mods", ImVec2(p.x + U(2) + tile / 2, cy), U(20), g_look ? g_look->title : kIconBlue, g_look ? g_look->card : rgba(11, 28, 70),
                  g_look ? 0 : kIconSkew);
        const float ty = cy - (ns.y + ds.y) / 2;
        text_at(dl, g_st.fonts.label, 15, ImVec2(text_x, ty), kInk, mod.name.c_str());
        if (!mod.version.empty()) {
            const std::string v = "v" + mod.version;
            text_at(dl, g_st.fonts.label, 12,
                    ImVec2(text_x + ns.x + U(10), ty + (ns.y - text_size(g_st.fonts.label, 12, v.c_str()).y) / 2), kMute,
                    v.c_str());
        }
        text_at(dl, g_st.fonts.text, 12, ImVec2(text_x, ty + ns.y), kMute, desc.c_str(), text_w);
        ImGui::SetCursorScreenPos(ImVec2(p.x + width - button_w - U(4), cy - U(15)));
        if (none) {
            text_at(dl, g_st.fonts.text, 12, ImVec2(p.x + width - button_w, cy - text_size(g_st.fonts.text, 12, no_options).y / 2), kMute, no_options);
        } else if (sk(open_label, "sliders", Tone::Glass, SkSize::Sm)) {
            g_st.mod = mod.name;
            g_st.reset_page_scroll = true;
        }
        dl->AddLine(ImVec2(p.x, p.y + height - 0.5f), ImVec2(p.x + width, p.y + height - 0.5f), kLine, 1);
        ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + height));
        ImGui::Dummy(ImVec2(width, 0));
        ImGui::PopID();
    }
    if (listed == 0) note_box(ui::L("No mod in use. Mods are added and turned on in the launcher."));
}

// --- the pause screen's frame --------------------------------------------------------------

struct NavEntry {
    int page;
    const char *label; // English, translated when drawn
    const char *icon;
};
constexpr NavEntry kNavEntries[kPageCount] = {
    {kPageStates, "Quick saves", "save"},
    {kPageGame, "Game", "sliders"},                {kPageDisplay, "Display", "monitor"},
    {kPageSound, "Sound", "speaker"},              {kPageControls, "Controls", "pad"},
    {kPageAccessibility, "Accessibility", "eye"},
    {kPageAchievements, "Achievements", "trophy"}, {kPageMods, "Mods", "mods"},
    {kPageMatch, "Match", "info"},                 {kPageSpeedrun, "Speedrun", "refresh"},
    {kPagePhoto, "Photo", "play"},
};
// The title over a page, the first of its group; null inside one. The first page of each group is always shown.
const char *group_title(int page) {
    return page == kPageStates ? ui::L("GAME") : page == kPageGame ? ui::L("SETTINGS") : page == (g_ie3_rows ? kPageAchievements : kPageMods) ? ui::L("EXTRAS") : nullptr;
}

// Match: once a match was played since the game started; Speedrun: with the timer on (Solo only).
bool page_shown(int page) {
    if (page == kPageMatch) {
        speedrun::MatchView v;
        return g_ie3_rows && settings().match_stats && speedrun::match_view(v);
    }
    if (page == kPageSpeedrun) return g_ie3_rows && settings().speedrun_timer;
    if (page == kPagePhoto) return goal_replay::switched_on();
    if (page == kPageAchievements) return g_ie3_rows; // GO has no list of them yet
    return true;
}
int pages_shown() {
    int n = 0;
    for (int page = 0; page < kPageCount; page++) n += page_shown(page);
    return n;
}

// The next page shown from `page`, one way or the other (L1 / R1).
int next_shown_page(int page, int step) {
    for (int i = 0; i < kPageCount; ++i) {
        page = (page + step + kPageCount) % kPageCount;
        if (page_shown(page)) break;
    }
    return page;
}

// The page's title, its subtitle, and whether "Restore this page" applies to it.
struct PageHead {
    const char *title = "";
    const char *subtitle = "";
    bool restorable = false;
};

PageHead page_head() {
    switch (g_st.page) {
    case kPageStates: return {ui::L("Quick saves"), ui::L("Come back to this exact moment later"), false};
    case kPagePhoto: return {ui::L("Photo & replays"), ui::L("The picture on screen and the last goal"), true};
    case kPageAchievements: return {ui::L("Achievements"), "", false};
    case kPageMatch: return {ui::L("Match"), ui::L("The match in progress, or the last one"), false};
    case kPageSpeedrun: return {ui::L("Speedrun"), ui::L("Splits and personal best"), false};
    case kPageDisplay: return {ui::L("Display"), ui::L("Everything applies right away"), true};
    case kPageSound: return {ui::L("Sound"), ui::L("The game's volume"), true};
    case kPageControls: return {ui::L("Controls"), ui::L("The 3DS buttons and the port's shortcuts"), true};
    case kPageGame: return {ui::L("Game"), ui::L("Matches, comfort and language"), true};
    case kPageAccessibility: return {ui::L("Accessibility"), ui::L("Menus, colours and keys"), true};
    default:
        if (const mods::ModInfo *mod = shown_mod()) { // a mod's options: its name and version, as on DS
            static std::string version;
            version = mod->version.empty() ? "" : "v" + mod->version;
            return {mod->name.c_str(), version.c_str(), false};
        }
        return {ui::L("Mods"), ui::L("Settings of the mods in use"), false};
    }
}

// Puts the current page's settings back to their defaults (the .ini's, ie_config.h).
void restore_page() {
    Settings &s = settings();
    const IeConfigValues d;
    switch (g_st.page) {
    case kPageDisplay:
        s.fullscreen = d.fullscreen;
        s.vsync_mode = d.vsync_mode;
        s.fps_cap = d.fps_cap;
        s.show_fps = d.show_fps;
        s.widescreen_mode = d.widescreen_mode;
        s.screen_layout = d.layout;
        s.phone_screens = d.phone_screens;
        s.touch_controls = d.touch_controls;
        s.touch_opacity = d.touch_opacity;
        s.touch_size = d.touch_size;
        s.touch_autohide = d.touch_autohide;
        s.touch_haptic = d.touch_haptic;
        s.touch_left_handed = d.touch_left_handed;
        s.second_window = d.second_window;
        s.swap_screens = d.swap_screens;
        s.picture_in_picture = d.pip;
        s.wide_side = d.wide_side;
        s.pip_spot = d.pip_spot;
        s.pip_x = d.pip_x;
        s.pip_y = d.pip_y;
        s.pip_size = d.pip_size;
        s.smart_layout = d.smart_layout;
        s.resolution_auto = d.resolution_3d_auto;
        s.resolution = d.resolution_3d;
        s.filter_mode = d.filter;
        s.smooth_textures = d.smooth_textures;
        s.screens = d.screens;
        s.text_font = d.text_font;
        if (themes_offered()) s.theme = d.theme, s.modern_menus = d.modern_menus, use_themed_menus(s.modern_menus);
        s.hd_textures = d.hd_textures;
        s.frame_interpolation = d.interpolate_3d;
        s.video_api = d.api;
        s.processor_3d = d.processor_3d;
        s.gpu_renderer = d.gpu_renderer;
        s.camera_zoom = d.camera_zoom;
        s.post_aa = d.post_aa;
        s.integer_scale = d.integer_scale;
        s.window_scale = d.window_scale;
        if (g_st.cb.on_display_changed) g_st.cb.on_display_changed();
        else s.save();
        break;
    case kPageSound:
        s.volume = d.volume;
        if (!game::game_settings::own_screen()) {
            s.music_volume = d.music_volume;
            s.effects_volume = d.effects_volume;
            s.game_levels_read = true;
        }
        s.mute = d.mute;
        s.mute_in_background = d.mute_unfocused;
        s.mono = d.mono;
        s.audio_latency = d.audio_latency;
        s.save();
        if (g_st.cb.on_audio_changed) g_st.cb.on_audio_changed();
        break;
    case kPageControls:
        g_st.capturing = false;
        s.button_icons = d.button_icons;
        s.keys_by_position = d.keys_by_position;
        s.cursor_stick = d.cursor_stick;
        s.cursor_speed = d.cursor_speed;
        s.cursor_acceleration = d.cursor_acceleration;
        s.rumble = d.rumble;
        s.button_play = d.button_play;
        s.pad_by_label = d.pad_by_label;
        s.button_style = d.button_style;
        if (s.ie_ini_active) s.reset_ie_controls();
        else s.reset_controls();
        s.save();
        if (g_st.cb.on_controls_reset) g_st.cb.on_controls_reset();
        break;
    case kPagePhoto:
        s.photo_size = d.photo_size;
        s.replay_offer = d.replay_offer;
        s.replay_seconds = d.replay_seconds;
        s.replay_speed = d.replay_speed;
        s.save();
        break;
    case kPageGame:
        s.sky_time = d.sky_time;
        pica::set_daylight_mode(s.sky_time);
        s.sky_weather = d.sky_weather;
        pica::set_weather_mode(s.sky_weather);
        s.sky_seasons = d.sky_seasons;
        pica::set_sky_seasons(s.sky_seasons);
        s.text_speed = d.text_speed;
        s.match_difficulty = d.match_difficulty;
        s.ground_marks = d.ground_marks;
        s.soft_shadows = d.soft_shadows, s.sunlight = d.sunlight;
        s.fast_forward_speed = d.fast_forward_speed;
        s.rewind = d.rewind;
        s.rewind_seconds = d.rewind_seconds;
        s.match_stats = d.match_stats;
        s.speedrun_timer = d.speedrun_timer;
        s.speedrun_corner = d.speedrun_corner;
        savestate::rewind_configure(s.rewind, s.rewind_seconds, savestate::REWIND_EVERY);
        s.save();
        break;
    case kPageAccessibility:
        s.color_filter = d.color_filter;
        s.color_strength = d.color_strength;
        s.ui_scale = d.ui_scale;
        s.high_contrast = d.high_contrast;
        s.match_markers = d.match_markers;
        s.reduce_flashes = d.reduce_flashes;
        s.hold_toggles = d.hold_toggles;
        s.save();
        break;
    default: break;
    }
}

// The launcher's backdrop over the dimmed game: dark glass, darker on the left behind the side
// menu, with faint speed lines, a thin edge and the cyan-to-blue strip on top.
void backdrop(ImDrawList *dl, ImVec2 origin, ImVec2 size) {
    if (g_look) return theme_page(dl, size, g_look->theme, g_u);
    const ImVec2 end(origin.x + size.x, origin.y + size.y);
    glow(dl, origin, end, 0, rgba(0, 0, 0, 0.6f), U(30), U(8));
    if (g_high_contrast) { // plain and opaque: nothing of the game behind, no speed lines
        dl->AddRectFilled(origin, end, rgba(0, 0, 0), U(4));
        dl->AddRect(origin, end, rgba(255, 255, 255, 0.85f), U(4), 0, std::max(1.0f, U(1.5f)));
        dl->AddRectFilled(origin, ImVec2(origin.x + size.x * 0.4f, origin.y + U(3)), kYellow);
        return;
    }
    const ImU32 dark = rgba(5, 11, 30, 0.97f), clear = rgba(5, 11, 30, 0.93f);
    const int first = dl->VtxBuffer.Size;
    dl->AddRectFilled(origin, end, dark, U(4));
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, origin,
                                                  ImVec2(origin.x + size.x * 0.45f, origin.y), dark, clear);
    const float lean = 0.53f; // repeating-linear-gradient(-62deg)
    dl->PushClipRect(origin, end, true);
    for (float x = origin.x - size.y * lean; x < origin.x + size.x * 0.5f; x += U(46)) {
        const float a = 0.04f * std::max(0.0f, 1 - (x - origin.x) / (size.x * 0.5f));
        dl->AddLine(ImVec2(x + size.y * lean, origin.y), ImVec2(x, end.y), rgba(120, 190, 255, a), U(2));
    }
    dl->PopClipRect();
    dl->AddRect(origin, end, rgba(120, 190, 255, 0.22f), U(4), 0, 1.0f);
    const float strip_end = origin.x + size.x * 0.4f;
    const ImVec2 strip[4] = {origin, ImVec2(strip_end, origin.y), ImVec2(strip_end - U(6), origin.y + U(3)),
                             ImVec2(origin.x, origin.y + U(3))};
    const int s0 = dl->VtxBuffer.Size;
    dl->AddConvexPolyFilled(strip, 4, kCyan);
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, s0, dl->VtxBuffer.Size, origin, ImVec2(strip_end, origin.y), kCyan,
                                                  kBlue);
}

// The footer (.foot): what the buttons do (keyboard keys, or the gamepad's buttons when one is
// used, following [ui] button_icons), then how the settings were saved.
void footer(ImDrawList *dl, ImVec2 lo, ImVec2 hi, float side) {
    if (!g_look) {
        dl->AddRectFilled(lo, hi, rgba(3, 7, 20, 0.72f), U(4), ImDrawFlags_RoundCornersBottom);
        dl->AddLine(lo, ImVec2(hi.x, lo.y), rgba(120, 190, 255, 0.18f), 1);
        const ImVec2 strip[4] = {ImVec2(hi.x - U(300) + U(4), lo.y), ImVec2(hi.x, lo.y), ImVec2(hi.x, lo.y + U(2)),
                                 ImVec2(hi.x - U(300), lo.y + U(2))};
        const int first = dl->VtxBuffer.Size;
        dl->AddConvexPolyFilled(strip, 4, kBlue);
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, strip[3], strip[1], kBlue, kCyan);
    }
    const ImU32 ink = orange_look() ? IM_COL32_WHITE : kMute;

    const float cy = (lo.y + hi.y) / 2;
    float x = lo.x + side;
    const bool pad = active_ui_family() != UiFamily::Keyboard;
    const PadFamily family = active_pad_family();
    auto label = [&](const char *text) {
        const ImVec2 ts = text_size(g_st.fonts.label, 12.5f, text);
        text_at(dl, g_st.fonts.label, 12.5f, ImVec2(x, cy - ts.y / 2), ink, text);
        x += ts.x + U(22);
    };
    if (g_st.capturing) {
        label(g_st.capture_gamepad ? ui::L("Press a button or move a stick") : ui::L("Press a key"));
        x += draw_key(dl, x, cy, ui::L("Esc")) + U(7);
        label(ui::L("Cancel"));
    } else if (g_phone_mode && !pad) {
        label(ui::L("Touch and swipe to change settings"));
    } else if (pad) {
        draw_dpad_glyph(dl, ImVec2(x + U(11), cy));
        x += U(29);
        label(ui::L("Choose"));
        draw_face(dl, ImVec2(x + U(11), cy), family, 0);
        x += U(29);
        label(ui::L("Change"));
        draw_face(dl, ImVec2(x + U(11), cy), family, 1);
        x += U(29);
        label(ui::L("Back"));
        const bool ps = family == PadFamily::PlayStation, nin = family == PadFamily::Nintendo;
        x += draw_pill(dl, x, cy, ps ? "L1" : nin ? "L" : "LB") + U(4);
        x += draw_pill(dl, x, cy, ps ? "R1" : nin ? "R" : "RB") + U(7);
        label(ui::L("Pages"));
    } else {
        x += draw_key(dl, x, cy, "↑") + U(4);
        x += draw_key(dl, x, cy, "↓") + U(7);
        label(ui::L("Choose"));
        x += draw_key(dl, x, cy, ui::L("Enter")) + U(7);
        label(ui::L("Change"));
        std::string menu_keys;
        for (int sc : settings().shortcut_keys[0]) {
            menu_keys += (menu_keys.empty() ? "" : " / ") +
                         key_label(sc);
        }
        if (menu_keys.empty()) menu_keys = ui::L("Esc");
        x += draw_key(dl, x, cy, menu_keys.c_str()) + U(7);
        label(ui::L("Resume"));
    }
    // as on the DS games: a failed write of the settings file is said in red instead
    const bool write_failed = settings().write_failed;
    const char *status = write_failed    ? ui::L("Could not write the settings file")
                         : g_st.pad_gone ? ui::L("Gamepad unplugged")
                                         : ui::L("Saved automatically");
    const ImVec2 ss = text_size(g_st.fonts.text, 12, status);
    if (x + ss.x < hi.x - side)
        text_at(dl, g_st.fonts.text, 12, ImVec2(hi.x - side - ss.x, cy - ss.y / 2),
                write_failed || g_st.pad_gone ? g_look && !orange_look() ? g_look->red : rgba(255, 120, 120) : ink, status);
}

// A confirmation (Restart, Quit, Restore this page): the launcher's panel, its title, the
// question, then Cancel and the confirming button, as on the DS menu.
void draw_confirm_modal() {
    if (g_st.open_confirm_popup) {
        ImGui::OpenPopup("##ie_confirm_modal");
        g_st.open_confirm_popup = false;
    }
    const ImGuiViewport *vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(std::min(U(460), vp->WorkSize.x * 0.9f), 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(U(26), U(22)));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImVec4(0, 0, 0, 0));
    const bool open = ImGui::BeginPopupModal("##ie_confirm_modal", nullptr,
                                             ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove |
                                                 ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings);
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

    const ConfirmModal kind = g_st.confirm_modal;
    const char *title = kind == ConfirmModal::Restart ? ui::L("Restart")
                        : kind == ConfirmModal::Quit  ? ui::L("Quit the game")
                                                      : ui::L("Restore this page");
    const bool refused = hle::fs::save_refused(); // the disk did not take the last save
    const char *question =
        kind == ConfirmModal::Restart
            ? refused ? ui::L("Go back to the title screen? Your last save could not be written: it will be lost.")
                      : ui::L("Go back to the title screen? Progress since the last save will be lost.")
        : kind == ConfirmModal::Quit
            ? refused ? ui::L("Close the game? Your last save could not be written: it will be lost.")
                      : ui::L("Close the game? Progress since the last save will be lost.")
            : ui::L("Put this page's settings back to their defaults?");
    const char *yes = kind == ConfirmModal::Restart ? ui::L("Restart")
                      : kind == ConfirmModal::Quit  ? ui::L("Quit")
                                                    : ui::L("Restore");
    const bool danger = kind != ConfirmModal::Restore;

    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->ChannelsSplit(2);
    dl->ChannelsSetCurrent(1);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float wrap = std::max(U(40), ImGui::GetContentRegionAvail().x);
    const ImVec2 ts = text_size(g_st.fonts.heavy, 22, title);
    text_at(dl, g_st.fonts.heavy, 22, at, kInk, title);
    const ImVec2 qs = text_size(g_st.fonts.text, 14, question, wrap);
    text_at(dl, g_st.fonts.text, 14, ImVec2(at.x, at.y + ts.y + U(6)), kSkInk, question, wrap);
    const float row_y = at.y + ts.y + U(6) + qs.y + U(22);
    const char *cancel = ui::L("Cancel");
    const float w_cancel = sk_width(cancel, nullptr, SkSize::Md), w_yes = sk_width(yes, nullptr, SkSize::Md);
    ImGui::SetCursorScreenPos(ImVec2(at.x + wrap - w_yes - U(10) - w_cancel - U(6), row_y));
    if (sk(cancel, nullptr, Tone::Glass, SkSize::Md, 0, false, "##confirm_cancel")) {
        g_st.confirm_modal = ConfirmModal::None;
        ImGui::CloseCurrentPopup();
    }
    ImGui::SetCursorScreenPos(ImVec2(at.x + wrap - w_yes - U(6), row_y));
    if (sk(yes, nullptr, danger ? Tone::Red : Tone::On, SkSize::Md, 0, false, "##confirm_yes")) {
        if (kind == ConfirmModal::Restore) restore_page();
        else g_st.pending_action = kind == ConfirmModal::Restart ? Action::Restart : Action::Quit;
        g_st.confirm_modal = ConfirmModal::None;
        ImGui::CloseCurrentPopup();
    }
    ImGui::SetItemDefaultFocus();
    if (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        g_st.confirm_modal = ConfirmModal::None;
        ImGui::CloseCurrentPopup();
    }
    dl->ChannelsSetCurrent(0);
    const ImVec2 wlo = ImGui::GetWindowPos(), whi(wlo.x + ImGui::GetWindowWidth(), wlo.y + ImGui::GetWindowHeight());
    dialog_back(dl, wlo, whi);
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
    g_st.renderer = renderer;
    g_st.initialized = true;
    gamepads_changed();
}

namespace {
void forget_dialogue_faces(); // dialogue_box.h
void forget_page_pictures();  // page_kit.h
void forget_page_drag();
void trim_page_pictures();
SDL_Texture *page_picture(SDL_Renderer *renderer, uint32_t id, const game::TeamPicture &picture, int w = game::kTeamPictureSize, int h = game::kTeamPictureSize);
}

void forget_page() {
    forget_page_pictures();
    forget_page_drag();
}

void shutdown() {
    if (!g_st.initialized) return;
    forget_dialogue_faces();
    forget_page_pictures();
    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    g_st = State{};
}

void set_active_renderer(const std::string &name, bool card_refused) {
    g_st.active_renderer = name;
    g_st.card_refused = card_refused;
}

namespace {
std::mutex g_place_lock;
std::string g_place;
} // namespace

void set_place(const std::string &place) {
    std::lock_guard lk(g_place_lock);
    g_place = place;
}
void set_lower_3d_offer(int from, int to, std::function<void(bool)> answer) {
    if (to != g_st.lower_to || from != g_st.lower_from) g_st.lower_asked = false;
    g_st.lower_from = to > 0 ? from : 0;
    g_st.lower_to = to > 0 ? to : 0;
    g_st.lower_answer = to > 0 ? std::move(answer) : nullptr;
}

void set_slow_notice(int from, int to, float shown) {
    g_st.notice_from = from;
    g_st.notice_to = to;
    g_st.notice_shown = std::clamp(shown, 0.0f, 1.0f);
}

void set_button_hints(std::vector<std::pair<int, const char *>> hints, float x, float y, float w, float h) {
    g_st.button_hints = std::move(hints);
    g_st.hints_at = ImVec2(x, y);
    g_st.hints_size = ImVec2(w, h);
}

void set_touch_words(std::vector<TouchWord> words) { g_st.touch_words = std::move(words); }

float interface_scale() { return std::clamp(float(settings().ui_scale) / 100.0f, 0.75f, 2.0f); }

void set_match(match_hud::Scene scene) { g_st.match = std::move(scene); }

void set_auto_resolution_scale(int scale) { g_st.auto_res_scale = (scale >= 1 && scale <= pica::kMaxResolutionScale) ? scale : 0; }

void open_benchmark_results() {
    g_st.page = kPageDisplay;
    g_st.show_bench_modal = true;
}

bool is_modal_open() {
    return g_st.open && (list_open() || g_st.ask_open || g_st.show_bench_modal || g_st.confirm_modal != ConfirmModal::None);
}

void dismiss_modal() {
    if (list_open()) { // the menu's key closes only the list
        g_open_list.close = true;
        return;
    }
    if (g_st.ask_open) {
        g_st.ask_dismiss = true;
        return;
    }
    g_st.show_bench_modal = false;
    g_st.confirm_modal = ConfirmModal::None;
    g_st.open_confirm_popup = false;
}

Kit kit() {
    if (!g_st.initialized) return {};
    const PadFamily family = active_pad_family();
    return {g_st.fonts.bold, g_st.fonts.heavy, g_st.fonts.label, active_ui_family() != UiFamily::Keyboard,
            family == PadFamily::PlayStation ? 1 : family == PadFamily::Nintendo ? 2 : 0, g_st.last_was_stylus};
}
std::string kit_pad_label(int code) { return pad_label_for_family(code, active_pad_family()); }
std::string kit_key_label(int scancode) { return short_key_label(scancode); }

// The yellow frame, from the same events (nav_ring.h).
static void track_nav_ring(const SDL_Event &e) {
    switch (e.type) {
    case SDL_EVENT_KEY_DOWN: {
        const SDL_Keycode k = e.key.key;
        const bool arrow = k == SDLK_UP || k == SDLK_DOWN || k == SDLK_LEFT || k == SDLK_RIGHT || k == SDLK_TAB;
        g_nav_ring = nav_ring_after(g_nav_ring, arrow ? NavInput::Arrow : NavInput::OtherKey);
        break;
    }
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN: g_nav_ring = nav_ring_after(g_nav_ring, NavInput::Gamepad); break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        if (std::abs(e.gaxis.value) > 16000) g_nav_ring = nav_ring_after(g_nav_ring, NavInput::Gamepad);
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_WHEEL:
    case SDL_EVENT_FINGER_DOWN: g_nav_ring = nav_ring_after(g_nav_ring, NavInput::MouseButton); break;
    case SDL_EVENT_MOUSE_MOTION:
        g_nav_ring = nav_ring_after(g_nav_ring, NavInput::MouseMove, std::fabs(e.motion.xrel) + std::fabs(e.motion.yrel));
        break;
    default: break;
    }
}

void track_input_device(const SDL_Event &e) {
    track_nav_ring(e);
    if (e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_MOUSE_BUTTON_DOWN || e.type == SDL_EVENT_FINGER_DOWN ||
        e.type == SDL_EVENT_GAMEPAD_ADDED || e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) g_st.pad_gone = false;
    // The stylus of the game: a click or a finger on it. The right button only moves the small screen.
    if (!g_st.open && ((e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == SDL_BUTTON_LEFT) || e.type == SDL_EVENT_FINGER_DOWN))
        g_st.last_was_stylus = true;
    else if (e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN ||
             (e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION && std::abs(e.gaxis.value) > 16000))
        g_st.last_was_stylus = false;
    if (e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
        g_st.last_was_gamepad = false;
    } else if (e.type == SDL_EVENT_FINGER_DOWN) {
        g_st.last_pad = 0; // put down: it may go
    } else if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
        g_st.last_was_gamepad = true;
        g_st.last_pad = e.gbutton.which;
        SDL_GamepadType t = SDL_GetGamepadTypeForID(e.gbutton.which);
        if (t != SDL_GAMEPAD_TYPE_UNKNOWN) g_st.detected_pad_type = t;
    } else if (e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION && std::abs(e.gaxis.value) > 16000) {
        g_st.last_was_gamepad = true;
        g_st.last_pad = e.gaxis.which;
        SDL_GamepadType t = SDL_GetGamepadTypeForID(e.gaxis.which);
        if (t != SDL_GAMEPAD_TYPE_UNKNOWN) g_st.detected_pad_type = t;
    }
}

void gamepads_changed() {
    if (g_st.initialized) ImGui_ImplSDL3_SetGamepadMode(ImGui_ImplSDL3_GamepadMode_AutoAll);
}

void set_connected_gamepad_type(SDL_GamepadType type) {
    if (type != SDL_GAMEPAD_TYPE_UNKNOWN) g_st.detected_pad_type = type;
}

void set_phone_mode(bool enabled) { g_phone_mode = enabled; }
void set_replay_unavailable(const std::string &why) { g_replay_unavailable = why; }
void set_replay_notice(const std::string &title, const std::string &body, float shown) {
    g_st.replay_title = title;
    g_st.replay_body = body;
    g_st.replay_shown = shown;
    if (shown <= .35f) g_st.replay_rect.clear();
}
bool replay_notice_hit(float x,float y) {
    return g_st.replay_rect.hit(x,y);
}
void set_ie3_rows(bool shown) { g_ie3_rows = shown; }
bool ie3_rows() { return g_ie3_rows; }

void open_photo_page() { g_st.page = kPagePhoto; }
void ask_quit() {
    g_st.confirm_modal = ConfirmModal::Quit;
    g_st.open_confirm_popup = true;
}
void open_game_page() { g_st.page = kPageGame, g_st.reset_page_scroll = true; }

void set_state_slot(int slot) { g_st.state_slot = std::clamp(slot, 1, savestate::SLOTS); }
int chosen_state_slot() { return g_st.chosen_slot; }
void refresh_state_slots() { g_st.slots_stale = true; }

bool is_open() { return g_st.open; }

SDL_JoystickID held_gamepad() { return g_st.last_was_gamepad ? g_st.last_pad : 0; }

bool gamepad_gone(SDL_JoystickID pad) {
    if (!g_st.last_was_gamepad || g_st.last_pad != pad) return false;
    g_st.last_was_gamepad = false;
    return g_st.pad_gone = true;
}

void set_open(bool open) {
    const bool opening = open && !g_st.open;
    g_st.open = open;
    if (opening) {
        g_st.controls_tab_chosen = false;
        g_st.just_opened = true;
        g_nav_ring = g_st.last_was_gamepad;
        g_preview_at = {};
        g_st.focus_page = false;
        g_st.slots_stale = true; // a save may have happened since
        if (const char *env_page = std::getenv("NTR_UI_PAGE"); env_page && *env_page) {
            if (std::strcmp(env_page, "states") == 0) g_st.page = kPageStates;
            else if (std::strcmp(env_page, "states-load") == 0 || std::strcmp(env_page, "states-delete") == 0) {
                g_st.page = kPageStates;
                g_test_ask = env_page[7] == 'l' ? 1 : 2;
            } else if (std::strcmp(env_page, "display") == 0) g_st.page = kPageDisplay;
            else if (std::strcmp(env_page, "sound") == 0) g_st.page = kPageSound;
            else if (std::strcmp(env_page, "controls") == 0) {
                g_st.page = kPageControls;
                g_st.controls_tab = 0;
                g_st.controls_tab_chosen = true;
            } else if (std::strcmp(env_page, "controls-pad") == 0 || std::strcmp(env_page, "controls-gamepad") == 0) {
                g_st.page = kPageControls;
                g_st.controls_tab = 1;
                g_st.controls_tab_chosen = true;
            } else if (std::strcmp(env_page, "achievements") == 0) g_st.page = kPageAchievements;
            else if (std::strcmp(env_page, "match") == 0) g_st.page = kPageMatch;
            else if (std::strcmp(env_page, "speedrun") == 0) g_st.page = kPageSpeedrun;
            else if (std::strcmp(env_page, "game") == 0) g_st.page = kPageGame;
            else if (std::strcmp(env_page, "accessibility") == 0) g_st.page = kPageAccessibility;
            else if (std::strcmp(env_page, "photo") == 0) g_st.page = kPagePhoto;
            else if (std::strcmp(env_page, "mods") == 0) {
                g_st.page = kPageMods;
                if (const char *env_mod = std::getenv("NTR_UI_MOD")) g_st.mod = env_mod; // that mod's options, as on DS
            } else if (std::strcmp(env_page, "restore") == 0) {
                g_st.page = kPageGame;
                g_st.confirm_modal = ConfirmModal::Restore;
                g_st.open_confirm_popup = true;
            }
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
        g_st.ask_open = g_st.ask_dismiss = false;
        g_st.just_opened = false;
        g_st.focus_page = false;
        g_st.reset_page_scroll = false;
        g_st.pending_action = Action::None;
    }
}

// A, B, X or Y placed by hand on the gamepad: they no longer follow its letters
static void placed_by_hand(Settings &s, int control) {
    if (control == C_A || control == C_B || control == C_X || control == C_Y) s.pad_by_label = false;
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
                    apply_captured_binding(s.shortcut_keys[g_st.capture_index], sc, g_st.capture_slot);
                } else {
                    apply_captured_binding(s.key_list[g_st.capture_index], sc, g_st.capture_slot);
                    s.sync_primary_bindings();
                }
                s.save();
                g_st.capturing = false;
                return true;
            }
        }
        if (g_st.capture_gamepad && e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && e.gbutton.button < SDL_GAMEPAD_BUTTON_COUNT) {
            Settings &s = settings();
            int code = int(e.gbutton.button);
            if (g_st.capture_shortcut) {
                apply_captured_binding(s.shortcut_pad[g_st.capture_index], code, g_st.capture_slot);
            } else {
                apply_captured_binding(s.pad_list[g_st.capture_index], code, g_st.capture_slot);
                placed_by_hand(s, g_st.capture_index);
                s.sync_primary_bindings();
            }
            s.save();
            g_st.capturing = false;
            lock_gamepad_keys();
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
                    apply_captured_binding(s.shortcut_pad[g_st.capture_index], code, g_st.capture_slot);
                } else {
                    apply_captured_binding(s.pad_list[g_st.capture_index], code, g_st.capture_slot);
                    placed_by_hand(s, g_st.capture_index);
                    s.sync_primary_bindings();
                }
                s.save();
                g_st.capturing = false;
                lock_gamepad_keys();
                return true;
            }
        }
        return true;
    }

    ImGui_ImplSDL3_ProcessEvent(&e);
    return true;
}

namespace {

// The colours of the words for as long as the pause menu draws itself in a theme.
struct Dressed {
    const ImU32 ink = kInk, mute = kMute, soft = kSkInk, line = kLine;
    const ImVec4 track = ImGui::GetStyle().Colors[ImGuiCol_ScrollbarBg], grab = ImGui::GetStyle().Colors[ImGuiCol_ScrollbarGrab];
    explicit Dressed(const ThemeLook *look) {
        g_look = look;
        if (!look) return;
        g_look_letters = orange_look();
        kInk = look->ink, kSkInk = look->ink, kMute = look->mute, kLine = look->line;
        bars(ImGui::ColorConvertU32ToFloat4(faded(look->field_edge, 0.25f)), ImGui::ColorConvertU32ToFloat4(look->field_edge));
    }
    ~Dressed() {
        const bool worn = g_look != nullptr;
        g_look = nullptr, g_look_letters = false, g_side_font = 13.5f;
        if (!worn) return;
        kInk = ink, kMute = mute, kSkInk = soft, kLine = line;
        bars(track, grab);
    }
    static void bars(const ImVec4 &behind, const ImVec4 &on) {
        ImGui::GetStyle().Colors[ImGuiCol_ScrollbarBg] = behind;
        ImGui::GetStyle().Colors[ImGuiCol_ScrollbarGrab] = on;
    }
};

// [video] theme. Inazuma is this menu's own look; high contrast keeps its own colours.
const ThemeLook *pause_look() {
    if (!themes_offered() || !g_ie3_rows || g_high_contrast) return nullptr;
    for (const ThemeLook &look : kLooks)
        if (settings().theme == look.name) return &look;
    return nullptr;
}

// The nearest letters to the game's, asked for by the arcade theme alone.
void load_game_letters(bool asked) {
    if (g_st.fonts.game || !asked) return;
    ImFontConfig embedded;
    embedded.FontDataOwnedByAtlas = false;
    size_t size = 0;
    unsigned char *const data = const_cast<unsigned char *>(letters::game_font(size));
    g_st.fonts.game = ImGui::GetIO().Fonts->AddFontFromMemoryTTF(data, int(size), kFontPixels, &embedded);
}

} // namespace

Action render(SDL_Window *window, SDL_Renderer *renderer) {
    if (!g_st.initialized || !g_st.open) return Action::None;
    sync_accessibility();
    const Dressed dressed(pause_look());
    load_game_letters(g_look_letters);

    int win_w = 1280, win_h = 720;
    SDL_GetWindowSize(window, &win_w, &win_h);
    g_st.pending_action = Action::None;

    ImGui_ImplSDLRenderer3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    keep_window_keys();

    const ImVec2 screen{float(win_w), float(win_h)};

    // The launcher's layout is about 1240 x 700 CSS pixels: the menu is scaled to fill the
    // window like it, within bounds (the DS engine's pause menu). It sits in a frame over the
    // dimmed game, which stays visible around it.
    const ImGuiViewport *viewport = ImGui::GetMainViewport();
    const ImVec2 full = viewport->Size;
    ImVec2 usable = full, safe_origin = viewport->Pos;
    // Keep every interactive item and the close/resume controls away from
    // display cutouts and the Android navigation gesture strip.
    SDL_Rect safe{};
    if (g_phone_mode && SDL_GetWindowSafeArea(window, &safe) && safe.w > 0 && safe.h > 0) {
        usable = ImVec2(float(safe.w), float(safe.h));
        safe_origin = ImVec2(viewport->Pos.x + safe.x, viewport->Pos.y + safe.y);
    }
    const bool narrow = usable.x / 1240 < 0.8f * usable.y / 700;
    // [accessibility] ui_scale: below 1 the frame shrinks (more of the game around it); above
    // 1 it takes the whole window and its contents grow, as far as the side menu still fits
    // (then with icons only, the narrow window's side menu). As on the DS games.
    const float shrink = std::min(1.0f, g_ui_scale), grow = std::max(1.0f, g_ui_scale);
    const float frac_x = g_look ? 1 : grow > 1 ? 0.98f : (narrow ? 0.96f : 0.9f) * shrink;
    const float frac_y = g_look ? 1 : grow > 1 ? 0.97f : (narrow ? 0.94f : 0.88f) * shrink;
    const ImVec2 size(std::floor(usable.x * frac_x), std::floor(usable.y * frac_y));
    const ImVec2 origin(safe_origin.x + std::floor((usable.x - size.x) / 2),
                        safe_origin.y + std::floor((usable.y - size.y) / 2));
    g_u = std::clamp(std::min(size.x / 1240, size.y / 700), 0.5f, 3.0f) * grow * (g_look ? shrink : 1); // a theme fills the window: only its words get smaller
    // A narrow window (stacked screens), or a menu made too large for its width, gets the side
    // menu as icons only, and so less room.
    const bool rail = narrow || size.x / g_u < (g_look ? 1239 : 1240);
    if (rail)
        g_u = std::min(std::clamp(std::min(size.x / 760, size.y / 700), 0.5f, 3.0f) * grow, std::max(0.5f, size.x / 760));
    {
        // The left column must fit above Restart and Quit: a fixed part (title, Resume, group
        // names, bottom row, footer) plus 44 per page.
        const float column = (rail ? g_look ? 346.0f : 294.0f : 390.0f) + 44.0f * float(pages_shown());
        g_u = std::min(g_u, std::max(0.5f, size.y / column));
    }
    static const float forced_unit = [] { // tests: NTR_UI_UNIT fixes the scale (1 = the launcher's pixels)
        const char *env = std::getenv("NTR_UI_UNIT");
        return env ? float(std::atof(env)) : 0.0f;
    }();
    if (forced_unit > 0) g_u = forced_unit;
    ImGuiStyle &style = ImGui::GetStyle();
    style.ScrollbarSize = U(10);
    style.ScrollbarRounding = U(5);

    ImGui::SetNextWindowPos(viewport->Pos);
    ImGui::SetNextWindowSize(full);
    ImGui::Begin("##ie_pause_root", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    g_st.ask_open = false; // until an ask_dialog of this frame is shown
    // The game dimmed behind the menu, as the DS engine draws it before its menu.
    dl->AddRectFilled(viewport->Pos, ImVec2(viewport->Pos.x + full.x, viewport->Pos.y + full.y), rgba(0, 0, 0, 170.0f / 255));
    backdrop(dl, origin, size);

    const float side = g_look ? U(rail ? 32 : 40) : rail ? U(18) : U(44), foot_h = U(g_look ? 60 : 44);
    // A theme has its titles in the bar at the top of the window.
    const float bar_h = !g_look ? 0 : U(orange_look() ? 58 : 76), top = g_look ? bar_h + U(orange_look() ? 36 : 22) : U(28);
    const float left_w = rail ? U(62) : U(250), gap = rail ? U(18) : U(30);
    const ImVec2 area_lo(origin.x + side, origin.y + top);
    const ImVec2 area_hi(origin.x + size.x - side, origin.y + size.y - foot_h - U(g_look ? 6 : 20));
    g_side_font = 13.5f;
    for (const float css : {15.5f, 18.0f}) { // a theme has them larger, all of one size: when the longest fits
        bool fits = g_look && !rail && (css < 16 || orange_look());
        for (const NavEntry &e : kNavEntries)
            fits = fits && (!page_shown(e.page) || text_size(g_st.fonts.label, css, ui::L(e.label)).x <= left_w - U(74));
        if (fits) g_side_font = css;
    }


    // Up and down stay in the column that has the navigation's focus. Left and right stay on the
    // same row inside the column and cross to the other column when nothing sits beside the
    // focused item on that row. LB / RB switch pages; B / Circle goes back one level: from the
    // page to the active side tab, and from the side menu back to the game.
    if (g_st.just_opened || ImGui::IsWindowAppearing()) g_st.focus_page = false;
    ImGuiContext &g = *GImGui;
    const bool popup_open = g_st.show_bench_modal || g_st.confirm_modal != ConfirmModal::None || g_st.open_confirm_popup ||
                            ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel) ||
                            g_open_list.frame == ImGui::GetFrameCount() - 1; // one that B just closed: that press does not leave the page too
    const float split_x = area_lo.x + left_w + gap / 2;
    bool nav_in_left = true;
    ImRect cur_nav_rect;
    if (g.NavWindow && g.NavId != 0) {
        const ImRect &r = g.NavWindow->NavRectRel[ImGuiNavLayer_Main];
        if (r.Min.x <= r.Max.x && r.Min.y <= r.Max.y) {
            cur_nav_rect = ImGui::WindowRectRelToAbs(g.NavWindow, r);
            nav_in_left = (cur_nav_rect.Min.x + cur_nav_rect.Max.x) / 2 < split_x;
        }
    }

    auto go_to = [&](int page) {
        if (g_st.page != page) g_st.reset_page_scroll = true;
        g_st.page = page;
        g_st.capturing = false;
    };
    bool focus_tab_now = false;
    if (!g_st.capturing && !popup_open) {
        const bool prev = ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false);
        const bool next = ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false);
        if (prev) go_to(next_shown_page(g_st.page, -1));
        if (next) go_to(next_shown_page(g_st.page, 1));
        if (prev || next) g_st.focus_page = true;
        if (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) {
            if (g_st.page == kPageMods && shown_mod()) { // B goes back from a mod's options, as on DS
                g_st.mod.clear();
            } else if (!nav_in_left) {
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

    bool lock_left = false, lock_page = false;
    bool check_right_enter = false, check_left_exit = false;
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

    // The confirmation is a modal popup, which blocks the rest by itself; the benchmark result
    // is a plain window over the menu.
    ImGui::BeginDisabled(g_st.show_bench_modal);

    // --- the left column: Pause, Resume, the pages in their groups, Restart and Quit ---
    const float nav_edge = g_look ? U(8) : 0; // the box around the lines goes past the column
    ImGui::SetCursorScreenPos(ImVec2(area_lo.x - nav_edge, area_lo.y));
    ImGui::BeginChild("nav", ImVec2(nav_edge + left_w + U(24), area_hi.y - area_lo.y + std::ceil(U(8))), ImGuiChildFlags_NavFlattened,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, lock_left);
    {
        ImDrawList *nl = ImGui::GetWindowDrawList();
        ImVec2 at = ImGui::GetCursorScreenPos();
        at.x += nav_edge + U(4);
        if (g_look) {
            const char *title = ui::L("Pause");
            const float css = orange_look() ? 28 : 30, title_h = text_size(g_st.fonts.heavy, css, title).y;
            if (!rail) text_at(dl, g_st.fonts.heavy, css, ImVec2(U(orange_look() ? 30 : 160), (bar_h - title_h) / 2), orange_look() ? kDsTitle : IM_COL32_WHITE, title);
            if (!orange_look()) draw_icon(dl, "gear", ImVec2(U(50), bar_h / 2), U(40), IM_COL32_WHITE, kSun, 0);
        } else if (!rail) {
            const char *title = ui::L("Pause");
            const ImVec2 ts = text_size(g_st.fonts.heavy, 40, title);
            text_at(nl, g_st.fonts.heavy, 40, ImVec2(at.x - U(2), at.y - U(6)), kInk, title);
            at.y += ts.y - U(8);
            // The game, when there is room for it above the rest of the column.
            const float group_h = U(12) + text_size(g_st.fonts.heavy, 11, "X").y + U(4);
            const float rest = U(18) + U(60) + 3 * group_h + float(pages_shown()) * U(44) + U(12) + U(36);
            const float sub_w = std::max(U(40), left_w);
            // "<title> · <place>", as on the DS games
            std::string subtitle = g_st.game_title;
            {
                std::lock_guard lk(g_place_lock);
                if (!g_place.empty()) subtitle += (subtitle.empty() ? "" : " \xC2\xB7 ") + g_place;
            }
            const ImVec2 ss = subtitle.empty() ? ImVec2(0, 0) : text_size(g_st.fonts.text, 13, subtitle.c_str(), sub_w);
            if (ss.y > 0 && at.y + ss.y + rest <= area_hi.y) {
                text_at(nl, g_st.fonts.text, 13, at, kMute, subtitle.c_str(), sub_w);
                at.y += ss.y;
            }
            at.y += U(18);
        }
        ImGui::SetCursorScreenPos(ImVec2(at.x + U(4), at.y));
        bool resume = false;
        if (rail && g_look) resume = act("##resume", left_w - U(8), 46);
        else if (rail) resume = sk("", "play", Tone::On, SkSize::Lg, left_w - U(8), false, "##resume");
        else resume = act(ui::L("Resume"), left_w - U(8), 52);
        if (resume) g_st.pending_action = Action::Resume;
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
        at.y += U(rail ? 46 : 52) + U(g_look ? 22 : 8);
        if (g_look) { // the lines' box
            float h = U(6);
            for (int i = 0; i < kPageCount; i++) {
                if (!page_shown(i)) continue;
                h += U(44);
                if (const char *group = group_title(i)) h += rail ? i ? U(14) : 0 : U(i ? 8 : 2) + text_size(g_st.fonts.heavy, 11, group).y + U(4);
            }
            look_list(nl, at, ImVec2(at.x + left_w, at.y + h));
            at.y += U(6);
        }
        for (int i = 0; i < kPageCount; i++) {
            if (!page_shown(i)) continue;
            const char *group = group_title(i);
            if (group && !rail) {
                at.y += U(!g_look ? 12 : i ? 8 : 2);
                const ImVec2 gs = text_size(g_st.fonts.heavy, 11, group);
                text_at(nl, g_st.fonts.heavy, 11, ImVec2(at.x + U(g_look ? 8 : 2), at.y), title_ink(), group);
                at.y += gs.y + U(4);
            } else if (group && (i || !g_look)) {
                at.y += U(14);
            }
            ImGui::SetCursorScreenPos(ImVec2(at.x + U(4), at.y));
            ImGui::PushID(i);
            const NavEntry &e = kNavEntries[i];
            const bool current = g_st.page == e.page;
            const char *name = ui::L(e.label);
            if (sk(rail ? "" : name, e.icon, current ? Tone::On : Tone::Glass, SkSize::Side, left_w - U(8), !rail, "##page")) {
                go_to(e.page);
            }
            if (current) {
                ImGuiWindow *w = ImGui::GetCurrentWindow();
                current_tab = {w, g.LastItemData.ID, g.CurrentFocusScopeId, ImGui::WindowRectAbsToRel(w, g.LastItemData.NavRect)};
                if (focus_tab_now) {
                    focus_tab_now = false;
                    focus_current_tab();
                }
            }
            if (rail && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", name);
            ImGui::PopID();
            at.y += U(38) + U(6);
        }
        // Restart and Quit, at the bottom.
        const float bottom = area_hi.y;
        const char *restart = ui::L("Restart");
        const char *quit = ui::L("Quit");
        auto ask = [&](ConfirmModal kind) {
            g_st.confirm_modal = kind;
            g_st.open_confirm_popup = true;
            g_st.capturing = false;
        };
        if (rail) {
            ImGui::SetCursorScreenPos(ImVec2(at.x + U(4), bottom - U(36) * 2 - U(6)));
            if (sk("", "refresh", Tone::Glass, SkSize::Md, left_w - U(8), false, "##restart")) ask(ConfirmModal::Restart);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", restart);
            ImGui::SetCursorScreenPos(ImVec2(at.x + U(4), bottom - U(36)));
            if (sk("×", nullptr, Tone::Red, SkSize::Md, left_w - U(8), false, "##quit")) ask(ConfirmModal::Quit);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", quit);
        } else {
            const float half = (left_w - U(8) - U(8)) / 2;
            ImGui::SetCursorScreenPos(ImVec2(at.x + U(4), bottom - U(36)));
            // The word without its icon when both do not fit; the icon alone only when even the
            // word cannot fit (large text on a small window).
            const bool with_icon = sk_width(restart, "refresh", SkSize::Md) <= half;
            const bool word = with_icon || sk_width(restart, nullptr, SkSize::Md) * 0.75f <= half;
            if (sk(word ? restart : "", with_icon || !word ? "refresh" : nullptr, Tone::Glass, SkSize::Md, half, false,
                   "##restart")) {
                ask(ConfirmModal::Restart);
            }
            if (!word && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", restart);
            ImGui::SetCursorScreenPos(ImVec2(at.x + U(4) + half + U(8), bottom - U(36)));
            if (sk(quit, nullptr, Tone::Red, SkSize::Md, half, false, "##quit")) ask(ConfirmModal::Quit);
        }
    }
    ImGui::PopItemFlag();
    ImGui::EndChild();
    if (check_right_enter && g.NavMoveScoringItems && !same_row(nav_best_result(), cur_nav_rect)) {
        ImGui::NavMoveRequestCancel();
        g_st.focus_page = true;
        lock_page = false;
    }

    // --- the page: title, subtitle and "Restore this page", then the panel -------------------
    const ImVec2 page_lo(area_lo.x + left_w + gap, area_lo.y);
    const float page_w = area_hi.x - page_lo.x;
    const PageHead head = page_head();
    float head_h = 0;
    {
        const float css = g_look ? 28 : 30;
        const ImVec2 ts = text_size(g_st.fonts.heavy, css, head.title);
        // In a theme, in the bar at the top of the window, past its stripes.
        const float head_x = g_look && !orange_look() ? std::max(page_lo.x, U(150)) : page_lo.x, head_y = g_look ? (bar_h - ts.y) / 2 : page_lo.y - U(2);
        const float tool_y = g_look ? (bar_h - U(30)) / 2 : page_lo.y + U(4);
        text_at(dl, g_st.fonts.heavy, css, ImVec2(head_x, head_y), g_look ? IM_COL32_WHITE : kInk, head.title);
        // Tools on the right, as on DS: "Back to mods" in a mod's options, "Restore this page" on the settings.
        const bool in_mod = g_st.page == kPageMods && shown_mod();
        const bool has_tool = in_mod || head.restorable;
        const char *tool = in_mod ? ui::L("Back to mods") : ui::L("Restore this page");
        const char *tool_icon = in_mod ? "mods" : "refresh";
        const float tw = has_tool ? sk_width(tool, tool_icon, SkSize::Sm) : 0;
        // Beside it, on every page: the menu's language, then the game's (used when it starts).
        Settings &s = settings();
        std::vector<std::string> tongues, words;
        std::vector<const char *> codes;
        int tongue = -1; // the one in use, even when the file has another way to say it ("pt")
        for (const ntr::UiLanguage &l : ui::languages()) {
            if (std::strcmp(l.code, ui::language_code()) == 0) tongue = int(codes.size());
            tongues.emplace_back(l.name), codes.push_back(l.code);
        }
        static const char *const kGame[] = {"auto", "en", "fr", "it", "es", "de"};
        int game_word = 0;
        for (int i = 0; i < 6; i++)
            if (s.game_language == kGame[i]) game_word = i;
        for (const char *name : {ui::L("Auto"), "English", "Français", "Italiano", "Español", "Deutsch"}) words.push_back(std::string(ui::L("Game: ")) + name);
        ImGui::SetCursorScreenPos(page_lo);
        // Too narrow for the two, the game's is on the Game page alone.
        const float globe = U(kListIcon), space = U(10), menu_w = globe + list_width(tongues) + (has_tool ? U(12) : 0), game_w = space + list_width(words);
        const float room = page_w - tw - U(6) - ts.x - U(10) - (head_x - page_lo.x);
        const bool tongues_on_top = menu_w < room, words_on_top = menu_w + game_w < room;
        const float tools_w = tw + (tongues_on_top ? menu_w : 0) + (words_on_top ? game_w : 0);
        const float tongue_x = page_lo.x + page_w - tools_w - U(6);
        if (tongues_on_top) {
            ImGui::PushItemFlag(ImGuiItemFlags_NoNav, lock_page);
            ImGui::SetCursorScreenPos(ImVec2(tongue_x, tool_y));
            const int menu = list_box("top_language", tongues, tongue, "", "globe");
            int game = -1;
            if (words_on_top) {
                ImGui::SetCursorScreenPos(ImVec2(tongue_x + globe + list_width(tongues) + space, tool_y));
                game = list_box("top_game_language", words, game_word);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", ui::L(kGameLanguageHint));
            }
            ImGui::PopItemFlag();
            if (menu >= 0 && menu != tongue) choose_languages(codes[size_t(menu)], nullptr);
            if (game >= 0 && game != game_word) choose_languages(nullptr, kGame[game]);
        }
        if (head.subtitle[0]) {
            const ImVec2 ss = text_size(g_st.fonts.label, 13, head.subtitle);
            const float sx = head_x + ts.x + U(14);
            if (sx + ss.x < page_lo.x + page_w - tools_w - U(20)) {
                text_at(dl, g_st.fonts.label, 13, ImVec2(sx, g_look ? (bar_h - ss.y) / 2 + U(3) : head_y + ts.y - ss.y - U(6)), g_look ? rgba(214, 230, 255) : kMute, head.subtitle);
            }
        }
        head_h = g_look ? 0 : ts.y + U(10);
        if (has_tool) {
            ImGui::SetCursorScreenPos(ImVec2(page_lo.x + page_w - tw - U(6), tool_y));
            ImGui::PushItemFlag(ImGuiItemFlags_NoNav, lock_page);
            if (sk(tool, tool_icon, Tone::Glass, SkSize::Sm, 0, false, "##tool")) {
                if (in_mod) {
                    g_st.mod.clear();
                } else {
                    g_st.confirm_modal = ConfirmModal::Restore;
                    g_st.open_confirm_popup = true;
                    g_st.capturing = false;
                }
            }
            ImGui::PopItemFlag();
        }
    }
    ImVec2 panel_lo(page_lo.x, page_lo.y + head_h), panel_hi(area_hi.x, area_hi.y);
    // The Display page beside its preview, or under it on a narrow window.
    if (g_st.page == kPageDisplay && g_st.cb.preview) {
        if (const Preview p = g_st.cb.preview(); p.available) {
            ImVec2 view_lo = panel_lo, view_hi = panel_hi;
            if (g_phone_mode && p.now && !p.has_3d) {
                const char *note = ui::L("No 3D in this scene: open this page in a town to judge the 3D.");
                const ImVec2 ts=text_size(g_st.fonts.text,12,note,panel_hi.x-panel_lo.x-U(32));
                const ImVec2 note_hi(panel_hi.x,panel_lo.y+ts.y+U(30));
                panel_back(dl,panel_lo,note_hi);
                text_at(dl,g_st.fonts.text,12,ImVec2(panel_lo.x+U(16),panel_lo.y+U(15)),kMute,note,panel_hi.x-panel_lo.x-U(32));
                panel_lo.y=note_hi.y+U(10);
            } else if (rail) {
                view_hi.y = panel_lo.y + std::floor((panel_hi.y - panel_lo.y) * 0.45f);
                panel_lo.y = view_hi.y + U(g_look ? 18 : 10);
            } else {
                view_lo.x = panel_hi.x - std::floor((panel_hi.x - panel_lo.x) * 0.46f);
                panel_hi.x = view_lo.x - U(g_look ? 18 : 12);
            }
            if (!(g_phone_mode && p.now && !p.has_3d)) preview_panel(dl, view_lo, view_hi, p, !popup_open);
        }
    }
    panel_back(dl, panel_lo, panel_hi);
    const float inside = g_look ? U(6) : 0; // clear of a theme's edges
    ImGui::SetCursorScreenPos(ImVec2(panel_lo.x, panel_lo.y + std::max(inside, U(3))));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(U(24), U(g_look ? 12 : 16)));
    ImGui::BeginChild("page", ImVec2(panel_hi.x - panel_lo.x - inside, panel_hi.y - panel_lo.y - std::max(2 * inside, U(3))),
                      ImGuiChildFlags_NavFlattened | ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PopStyleVar();
    if (g_st.reset_page_scroll) {
        ImGui::SetScrollY(0.0f);
        g_st.reset_page_scroll = false;
    }
    const bool focusing_page = g_st.focus_page;
    if (g_st.focus_page) { // right from the side menu, or LB / RB: the first item of the page
        g_st.focus_page = false;
        ImGui::SetKeyboardFocusHere();
        ImGui::SetNavCursorVisible(true);
    }
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, lock_page);
    if (!page_shown(g_st.page)) g_st.page = kPageGame; // the timer switched off, for one
    switch (g_st.page) {
    case kPageStates: draw_states_page(); break;
    case kPagePhoto: draw_photo_page(); break;
    case kPageAchievements: draw_achievements_page(); break;
    case kPageMatch: draw_match_page(); break;
    case kPageSpeedrun: draw_speedrun_page(); break;
    case kPageDisplay: draw_display_page(); break;
    case kPageSound: draw_sound_page(); break;
    case kPageControls: draw_controls_page(); break;
    case kPageGame: draw_game_page(); break;
    case kPageAccessibility: draw_accessibility_page(); break;
    default: draw_mods_page(); break;
    }
    ImGui::PopItemFlag();
    ImGui::Dummy(ImVec2(1, U(16)));
    // The arrows bring the chosen item well inside the page, as on DS, with a row's height more
    // on each side: its description stayed under the edge.
    if (ImGuiWindow *page = ImGui::GetCurrentWindow(); g.NavJustMovedToId != 0 && g.NavWindow == page) {
        ImRect rect = ImGui::WindowRectRelToAbs(page, page->NavRectRel[ImGuiNavLayer_Main]);
        rect.Min.y -= U(44);
        rect.Max.y += U(44);
        ImGui::ScrollToRect(page, rect, ImGuiScrollFlags_KeepVisibleEdgeY | ImGuiScrollFlags_NoScrollParent);
    }
    // For tests: NTR_UI_SCROLL=<percent> keeps the page scrolled that far down.
    if (const char *scroll = std::getenv("NTR_UI_SCROLL"); scroll && *scroll) {
        ImGui::SetScrollY(ImGui::GetScrollMaxY() * float(std::atoi(scroll)) / 100.0f);
    }
    ImGui::EndChild();

    // Entering an empty page, or pressing Left with nothing to the left on the row inside the
    // page, moves the focus straight to the active side tab.
    if (focusing_page && g.NavMoveScoringItems) {
        ImGui::NavMoveRequestCancel();
        focus_current_tab();
    } else if (check_left_exit && g.NavMoveScoringItems && !same_row(nav_best_result(), cur_nav_rect)) {
        ImGui::NavMoveRequestCancel();
        focus_current_tab();
    }

    ImGui::EndDisabled();

    footer(dl, ImVec2(origin.x, origin.y + size.y - foot_h), ImVec2(origin.x + size.x, origin.y + size.y - (g_look ? U(10) : 0)), side);

    // Restart / Quit / Restore this page confirmation.
    draw_confirm_modal();

    // The PC did not keep up with the 3D resolution (the slowdown notice): asked once, when the
    // menu opens, as on the DS games. Yes stores the lower one like the Display page's choice;
    // No, Escape or B keeps it. Either way, not asked again.
    if (g_st.lower_to > 0 && !g_st.lower_asked && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) {
        g_st.lower_asked = true;
        ImGui::OpenPopup("##lower_3d");
    }
    if (g_st.lower_to > 0) {
        char question[400], yes[64], no[64];
        std::snprintf(question, sizeof question,
                      ui::L("Your PC could not keep up with the 3D at ×%d: frames came late and the sound cut out. Switch the 3D resolution to ×%d? You can change it at any time on the Display page."),
                      g_st.lower_from, g_st.lower_to);
        std::snprintf(yes, sizeof yes, ui::L("Switch to ×%d"), g_st.lower_to);
        std::snprintf(no, sizeof no, ui::L("Keep ×%d"), g_st.lower_from);
        bool kept = false;
        const int to = g_st.lower_to;
        if (ask_dialog("##lower_3d", ui::L("3D resolution too high"), question, yes, false, no, &kept)) {
            Settings &st = settings();
            st.resolution_auto = false;
            st.resolution = to;
            if (g_st.cb.on_display_changed) g_st.cb.on_display_changed();
            else st.save();
            if (g_st.lower_answer) g_st.lower_answer(true);
        } else if (kept && g_st.lower_answer) {
            g_st.lower_answer(false);
        }
    }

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
            if (g_look) {
                look_panel(mdl, mlo, mhi);
            } else {
                mdl->AddRectFilled(mlo, mhi, rgba(9, 24, 62, 0.98f), U(12.0f));
                mdl->AddRect(mlo, mhi, rgba(58, 208, 255, 0.55f), U(12.0f), 0, U(1.6f));
            }

            const float pad = U(24.0f);
            float y = mlo.y + U(20.0f);
            text_at(mdl, g_st.fonts.heavy, 19.0f, ImVec2(mlo.x + pad, y), bright_ink(),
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
            text_at(mdl, g_st.fonts.text, 13.0f, ImVec2(mlo.x + pad, y), g_look ? title_ink() : kCyan, summary, mw - pad * 2.0f);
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
                                       g_look ? g_look->hover : rgba(42, 107, 255, 0.28f), U(6.0f));
                    mdl->AddRect(ImVec2(mlo.x + pad, y), ImVec2(mhi.x - pad, y + row_h - U(4.0f)),
                                 g_look ? g_look->on : rgba(58, 208, 255, 0.50f), U(6.0f), 0, U(1.1f));
                }
                const ImU32 col = is_rec ? bright_ink() : (row.sustainable ? kInk : kMute);
                char c0[24], c1[24], c2[24], c3[24], c4[24];
                std::snprintf(c0, sizeof c0, "\xC3\x97%d", row.scale);
                std::snprintf(c1, sizeof c1, "%.1f ms", row.p50_ms);
                std::snprintf(c2, sizeof c2, "%.1f ms", row.p95_ms);
                std::snprintf(c3, sizeof c3, "%.1f ms", row.p99_ms);
                std::snprintf(c4, sizeof c4, "%.1f%%", row.within_budget_pct);
                const float ty = y + U(6.0f);
                text_at(mdl, is_rec ? g_st.fonts.bold : g_st.fonts.text, 13.0f, ImVec2(col_x[0], ty),
                        is_rec ? title_ink() : col, c0);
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
                s.resolution = std::clamp(bench.recommended_scale, 1, pica::kMaxResolutionScale);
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
    render_ui(renderer);
    return g_st.pending_action;
}

namespace {
uint64_t g_card_since = 0; // when the match statistics card came up (SDL ns), 0: not shown
constexpr double kCardS = 12, kCardSlideS = 0.35;

// How much of the card shows (0 hidden to 1), sliding in and out over its 12 seconds.
float card_shown() {
    if (!g_card_since) return 0;
    const double t = double(SDL_GetTicksNS() - g_card_since) / 1e9;
    if (t > kCardS) {
        g_card_since = 0;
        return 0;
    }
    const float linear = float(std::clamp(std::min(t, kCardS - t) / kCardSlideS, 0.0, 1.0));
    return 1 - (1 - linear) * (1 - linear);
}

// The timer in a corner (0 top left, 1 top right, 2 bottom left, 3 bottom right): the run's in-game
// time coloured against the personal best, the last split and its delta, ASSISTED when rewind, fast
// forward, savestates or cheats were used (the DS engine's speedrun_overlay). Gives its foot.
float draw_speedrun_overlay(ImDrawList *dl, ImVec2 screen, const speedrun::Timer &timer, int corner) {
    const float saved_u = g_u;
    g_u = std::clamp(screen.y / 620, 0.55f, 2.4f); // a little smaller than the notices
    const float pad = U(8);
    const std::string time = speedrun::format(timer.frames());
    std::string line, delta_text;
    ImU32 delta_ink = kSkInk;
    const auto &run = timer.splits();
    if (!run.empty()) {
        line = run.back().name;
        int64_t d = 0;
        if (timer.delta(run.size() - 1, d)) {
            delta_text = speedrun::format(d, true);
            delta_ink = split_ink(timer.colour(run.size() - 1));
        } else {
            delta_text = speedrun::format(run.back().frames);
        }
    } else if (!timer.next_split_name().empty()) {
        line = std::string(ui::L("Next:")) + " " + timer.next_split_name();
    }
    const char *tag = timer.assisted() ? ui::L("ASSISTED") : (!timer.running() ? ui::L("STOPPED") : nullptr);
    const ImVec2 ts = text_size(g_st.fonts.heavy, 22, time.c_str());
    const ImVec2 ls = line.empty() ? ImVec2(0, 0) : text_size(g_st.fonts.label, 11.5f, line.c_str());
    const ImVec2 ds = delta_text.empty() ? ImVec2(0, 0) : text_size(g_st.fonts.heavy, 11.5f, delta_text.c_str());
    const ImVec2 gs = tag ? text_size(g_st.fonts.heavy, 9.5f, tag) : ImVec2(0, 0);
    const float width = std::max({ts.x + (tag ? gs.x + U(8) : 0), ls.x + (ds.x ? ds.x + U(10) : 0), U(120)}) + pad * 2;
    const float height = ts.y + (line.empty() ? 0 : std::max(ls.y, ds.y)) + pad * 1.5f;
    const float margin = U(10);
    const float x = (corner & 1) ? screen.x - width - margin : margin;
    const float y = (corner & 2) ? screen.y - height - margin : margin;
    const ImVec2 lo(x, y), hi(x + width, y + height);
    dl->AddRectFilledMultiColor(lo, hi, rgba(10, 24, 62, 0.78f), rgba(10, 24, 62, 0.78f), rgba(6, 14, 40, 0.84f),
                                rgba(6, 14, 40, 0.84f));
    dl->AddRect(lo, hi, rgba(120, 190, 255, 0.22f));
    const ImVec2 strip[4] = {lo, ImVec2(lo.x + width * 0.5f, lo.y), ImVec2(lo.x + width * 0.5f - U(4), lo.y + U(2)),
                             ImVec2(lo.x, lo.y + U(2))};
    dl->AddConvexPolyFilled(strip, 4, timer.assisted() ? kAssistInk : kCyan);
    text_at(dl, g_st.fonts.heavy, 22, ImVec2(lo.x + pad, lo.y + pad * 0.6f), live_ink(timer), time.c_str());
    if (tag)
        text_at(dl, g_st.fonts.heavy, 9.5f, ImVec2(hi.x - pad - gs.x, lo.y + pad * 0.6f + (ts.y - gs.y) / 2),
                timer.assisted() ? kAssistInk : kMute, tag);
    if (!line.empty()) {
        const float ly = lo.y + pad * 0.6f + ts.y;
        dl->PushClipRect(lo, ImVec2(hi.x - pad - (ds.x ? ds.x + U(6) : 0), hi.y), true);
        text_at(dl, g_st.fonts.label, 11.5f, ImVec2(lo.x + pad, ly), kSkInk, line.c_str());
        dl->PopClipRect();
        if (ds.x) text_at(dl, g_st.fonts.heavy, 11.5f, ImVec2(hi.x - pad - ds.x, ly), delta_ink, delta_text.c_str());
    }
    g_u = saved_u;
    return hi.y;
}

// The card after the final whistle, at the top centre; `shown` 0..1 (the DS engine's match_stats_card).
void draw_match_card(ImDrawList *dl, ImVec2 screen, const speedrun::MatchView &v, float shown) {
    if (!v.stats) return;
    const float saved_u = g_u;
    g_u = std::clamp(screen.y / 620, 0.55f, 2.4f);
    constexpr float kScale = 0.72f; // compact: the game's own screens go on under it
    const float pad = U(10), width = std::min(U(300), screen.x - U(24));
    const float rows = v.detailed ? 8 : 1;
    const float height = pad * 2 + U(14) + U(20) + rows * U(34) * kScale;
    const float top = U(12);
    const ImVec2 lo((screen.x - width) / 2, top - (1 - shown) * (top + height));
    const ImVec2 hi(lo.x + width, lo.y + height);
    dl->AddRectFilledMultiColor(lo, hi, faded(rgba(10, 24, 62), 0.95f * shown), faded(rgba(10, 24, 62), 0.95f * shown),
                                faded(rgba(6, 14, 40), 0.97f * shown), faded(rgba(6, 14, 40), 0.97f * shown));
    dl->AddRect(lo, hi, faded(rgba(120, 190, 255, 0.28f), shown));
    const ImVec2 strip[4] = {lo, ImVec2(lo.x + width * 0.62f, lo.y), ImVec2(lo.x + width * 0.62f - U(6), lo.y + U(3)),
                             ImVec2(lo.x, lo.y + U(3))};
    const int first = dl->VtxBuffer.Size;
    dl->AddConvexPolyFilled(strip, 4, faded(kCyan, shown));
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, lo, strip[1], faded(kCyan, shown),
                                                  faded(kBlue, shown));
    const ImVec2 in(lo.x + pad, lo.y + pad);
    text_at(dl, g_st.fonts.heavy, 10, in, kYellow, ui::L("MATCH STATISTICS"));
    team_heads(dl, ImVec2(in.x, in.y + U(14)), width - pad * 2, kScale, v);
    stats_rows(dl, ImVec2(in.x, in.y + U(34)), width - pad * 2, kScale, v);
    g_u = saved_u;
}

double g_fps_counter = -1; // set_fps_counter
bool g_fps_page = false;

// Over a page with a theme, whose corners have its title and its keys: the time alone, small, at the top, in the
// middle or left of it for the counter beside it (the DS engine's).
void draw_page_timer(ImDrawList *dl, ImVec2 screen, const speedrun::Timer &timer) {
    const std::string time = speedrun::format(timer.frames());
    const float pad = U(6);
    const ImVec2 t = text_size(g_st.fonts.heavy, 12, time.c_str()), hi(g_fps_counter >= 0 ? screen.x / 2 - U(2) : (screen.x + t.x) / 2 + pad, U(2) + t.y + pad), lo(hi.x - t.x - pad * 2, U(2));
    dl->AddRectFilled(lo, hi, rgba(6, 14, 40, 0.72f), U(3));
    text_at(dl, g_st.fonts.heavy, 12, ImVec2(lo.x + pad, lo.y + pad / 2), live_ink(timer), time.c_str());
}

// The pictures per second, under the speedrun timer when it has the same corner (the DS engine's fps_counter).
void draw_fps_counter(ImDrawList *dl, float top, float width, bool beside) {
    char text[16];
    std::snprintf(text, sizeof text, "%.0f FPS", g_fps_counter);
    const float pad = U(6);
    const ImVec2 t = text_size(g_st.fonts.heavy, 12, text);
    const ImVec2 lo = g_fps_page ? ImVec2(beside ? width / 2 + U(2) : (width - t.x) / 2 - pad, U(2)) : ImVec2(U(10), top); // above a page's title and words
    dl->AddRectFilled(lo, ImVec2(lo.x + t.x + pad * 2, lo.y + t.y + pad), rgba(6, 14, 40, 0.72f), U(3));
    text_at(dl, g_st.fonts.heavy, 12, ImVec2(lo.x + pad, lo.y + pad / 2), IM_COL32_WHITE, text);
}

int corner_index(const std::string &corner) {
    return corner == "top_right" ? 1 : corner == "bottom_left" ? 2 : corner == "bottom_right" ? 3 : 0;
}
} // namespace

void set_fps_counter(double fps, bool page) { g_fps_counter = fps, g_fps_page = page; }

bool hud_speedrun_wanted() {
    if (speedrun::take_card()) g_card_since = SDL_GetTicksNS();
    // NTR_STATS_CARD=1 (screenshots, tests): the card of the match so far stays up
    static const bool card_test = std::getenv("NTR_STATS_CARD") != nullptr;
    speedrun::MatchView v;
    if (card_test && speedrun::match_view(v) && !g_card_since) g_card_since = SDL_GetTicksNS();
    return speedrun::timer_on() || card_shown() > 0;
}

namespace {
// On three lines at most, and no word cut, except in a language that has no spaces.
void draw_touch_word(ImDrawList *dl, const TouchWord &t) {
    constexpr float kLine = 0.78f; // of the font's line, which has room above and below the letters
    ImFont *const font = g_st.fonts.label;
    const char *const word = ui::L(t.text);
    const bool spaces = uint8_t(*word) < 0xE0;
    for (float px = std::floor(t.h / kLine);; px -= 1) {
        const auto width = [&](const char *a, const char *b) { return font->CalcTextSizeA(px, FLT_MAX, 0.0f, a, b).x; };
        std::vector<std::string> lines(1);
        for (const char c : text_lines::wrapped(word, t.w, width)) {
            if (c == '\n') lines.emplace_back();
            else lines.back() += c;
        }
        float widest = 0;
        const auto measure = [&](const std::string &s) { widest = std::max(widest, width(s.data(), s.data() + s.size())); };
        std::ranges::for_each(lines, measure);
        for (const char *a = word; spaces && *a;) {
            const size_t n = std::strcspn(a, " ");
            measure(std::string(a, n));
            a += n + (a[n] != 0);
        }
        const float h = float(lines.size()) * kLine * px;
        if (px > 7 && (widest > t.w || lines.size() > 3 || h > t.h)) continue;
        if (t.tag) {
            const ImVec2 half(std::max(widest / 2 + 0.3f * px, t.cover_w / 2), std::max(h / 2 + 0.02f * px, t.cover_h / 2)), lo(t.x - half.x, t.y - half.y), hi(t.x + half.x, t.y + half.y);
            dl->AddRectFilled(lo, hi, faded(rgba(6, 14, 34, 0.86f), t.alpha), half.y);
            dl->AddRect(lo, hi, faded(t.contrast ? IM_COL32_WHITE : rgba(120, 190, 255, 0.4f), t.alpha), half.y);
        }
        float y = t.y - h / 2 - (1 - kLine) * px / 2;
        for (const std::string &s : lines) {
            const ImVec2 at(std::floor(t.x - width(s.data(), s.data() + s.size()) / 2 + 0.5f), std::floor(y + 0.5f));
            if (!t.contrast) dl->AddText(font, px, ImVec2(at.x, at.y + std::max(1.0f, px * 0.06f)), faded(rgba(0, 0, 0, 0.6f), t.alpha), s.c_str());
            dl->AddText(font, px, at, faded(IM_COL32_WHITE, t.alpha), s.c_str());
            y += kLine * px;
        }
        return;
    }
}

// What the buttons do in a match, as on the DS games: each with the key or the gamepad button bound to it, as
// the device used last shows it; in a row when it fits, else one under the other, smaller if need be.
void draw_button_hints(ImDrawList *dl) {
    struct Item {
        int code;
        std::string key;
        const char *text;
        float glyph, width;
    };
    const Settings &s = settings();
    const PadFamily family = active_pad_family();
    const bool pad = active_ui_family() != UiFamily::Keyboard;
    std::vector<Item> items;
    for (const auto &[control, text] : g_st.button_hints) {
        const int code = pad ? s.pad[control] : s.keys[control];
        if (code == (pad ? int(PAD_NONE) : 0)) continue;
        items.push_back({code, pad ? std::string() : short_key_label(code), ui::L(text), 0, 0});
    }
    const float saved = g_u, base = std::min(g_u, 1.6f * g_ui_scale);
    const ImVec2 at = g_st.hints_at, size = g_st.hints_size;
    for (float k = 1.0f; !items.empty(); k -= 0.1f) {
        if (k < 0.5f) { // too small to read: without the last one
            items.pop_back();
            k = 1.1f;
            continue;
        }
        g_u = base * k;
        const float pad_px = U(8), h = U(28), gap = U(18), n = float(items.size());
        float row_w = -gap, col_w = 0;
        for (Item &it : items) {
            it.glyph = U(22);
            if (!pad) {
                ImFont *font = has_arrow_utf8(it.key.c_str()) ? g_st.fonts.label : g_st.fonts.bold;
                const float px = diagram_font_px(font, 14.5f, U(1) * 0.9f);
                it.glyph = std::max(U(21), font->CalcTextSizeA(px, FLT_MAX, 0.0f, it.key.c_str()).x + U(17));
            } else if (const int c = it.code; c != SDL_GAMEPAD_BUTTON_SOUTH && c != SDL_GAMEPAD_BUTTON_EAST &&
                                              c != SDL_GAMEPAD_BUTTON_WEST && c != SDL_GAMEPAD_BUTTON_NORTH) {
                it.glyph = pill_width(pad_label_for_family(c, family).c_str());
            }
            it.width = it.glyph + U(6) + text_size(g_st.fonts.label, 13, it.text).x;
            row_w += it.width + gap;
            col_w = std::max(col_w, it.width);
        }
        const bool row = row_w + 2 * pad_px <= size.x && h + 2 * pad_px <= size.y;
        const float lean = row ? 0 : kSkew * (n - 1) * h / 2;
        if (!row && (col_w + 2 * (pad_px + lean) > size.x || n * h + 2 * pad_px > size.y)) continue;
        const float bw = (row ? row_w : col_w) + 2 * (pad_px + lean), bh = (row ? h : n * h) + 2 * pad_px;
        const ImVec2 lo(std::floor(at.x + (size.x - bw) / 2), std::floor(at.y + size.y - bh - std::min(U(8), (size.y - bh) / 2)));
        const ImVec2 hi(lo.x + bw, lo.y + bh);
        fill_slanted(dl, lo, hi, kSkew, rgba(6, 16, 44, 0.78f), rgba(6, 16, 44, 0.78f), -1, U(3));
        outline_slanted(dl, lo, hi, kSkew, rgba(120, 190, 255, 0.28f), U(1), -1, U(3));
        float x = lo.x + pad_px + lean, cy = lo.y + pad_px + h / 2;
        for (const Item &it : items) {
            if (!pad) draw_keycap_scaled(dl, x, cy, it.glyph, U(21), U(1) * 0.9f, it.key, false);
            else if (it.glyph == U(22)) draw_pad_glyph_scaled(dl, x, cy, it.glyph, U(22), U(1), it.code, family, false);
            else draw_pill(dl, x, cy, pad_label_for_family(it.code, family).c_str());
            const ImVec2 ts = text_size(g_st.fonts.label, 13, it.text);
            text_at(dl, g_st.fonts.label, 13, ImVec2(x + it.glyph + U(6), cy - ts.y / 2), IM_COL32_WHITE, it.text);
            if (row) x += it.width + gap;
            else cy += h;
        }
        break;
    }
    g_u = saved;
}
} // namespace

namespace {
// The button of the device used last that takes a command of a match, or lets a shot go: A or B, wherever it is bound.
void draw_take_button(ImDrawList *dl, float cx, float cy, float h, bool let_go) {
    const Settings &s = settings();
    const bool pad = active_ui_family() != UiFamily::Keyboard;
    const int button = let_go ? C_B : C_A, code = pad ? s.pad[button] : s.keys[button];
    if (code == (pad ? int(PAD_NONE) : 0)) return;
    if (pad) return draw_pad_glyph_scaled(dl, cx - h / 2, cy, h, h, h / 22, code, active_pad_family(), false);
    draw_keycap_scaled(dl, cx - h / 2, cy, h * 1.3f, h, h / 24, short_key_label(code), false);
}

void draw_match(ImDrawList *dl, SDL_Renderer *renderer, ImVec2 screen) {
    trim_page_pictures();
    match_hud::Pen pen;
    pen.list = dl;
    pen.text = g_st.fonts.text, pen.bold = g_st.fonts.bold, pen.label = g_st.fonts.label, pen.heavy = g_st.fonts.heavy;
    pen.icon = [dl](const char *name, float x, float y, float size, unsigned main, unsigned cut) {
        draw_icon(dl, name, ImVec2(x, y), size, main, cut, 0);
    };
    pen.face = [dl, renderer](const game::match_view::Player &who, float x, float y, float side) {
        SDL_Texture *t = page_picture(renderer, who.face_id, who.face);
        if (t) dl->AddImage(ImTextureRef(t), ImVec2(x, y), ImVec2(x + side, y + side));
        return t != nullptr;
    };
    pen.take_button = [dl](float x, float y, float h, bool let_go) { draw_take_button(dl, x, y, h, let_go); };
    match_hud::draw(pen, g_st.match, screen.x, screen.y, g_ui_scale);
}
} // namespace

void render_hud_overlay(SDL_Window *window, SDL_Renderer *renderer, const std::string &toast, const std::string &badge,
                        const AchievementToast *achievement) {
    const bool show_ach = achievement != nullptr && achievement->shown > 0.001f && !achievement->title.empty();
    const bool show_notice = g_st.notice_to > 0 && g_st.notice_shown > 0.001f;
    g_st.replay_rect.clear();
    const bool show_replay = !g_st.replay_title.empty() && g_st.replay_shown > 0.001f;
    const bool show_timer = speedrun::timer_on();
    const float card = card_shown();
    if (!g_st.initialized || g_st.open ||
        (toast.empty() && badge.empty() && !show_ach && !show_notice && !show_replay && !show_timer && card <= 0 && g_fps_counter < 0 &&
         g_st.button_hints.empty() && g_st.touch_words.empty() && !g_st.match.shown()))
        return;

    int win_w = 1280, win_h = 720;
    SDL_GetWindowSize(window, &win_w, &win_h);
    sync_accessibility();
    g_u = std::clamp(std::min(float(win_w) / 1180.0f, float(win_h) / 680.0f), 0.72f, 1.45f) * g_ui_scale;

    ImGui_ImplSDLRenderer3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    keep_window_keys();

    const ImVec2 screen{float(win_w), float(win_h)};
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(screen);
    constexpr ImGuiWindowFlags kHudFlags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoInputs |
        ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoFocusOnAppearing;
    ImGui::Begin("##ie_hud_overlay", nullptr, kHudFlags);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    if (g_st.match.shown()) draw_match(dl, renderer, screen);
    if (!g_st.button_hints.empty()) draw_button_hints(dl);
    for (const TouchWord &t : g_st.touch_words) draw_touch_word(dl, t);
    // the speedrun timer (Solo) and the last match's statistics card (12 s, sliding), as on DS
    const int corner = corner_index(settings().speedrun_corner);
    const bool on_page = show_timer && g_fps_page && themed_menus();
    float timer_foot = 0;
    if (on_page) draw_page_timer(dl, screen, speedrun::timer());
    else if (show_timer) timer_foot = draw_speedrun_overlay(dl, screen, speedrun::timer(), corner);
    if (g_fps_counter >= 0) draw_fps_counter(dl, show_timer && corner == 0 ? timer_foot + U(4) : U(10), screen.x, on_page);
    if (card > 0) {
        speedrun::MatchView v;
        if (speedrun::match_view(v)) draw_match_card(dl, screen, v, card);
    }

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

    // The slowdown notice (sdl.cpp, perf_warning.h), in the achievements' style, under one when
    // it is there: the menu then asks whether to lower the 3D resolution.
    if (show_notice) {
        const float shown = g_st.notice_shown;
        const float pad = U(12.0f), icon_sz = U(30.0f);
        char title[160], body[320];
        std::snprintf(title, sizeof title, ui::L("The PC is not keeping up at ×%d"), g_st.notice_from);
        std::snprintf(body, sizeof body,
                      ui::L("Frames come late and the sound cuts out. Open the menu to switch the 3D resolution to ×%d."),
                      g_st.notice_to);
        const float wrap = std::min(U(300.0f), screen.x - icon_sz - pad * 5.0f);
        const ImVec2 t1 = text_size(g_st.fonts.label, 15.0f, title, wrap), t2 = text_size(g_st.fonts.text, 13.0f, body, wrap);
        const float width = std::min(icon_sz + std::max(t1.x, t2.x) + pad * 3.0f, screen.x - pad * 2.0f);
        const float height = std::max(icon_sz, t1.y + U(2.0f) + t2.y) + pad * 2.0f;
        const float top = show_ach ? top_right_y + U(42.0f) + pad * 2.0f + U(10.0f) : top_right_y;
        const ImVec2 lo(screen.x - width - U(16.0f), top - (1.0f - shown) * (top + height));
        const ImVec2 hi(lo.x + width, lo.y + height);
        dl->AddRectFilledMultiColor(lo, hi, faded(rgba(10, 24, 62), 0.95f * shown), faded(rgba(10, 24, 62), 0.95f * shown),
                                    faded(rgba(6, 14, 40), 0.97f * shown), faded(rgba(6, 14, 40), 0.97f * shown));
        dl->AddRect(lo, hi, faded(rgba(255, 210, 90, 0.35f), shown), U(6.0f), 0, U(1.2f));
        const ImVec2 strip[4] = {lo, ImVec2(lo.x + width * 0.62f, lo.y),
                                 ImVec2(lo.x + width * 0.62f - U(6.0f), lo.y + U(3.0f)), ImVec2(lo.x, lo.y + U(3.0f))};
        dl->AddConvexPolyFilled(strip, 4, faded(kYellow, shown));
        draw_icon(dl, "monitor", ImVec2(lo.x + pad + icon_sz * 0.5f, lo.y + height * 0.5f), icon_sz, faded(kYellow, shown),
                  faded(rgba(6, 14, 40), shown));
        const float text_x = lo.x + pad * 2.0f + icon_sz;
        const float text_y = lo.y + (height - t1.y - U(2.0f) - t2.y) * 0.5f;
        dl->PushClipRect(lo, ImVec2(hi.x - pad * 0.5f, hi.y), true);
        text_at(dl, g_st.fonts.label, 15.0f, ImVec2(text_x, text_y), faded(IM_COL32_WHITE, shown), title, wrap);
        text_at(dl, g_st.fonts.text, 13.0f, ImVec2(text_x, text_y + t1.y + U(2.0f)), faded(kSkInk, shown), body, wrap);
        dl->PopClipRect();
    }

    // The goal replay's notice (as on DS): top centre, clear of the corner notices.
    if (show_replay) {
        const float shown = std::clamp(g_st.replay_shown, 0.0f, 1.0f);
        const float pad = U(12.0f), icon_sz = U(28.0f);
        const char *title = g_st.replay_title.c_str(), *body = g_st.replay_body.c_str();
        const float wrap = std::min(U(320.0f), screen.x - icon_sz - pad * 5.0f);
        const ImVec2 t1 = text_size(g_st.fonts.label, 15.0f, title, wrap), t2 = text_size(g_st.fonts.text, 13.0f, body, wrap);
        const float width = std::min(icon_sz + std::max(t1.x, t2.x) + pad * 3.0f, screen.x - pad * 2.0f);
        const float height = std::max(icon_sz, t1.y + U(2.0f) + t2.y) + pad * 2.0f;
        const float top = pad + U(18.0f);
        const ImVec2 lo((screen.x - width) * 0.5f, top - (1.0f - shown) * (top + height));
        const ImVec2 hi(lo.x + width, lo.y + height);
        g_st.replay_rect.update({lo.x,lo.y,hi.x-lo.x,hi.y-lo.y},shown);
        dl->AddRectFilledMultiColor(lo, hi, faded(rgba(12, 30, 66), 0.95f * shown), faded(rgba(12, 30, 66), 0.95f * shown),
                                    faded(rgba(6, 16, 40), 0.97f * shown), faded(rgba(6, 16, 40), 0.97f * shown));
        dl->AddRect(lo, hi, faded(rgba(255, 210, 90, 0.4f), shown));
        const ImVec2 strip[4] = {lo, ImVec2(lo.x + width * 0.62f, lo.y),
                                 ImVec2(lo.x + width * 0.62f - U(6.0f), lo.y + U(3.0f)), ImVec2(lo.x, lo.y + U(3.0f))};
        dl->AddConvexPolyFilled(strip, 4, faded(kYellow, shown));
        draw_icon(dl, "play", ImVec2(lo.x + pad + icon_sz * 0.5f, lo.y + height * 0.5f), icon_sz, faded(kYellow, shown),
                  faded(rgba(6, 16, 40), shown));
        const float text_x = lo.x + pad * 2.0f + icon_sz;
        const float text_y = lo.y + (height - t1.y - U(2.0f) - t2.y) * 0.5f;
        dl->PushClipRect(lo, ImVec2(hi.x - pad * 0.5f, hi.y), true);
        text_at(dl, g_st.fonts.label, 15.0f, ImVec2(text_x, text_y), faded(IM_COL32_WHITE, shown), title, wrap);
        text_at(dl, g_st.fonts.text, 13.0f, ImVec2(text_x, text_y + t1.y + U(2.0f)), faded(kSkInk, shown), body, wrap);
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
    render_ui(renderer);
}

void render_paused(SDL_Window *window, SDL_Renderer *renderer, const std::string &resume_input) {
    if (!g_st.initialized || g_st.open) return;
    int win_w = 1280, win_h = 720;
    SDL_GetWindowSize(window, &win_w, &win_h);
    sync_accessibility();
    g_u = std::clamp(std::min(float(win_w) / 1180.0f, float(win_h) / 680.0f), 0.72f, 1.45f) * g_ui_scale;

    ImGui_ImplSDLRenderer3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    keep_window_keys();
    const ImVec2 screen{float(win_w), float(win_h)};
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(screen);
    constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                        ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav |
                                        ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings |
                                        ImGuiWindowFlags_NoFocusOnAppearing;
    ImGui::Begin("##ie_paused", nullptr, kFlags);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(ImVec2(0, 0), screen, IM_COL32(0, 0, 0, 140));
    const char *title = ui::L("Paused");
    const float title_css = std::max(32.0f, screen.y / 12.0f) / g_u;
    const ImVec2 ts = text_size(g_st.fonts.heavy, title_css, title);
    const ImVec2 at((screen.x - ts.x) * 0.5f, (screen.y - ts.y) * 0.5f);
    text_at(dl, g_st.fonts.heavy, title_css, ImVec2(at.x + 3, at.y + 3), IM_COL32(0, 0, 0, 160), title);
    text_at(dl, g_st.fonts.heavy, title_css, at, IM_COL32_WHITE, title);
    const std::string hint = std::string(ui::L("Press ")) + resume_input + ui::L(" to resume");
    const float hint_css = std::clamp(screen.y / 36.0f, 14.0f, 40.0f) / g_u;
    const ImVec2 hs = text_size(g_st.fonts.text, hint_css, hint.c_str());
    text_at(dl, g_st.fonts.text, hint_css, ImVec2((screen.x - hs.x) * 0.5f, at.y + ts.y + 8.0f),
            IM_COL32(220, 220, 230, 220), hint.c_str());
    ImGui::End();
    ImGui::Render();
    render_ui(renderer);
}

// --- Photo mode's panel (the DS engine's photo_panel): on the right, over the frozen picture ----

bool handle_photo_event(const SDL_Event &e) {
    if (!g_st.initialized) return false;
    ImGui_ImplSDL3_ProcessEvent(&e);
    const ImGuiIO &io = ImGui::GetIO();
    const bool mouse = e.type == SDL_EVENT_MOUSE_MOTION || e.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
                       e.type == SDL_EVENT_MOUSE_BUTTON_UP || e.type == SDL_EVENT_MOUSE_WHEEL;
    return mouse && io.WantCaptureMouse;
}

PhotoAction render_photo_panel(SDL_Window *window, SDL_Renderer *renderer, PhotoPanel &d, const std::string &toast) {
    if (!g_st.initialized) return PhotoAction::None;
    PhotoAction action = PhotoAction::None;
    int win_w = 1280, win_h = 720;
    SDL_GetWindowSize(window, &win_w, &win_h);
    sync_accessibility();
    ImGui_ImplSDLRenderer3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    keep_window_keys();
    const ImVec2 screen{float(win_w), float(win_h)};
    g_u = std::clamp(std::min(screen.x / 1240, screen.y / 700), 0.5f, 3.0f) * g_ui_scale;
    if (d.visible) {
        const float w = std::min(U(380), screen.x * 0.42f);
        const ImVec2 pos(screen.x - w - U(14), U(14));
        const ImVec2 size(w, screen.y - U(28));
        ImGui::SetNextWindowPos(pos);
        ImGui::SetNextWindowSize(size);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(U(18), U(14)));
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
        ImGui::Begin("##ie_photo", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                         ImGuiWindowFlags_NoNavInputs | ImGuiWindowFlags_NoNavFocus);
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        ImDrawList *dl = ImGui::GetWindowDrawList();
        dl->PushClipRectFullScreen();
        panel_back(dl, pos, ImVec2(pos.x + size.x, pos.y + size.y));
        dl->PopClipRect();
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const char *title = ui::L("PHOTO MODE");
        const ImVec2 ts = text_size(g_st.fonts.heavy, 24, title);
        text_at(dl, g_st.fonts.heavy, 24, at, kInk, title);
        ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + ts.y + U(8)));
        // the actions first, always in sight; the settings under them
        if (sk(ui::L("Save the photo"), nullptr, Tone::On, SkSize::Md, -1)) action = PhotoAction::Save;
        ImGui::Dummy(ImVec2(1, U(2)));
        const float half = (ImGui::GetContentRegionAvail().x - U(8)) / 2;
        if (sk(d.camera ? ui::L("Reset the camera") : ui::L("Reset the look"), nullptr, Tone::Glass, SkSize::Md, half)) action = PhotoAction::Reset;
        ImGui::SameLine(0, U(8));
        if (sk(ui::L("Back to the game"), nullptr, Tone::Red, SkSize::Md, half)) action = PhotoAction::Close;

        // The settings scroll; the keys or the gamepad's buttons stay under them, always in sight.
        static float keys_h = 0;
        ImGui::Dummy(ImVec2(1, U(2)));
        const ImVec2 room = ImGui::GetContentRegionAvail(), from = ImGui::GetCursorScreenPos();
        const float list_h = std::max(U(60), room.y - keys_h - U(6));
        ImGui::SetCursorScreenPos(ImVec2(from.x - U(8), from.y));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(U(8), 0));
        ImGui::BeginChild("##ph_settings", ImVec2(room.x + U(16), list_h), ImGuiChildFlags_AlwaysUseWindowPadding,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoNavInputs | ImGuiWindowFlags_NoNavFocus);
        ImGui::PopStyleVar();
        ImDrawList *list = ImGui::GetWindowDrawList();
        const float list_top = from.y, list_end = from.y + list_h;

        // A gamepad's D-pad: up and down choose a setting, left and right change it.
        const int rows = (d.camera ? 3 : 0) + (d.sized ? 7 : 6);
        const bool pad = kit().pad;
        if (!pad) d.row = -1;
        else if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadDown)) d.row = (d.row + 1) % rows;
        else if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadUp)) d.row = (std::max(d.row, 0) + rows - 1) % rows;
        const int step = !pad ? 0 : int(ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight)) - int(ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft));
        int at_row = 0;
        // `change(direction)`: what left (-1) and right (1) do to the setting drawn by `draw`
        auto setting = [&](const std::function<void()> &draw, const std::function<void(int)> &change) {
            const bool chosen = at_row++ == d.row;
            if (chosen && step) change(step);
            const ImVec2 lo = ImGui::GetCursorScreenPos();
            const float width = ImGui::GetContentRegionAvail().x;
            draw();
            if (!chosen) return;
            const ImVec2 hi(lo.x + width, ImGui::GetCursorScreenPos().y - ImGui::GetStyle().ItemSpacing.y);
            list->AddRect(ImVec2(lo.x - U(6), lo.y), ImVec2(hi.x + U(6), hi.y), kYellow, U(3), 0, U(1.6f));
            // the first setting shows its section's name too
            if (d.row == 0) ImGui::SetScrollY(0);
            else if (lo.y < list_top + U(4)) ImGui::SetScrollY(ImGui::GetScrollY() - (list_top + U(4) - lo.y));
            else if (hi.y > list_end - U(4)) ImGui::SetScrollY(ImGui::GetScrollY() + hi.y - (list_end - U(4)));
        };
        const auto turn = [](int &value, int by, int lo, int hi) { value = std::clamp(value + by, lo, hi); };
        if (d.camera) {
            section_header(ui::L("CAMERA"));
            setting([&] {
                opt(ui::L("Zoom"), nullptr, U(kSliderW), U(20), [&] {
                    int v = int(std::lround(d.zoom * 100));
                    if (slider("##ph_zoom", v, 35, 600, 5, " %")) d.zoom = float(v) / 100;
                });
            }, [&](int by) {
                int v = int(std::lround(d.zoom * 100));
                turn(v, by * 5, 35, 600);
                d.zoom = float(v) / 100;
            });
            setting([&] {
                opt(ui::L("Tilt"), nullptr, U(kSliderW), U(20), [&] {
                    int v = int(std::lround(d.roll_deg));
                    if (slider("##ph_roll", v, -45, 45, 1, "°")) d.roll_deg = float(v);
                });
            }, [&](int by) { d.roll_deg = float(std::clamp(int(std::lround(d.roll_deg)) + by, -45, 45)); });
            setting([&] {
                opt(ui::L("2D elements drawn in 3D"), ui::L("Off: only the 3D scene, without the flat marks and menus."),
                    U(kToggleW), U(kToggleH), [&] {
                        bool shown = !d.hide_flat;
                        if (toggle("##ph_flat", shown)) d.hide_flat = !shown;
                    });
            }, [&](int by) { d.hide_flat = by < 0; });
        }
        section_header(ui::L("LOOK"));
        auto row = [&](const char *name, const char *id, int &value, int lo, int hi, int by, const char *suffix) {
            setting([&] { opt(name, nullptr, U(kSliderW), U(20), [&] { slider(id, value, lo, hi, by, suffix); }); },
                    [&](int way) { turn(value, way * by, lo, hi); });
        };
        row(ui::L("Contrast"), "##ph_contrast", d.contrast, 50, 200, 5, " %");
        row(ui::L("Saturation"), "##ph_saturation", d.saturation, 0, 200, 5, " %");
        row(ui::L("Brightness"), "##ph_brightness", d.brightness, -50, 50, 2, " %");
        row(ui::L("Vignette"), "##ph_vignette", d.vignette, 0, 100, 5, " %");
        {
            const std::vector<std::string> tones = {ui::L("None"), ui::L("Black & white"), ui::L("Sepia"), ui::L("Warm"),
                                                    ui::L("Cold")};
            const ImVec2 box = seg_box(tones);
            setting([&] {
                opt(ui::L("Tone"), nullptr, box.x, box.y, [&] {
                    const int pressed = seg("##ph_tone", tones, d.tone);
                    if (pressed >= 0) d.tone = pressed;
                });
            }, [&](int by) { turn(d.tone, by, 0, int(tones.size()) - 1); });
        }
        section_header(ui::L("PHOTO"));
        setting([&] {
            opt(ui::L("Touch screen"), ui::L("The bottom screen under the photo."), U(kToggleW), U(kToggleH),
                [&] { toggle("##ph_bottom", d.show_bottom); });
        }, [&](int by) { d.show_bottom = by > 0; });
        if (d.sized) {
            const std::vector<std::string> sizes = {"×1", "×2", "×3", "×4"};
            char desc[96];
            std::snprintf(desc, sizeof desc, ui::L("%d × %d pixels"), d.out_w, d.out_h);
            const ImVec2 box = seg_box(sizes);
            setting([&] {
                opt(ui::L("Size"), desc, box.x, box.y, [&] {
                    const int pressed = seg("##ph_size", sizes, d.size - 1);
                    if (pressed >= 0) d.size = pressed + 1;
                });
            }, [&](int by) { turn(d.size, by, 1, int(sizes.size())); });
        }
        ImGui::EndChild();
        ImGui::SetCursorScreenPos(ImVec2(from.x, list_end + U(6)));
        const float keys_y = ImGui::GetCursorScreenPos().y;
        note_box(d.keys.c_str());
        keys_h = ImGui::GetCursorScreenPos().y - keys_y;
        ImGui::End();
    }
    if (!toast.empty()) {
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(screen);
        ImGui::Begin("##ie_photo_toast", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoInputs |
                         ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings |
                         ImGuiWindowFlags_NoFocusOnAppearing);
        ImDrawList *dl = ImGui::GetWindowDrawList();
        const float max_w = std::max(U(180.0f), screen.x - U(80.0f));
        const ImVec2 ts = text_size(g_st.fonts.bold, 13.5f, toast.c_str(), max_w);
        const float px = U(18.0f), py = U(8.0f);
        const float bw = std::min(max_w + px * 2.0f, ts.x + px * 2.0f), bh = ts.y + py * 2.0f;
        const ImVec2 lo((screen.x - bw) * 0.5f, screen.y - bh - U(20.0f)), hi(lo.x + bw, lo.y + bh);
        fill_slanted(dl, lo, hi, kSkew, rgba(8, 20, 52, 0.88f), rgba(14, 38, 92, 0.92f), -1, U(6));
        outline_slanted(dl, lo, hi, kSkew, rgba(58, 208, 255, 0.60f), U(1.2f), -1, U(6));
        text_at(dl, g_st.fonts.bold, 13.5f, ImVec2(lo.x + px, lo.y + py), IM_COL32_WHITE, toast.c_str(), max_w);
        ImGui::End();
    }
    ImGui::Render();
    render_ui(renderer);
    return action;
}

} // namespace frontend::pause_menu

#include "theme.h"
// after it
#include "dialogue_box.h"

#include "page_kit.h"
#include "team_page.h"
#include "page_parts.h"
#include "items_page.h"
#include "equipment_page.h"
#include "formation_page.h"
#include "techniques_page.h"
#include "save_page.h"
#include "shop_page.h"
#include "binder_page.h"
#include "index_page.h"
#include "blog_page.h"
#include "records_page.h"
#include "help_page.h"
#include "shirts_page.h"
#include "relations_page.h"
#include "tournament_page.h"
#include "train_page.h"
#include "field_menu.h"
// after them
#include "themes.h"
#include "themed_parts.h"
#include "themed_equipment.h"
#include "themed_techniques.h"
#include "themed_formation.h"
#include "themed_items.h"
#include "themed_shop.h"
#include "themed_team.h"
#include "themed_save.h"
#include "themed_blog.h"
#include "themed_records.h"
#include "themed_help.h"
#include "themed_shirts.h"
#include "themed_binder.h"
#include "themed_index.h"
#include "themed_relations.h"
#include "themed_menu.h"
#include "themed_tournament.h"
#include "themed_train.h"
#include "themed_capsule.h"
#include "themed_cup.h"
#include "themed_transfer.h"
#include "themed_lineup.h"
#include "themed_join.h"
#include "themed_friendly.h"
#include "themed_name.h"
#include "themed_map.h"
#include "themed_bonus.h"
#include "themed_dialogue.h"

namespace frontend::pause_menu {

void set_page_touch(const PageTouch &touch) { g_kit.touch = touch; }
namespace {
void forget_page_drag() { g_form_drag = {}, g_team_drag = {}; }
}
bool page_dragging() { return g_form_drag.place >= 0 || g_team_drag.place >= 0 || g_team_drag.bar; }
bool touch_alone() { return SDL_HasScreenKeyboardSupport() && !SDL_HasKeyboard(); }
int theme_look() { return !themed_menus() ? 0 : sheet_theme() == MenuTheme::Arcade ? 1 : 2; }

int render_page(SDL_Window *window, SDL_Renderer *renderer, const game::pages::View &view, const PageMouse &mouse, SDL_Texture *scene) {
    using game::pages::Kind;
    if (!g_st.initialized || view.kind == Kind::None) return -1;
    int w = 0, h = 0;
    SDL_GetWindowSize(window, &w, &h);
    if (w <= 0 || h <= 0) return -1;
    sync_accessibility();
    load_game_letters(themed_menus() && sheet_theme() == MenuTheme::Arcade);
    ImGui_ImplSDLRenderer3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    keep_window_keys();
    int area = -1;
    switch (view.kind) {
        case Kind::Team: area = view.team.grid.across ? themed_team_page(renderer, view.team, mouse) : draw_team_page(renderer, view.team, mouse, float(w), float(h)); break;
        case Kind::Items: area = themed_menus() ? themed_items_page(renderer, view.items, mouse) : draw_items_page(renderer, view.items, mouse, float(w), float(h)); break;
        case Kind::Equipment: area = themed_menus() ? themed_equipment_page(renderer, view.equipment, mouse) : draw_equipment_page(renderer, view.equipment, mouse, float(w), float(h)); break;
        case Kind::Formation: area = themed_menus() ? themed_formation_page(renderer, view.formation, mouse) : draw_formation_page(renderer, view.formation, mouse, float(w), float(h)); break;
        case Kind::Techniques: area = themed_menus() ? themed_techniques_page(renderer, view.techniques, mouse) : draw_techniques_page(renderer, view.techniques, mouse, float(w), float(h)); break;
        case Kind::Save: area = themed_menus() ? themed_save_page(renderer, view.save, mouse) : draw_save_page(renderer, view.save, mouse, float(w), float(h)); break;
        case Kind::Shop: area = themed_menus() ? themed_shop_page(renderer, view.shop, mouse) : draw_shop_page(renderer, view.shop, mouse, float(w), float(h)); break;
        case Kind::Binder: area = themed_menus() ? themed_binder_page(renderer, view.binder, mouse) : draw_binder_page(renderer, view.binder, mouse, float(w), float(h)); break;
        case Kind::Index: area = themed_menus() ? themed_index_page(renderer, view.index, mouse) : draw_index_page(renderer, view.index, mouse, float(w), float(h)); break;
        case Kind::Blog: area = themed_menus() ? themed_blog_page(renderer, view.blog, mouse) : draw_blog_page(renderer, view.blog, mouse, float(w), float(h)); break;
        case Kind::Records: area = themed_menus() ? themed_records_page(renderer, view.records, mouse) : draw_records_page(renderer, view.records, mouse, float(w), float(h)); break;
        case Kind::Help: area = themed_menus() ? themed_help_page(renderer, view.help, mouse) : draw_help_page(renderer, view.help, mouse, float(w), float(h)); break;
        case Kind::Shirts: area = themed_menus() ? themed_shirts_page(scene, view.shirts, mouse) : draw_shirts_page(scene, view.shirts, mouse, float(w), float(h)); break;
        case Kind::Relations: area = themed_menus() ? themed_relations_page(renderer, view.relations, mouse) : draw_relations_page(renderer, view.relations, mouse, float(w), float(h)); break;
        case Kind::Tournament: area = themed_menus() ? themed_tournament_page(renderer, view.tournament, mouse) : draw_tournament_page(renderer, view.tournament, mouse, float(w), float(h)); break;
        case Kind::Train: area = themed_menus() ? themed_train_page(renderer, view.train, mouse) : draw_train_page(renderer, view.train, mouse, float(w), float(h)); break;
        case Kind::Capsule: area = themed_capsule_page(renderer, view.capsule, mouse); break; // in the themes only
        case Kind::Cup: area = themed_cup_page(renderer, view.cup, mouse); break; // in the themes only
        case Kind::Transfer: area = themed_transfer_page(renderer, view.transfer, mouse); break; // in the themes only
        case Kind::Lineup: area = themed_lineup_page(renderer, view.lineup, mouse); break; // in the themes only
        case Kind::Join: area = themed_join_page(renderer, view.join, mouse); break; // in the themes only
        case Kind::Friendly: area = themed_friendly_page(renderer, view.friendly, mouse); break; // in the themes only
        case Kind::Name: area = themed_name_page(view.name, mouse); break; // in the themes only
        case Kind::Map: area = themed_map_page(renderer, view.map, mouse); break; // in the themes only
        case Kind::Bonus: area = themed_bonus_page(renderer, view.bonus, mouse); break; // in the themes only
        case Kind::Menu: area = themed_menus() ? themed_field_menu(renderer, view.menu, mouse) : draw_field_menu(renderer, view.menu, mouse, float(w), float(h)); break;
        case Kind::None: break;
    }
    ImGui::Render();
    render_ui(renderer);
    return area;
}

} // namespace frontend::pause_menu
