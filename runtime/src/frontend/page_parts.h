// What the pages of the menu's inventory share (items_page.h and those after it), in the look of theme.h: the title and
// its tabs, a player's face on the colour of their element, the picture of an item's kind, a gauge that shows a gain.
// The same as in the DS games' engine. Included by pause_menu.cpp only, after page_kit.h and team_page.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

// The page's own ground over the kit's, its title; where the tabs start.
float page_title(const KitFrame &f, const char *title) {
    if (!g_high_contrast) theme_ground(f.dl, ImVec2(f.W, f.H));
    return f.x0 + kit_text(f.dl, g_st.fonts.heavy, 40, f.x0, 46 * f.fit, kTheme.title, title, f.cw * 0.3f) + U(28);
}

// A tab of the title's line, `open` while the mouse can choose it; where the next one starts.
float page_tab(ImDrawList *dl, float x, float cy, const char *label, bool on, bool open, int area) {
    const float w = text_size(g_st.fonts.heavy, 18, label).x + U(34);
    const ImVec2 lo(x, cy - U(21)), hi(x + w, cy + U(21));
    const bool hover = open && !on && kit_zone(lo, hi, area);
    if (on) dl->AddRectFilled(lo, hi, kTheme.on, U(kTheme.round_button));
    else theme_plate(dl, lo, hi, hover ? Plate::Hover : Plate::Normal, kTheme.round_button);
    kit_text(dl, g_st.fonts.heavy, 18, x + U(17), cy, on ? kTheme.on_ink : kTheme.ink, label, w - U(34));
    return x + w + U(8);
}

// The face of a player on their element's colour; `corners`: the round ones.
void page_face(ImDrawList *dl, SDL_Renderer *renderer, const TeamPlayer &p, ImVec2 lo, ImVec2 hi, float round, float light = 1,
               ImDrawFlags corners = ImDrawFlags_RoundCornersLeft) {
    const ImU32 col = kTheme.element[p.element >= 1 && p.element <= 4 ? p.element : 0];
    dl->AddRectFilled(lo, hi, faded(col, light), round, corners);
    SDL_Texture *const t = kit_picture(renderer, p);
    if (!t) return;
    const float w = hi.x - lo.x, h = hi.y - lo.y, side = std::max(w, h); // cut to the box, from the top of the head
    dl->AddImageRounded(as_texture_ref(t), lo, hi, ImVec2(0.5f - w / side / 2, side > h ? 0.06f : 0),
                        ImVec2(0.5f + w / side / 2, (side > h ? 0.06f : 0) + h / side), faded(IM_COL32_WHITE, light), round, corners);
}

// The team, all on one line from `top`, the chosen one framed, between the keys that turn to the one before and after:
// a click on `area` + place. The side of a face.
float page_team(const KitFrame &f, SDL_Renderer *renderer, const TeamPlayer *players, int count, int chosen, bool alone, bool free, int area, float top) {
    constexpr int kMost = 16;
    const float keys = U(30), each = (f.x1 - f.x0 - 2 * keys) / kMost, side = std::min(each - 8 * f.fit, 62 * f.fit);
    if (!alone) f.key(C_L, f.x0, top + side / 2);
    if (!alone) f.key(C_R, f.x0 + keys + each * float(count) + U(4), top + side / 2);
    for (int i = 0; i < count; i++) {
        const ImVec2 lo(f.x0 + keys + each * float(i) + (each - side) / 2, top), hi(lo.x + side, lo.y + side);
        const bool on = i == chosen, hover = free && !on && kit_zone(lo, hi, area + i);
        page_face(f.dl, renderer, players[i], lo, hi, U(kTheme.round_button), on || hover ? 1.0f : 0.6f, ImDrawFlags_RoundCornersAll);
        if (on) outline_slanted(f.dl, ImVec2(lo.x - 2, lo.y - 2), ImVec2(hi.x + 2, hi.y + 2), kTheme.lean, kTheme.on, U(3), -1, U(kTheme.round_button));
    }
    return side;
}

