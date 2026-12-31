// What [video] theme changes in the pause menu, the same as in the DS games' engine (its runtime/ui/look.h): the colours and
// the shapes of three themes. Inazuma is the menu's own look: nothing here is used then (`g_look` is null), nor out of the
// pause menu. Included by pause_menu.cpp only, after its slanted shapes.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

// --- Arcade: the orange lines and the letters of the DS's menus, on embers. Victory Light: a light page with cards. Victory
// Dark: the same in dark blue. ---
constexpr ImU32 kEmber = rgba(66, 30, 24), kEmberLine = rgba(166, 82, 40), kEmberBand = rgba(46, 20, 17), kEmberDeep = rgba(28, 12, 12);
constexpr ImU32 kEmberRim = rgba(196, 84, 20), kEmberList = rgba(36, 16, 14);
constexpr ImU32 kDsRow = rgba(222, 82, 0), kDsChosen = rgba(255, 140, 28), kDsRowLine = rgba(107, 49, 8), kDsTitle = rgba(247, 165, 16);
constexpr ImU32 kDsBlack = rgba(24, 24, 24), kDsEdge = rgba(231, 231, 231);
constexpr ImU32 kNight = rgba(23, 35, 58), kBar[2] = {rgba(13, 139, 255), rgba(10, 73, 207)}, kSun = rgba(255, 180, 0);

enum class MenuTheme { Arcade, VictoryLight, VictoryDark, Inazuma }; // the last for the game's menus alone

// The page's ground and its bar on top. `sx`, `sy`: where a sheet of 1280 x 720 scaled by `s` starts in the window.
void theme_page(ImDrawList *dl, ImVec2 size, MenuTheme theme, float s, float sx = 0, float sy = 0) {
    const auto down = [&](float y) { return std::floor(sy + y * s + 0.5f); };
    if (theme == MenuTheme::Arcade) {
        dl->AddRectFilledMultiColor(ImVec2(0, 0), size, rgba(52, 20, 16), rgba(52, 20, 16), rgba(98, 36, 14), rgba(98, 36, 14));
        dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(size.x, down(60)), rgba(34, 14, 14), rgba(140, 46, 10), rgba(140, 46, 10), rgba(34, 14, 14));
        dl->AddRectFilled(ImVec2(0, down(56)), ImVec2(size.x, down(60)), kDsChosen);
        dl->AddRectFilled(ImVec2(0, down(60)), ImVec2(size.x, down(64)), kEmberDeep);
        const float m = 14 * s, t = std::max(1.0f, std::floor(4 * s + 0.5f));
        const ImVec2 a(std::floor(m), down(74)), b(std::floor(size.x - m), std::floor(size.y - 12 * s));
        dl->AddRectFilled(a, ImVec2(b.x, a.y + t), kEmberRim), dl->AddRectFilled(ImVec2(a.x, b.y - t), b, kEmberRim);
        dl->AddRectFilled(a, ImVec2(a.x + t, b.y), kEmberRim), dl->AddRectFilled(ImVec2(b.x - t, a.y), b, kEmberRim);
        return;
    }
    const auto at = [&](float x, float y) { return ImVec2(std::floor(sx + x * s + 0.5f), down(y)); };
    if (theme == MenuTheme::Inazuma) {
        dl->AddRectFilledMultiColor(ImVec2(0, 0), size, rgba(5, 11, 30), rgba(12, 30, 82), rgba(6, 13, 36), rgba(5, 11, 30));
        for (float x = -size.y * 0.53f; x < size.x * 0.6f; x += 46 * s) // the launcher's speed lines
            dl->AddLine(ImVec2(x + size.y * 0.53f, 0), ImVec2(x, size.y), rgba(120, 190, 255, 0.05f * std::clamp(1 - x / (size.x * 0.6f), 0.0f, 1.0f)), 2 * s);
        const float line = down(76), strip = size.x * 0.4f, high = std::ceil(3 * s);
        dl->AddRectFilled(ImVec2(0, 0), ImVec2(size.x, line), rgba(3, 7, 20, 0.88f));
        dl->AddRectFilled(ImVec2(0, line), ImVec2(size.x, line + 1), rgba(120, 190, 255, 0.3f));
        dl->AddRectFilledMultiColor(ImVec2(0, line), ImVec2(strip, line + high), rgba(58, 208, 255), rgba(42, 107, 255), rgba(42, 107, 255), rgba(58, 208, 255));
        return;
    }
    const bool dark = theme == MenuTheme::VictoryDark;
    if (dark) dl->AddRectFilledMultiColor(ImVec2(0, 0), size, rgba(12, 28, 72), rgba(16, 38, 94), rgba(6, 13, 38), rgba(9, 21, 56));
    else dl->AddRectFilledMultiColor(ImVec2(0, 0), size, rgba(226, 234, 242), rgba(214, 225, 235), rgba(188, 205, 221), rgba(204, 217, 229));
    dl->AddCircleFilled(at(1000, -120), 560 * s, dark ? rgba(255, 255, 255, 0.04f) : rgba(255, 255, 255, 0.6f), 96);
    const float y1 = down(76);
    dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(size.x, y1), kBar[0], kBar[1], kBar[1], kBar[0]);
    dl->AddRectFilled(ImVec2(0, y1), ImVec2(size.x, y1 + std::ceil(3 * s)), rgba(8, 58, 159, 0.4f));
    const float top = -sy / std::max(s, 0.01f), lean = 28 * (76 - top) / 76;
    const ImVec2 sun[4] = {ImVec2(0, 0), at(90 + lean, top), at(90, 76), ImVec2(0, y1)};
    dl->AddConvexPolyFilled(sun, 4, kSun);
    for (int i = 0; i < 3; i++) {
        const float x = 100 + 13 * float(i);
        const ImVec2 stripe[4] = {at(x + lean, top), at(x + lean + 5, top), at(x + 5, 76), at(x, 76)};
        dl->AddConvexPolyFilled(stripe, 4, rgba(255, 255, 255, 0.8f));
    }
}

