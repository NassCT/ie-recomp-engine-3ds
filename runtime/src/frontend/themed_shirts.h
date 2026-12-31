// The "Shirts" page in the looks of themes.h, over the same view and with the same areas as shirts_page.h: the shirts on
// the left, the player who tries them on beside them, the game's own 3D. Included by pause_menu.cpp only, after
// themed_help.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

// `scene`: the game's small screen, where its 3D is.
int themed_shirts_page(SDL_Texture *scene, const ShirtsView &v, const PageMouse &mouse) {
    Sheet b(mouse);
    b.ground(ui::L("Shirts"), "shirt");
    if (!v.ready) return b.end(v.dark);
    const ImU32 ink = b.orange ? IM_COL32_WHITE : b.look.ink, strong = b.orange ? IM_COL32_WHITE : b.look.title;
    sheet_aside(b, ui::L("For friendly matches and multiplayer"), 560);

    // The list, scrolled only when the line would leave it.
    constexpr int kShown = 10;
    constexpr float x = 44, y = 96, w = 540, step = 52.5f, h = 46;
    static int first = 0;
    const int count = int(v.lines.size());
    first = std::clamp(std::clamp(first, v.line - kShown + 1, v.line), 0, std::max(count - kShown, 0));
    sheet_list(b, x, y, w, step * float(std::min(count, kShown)));
    for (int i = first; i < std::min(count, first + kShown); i++) {
        const ShirtsLine &line = v.lines[size_t(i)];
        const float row = y + step * float(i - first), cy = row + h / 2 - (b.orange ? 2 : 0);
        const bool on = i == v.line, hover = !on && b.zone(x, row, w - 18, h, kShirtsLine + i);
        b.row(x, row, w - 18, h, on, true, hover);
        b.mark("shirt", x + 38, cy, 26, on || b.orange ? IM_COL32_WHITE : b.look.accent, b.row_cut(on));
        const ImU32 worn = on || b.orange ? IM_COL32_WHITE : b.look.more;
        const float ww = line.worn ? std::min(b.wide(18, ui::L("Worn"), Say::Bold) + 1, 110.0f) : 0, right = x + w - 36;
        if (line.worn) b.say(right - ww, cy, 18, worn, ui::L("Worn"), ww, 1, Say::Bold), b.mark("check", right - ww - 18, cy, 18, worn, b.row_cut(on));
        b.say(x + 64, cy, 22, b.row_ink(on, true), line.name.c_str(), right - (ww > 0 ? ww + 38 : 0) - x - 64, 0, Say::Bold);
    }
    if (count > kShown) b.scroll(x + w - 10, y, step * kShown - 6, first, kShown, count);

    // The player: the left of the small screen, its words left out.
    constexpr float left = 612, top = 94, wide = 624, high = 526, tall = high - 28, broad = tall * 122 / 204;
    constexpr float kLeft = 22, kTop = 26, kWide = 122, kHigh = 204; // in pixels of the 3DS, under the line of help
    b.card(left, top, wide, high, 12);
    float tw = 0, th = 0;
    if (scene && SDL_GetTextureSize(scene, &tw, &th) && tw > 0 && th > 0) {
        const float px = th / 240, margin = (tw / px - 320) / 2; // a wide picture has more on both sides
        const ImVec2 from((margin + kLeft) * px / tw, kTop / 240), to((margin + kLeft + kWide) * px / tw, (kTop + kHigh) / 240);
        b.dl->AddImageRounded(as_texture_ref(scene), b.at(left + 14, top + 14), b.at(left + 14 + broad, top + 14 + tall), from, to, IM_COL32_WHITE, b.orange ? 0 : b.corner(8) * b.s);
    }
    constexpr float in = left + broad + 38, room = left + wide - 24 - in;
    if (v.line < count) {
        const float under = b.text(in, top + 24, 27, 32, strong, v.lines[size_t(v.line)].name, room, 3, Say::Bold);
        b.text(in, under + 12, 21, 27, ink, on_one_line(v.about), room, 9);
    }

    // Who tries it on.
    constexpr float who = top + high - 116, each = (room - 10) / 2;
    for (int i = 0; i < 2; i++) {
        const float ax = i ? in + room - 40 : in, side = i ? 1.0f : -1.0f, cx = ax + 20, cy = who + 20;
        const bool hover = b.zone(ax, who, 40, 40, i ? kShirtsPlayerNext : kShirtsPlayerBefore);
        b.box(ax, who, 40, 40, hover ? b.look.chosen : b.orange ? kDsRow : b.look.cell, b.orange ? 0 : 7);
        b.dl->AddTriangleFilled(b.at(cx + side * 7, cy), b.at(cx - side * 6, cy - 9), b.at(cx - side * 6, cy + 9), hover || b.orange ? IM_COL32_WHITE : b.look.ink);
    }
    b.say(in + 46, who + 20, 22, strong, v.player.c_str(), room - 92, 0.5f, Say::Bold);
    const char *const kinds[2] = {ui::L("Player"), ui::L("Goalkeeper")};
    for (int i = 0; i < 2; i++) sheet_choice(b, in + (each + 10) * float(i), who + 52, each, 40, kinds[i], v.keeper == (i == 1), kShirtsKeeper);

    b.action(C_B, ui::L("Leave"), kShirtsBack);
    b.action(C_X, ui::L("Player or goalkeeper"), kShirtsKeeper);
    b.action(C_A, ui::L("Wear"), kShirtsWear);
    return b.end(v.dark);
}

} // namespace
} // namespace frontend::pause_menu