// The large portrait of a sheet: on a shade of their element's colour, its right side slanted.
void page_portrait(ImDrawList *dl, SDL_Renderer *renderer, const TeamPlayer &p, ImVec2 lo, ImVec2 hi, float lean, float round) {
    const ImU32 col = kTheme.element[p.element >= 1 && p.element <= 4 ? p.element : 0];
    auto shade = [&](float to, float how) {
        const ImVec4 c = ImGui::ColorConvertU32ToFloat4(col);
        return ImGui::ColorConvertFloat4ToU32(ImVec4(c.x + (to - c.x) * how, c.y + (to - c.y) * how, c.z + (to - c.z) * how, 1));
    };
    const int first = dl->VtxBuffer.Size;
    dl->PathArcTo(ImVec2(lo.x + round, lo.y + round), round, IM_PI, IM_PI * 1.5f, 8);
    dl->PathLineTo(ImVec2(hi.x, lo.y));
    dl->PathLineTo(ImVec2(hi.x - lean, hi.y));
    dl->PathLineTo(ImVec2(lo.x, hi.y));
    dl->PathFillConvex(col);
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, lo, ImVec2(lo.x, hi.y), shade(1, 0.12f), shade(0, 0.2f));
    SDL_Texture *const t = kit_picture(renderer, p);
    if (!t) return;
    constexpr float kFeet = 0.965f; // nothing is drawn under it in the cartridge's picture
   // Its lower side on the box's, centered on the slanted box and cut by its sides.
    const float w = hi.x - lo.x, h = hi.y - lo.y, side = std::min(h, w * 1.25f), middle = lo.x + (w - lean / 2) / 2;
    auto uv = [&](float x, float y) { return ImVec2((x - middle) / side + 0.5f, kFeet - (hi.y - y) / side); };
    const float left = std::max(lo.x, middle - side / 2), top = hi.y - side * kFeet;
    auto edge = [&](float y) { return std::min(hi.x - lean * (y - lo.y) / h, middle + side / 2); };
    const float right = middle + side / 2, meet = lean > 0 ? std::clamp(lo.y + (hi.x - right) * h / lean, top, hi.y) : hi.y;
    auto part = [&](float a, float b) { // between two heights
        if (b <= a) return;
        dl->AddImageQuad(as_texture_ref(t), ImVec2(left, a), ImVec2(edge(a), a), ImVec2(edge(b), b), ImVec2(left, b), uv(left, a), uv(edge(a), a), uv(edge(b), b), uv(left, b));
    };
    part(top, meet);
    part(meet, hi.y);
}

// A team's emblem, whole in a square of `side`.
void page_emblem(ImDrawList *dl, SDL_Renderer *renderer, const Emblem &e, ImVec2 mid, float side, float light = 1) {
    SDL_Texture *const picture = page_picture(renderer, e.id, e.picture, e.width, e.height);
    if (!picture) return;
    const float most = float(std::max(e.width, e.height)), w = side * float(e.width) / most / 2, h = side * float(e.height) / most / 2;
    dl->AddImage(as_texture_ref(picture), ImVec2(mid.x - w, mid.y - h), ImVec2(mid.x + w, mid.y + h), ImVec2(0, 0), ImVec2(1, 1), faded(IM_COL32_WHITE, light));
}

// A gauge: what there is, then what would come. `gain` 0: the gauge alone.
void page_gauge(ImDrawList *dl, ImVec2 lo, float w, float h, int now, int gain, int most, ImU32 col, float light = 1) {
    const float round = h / 2;
    auto part = [&](int value) { return most > 0 ? w * float(std::clamp(value, 0, most)) / float(most) : 0.0f; };
    dl->AddRectFilled(lo, ImVec2(lo.x + w, lo.y + h), kTheme.gauge, round);
    if (gain > 0) dl->AddRectFilled(lo, ImVec2(lo.x + part(now + gain), lo.y + h), faded(kTheme.more, light), round);
    if (part(now) > 0) dl->AddRectFilled(lo, ImVec2(lo.x + part(now), lo.y + h), faded(col, light), round, gain > 0 ? ImDrawFlags_RoundCornersLeft : ImDrawFlags_RoundCornersAll);
}

// Where the lines shown are in a longer list.
void page_scroll(ImDrawList *dl, float x, float top, float bottom, int first, int shown, int all) {
    const float w = U(4), h = bottom - top, y = top + h * float(first) / float(all);
    dl->AddRectFilled(ImVec2(x, top), ImVec2(x + w, bottom), kTheme.gauge, w / 2);
    dl->AddRectFilled(ImVec2(x, y), ImVec2(x + w, y + h * float(shown) / float(all)), kCyan, w / 2);
}

// The picture of an item, by its kind in the cartridge's list.
const char *page_item_icon(int kind) {
    switch (kind) {
        case 1: return "bottle";
        case 2: return "snack";
        case 3: return "star";
        case 9: return "folder";
        case 11: return "info";
        case 12: return "book";
        case 14: case 17: return "pitch";
        case 15: return "technique";
        case 21: return "shirt";
        case 22: return "boot";
        case 23: return "glove";
        case 24: return "bracelet";
        case 25: return "pendant";
        default: return "info";
    }
}

} // namespace
} // namespace frontend::pause_menu