struct ThemeLook {
    MenuTheme theme;
    const char *name; // in the settings file, the launcher's too
    ImU32 ink, mute, line, title;              // words, quieter ones, the line under a setting, a group's name
    ImU32 field, field_edge, field_lit;        // a closed list, a switch that is off, the bar of a value
    ImU32 on, on_edge, focus;                  // what is chosen or on, the cursor of the arrows
    ImU32 popup, popup_edge, hover, card;      // an open list, the line under the mouse, a card inside a panel
    // Of the two Victory: a panel, its edge, its shadow; a line of the menu, its right end, under the mouse; an empty picture; red words, their button, its edge
    ImU32 panel = 0, edge = 0, shade = 0, paper = 0, paper_end = 0, paper_lit = 0, empty[2] = {}, red = 0, red_paper = 0, red_edge = 0;
};
constexpr ThemeLook kLooks[3] = {
    {MenuTheme::Arcade, "arcade", IM_COL32_WHITE, rgba(240, 200, 170), rgba(166, 82, 40, 0.6f), rgba(255, 181, 49), kEmberDeep, rgba(214, 128, 72), IM_COL32_WHITE,
     rgba(240, 112, 8), IM_COL32_WHITE, rgba(255, 240, 90), kEmberDeep, kDsEdge, rgba(255, 255, 255, 0.16f), kEmberBand},
    {MenuTheme::VictoryLight, "victory_light", rgba(38, 55, 77), rgba(88, 104, 126), rgba(214, 223, 232), rgba(10, 95, 226), rgba(236, 241, 247), rgba(172, 188, 207), rgba(10, 95, 226),
     rgba(10, 95, 226), rgba(10, 73, 207), rgba(255, 150, 0), IM_COL32_WHITE, rgba(172, 188, 207), rgba(10, 95, 226, 0.12f), rgba(236, 241, 247),
     rgba(250, 252, 254), rgba(195, 207, 220), rgba(142, 165, 191), IM_COL32_WHITE, rgba(241, 244, 248), rgba(210, 226, 246), {rgba(206, 217, 230), rgba(186, 200, 217)},
     rgba(196, 44, 36), rgba(253, 240, 238), rgba(222, 120, 112)},
    {MenuTheme::VictoryDark, "victory_dark", rgba(236, 240, 247), rgba(172, 192, 228), rgba(46, 78, 152), rgba(96, 170, 255), rgba(12, 26, 64), rgba(82, 116, 190), rgba(96, 170, 255),
     rgba(28, 112, 240), rgba(96, 170, 255), rgba(255, 180, 0), rgba(15, 31, 74), rgba(82, 116, 190), rgba(96, 170, 255, 0.16f), rgba(15, 31, 74),
     rgba(22, 45, 102), rgba(46, 78, 152), rgba(5, 12, 34), rgba(30, 58, 124), rgba(22, 45, 102), rgba(36, 84, 176), {rgba(32, 60, 128), rgba(18, 38, 90)},
     rgba(255, 138, 128), rgba(72, 28, 50), rgba(168, 70, 68)}};

