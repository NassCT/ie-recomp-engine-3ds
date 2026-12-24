// The game's shirts as one page (game/shirts_view.h), in the look of theme.h: the list on the left, the player who tries
// them on, drawn in 3D by the game, on the right. The same drawing as in the DS games' engine. Included by pause_menu.cpp
// only, after page_parts.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

// `scene`: the game's small screen, where its 3D is.
int draw_shirts_page(SDL_Texture *scene, const ShirtsView &v, const PageMouse &mouse, float width, float height) {
    KitFrame f(width, height, mouse);
    ImDrawList *dl = f.dl;
    const float fit = f.fit, x0 = f.x0, x1 = f.x1;
    const float x = page_title(f, ui::L("Shirts"));
    if (!v.ready) return f.end(v.dark);
    kit_text(dl, g_st.fonts.label, 19, x, 50 * fit, kTheme.soft, ui::L("For friendly matches and multiplayer"), x1 - x);

    // The list, scrolled only when the line would leave it.
    constexpr int kShown = 10;
    static int first = 0;
    const int count = int(v.lines.size());
    first = std::clamp(std::clamp(first, v.line - kShown + 1, v.line), 0, std::max(count - kShown, 0));
    const float top = 96 * fit, bottom = f.H - 66 * fit, gap = 8 * fit, h = std::min((bottom - top + gap) / kShown, 76 * fit);
    const float side = f.cw * 0.46f, slim = count > kShown ? 14 * fit : 0;
    for (int i = first; i < std::min(count, first + kShown); i++) {
        const ShirtsLine &line = v.lines[size_t(i)];
        const ImVec2 lo(x0, top + h * float(i - first)), hi(x0 + side - slim, lo.y + h - gap);
        const bool on = i == v.line, hover = !on && kit_zone(lo, hi, kShirtsLine + i);
        theme_plate(dl, lo, hi, on ? Plate::Chosen : hover ? Plate::Hover : Plate::Normal);
        const float cy = (lo.y + hi.y) / 2, at = lo.x + U(56);
        draw_icon(dl, "shirt", ImVec2(lo.x + U(30), cy), U(24), on ? kTheme.on_ink : kTheme.ink, on ? kTheme.on : kTheme.plate_bottom, 0);
        const float worn = line.worn ? kit_text(dl, g_st.fonts.heavy, 16, hi.x - U(116), cy, on ? kTheme.on_ink : kTheme.level, ui::L("Worn"), U(100), 1) : 0;
        kit_text(dl, g_st.fonts.heavy, 21, at, cy, on ? kTheme.on_ink : kTheme.title, line.name.c_str(), hi.x - at - U(20) - (worn > 0 ? worn + U(12) : 0));
    }
    if (slim > 0) page_scroll(dl, x0 + side - U(4), top, top + h * kShown - gap, first, kShown, count);

    // The player: the left of the small screen, its words left out.
    const float left = x0 + side + 22 * fit, pad = 24 * fit, high = bottom - top;
    theme_panel(dl, ImVec2(left, top), ImVec2(x1, bottom));
    constexpr float kLeft = 22, kTop = 26, kWide = 122, kHigh = 204; // in pixels of the 3DS, under the line of help
    const float room = (x1 - left) * 0.56f, tall = std::min(high - 16 * fit, room * kHigh / kWide), broad = tall * kWide / kHigh;
    float tw = 0, th = 0;
    if (scene && SDL_GetTextureSize(scene, &tw, &th) && tw > 0 && th > 0) {
        const float px = th / 240, margin = (tw / px - 320) / 2; // a wide picture has more on both sides
        const ImVec2 lo(left + 8 * fit + (room - broad) / 2, top + (high - tall) / 2), hi(lo.x + broad, lo.y + tall);
        const ImVec2 from((margin + kLeft) * px / tw, kTop / 240), to((margin + kLeft + kWide) * px / tw, (kTop + kHigh) / 240);
        dl->AddImageRounded(as_texture_ref(scene), lo, hi, from, to, IM_COL32_WHITE, U(kTheme.round_line));
    }
    const float words = left + room + 16 * fit, wide = x1 - pad - words;
    float y = top + pad;
    if (v.line < count) {
        const char *const name = v.lines[size_t(v.line)].name.c_str();
        text_at(dl, g_st.fonts.heavy, 25, ImVec2(words, y), kTheme.title, name, wide);
        y += text_size(g_st.fonts.heavy, 25, name, wide).y + 10 * fit;
        text_at(dl, g_st.fonts.text, 19, ImVec2(words, y), kTheme.ink, v.about.c_str(), wide);
    }

    // Who tries it on.
    y = bottom - pad - 88 * fit;
    const ImVec2 arrows[2] = {ImVec2(words, y), ImVec2(x1 - pad - U(34), y)};
    for (int i = 0; i < 2; i++) {
        const ImVec2 lo = arrows[i], hi(lo.x + U(34), lo.y + U(36)), c((lo.x + hi.x) / 2, (lo.y + hi.y) / 2);
        const float s = (i ? 1.0f : -1.0f) * U(6);
        theme_plate(dl, lo, hi, kit_zone(lo, hi, i ? kShirtsPlayerNext : kShirtsPlayerBefore) ? Plate::Hover : Plate::Normal, kTheme.round_button);
        dl->AddTriangleFilled(ImVec2(c.x + s, c.y), ImVec2(c.x - s, c.y - U(8)), ImVec2(c.x - s, c.y + U(8)), kTheme.ink);
    }
    kit_text(dl, g_st.fonts.heavy, 20, words + U(40), y + U(18), kTheme.title, v.player.c_str(), wide - U(80), 0.5f);
    y += U(36) + 12 * fit;
    const char *const kinds[2] = {ui::L("Player"), ui::L("Goalkeeper")};
    for (int i = 0; i < 2; i++) {
        const ImVec2 lo(words + (wide + gap) / 2 * float(i), y), hi(lo.x + (wide - gap) / 2, y + U(34));
        const bool on = v.keeper == (i == 1), hover = !on && kit_zone(lo, hi, kShirtsKeeper);
        if (on) dl->AddRectFilled(lo, hi, kTheme.set, U(kTheme.round_button));
        else theme_plate(dl, lo, hi, hover ? Plate::Hover : Plate::Normal, kTheme.round_button);
        kit_text(dl, g_st.fonts.heavy, 16, lo.x + U(6), (lo.y + hi.y) / 2, on ? kTheme.title : kTheme.ink, kinds[i], hi.x - lo.x - U(12), 0.5f);
    }
    f.action(C_B, ui::L("Leave"), kShirtsBack, true);
    f.action(C_A, ui::L("Wear"), kShirtsWear, true);
    f.action(C_X, ui::L("Player or goalkeeper"), kShirtsKeeper, true);
    return f.end(v.dark);
}

} // namespace
} // namespace frontend::pause_menu