// A frame of `t` pixels just inside lo, hi, with square corners.
void square_frame(ImDrawList *dl, ImVec2 lo, ImVec2 hi, float t, ImU32 col) {
    dl->AddRectFilled(lo, ImVec2(hi.x, lo.y + t), col), dl->AddRectFilled(ImVec2(lo.x, hi.y - t), hi, col);
    dl->AddRectFilled(ImVec2(lo.x, lo.y + t), ImVec2(lo.x + t, hi.y - t), col), dl->AddRectFilled(ImVec2(hi.x - t, lo.y + t), ImVec2(hi.x, hi.y - t), col);
}
float dot_px(float css) { return std::max(1.0f, std::floor(U(css) + 0.5f)); }
// Arcade, whose shapes are the console's: square, in whole pixels.
bool orange_look() { return g_look && g_look->theme == MenuTheme::Arcade; }

// A panel over the ground: the DS's blue sheet, or a white card.
void look_panel(ImDrawList *dl, ImVec2 lo, ImVec2 hi) {
    if (orange_look()) {
        const float a = dot_px(3), b = a + dot_px(3);
        dl->AddRectFilled(ImVec2(lo.x - a, lo.y - a), ImVec2(hi.x + a, hi.y + a), kEmberList);
        dl->AddRectFilled(lo, hi, kEmberLine);
        dl->AddRectFilled(ImVec2(lo.x + b - a, lo.y + b - a), ImVec2(hi.x - b + a, hi.y - b + a), kEmber);
        return;
    }
    dl->AddRectFilled(ImVec2(lo.x, lo.y + U(4)), ImVec2(hi.x, hi.y + U(4)), g_look->shade, U(12));
    dl->AddRectFilled(lo, hi, g_look->panel, U(12));
    dl->AddRect(lo, hi, g_look->edge, U(12), 0, dot_px(1));
}

// The box of the DS's menus, behind its orange lines.
void look_list(ImDrawList *dl, ImVec2 lo, ImVec2 hi) {
    if (!orange_look()) return;
    const float t = dot_px(3);
    dl->AddRectFilled(ImVec2(lo.x - 2 * t, lo.y - 2 * t), ImVec2(hi.x + 2 * t, hi.y + 2 * t), kDsBlack);
    dl->AddRectFilled(ImVec2(lo.x - t, lo.y - t), ImVec2(hi.x + t, hi.y + t), kDsEdge);
    dl->AddRectFilled(lo, hi, kDsBlack);
}

// A line of the menu on the left.
void look_row(ImDrawList *dl, ImVec2 lo, ImVec2 hi, bool chosen, bool lit) {
    if (orange_look()) {
        dl->AddRectFilled(lo, hi, chosen || lit ? kDsChosen : kDsRow);
        dl->AddRectFilled(ImVec2(lo.x, hi.y - dot_px(3)), hi, kDsRowLine);
        if (chosen) square_frame(dl, lo, hi, dot_px(3), IM_COL32_WHITE);
        return;
    }
    const float lean = U(7);
    const ImVec2 quad[4] = {ImVec2(lo.x + lean, lo.y), ImVec2(hi.x, lo.y), ImVec2(hi.x - lean, hi.y), ImVec2(lo.x, hi.y)};
    const ImU32 from = chosen ? rgba(10, 108, 240) : g_look->paper, to = chosen ? rgba(10, 79, 214) : lit ? g_look->paper_lit : g_look->paper_end;
    const int first = dl->VtxBuffer.Size;
    dl->AddConvexPolyFilled(quad, 4, from);
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, lo, ImVec2(hi.x, lo.y), from, to);
}

// A button: the DS's dark key with its white edge, or a small card.
enum class Pill { Rest, On, Red, Main };
void look_pill(ImDrawList *dl, ImVec2 lo, ImVec2 hi, Pill kind, bool lit, float alpha) {
    if (orange_look()) {
        const float t = dot_px(2.2f), r = std::min(U(9), (hi.y - lo.y) / 3);
        const ImU32 in = kind == Pill::On || kind == Pill::Main ? lit ? rgba(255, 164, 70) : kDsChosen : kind == Pill::Red ? lit ? rgba(214, 60, 44) : rgba(176, 36, 28)
                         : lit ? rgba(92, 92, 92) : rgba(57, 57, 57);
        dl->AddRectFilled(ImVec2(lo.x - t, lo.y - t), ImVec2(hi.x + t, hi.y + t), faded(kDsBlack, alpha), r + t);
        dl->AddRectFilled(lo, hi, faded(kDsEdge, alpha), r);
        dl->AddRectFilled(ImVec2(lo.x + t, lo.y + t), ImVec2(hi.x - t, hi.y - t), in, std::max(0.0f, r - t));
        return;
    }
    const float r = U(6);
    if (kind == Pill::Main) {
        const float lean = U(10);
        const ImVec2 quad[4] = {ImVec2(lo.x + lean, lo.y), ImVec2(hi.x, lo.y), ImVec2(hi.x - lean, hi.y), ImVec2(lo.x, hi.y)};
        dl->AddConvexPolyFilled(quad, 4, lit ? rgba(255, 200, 60) : kSun);
        return;
    }
    if (kind == Pill::On) {
        const int first = dl->VtxBuffer.Size;
        dl->AddRectFilled(lo, hi, faded(rgba(10, 108, 240), alpha), r);
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, lo, ImVec2(lo.x, hi.y), rgba(13, 122, 250), rgba(10, 79, 214));
        return;
    }
    dl->AddRectFilled(lo, hi, faded(kind == Pill::Red ? lit ? g_look->red_edge : g_look->red_paper : lit ? g_look->paper_lit : g_look->paper, kind == Pill::Red && lit ? 0.35f * alpha : alpha), r);
    dl->AddRect(lo, hi, faded(kind == Pill::Red ? g_look->red_edge : lit ? g_look->on : g_look->field_edge, alpha), r, 0, dot_px(1));
}

// A field: a closed list, a switch, the bar of a value.
void look_field(ImDrawList *dl, ImVec2 lo, ImVec2 hi, bool on, bool lit, float alpha, float round) {
    const ImU32 in = faded(on ? g_look->on : g_look->field, alpha), edge = faded(on ? g_look->on_edge : lit ? g_look->field_lit : g_look->field_edge, alpha);
    if (orange_look()) {
        dl->AddRectFilled(lo, hi, in);
        square_frame(dl, lo, hi, dot_px(1.6f), edge);
    } else {
        dl->AddRectFilled(lo, hi, in, round);
        dl->AddRect(lo, hi, edge, round, 0, dot_px(1));
    }
}

} // namespace
} // namespace frontend::pause_menu
