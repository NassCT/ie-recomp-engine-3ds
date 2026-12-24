// The team as one page (game/team_view.h), drawn over the whole window, the same as in the DS games' engine. Included by
// pause_menu.cpp only, after theme.h, which has its colours, and page_kit.h, whose parts it uses. The chosen player on
// top, or the two who may change places; the match's team on the pitch in its formation, with the strength of its lines,
// and the bench; the filters and the keys; the reserve, sixteen cards a row. A player is dragged to another one's place;
// the arrows and the buttons do the same. The window gives the mouse and gets back what it did, one of the page's areas
// (TeamArea).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

constexpr const ImU32 (&kTeamElement)[5] = kTheme.element;
constexpr ImU32 kTeamMore = kTheme.more, kTeamLess = kTheme.less;

const char *team_element(int element) {
    const char *const names[5] = {"", ui::L("Wind"), ui::L("Wood"), ui::L("Fire"), ui::L("Earth")};
    return names[element];
}

// The element's icon, on a ground of the colour `cut`.
void team_element_icon(ImDrawList *dl, int element, ImVec2 center, float size, ImU32 col, ImU32 cut) {
    const char *const names[5] = {"", "wind", "wood", "fire", "earth"};
    if (element >= 1 && element <= 4) draw_icon(dl, names[element], center, size, col, cut, 0);
}

const char *team_sort(int sort) {
    const char *const names[kTeamByStat] = {ui::L("Usual"),   ui::L("Name"), ui::L("Level"), ui::L("Position"),
                                            ui::L("Element"), ui::L("FP"),   ui::L("TP")};
    return sort < kTeamByStat ? names[sort] : kit_stat(sort - kTeamByStat);
}

// The mouse between two pictures: a card pressed, then dragged, or the bar of the reserve.
struct TeamDrag {
    int place = -1, over = -1; // the card pressed, the one under the mouse
    bool moving = false, bar = false;
    ImVec2 from;
    double scrolled = 0; // when the reserve last moved by itself
    TeamPlayer face; // the carried one: their card may have scrolled away
} g_team_drag;

// What the mouse does over a player's place.
bool team_touch(const TeamPlayer &p, int place, ImVec2 lo, ImVec2 hi, bool free) {
    if (!free || !(p.uid || place < kTeamPlayers) || !kit_hovered(lo, hi)) return false;
    g_team_drag.over = place;
    if (g_kit.mouse.menu) g_kit.clicked = kTeamMenu + place;
    else if (g_kit.mouse.clicked) g_kit.clicked = kTeamPick + place;
    return true;
}

ImU32 team_shade(ImU32 col, ImU32 to, float how) { // some of another colour in this one
    ImU32 out = IM_COL32_A_MASK;
    for (int shift = 0; shift < 24; shift += 8) {
        const float a = float(col >> shift & 0xFF), b = float(to >> shift & 0xFF);
        out |= ImU32(a + (b - a) * how) << shift;
    }
    return out;
}

// The face on the colour of the element: in the box, its head may go over the top.
void team_face(ImDrawList *dl, SDL_Renderer *renderer, const TeamPlayer &p, ImVec2 lo, ImVec2 hi, float over, float round, ImDrawFlags corners,
               bool pale, float fade, bool turned = false) {
    const ImU32 colour = kTheme.element[std::clamp(p.element, 0, 4)];
    const ImU32 top = pale ? team_shade(colour, IM_COL32_WHITE, 0.35f) : colour, bottom = team_shade(colour, kTheme.ground, pale ? 0.1f : 0.35f);
    const int first = dl->VtxBuffer.Size;
    dl->AddRectFilled(lo, hi, IM_COL32_WHITE, round, corners);
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, lo, ImVec2(lo.x, hi.y), team_shade(kTheme.ground, top, fade),
                                                  team_shade(kTheme.ground, bottom, fade));
    if (SDL_Texture *t = kit_picture(renderer, p)) {
        const float side = std::max(hi.x - lo.x, hi.y - lo.y + over), left = std::floor((lo.x + hi.x - side) / 2);
        dl->PushClipRect(ImVec2(lo.x, lo.y - over), hi, true);
        dl->AddImage(as_texture_ref(t), ImVec2(left, hi.y - side), ImVec2(left + side, hi.y), ImVec2(turned ? 1 : 0, 0), ImVec2(turned ? 0 : 1, 1),
                     faded(IM_COL32_WHITE, fade));
        dl->PopClipRect();
    }
}

// What the team wins or loses by a swap.
void team_gain(ImDrawList *dl, float right, float cy, int gain, float css) {
    char text[16];
    std::snprintf(text, sizeof text, gain ? "%+d" : "=", gain);
    const float h = U(css * 1.5f), w = std::max(U(css * 2.0f), text_size(g_st.fonts.heavy, css, text).x + U(12));
    const ImVec2 lo(right - w, cy - h / 2), hi(right, cy + h / 2);
    dl->AddRectFilled(ImVec2(lo.x - U(2), lo.y - U(2)), ImVec2(hi.x + U(2), hi.y + U(2)), kTheme.plate_bottom, h);
    dl->AddRectFilled(lo, hi, gain > 0 ? kTheme.more_ground : gain < 0 ? kTheme.less_ground : kTheme.same, h);
    kit_text(dl, g_st.fonts.heavy, css, lo.x, cy, IM_COL32_WHITE, text, w, 0.5f);
}

void team_outline(ImDrawList *dl, ImVec2 lo, ImVec2 hi, ImU32 col, float width) {
    dl->AddRect(ImVec2(lo.x - U(width / 2), lo.y - U(width / 2)), ImVec2(hi.x + U(width / 2), hi.y + U(width / 2)), col, U(kTheme.round_player + 1),
                0, U(width));
}

// The marks both cards have: who is carried, who has just moved, who walks with the hero.
void team_marks(ImDrawList *dl, const TeamView &v, const TeamPlayer &p, int place, ImVec2 lo, ImVec2 hi, bool hover) {
    const bool chosen = v.place == place, carried = v.carried == place;
    if (p.walking) dl->AddRectFilled(ImVec2(lo.x + U(5), hi.y - U(1.5f)), ImVec2(hi.x - U(5), hi.y + U(1.5f)), kCyan, U(1));
    if (carried) team_outline(dl, lo, hi, kOrange, 3);
    else if (chosen) team_outline(dl, lo, hi, kTheme.on_edge, g_high_contrast ? 4.0f : 3.0f);
    else if (hover && v.dragged && !p.refuses) team_outline(dl, lo, hi, kCyan, 3);
    if (v.fresh > 0 && (v.swapped[0] == place || v.swapped[1] == place))
        dl->AddRectFilled(lo, hi, rgba(180, 230, 255, 0.75f * v.fresh), U(kTheme.round_player));
}

// A player of the match's team: on the pitch or on the bench.
void team_plate(ImDrawList *dl, SDL_Renderer *renderer, const TeamView &v, int place, ImVec2 lo, ImVec2 hi, bool free) {
    const TeamPlayer nobody, &p = place >= 0 ? v.team[place] : nobody;
    const float round = U(kTheme.round_player), h = hi.y - lo.y;
    const bool chosen = v.place == place, carried = v.carried == place;
    const bool hover = place >= 0 && team_touch(p, place, lo, hi, free);
    if (!p.uid) {
        const bool here = place >= 0 && v.carried >= 0 && !p.refuses;
        dl->AddRectFilled(lo, hi, faded(kTheme.ground, 0.35f), round);
        dl->AddRect(lo, hi, here ? kCyan : kTheme.edge, round, 0, U(here ? 2 : 1));
        if (chosen) team_outline(dl, lo, hi, kTheme.on_edge, 3);
        return;
    }
    const bool dim = !carried && (p.refuses || (p.rated && p.gain < 0 && !chosen));
    const float fade = carried ? 0.4f : p.refuses ? 0.4f : dim ? 0.75f : 1.0f;
    dl->AddRectFilled(ImVec2(lo.x, lo.y + U(3)), ImVec2(hi.x, hi.y + U(3)), kTheme.shadow, round);
    const ImU32 top = chosen ? kTheme.on : dim ? kTheme.off : kTheme.plate_top, bottom = chosen ? kTheme.on : dim ? kTheme.off : kTheme.plate_bottom;
    const int first = dl->VtxBuffer.Size;
    dl->AddRectFilled(lo, hi, IM_COL32_WHITE, round);
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, lo, ImVec2(lo.x, hi.y), top, bottom);
    if (hover && !chosen) dl->AddRectFilled(lo, hi, kTheme.hover, round);
    const float face = h * 1.2f;
    team_face(dl, renderer, p, lo, ImVec2(lo.x + face, hi.y), h * 0.24f, round, ImDrawFlags_RoundCornersLeft, false, fade);
    if (!chosen) dl->AddRect(lo, hi, kTheme.edge, round, 0, U(1));
    const ImU32 ink = chosen ? kTheme.on_ink : faded(kTheme.title, fade), soft = chosen ? kTheme.on_soft : faded(kTheme.soft, fade);
    const float x = lo.x + face + h * 0.13f, end = hi.x - h * 0.12f, up = lo.y + h * 0.29f, low = lo.y + h * 0.73f;
    kit_text(dl, g_st.fonts.heavy, 16, x, up, ink, p.name.c_str(), end - x);
    char level[16];
    std::snprintf(level, sizeof level, "%d", p.level);
    const float level_w = text_size(g_st.fonts.heavy, 16, level).x, mark = h * 0.4f;
    kit_text(dl, g_st.fonts.heavy, 16, end - level_w, low, ink, level, level_w);
    team_element_icon(dl, p.element, ImVec2(x + mark / 2, low), mark,
                      chosen ? team_shade(kTheme.element[p.element], kTheme.ground, 0.25f) : faded(kTheme.element[p.element], fade),
                      chosen ? kTheme.on : bottom);
    const float px = x + mark + h * 0.08f;
    char where[64];
    std::snprintf(where, sizeof where, "%s  %s", kit_position(p.position, false), ui::L("Lv."));
    kit_text(dl, g_st.fonts.label, 14, px, low, soft, where, end - level_w - h * 0.06f - px, 1);
    if (p.captain) { // an armband's C
        const ImVec2 c(lo.x + face - h * 0.08f, hi.y - h * 0.24f);
        dl->AddCircleFilled(c, h * 0.21f, kTheme.plate_bottom);
        dl->AddCircleFilled(c, h * 0.17f, faded(kTheme.accent, fade));
        kit_text(dl, g_st.fonts.heavy, 11, c.x - h * 0.2f, c.y, kTheme.on_ink, "C", h * 0.38f, 0.5f);
    }
    if (p.locked && !p.captain)
        draw_icon(dl, "lock", ImVec2(lo.x + face - h * 0.1f, hi.y - h * 0.22f), h * 0.34f, faded(kIconBlue, fade), kTheme.plate_bottom, 0);
    team_marks(dl, v, p, place, lo, hi, hover);
    if (p.rated && !carried) team_gain(dl, hi.x + U(10), lo.y - U(1), p.gain, 16);
    if (p.arriving) team_outline(dl, lo, hi, kTheme.more, 3);
}

// A player of the reserve.
void team_card(ImDrawList *dl, SDL_Renderer *renderer, const TeamView &v, const TeamPlayer &p, int place, ImVec2 lo, ImVec2 hi, bool free) {
    const float w = hi.x - lo.x, round = U(kTheme.round_player), strip = U(19);
    const bool chosen = v.place == place, carried = v.carried == place, hover = team_touch(p, place, lo, hi, free);
    const float fade = carried ? 0.35f : p.refuses ? 0.3f : 1.0f;
    const ImU32 ground = chosen ? kTheme.on : kTheme.plate_top;
    dl->AddRectFilled(lo, hi, ground, round);
    team_face(dl, renderer, p, lo, ImVec2(hi.x, hi.y - strip), 0, round, ImDrawFlags_RoundCornersTop, true, fade);
    if (hover && !chosen) dl->AddRectFilled(lo, hi, kTheme.hover, round);
    kit_text(dl, g_st.fonts.bold, 14, lo.x + U(2), hi.y - strip / 2, chosen ? kTheme.on_ink : faded(kTheme.ink, fade), p.name.c_str(), w - U(4),
             0.5f);
    const float mark = U(18);
    if (p.element >= 1 && p.element <= 4) {
        const ImVec2 c(lo.x + mark / 2 + U(1), lo.y + mark / 2 + U(1));
        dl->AddCircleFilled(c, mark / 2, kTheme.plate_bottom);
        team_element_icon(dl, p.element, c, mark * 0.78f, kTheme.element[p.element], kTheme.plate_bottom);
    }
    char number[16];
    const bool sorted = v.sort >= kTeamByFp;
    std::snprintf(number, sizeof number, "%d", sorted ? p.value : p.level);
    const float nw = text_size(g_st.fonts.heavy, 14, number).x + U(7);
    dl->AddRectFilled(ImVec2(hi.x - nw - U(1), lo.y + U(1)), ImVec2(hi.x - U(1), lo.y + mark + U(1)), kTheme.plate_bottom, U(4));
    kit_text(dl, g_st.fonts.heavy, 14, hi.x - nw - U(1), lo.y + U(1) + mark / 2, sorted ? kTheme.accent : IM_COL32_WHITE, number, nw, 0.5f);
    dl->AddRectFilled(ImVec2(lo.x, hi.y - strip - U(2)), ImVec2(hi.x, hi.y - strip), faded(kKitPosition[std::clamp(p.position, 0, 4)], fade));
    if (p.locked) draw_icon(dl, "lock", ImVec2(hi.x - U(9), hi.y - strip - U(12)), U(14), faded(IM_COL32_WHITE, fade), kTheme.plate_bottom, 0);
    team_marks(dl, v, p, place, lo, hi, hover);
    if (p.rated && !carried) team_gain(dl, hi.x - U(1), hi.y - strip - U(11), p.gain, 14);
}

// A choice that stays lit: a filter, a sort. `cursor`: the arrows are on it; `element`: its icon, alone when `label` is empty.
void team_chip(ImDrawList *dl, ImVec2 lo, ImVec2 hi, const char *label, float css, bool on, bool cursor, ImU32 colour, int area, int element = 0) {
    const bool hover = kit_zone(lo, hi, area);
    dl->AddRectFilled(lo, hi, on ? kTheme.on : hover ? kTheme.hover : kTheme.band, U(kTheme.round_player));
    if (cursor) dl->AddRect(lo, hi, kTheme.on_edge, U(kTheme.round_player), 0, U(2.5f));
    const float cy = (lo.y + hi.y) / 2, mark = element ? U(18) : 0, lead = element && *label ? mark + U(5) : 0;
    const float w = hi.x - lo.x - U(8), tw = std::min(text_size(g_st.fonts.label, css, label).x, w - lead);
    const float x = lo.x + U(4) + (w - tw - lead) / 2;
    if (element)
        team_element_icon(dl, element, ImVec2(*label ? x + mark / 2 : (lo.x + hi.x) / 2, cy), mark, on ? kTheme.on_ink : colour,
                          on ? kTheme.on : kTheme.plate_bottom);
    kit_text(dl, g_st.fonts.label, css, x + lead, cy, on ? kTheme.on_ink : colour, label, tw);
}

void team_arrow(ImDrawList *dl, float x, float cy, bool up, ImU32 col) {
    const float r = U(4.5f), d = up ? -r : r;
    dl->AddTriangleFilled(ImVec2(x - r, cy - d * 0.6f), ImVec2(x + r, cy - d * 0.6f), ImVec2(x, cy + d * 0.8f), col);
}

bool team_up(const TeamView &v) { // the arrow of the sort: numbers start from the highest, names and kinds from the first
    return (v.sort == kTeamByName || v.sort == kTeamByPosition || v.sort == kTeamByElement) != v.reversed;
}

// The search, in the title's line.
void team_search(ImDrawList *dl, const TeamView &v, ImVec2 lo, ImVec2 hi, bool free) {
    const bool typing = v.mode == TeamMode::Typing;
    const float cy = (lo.y + hi.y) / 2, h = hi.y - lo.y;
    const ImVec2 cross(hi.x - h / 2, cy);
    const bool clear = !v.search.empty() && free && kit_zone(ImVec2(hi.x - h, lo.y), hi, kTeamSearchClear);
    const bool hover = !clear && free && kit_zone(lo, hi, kTeamSearch);
    dl->AddRectFilled(lo, hi, rgba(5, 12, 34, 0.8f), U(4));
    dl->AddRect(lo, hi, typing ? kYellow : rgba(120, 190, 255, hover ? 0.7f : 0.3f), U(4), 0, U(typing ? 2 : 1));
    const ImVec2 glass(lo.x + U(16), cy - U(1));
    dl->AddCircle(glass, U(5), kIconBlue, 0, U(2));
    dl->AddLine(ImVec2(glass.x + U(4), glass.y + U(4)), ImVec2(glass.x + U(8), glass.y + U(8)), kIconBlue, U(2));
    const float x = lo.x + U(32), room = hi.x - x - h;
    float w = 0;
    if (!v.search.empty()) w = kit_text(dl, g_st.fonts.label, 16, x, cy, IM_COL32_WHITE, v.search.c_str(), room);
    else if (!typing) kit_text(dl, g_st.fonts.text, 15, x, cy, kMute, ui::L("Search a name"), room + h - U(8));
    if (typing && std::fmod(ImGui::GetTime(), 1.0) < 0.6)
        dl->AddLine(ImVec2(x + w + U(2), cy - U(9)), ImVec2(x + w + U(2), cy + U(9)), kYellow, U(2));
    if (v.search.empty()) return;
    const float r = U(5);
    const ImU32 col = clear ? IM_COL32_WHITE : kMute;
    dl->AddLine(ImVec2(cross.x - r, cross.y - r), ImVec2(cross.x + r, cross.y + r), col, U(2));
    dl->AddLine(ImVec2(cross.x - r, cross.y + r), ImVec2(cross.x + r, cross.y - r), col, U(2));
}

// The panel in the place of the sheet: the reserve changes as the choices do.
void team_arrange(ImDrawList *dl, const TeamView &v, ImVec2 lo, ImVec2 hi) {
    const float gap = U(8), w = (hi.x - lo.x - 3 * gap) / 4, h = U(36);
    float y = lo.y;
    auto title = [&](const char *text) {
        kit_text(dl, g_st.fonts.heavy, 19, lo.x, y + U(14), IM_COL32_WHITE, text, hi.x - lo.x);
        y += U(36);
    };
    auto chips = [&](int first, int count, auto &&label, auto &&on, auto &&colour, bool elements = false) {
        for (int i = 0; i < count; i++) {
            const ImVec2 a(lo.x + float(i % 4) * (w + gap), y + float(i / 4) * (h + gap)), b(a.x + w, a.y + h);
            team_chip(dl, a, b, label(i), 14, on(i), v.line == first + i, colour(i), kTeamArrangeItem + first + i, elements ? i + 1 : 0);
            if (first == 0 && i && on(i)) team_arrow(dl, b.x - U(9), a.y + U(9), team_up(v), kKitDark);
        }
        y += float((count + 3) / 4) * (h + gap) + U(12);
    };
    title(ui::L("Sort the reserve"));
    chips(0, kTeamSorts, team_sort, [&](int i) { return v.sort == i; }, [](int) { return kSkInk; });
    title(ui::L("Position"));
    chips(
        kTeamArrangePosition, 4, [](int i) { return kit_position(i + 1, true); }, [&](int i) { return v.position == i + 1; },
        [](int i) { return kKitPosition[i + 1]; });
    title(ui::L("Element"));
    chips(
        kTeamArrangeElement, 4, [](int i) { return team_element(i + 1); }, [&](int i) { return v.element_shown == i + 1; },
        [](int i) { return kTeamElement[i + 1]; }, true);
    team_chip(dl, ImVec2(lo.x, y), ImVec2(lo.x + 2 * w + gap, y + h), ui::L("Show everyone"), 14, false, v.line == kTeamArrangeAll, kSkInk,
              kTeamArrangeItem + int(kTeamArrangeAll));
}

// Everything about the chosen player, in the box lo..hi.
void team_sheet(ImDrawList *dl, SDL_Renderer *renderer, const TeamView &v, ImVec2 lo, ImVec2 hi) {
    const TeamPlayer &p = v.chosen;
    if (!p.uid) return;
    const float w = hi.x - lo.x, h = hi.y - lo.y;
    const float face = std::min(h * 0.34f, w * 0.40f);
    if (SDL_Texture *t = kit_picture(renderer, p)) dl->AddImage(as_texture_ref(t), lo, ImVec2(lo.x + face, lo.y + face));
    dl->AddRectFilledMultiColor(ImVec2(lo.x, lo.y + face), ImVec2(hi.x, lo.y + face + U(1.5f)), kCyan, faded(kCyan, 0), faded(kCyan, 0), kCyan);

    const float x = lo.x + face + U(18), room = hi.x - x;
    float y = lo.y + face * 0.17f;
    kit_text(dl, g_st.fonts.heavy, 32, x, y, IM_COL32_WHITE, v.full_name.empty() ? p.name.c_str() : v.full_name.c_str(), room);
    if (v.compared) {
        char text[128];
        std::snprintf(text, sizeof text, ui::L("compared with %s"), v.carried_name.c_str());
        kit_text(dl, g_st.fonts.text, 14, x, lo.y + U(2), kMute, text, room);
    }
    y = lo.y + face * 0.42f;
    float at = x;
    const char *position = kit_position(p.position, true);
    const float tag = std::min(room * 0.42f, text_size(g_st.fonts.label, 14, position).x + U(16));
    kit_tag(dl, at, y, tag, 14, kKitPosition[std::clamp(p.position, 0, 4)], position);
    at += tag + U(12);
    const int element = v.element >= 1 && v.element <= 4 ? v.element : 0;
    if (element) { // its name too where there is room
        team_element_icon(dl, element, ImVec2(at + U(10), y), U(20), kTeamElement[element], kKitDark);
        at += U(25);
        if (hi.x - at > U(170)) at += kit_text(dl, g_st.fonts.label, 15.5f, at, y, kTeamElement[element], team_element(element), room * 0.24f);
        at += U(10);
    }
    char level[48], number[24];
    std::snprintf(level, sizeof level, "%d", p.level);
    at += kit_text(dl, g_st.fonts.text, 15, at, y, kMute, ui::L("Lv."), U(40)) + U(4);
    at += kit_text(dl, g_st.fonts.heavy, 21, at, y, IM_COL32_WHITE, level, U(44)) + U(12);
    if (v.number > 0 && hi.x - at > U(26)) {
        std::snprintf(number, sizeof number, ui::L("No. %d"), v.number);
        kit_text(dl, g_st.fonts.text, 15, at, y, kMute, number, hi.x - at);
    }
    const float gauge = (room - U(18)) / 2;
    kit_gauge(dl, x, lo.y + face * 0.62f, gauge, ui::L("FP"), v.fp, v.fp_max, kYellow);
    kit_gauge(dl, x + gauge + U(18), lo.y + face * 0.62f, gauge, ui::L("TP"), v.tp, v.tp_max, rgba(110, 224, 130));

    // Stats beside techniques, then what the player wears and the profile.
    const float foot = h * 0.215f, top = lo.y + face + U(14), step = (hi.y - foot - top) / 7;
    const bool wide = w * 0.40f - U(150) > U(50); // no room for the bars: it goes to the techniques' names
    const float left = v.compared ? std::min(w * 0.45f, U(172))
                       : wide     ? w * 0.40f
                                  : std::min(w * 0.40f, U(136)),
                tx = lo.x + left + U(wide ? 26 : 20);
    for (int i = 0; i < 7; i++) {
        const float cy = top + step * (float(i) + 0.5f);
        char value[16];
        std::snprintf(value, sizeof value, "%d", v.stats[i]);
        const float name_w = v.compared ? left - U(84) : wide ? U(100) : left - U(44);
        kit_text(dl, g_st.fonts.text, 17, lo.x, cy, kSkInk, kit_stat(i), name_w);
        kit_text(dl, g_st.fonts.heavy, 18, lo.x + name_w, cy, IM_COL32_WHITE, value, U(40), 1);
        if (v.compared) {
            const int more = v.stats[i] - v.other[i];
            std::snprintf(value, sizeof value, "%+d", more);
            kit_text(dl, g_st.fonts.label, 15, lo.x + name_w + U(46), cy,
                     !more      ? kMute
                     : more > 0 ? kTeamMore
                                : kTeamLess,
                     more ? value : "=", U(38));
            continue;
        }
        if (!wide) continue;
        const ImVec2 b(lo.x + U(152), cy - U(3));
        fill_slanted(dl, b, ImVec2(lo.x + left, cy + U(3)), kSkew, rgba(255, 255, 255, 0.10f), rgba(255, 255, 255, 0.10f));
        fill_slanted(dl, b, ImVec2(b.x + (lo.x + left - b.x) * std::clamp(float(v.stats[i]) / 99.0f, 0.02f, 1.0f), cy + U(3)), kSkew, kBlue, kCyan);
    }
    const char *const kinds[6] = {"", ui::L("DRIBBLE"), ui::L("BLOCK"), ui::L("SHOT"), ui::L("CATCH"), ui::L("SKILL")};
    float kind_w = 0;
    for (const char *k : kinds) kind_w = std::max(kind_w, text_size(g_st.fonts.label, 11.5f, k).x + U(14));
    kind_w = std::min(kind_w, U(w < U(360) ? 58 : 76));
    const int lines = int(v.techniques.size()) + v.unknown;
    const float line = std::min(step * 7 / 6, U(42));
    for (int i = 0; i < std::min(lines, 6); i++) {
        const float cy = top + line * (float(i) + 0.5f), name_x = tx + kind_w + U(12);
        if (i >= int(v.techniques.size())) { // still to learn
            kit_tag(dl, tx, cy, kind_w, 11.5f, rgba(90, 108, 150), "?");
            kit_text(dl, g_st.fonts.bold, 17, name_x, cy, faded(kMute, 0.6f), ui::L("To learn"), hi.x - name_x);
            continue;
        }
        const TeamTechnique &t = v.techniques[size_t(i)];
        kit_tag(dl, tx, cy, kind_w, 11.5f, kKitKind[std::clamp(t.kind, 0, 5)], kinds[std::clamp(t.kind, 0, 5)]);
        char cost[32] = "", grown[32] = "";
        if (t.kind != 5 && t.cost > 0) std::snprintf(cost, sizeof cost, "%s %d", ui::L("TP"), t.cost);
        if (t.level > 0) std::snprintf(grown, sizeof grown, "%s%d", ui::L("Lv."), t.level);
        const float cost_w = text_size(g_st.fonts.text, 14, cost).x, grown_w = text_size(g_st.fonts.label, 13, grown).x;
        // What it costs and its level are at the end of the line, or under the name where the sheet is narrow.
        const bool under = hi.x - name_x < U(200) && (*cost || *grown);
        const float up = under ? cy - U(8) : cy, low = under ? cy + U(9) : cy;
        float right = hi.x;
        if (under) {
            kit_text(dl, g_st.fonts.text, 14, name_x, low, kMute, cost, cost_w);
            kit_text(dl, g_st.fonts.label, 13, name_x + cost_w + (*cost ? U(10) : 0), low, kYellow, grown, grown_w);
        } else {
            if (*cost) kit_text(dl, g_st.fonts.text, 14, right -= cost_w, cy, kMute, cost, cost_w), right -= U(8);
            if (*grown) kit_text(dl, g_st.fonts.label, 13, right -= grown_w, cy, kYellow, grown, grown_w), right -= U(8);
        }
        const float used = kit_text(dl, g_st.fonts.bold, 18, name_x, up, IM_COL32_WHITE, t.name.c_str(), right - name_x - (t.blocks ? U(16) : 0));
        if (t.blocks) kit_text(dl, g_st.fonts.heavy, 12, name_x + used + U(4), up - U(6), kKitKind[2], "B", U(14));
    }
    const float bottom = hi.y - foot + U(8);
    dl->AddLine(ImVec2(lo.x, bottom), ImVec2(hi.x, bottom), kLine, 1);
    std::string worn = v.boots;
    for (const std::string &a : v.accessories)
        if (!a.empty()) worn += (worn.empty() ? "" : "  ·  ") + a;
    char xp[64];
    std::snprintf(xp, sizeof xp, "%s %u", ui::L("Experience"), unsigned(v.experience));
    const float xp_w = text_size(g_st.fonts.text, 15, xp).x, wy = bottom + U(18);
    kit_text(dl, g_st.fonts.bold, 15.5f, lo.x, wy, kSkInk, worn.c_str(), w);
    kit_text(dl, g_st.fonts.text, 15, lo.x, wy + U(21), kMute, xp, xp_w);
    dl->PushClipRect(ImVec2(lo.x, wy + U(32)), hi, true);
    text_at(dl, g_st.fonts.text, 15.5f, ImVec2(lo.x, wy + U(34)), kInk, v.profile.c_str(), w);
    dl->PopClipRect();
}

// The bar of the reserve: how far it is, and the mouse moves it.
void team_bar(ImDrawList *dl, const TeamView &v, ImVec2 lo, ImVec2 hi, bool free) {
    const int hidden = v.rows - kTeamRows;
    if (hidden <= 0) return;
    const PageMouse &m = g_kit.mouse;
    const float all = hi.y - lo.y, size = std::max(U(28), all * float(kTeamRows) / float(v.rows)), room = all - size;
    const bool hover = free && kit_hovered(ImVec2(lo.x - U(4), lo.y), ImVec2(hi.x + U(4), hi.y));
    if (hover && m.clicked) g_team_drag.bar = true;
    if (g_team_drag.bar && m.held) {
        const int row = std::clamp(int(std::lround((m.y - lo.y - size / 2) / std::max(1.0f, room) * float(hidden))), 0, hidden);
        static int asked = -1; // once for each row: the game takes one a frame, there may be more pictures
        if (m.clicked) asked = -1;
        if (row != (asked < 0 ? v.scroll : asked)) g_kit.clicked = kTeamScroll + (asked = row);
    }
    const float y = lo.y + room * float(v.scroll) / float(hidden);
    dl->AddRectFilled(lo, hi, rgba(120, 190, 255, 0.10f), U(3));
    dl->AddRectFilled(ImVec2(lo.x, y), ImVec2(hi.x, y + size), rgba(120, 190, 255, hover || g_team_drag.bar ? 0.9f : 0.5f), U(3));
}

// What the mouse does with a card between two pictures, and the card that follows it.
void team_drag(ImDrawList *dl, SDL_Renderer *renderer, const TeamView &v, bool free, float card_w, ImVec2 list_lo, ImVec2 list_hi) {
    TeamDrag &d = g_team_drag;
    const PageMouse &m = g_kit.mouse;
    if (!m.inside) return; // drawn for a picture: the mouse is not there
    const int over = std::exchange(d.over, -1);
    if (m.lost) {
        if (d.place >= 0 && d.moving) g_kit.clicked = kTeamLetGo;
        d.place = -1;
        d.moving = d.bar = false;
        return;
    }
    static int before = -1;
    if (m.clicked) {
        d.place = free && over >= 0 && v.mode != TeamMode::Carry ? over : -1;
        d.moving = false;
        d.from = ImVec2(m.x, m.y);
    }
    if (!m.held) {
        if (d.place >= 0 && d.moving) g_kit.clicked = over >= 0 && over != d.place ? kTeamDrop + over : kTeamLetGo;
        d.place = -1;
        d.moving = d.bar = false;
        return;
    }
    if (d.place < 0) return;
    if (!d.moving) {
        if (std::hypot(m.x - d.from.x, m.y - d.from.y) < U(6)) return;
        d.moving = true;
        before = d.place;
        g_kit.clicked = kTeamDrag + d.place;
        return;
    }
    if (!v.dragged) return; // not yet, or refused
    if (over >= 0 && over != before) g_kit.clicked = kTeamOver + (before = over);
    // Held over the edge of the reserve: it moves.
    const double now = ImGui::GetTime();
    const bool up = m.y < list_lo.y + U(14) && m.y > list_lo.y - U(24), down = m.y > list_hi.y - U(14);
    if ((up || down) && now - d.scrolled > 0.16 && g_kit.clicked < 0) {
        d.scrolled = now;
        g_kit.clicked = up ? kTeamPrevious : kTeamNext;
    }
    const TeamPlayer *who = nullptr;
    for (int i = 0; i < kTeamPlayers; i++)
        if (i == v.carried) who = &v.team[i];
    for (int i = 0; i < kTeamShown; i++)
        if (v.shown[i].uid && v.shown_place[i] == v.carried) who = &v.shown[i];
    if (who) d.face = *who;
    const float high = card_w * 0.31f; // a plate that follows the mouse
    const ImVec2 lo(m.x - card_w * 0.3f, m.y - high * 0.6f), hi(lo.x + card_w, lo.y + high);
    TeamView held;
    held.team[0] = d.face;
    held.team[0].rated = held.team[0].refuses = held.team[0].walking = false;
    held.place = -1;
    glow(dl, lo, hi, 0, rgba(0, 0, 0, 0.55f), U(18), U(8));
    team_plate(dl, renderer, held, 0, lo, hi, false);
    team_outline(dl, lo, hi, kOrange, 3);
}

// The stadium at night, all drawn: the stands, then the pitch seen from the side line with our goal on the left.
void team_stadium(ImDrawList *dl, float W, float top, float bottom, float fit) {
    if (g_high_contrast) return;
    const ImU32 clear = faded(kTheme.ground, 0), stand = team_shade(kTheme.ground, kTheme.plate_top, 0.8f);
    dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(W, top), kTheme.ground, kTheme.ground, stand, stand);
    constexpr ImU32 kShirts[4] = {rgba(255, 211, 77), rgba(42, 110, 220), rgba(220, 230, 250), rgba(200, 70, 60)};
    uint32_t seed = 7;
    const float step = 11 * fit;
    for (int row = 0; float(row) * step < top - 26 * fit; row++) { // who is watching, far back
        for (float x = float(row % 2) * step / 2; x < W; x += step) {
            seed = seed * 1664525u + 1013904223u;
            if ((seed >> 28) < 4) continue;
            const float size = 5 * fit, y = float(row) * step + float(seed >> 20 & 3) * fit;
            dl->AddRectFilled(ImVec2(x, y), ImVec2(x + size, y + size), faded(kShirts[seed >> 24 & 3], 0.05f + 0.11f * y / top), 2 * fit);
        }
    }
    const float board = top - 17 * fit;
    dl->AddRectFilledMultiColor(ImVec2(0, board), ImVec2(W, top), kOnLeft, kOnRight, kOnRight, kOnLeft);
    dl->AddRectFilled(ImVec2(0, board), ImVec2(W, top), faded(kTheme.ground, 0.45f));

    // The pitch: `along` from our goal, 0 to 1, `across` from the far line to the near one.
    const auto on = [&](float along, float across) {
        const float left = 0.15f - 0.15f * across, right = 1.02f + 0.26f * across;
        return ImVec2((left + along * (right - left)) * W, top + 10 * fit + across * (bottom - top - 14 * fit));
    };
    dl->PushClipRect(ImVec2(0, top), ImVec2(W, bottom), true);
    dl->AddRectFilled(ImVec2(0, top), ImVec2(W, bottom), kTheme.grass[1]);
    constexpr int kStripes = 14;
    for (int i = -2; i < kStripes; i += 2) {
        const float a = float(i) / kStripes, b = float(i + 1) / kStripes;
        const ImVec2 quad[4] = {on(a, -0.1f), on(b, -0.1f), on(b, 1.1f), on(a, 1.1f)};
        dl->AddConvexPolyFilled(quad, 4, kTheme.grass[0]);
    }
    const float line = std::max(1.0f, 2 * fit);
    const auto stroke = [&](float a, float b, float c, float d) { dl->AddLine(on(a, b), on(c, d), kTheme.chalk, line); };
    const auto box = [&](float depth, float half) {
        stroke(0, 0.5f - half, depth, 0.5f - half), stroke(depth, 0.5f - half, depth, 0.5f + half), stroke(depth, 0.5f + half, 0, 0.5f + half);
    };
    stroke(0, 0, 1.3f, 0), stroke(0, 1, 1.3f, 1), stroke(0, 0, 0, 1), stroke(0.66f, 0, 0.66f, 1);
    box(0.20f, 0.34f), box(0.07f, 0.17f);
    ImVec2 round[33];
    for (int i = 0; i <= 32; i++) round[i] = on(0.66f + 0.115f * std::cos(float(i) * IM_PI / 16), 0.5f + 0.24f * std::sin(float(i) * IM_PI / 16));
    dl->AddPolyline(round, 33, kTheme.chalk, 0, line);
    for (int i = 0; i <= 12; i++) {
        const float angle = (float(i) / 12 - 0.5f) * 1.9f;
        round[i] = on(0.14f + 0.115f * std::cos(angle), 0.5f + 0.24f * std::sin(angle));
    }
    dl->PushClipRect(ImVec2(on(0.20f, 0.5f).x, top), ImVec2(W, bottom), true);
    dl->AddPolyline(round, 13, kTheme.chalk, 0, line);
    dl->PopClipRect();
    for (const float along : {0.135f, 0.66f}) dl->AddCircleFilled(on(along, 0.5f), 3 * fit, kTheme.chalk);
    // Our goal and its net.
    const ImVec2 a = on(0, 0.40f), b = on(0, 0.62f);
    const float high = 62 * fit, deep = 34 * fit;
    const ImU32 net = rgba(255, 255, 255, 0.16f), post = rgba(228, 236, 250);
    for (int i = 0; i <= 8; i++) {
        const float t = float(i) / 8;
        const ImVec2 foot(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t);
        dl->AddLine(ImVec2(foot.x, foot.y - high), ImVec2(foot.x - deep, foot.y - high * 0.86f), net);
        dl->AddLine(ImVec2(foot.x - deep, foot.y - high * 0.86f), ImVec2(foot.x - deep * 1.15f, foot.y), net);
        const float y = high * t;
        dl->AddLine(ImVec2(a.x - deep, a.y - y * 0.86f), ImVec2(b.x - deep, b.y - y * 0.86f), net);
    }
    for (const ImVec2 foot : {a, b}) dl->AddLine(foot, ImVec2(foot.x, foot.y - high), post, 4 * fit);
    dl->AddLine(ImVec2(a.x, a.y - high), ImVec2(b.x, b.y - high), post, 4 * fit);
    // Night: the light falls on the middle.
    const ImU32 night = faded(kTheme.ground, 0.55f);
    dl->AddRectFilledMultiColor(ImVec2(0, top), ImVec2(W * 0.3f, bottom), night, clear, clear, night);
    dl->AddRectFilledMultiColor(ImVec2(W * 0.7f, top), ImVec2(W, bottom), clear, night, night, clear);
    dl->PopClipRect();
}

// The strength of the defense, the midfield and the attack, under each: our own reckoning, and what a change does to it.
void team_strengths(ImDrawList *dl, const std::array<team::PitchSpot, kTeamEleven> &spots, const int (&before)[3], const int (&after)[3], float plate,
                    float bottom, float fit) {
    const char *const lines[3] = {ui::L("Defense"), ui::L("Midfield"), ui::L("Attack")};
    for (int k = 0; k < 3; k++) {
        float sum = 0;
        int n = 0;
        for (const team::PitchSpot &at : spots)
            if (at.role == k + 2) sum += at.x, n++;
        if (!n) continue;
        const float w = plate * 1.02f, x = std::floor(sum / float(n) - w / 2), cy = bottom - 17 * fit;
        dl->AddRectFilled(ImVec2(x, cy - 13 * fit), ImVec2(x + w, cy + 13 * fit), faded(kTheme.ground, 0.78f), U(kTheme.round_player));
        const int now = after[k], more = now - before[k];
        char text[16];
        std::snprintf(text, sizeof text, "%d", now);
        float right = x + w - U(9);
        if (more) {
            char by[16];
            std::snprintf(by, sizeof by, "%+d", more);
            const float bw = text_size(g_st.fonts.heavy, 15, by).x;
            kit_text(dl, g_st.fonts.heavy, 15, right - bw, cy, more > 0 ? kTheme.more : kTheme.less, by, bw), right -= bw + U(5);
        }
        const float nw = text_size(g_st.fonts.heavy, 17, text).x;
        kit_text(dl, g_st.fonts.heavy, 17, right - nw, cy, IM_COL32_WHITE, text, nw), right -= nw + U(8);
        kit_text(dl, g_st.fonts.label, 15, x + U(9), cy, kTheme.ink, lines[k], right - x - U(9));
    }
}

constexpr const char *kTeamStatIcons[7] = {"boot", "power", "target", "shield", "speed", "battery", "fist"};
constexpr const char *kTeamKindIcons[6] = {"", "speed", "shield", "technique", "glove", "star"};

// The two gauges' most and the seven stats, each under its icon; with `other`, both players' numbers.
void team_numbers(ImDrawList *dl, const TeamView &v, ImVec2 lo, ImVec2 hi) {
    constexpr int kCells = 9;
    const float gap = U(3), w = (hi.x - lo.x - gap * (kCells - 1)) / kCells;
    for (int i = 0; i < kCells; i++) {
        const ImVec2 a(lo.x + float(i) * (w + gap), lo.y), b(a.x + w, hi.y);
        const int mine = i == 0 ? v.fp_max : i == 1 ? v.tp_max : v.stats[i - 2];
        const int other = i == 0 ? v.other_fp : i == 1 ? v.other_tp : v.other[i - 2];
        dl->AddRectFilled(a, b, faded(kTheme.ground, 0.55f), U(4));
        const float up = a.y + (b.y - a.y) * 0.29f, low = a.y + (b.y - a.y) * 0.73f;
        if (i < 2) kit_text(dl, g_st.fonts.label, 14, a.x, up, kTheme.accent, i ? ui::L("TP") : ui::L("FP"), w, 0.5f);
        else draw_icon(dl, kTeamStatIcons[i - 2], ImVec2((a.x + b.x) / 2, up), U(18), kTheme.accent, kTheme.plate_bottom, 0);
        char text[16];
        if (!v.compared) {
            std::snprintf(text, sizeof text, "%d", mine);
            kit_text(dl, g_st.fonts.heavy, 19, a.x, low, IM_COL32_WHITE, text, w, 0.5f);
            continue;
        }
        const float half = w / 2 - U(1);
        std::snprintf(text, sizeof text, "%d", other);
        kit_text(dl, g_st.fonts.heavy, 15, a.x + U(1), low, other > mine ? kTheme.more : other == mine ? kTheme.ink : kTheme.soft, text, half, 0.5f);
        std::snprintf(text, sizeof text, "%d", mine);
        kit_text(dl, g_st.fonts.heavy, 15, a.x + w / 2, low,
                 mine > other    ? IM_COL32_WHITE
                 : mine == other ? kTheme.ink
                                 : kTheme.soft,
                 text, half, 0.5f);
    }
}

void team_technique(ImDrawList *dl, const TeamTechnique &t, float x, float cy, float room, float css) {
    char cost[16] = "";
    if (t.kind != 5 && t.cost > 0) std::snprintf(cost, sizeof cost, "%d", t.cost);
    const float cost_w = *cost ? text_size(g_st.fonts.heavy, css, cost).x + U(6) : 0, mark = U(css + 2);
    draw_icon(dl, kTeamKindIcons[std::clamp(t.kind, 0, 5)], ImVec2(x + mark / 2, cy), mark, kKitKind[std::clamp(t.kind, 0, 5)], kTheme.plate_bottom,
              0);
    kit_text(dl, g_st.fonts.bold, css, x + mark + U(6), cy, kTheme.ink, t.name.c_str(), room - mark - U(6) - cost_w);
    if (*cost) kit_text(dl, g_st.fonts.heavy, css, x + room - cost_w, cy, kTheme.accent, cost, cost_w, 1);
}

// The chosen player in a line: the face, the name, the numbers, the techniques.
void team_top(ImDrawList *dl, SDL_Renderer *renderer, const TeamView &v, ImVec2 lo, ImVec2 hi) {
    const TeamPlayer &p = v.chosen;
    theme_panel(dl, ImVec2(lo.x, lo.y - U(20)), hi, kTheme.round_line);
    if (!p.uid) return;
    const float h = hi.y - lo.y, face = h * 1.05f, w = hi.x - lo.x, pad = U(10);
    const int lines = std::min(int(v.techniques.size()) + v.unknown, 6), columns = lines > 4 ? 2 : 1, rows = (lines + columns - 1) / columns;
    const bool many = columns > 1;
    team_face(dl, renderer, p, lo, ImVec2(lo.x + face, hi.y), 0, U(kTheme.round_line), ImDrawFlags_RoundCornersBottomLeft, false, 1);
    const float x = lo.x + face + pad, techniques = many ? std::clamp(w * 0.42f, U(260), U(400)) : std::clamp(w * 0.27f, U(150), U(236)),
                split = hi.x - techniques - pad;
    const float up = lo.y + h * 0.27f;
    char text[64];
    std::snprintf(text, sizeof text, "%s %d", ui::L("Lv."), p.level);
    const char *const where = kit_position(p.position, true);
    float right = split - pad;
    const float level_w = text_size(g_st.fonts.heavy, 18, text).x;
    kit_text(dl, g_st.fonts.heavy, 18, right - level_w, up, IM_COL32_WHITE, text, level_w), right -= level_w + U(10);
    const float where_w = std::min(text_size(g_st.fonts.label, 16, where).x, w * 0.14f);
    kit_text(dl, g_st.fonts.label, 16, right - where_w, up, kKitPosition[std::clamp(p.position, 0, 4)], where, where_w), right -= where_w + U(8);
    team_element_icon(dl, p.element, ImVec2(right - U(12), up), U(24), kTheme.element[std::clamp(p.element, 0, 4)], kTheme.plate_bottom),
        right -= U(32);
    kit_text(dl, g_st.fonts.heavy, 28, x, up, IM_COL32_WHITE, v.full_name.empty() ? p.name.c_str() : v.full_name.c_str(), right - x);
    team_numbers(dl, v, ImVec2(x, lo.y + h * 0.5f), ImVec2(split - pad, hi.y - U(9)));
    if (!lines) return;
    const float line = U(27), css = many ? 15.0f : 16.0f, room = many ? (techniques - U(14)) / 2 : techniques;
    const float first = lo.y + (h - line * float(rows)) / 2 + line / 2;
    for (int i = 0; i < lines; i++) {
        const float cy = first + line * float(i % rows), tx = split + float(i / rows) * (room + U(14));
        if (i < int(v.techniques.size())) team_technique(dl, v.techniques[size_t(i)], tx, cy, room, css);
        else kit_text(dl, g_st.fonts.bold, css, tx + U(css + 8), cy, kTheme.off_ink, ui::L("To learn"), room - U(css + 8));
    }
}

// The two who may change places: the carried one on the left, the one of the place on the right.
void team_versus(ImDrawList *dl, SDL_Renderer *renderer, const TeamView &v, ImVec2 lo, ImVec2 hi) {
    theme_panel(dl, ImVec2(lo.x, lo.y - U(20)), hi, kTheme.round_line);
    const float h = hi.y - lo.y, face = h * 0.95f, pad = U(10), mid = (lo.x + hi.x) / 2;
    team_face(dl, renderer, v.carried_player, lo, ImVec2(lo.x + face, hi.y), 0, U(kTheme.round_line), ImDrawFlags_RoundCornersBottomLeft, false, 1);
    team_face(dl, renderer, v.chosen, ImVec2(hi.x - face, lo.y), hi, 0, U(kTheme.round_line), ImDrawFlags_RoundCornersBottomRight, false, 1, true);
    const float left = lo.x + face + pad, right = hi.x - face - pad, half = mid - left - U(38), up = lo.y + h * 0.19f;
    const auto who = [&](const TeamPlayer &p, float x, float align) {
        char text[96];
        std::snprintf(text, sizeof text, "%s %s %d", kit_position(p.position, false), ui::L("Lv."), p.level);
        const float tag = std::min(text_size(g_st.fonts.label, 15, text).x, half * 0.45f), name = half - tag - U(8);
        kit_text(dl, g_st.fonts.heavy, 22, align ? x - name : x, up, IM_COL32_WHITE, p.name.c_str(), name, align);
        const float used = std::min(text_size(g_st.fonts.heavy, 22, p.name.c_str()).x, name) + U(8);
        kit_text(dl, g_st.fonts.label, 15, align ? x - used - tag : x + used, up, kTheme.soft, text, tag);
    };
    who(v.carried_player, left, 0), who(v.chosen, right, 1);
    draw_icon(dl, "swap", ImVec2(mid, up), U(24), kTheme.accent, kTheme.plate_bottom, 0);
    team_numbers(dl, v, ImVec2(left, lo.y + h * 0.36f), ImVec2(right, lo.y + h * 0.75f));
    const auto techniques = [&](const std::vector<TeamTechnique> &all, float x) {
        const float room = (mid - left - U(12)) / 2;
        int n = 0;
        for (const TeamTechnique &t : all)
            if (t.kind != 5 && n < 2) team_technique(dl, t, x + float(n++) * (room + U(4)), lo.y + h * 0.87f, room - U(6), 14);
    };
    techniques(v.other_techniques, left), techniques(v.techniques, mid + U(8));
}

void team_heading(ImDrawList *dl, const char *mark, const char *text, float x, float cy, float room) {
    if (mark) draw_icon(dl, mark, ImVec2(x + U(9), cy), U(18), kTheme.accent, kTheme.plate_bottom, 0), x += U(26), room -= U(26);
    kit_text(dl, g_st.fonts.heavy, 17, x, cy, IM_COL32_WHITE, text, room);
}

// The line-ups, over the reserve: the pitch above shows the one under the marker.
void team_lineups(const KitFrame &f, const TeamView &v, ImVec2 lo, ImVec2 hi) {
    ImDrawList *dl = f.dl;
    theme_panel(dl, lo, hi);
    const float pad = U(18), gap = U(24), w = (hi.x - lo.x - 2 * pad - gap) / 2, head = lo.y + U(24), top = lo.y + U(44), foot = U(30);
    const float line = (hi.y - foot - top) / 4, h = line - U(6);
    const float left = lo.x + pad, right = left + w + gap;
    team_heading(dl, "star", ui::L("Best team"), left, head, w);
    team_heading(dl, "shirt", ui::L("Your line-ups"), right, head, w);
    const char *const kinds[3] = {ui::L("Balanced"), ui::L("Attack first"), ui::L("Defense first")};
    static ImVec2 mouse; // the marker follows it only when it moves: the arrows may have gone elsewhere
    const bool moved = g_kit.mouse.inside && (mouse.x != g_kit.mouse.x || mouse.y != g_kit.mouse.y);
    if (g_kit.mouse.inside) mouse = ImVec2(g_kit.mouse.x, g_kit.mouse.y);
    for (int i = 0; i < kTeamLineups; i++) {
        const bool kept = i >= kTeamKept && i < kTeamUndo, on = v.lineups[i].on, here = v.line == i;
        const int row = i == kTeamUndo ? 3 : i % 3;
        const ImVec2 a(kept ? right : left, top + line * float(row)), b(a.x + w, a.y + h);
        const float cy = (a.y + b.y) / 2, save_w = kept ? U(150) : 0;
        const bool over = kit_hovered(a, b);
        if (over && !here && g_kit.clicked < 0 && moved) g_kit.clicked = kTeamLineupOver + i;
        dl->AddRectFilled(a, b, here ? kTheme.on : kTheme.band, U(kTheme.round_player));
        if (over && g_kit.mouse.clicked && !(kept && g_kit.mouse.x > b.x - save_w)) g_kit.clicked = kTeamLineup + i;
        const ImU32 ink = here ? kTheme.on_ink : on ? kTheme.ink : kTheme.off_ink, soft = here ? kTheme.on_soft : kTheme.soft;
        char text[64];
        if (kept) std::snprintf(text, sizeof text, ui::L("Line-up %d"), i - kTeamKept + 1);
        const float x = a.x + U(14), used = kit_text(dl, g_st.fonts.heavy, 18, x, cy, ink,
                                                     kept             ? text
                                                     : i == kTeamUndo ? ui::L("As it was before")
                                                                      : kinds[i],
                                                     w - save_w - U(28)) +
                                            U(14);
        if (!kept) continue;
        kit_text(dl, g_st.fonts.label, 15, x + used, cy, soft, on ? v.lineups[i].formation.c_str() : ui::L("Empty"), w - save_w - used - U(28));
        const ImVec2 sa(b.x - save_w, a.y + U(3)), sb(b.x - U(4), b.y - U(3));
        const bool save = kit_zone(sa, sb, kTeamLineupSave + i - kTeamKept);
        dl->AddRectFilled(sa, sb, save ? kTheme.on_edge : kTheme.plate_bottom, U(kTheme.round_player));
        kit_text(dl, g_st.fonts.label, 15, sa.x + U(4), cy, save ? kTheme.on_ink : IM_COL32_WHITE, on ? ui::L("Replace") : ui::L("Save"),
                 sb.x - sa.x - U(8), 0.5f);
    }
    char text[128];
    const float cy = hi.y - U(18);
    if (v.missing) {
        std::snprintf(text, sizeof text, ui::L("Players who cannot take their place: %d"), v.missing);
        kit_text(dl, g_st.fonts.label, 15, right, cy, kTheme.less, text, w);
    }
    kit_text(dl, g_st.fonts.text, 14, left, cy, kTheme.soft, ui::L("These numbers are our own reckoning, not the game's."), w);
}

// The numbers of the shirts, each with who wears it: the chosen player takes one, and gives theirs in exchange.
void team_wear(ImDrawList *dl, SDL_Renderer *renderer, const TeamView &v, ImVec2 center) {
    constexpr int kRows = kTeamNumbers / kTeamNumberColumns;
    const float w = U(76), h = U(66), gap = U(6), pad = U(18), head = U(50);
    const float all_w = w * kTeamNumberColumns + gap * (kTeamNumberColumns - 1), all_h = h * kRows + gap * (kRows - 1);
    const ImVec2 lo(std::floor(center.x - all_w / 2 - pad), std::floor(center.y - (all_h + head + pad) / 2));
    const ImVec2 hi(lo.x + all_w + 2 * pad, lo.y + all_h + head + pad);
    theme_panel(dl, lo, hi);
    kit_text(dl, g_st.fonts.heavy, 19, lo.x + pad, lo.y + U(26), kTheme.accent, ui::L("Which number?"), all_w);
    for (int i = 0; i < kTeamNumbers; i++) {
        const ImVec2 a(lo.x + pad + float(i % kTeamNumberColumns) * (w + gap), lo.y + head + float(i / kTeamNumberColumns) * (h + gap));
        const ImVec2 b(a.x + w, a.y + h);
        const bool hover = kit_zone(a, b, kTeamWear + i), here = v.line == i;
        const int who = v.wearer[i];
        theme_plate(dl, a, b, here ? Plate::Chosen : hover ? Plate::Hover : Plate::Normal, 6);
        char number[8];
        std::snprintf(number, sizeof number, "%d", i + 1);
        const ImU32 ink = here ? kTheme.on_ink : kTheme.title;
        if (who < 0 || who >= kTeamPlayers) {
            kit_text(dl, g_st.fonts.heavy, 22, a.x, (a.y + b.y) / 2, ink, number, w, 0.5f);
            continue;
        }
        const TeamPlayer &p = v.team[who];
        const float strip = U(20);
        if (SDL_Texture *t = kit_picture(renderer, p)) {
            const float side = h - strip;
            dl->AddImage(as_texture_ref(t), ImVec2(b.x - side - U(2), b.y - strip - side), ImVec2(b.x - U(2), b.y - strip));
        }
        kit_text(dl, g_st.fonts.heavy, 20, a.x + U(7), a.y + U(16), ink, number, w * 0.4f);
        kit_text(dl, g_st.fonts.label, 13, a.x + U(3), b.y - strip / 2, here ? kTheme.on_soft : kTheme.soft, p.name.c_str(), w - U(6), 0.5f);
    }
}

int draw_team_page(SDL_Renderer *renderer, const TeamView &v, const PageMouse &mouse, float width, float height) {
    KitFrame f(width, height, mouse);
    ImDrawList *dl = f.dl;
    const float fit = f.fit, x0 = f.x0, x1 = f.x1, cw = f.cw;
    // Down the page: the title and the chosen player, the pitch, the line of the filters and the keys, the reserve.
    const float top = 134 * fit, bottom = 450 * fit, bar = 40 * fit, tray = bottom + bar;
    team_stadium(dl, f.W, top, bottom, fit);
    if (v.ready) {
        const bool free = v.mode == TeamMode::List || v.mode == TeamMode::Carry || v.mode == TeamMode::Typing;
        const bool filters = free || v.mode == TeamMode::Arrange, wide = cw > 1100 * fit;
        char text[256];
        int members = 0;
        bool walking = false;
        for (const TeamPlayer &p : v.team) members += p.uid != 0, walking = walking || p.walking;

        const float title_w = 186 * fit, note_w = wide ? 214 * fit : 0;
        const ImVec2 card_lo(x0 + title_w, 0), card_hi(x1 - (wide ? note_w + 14 * fit : 0), 122 * fit);
        kit_text(dl, g_st.fonts.heavy, 36, x0, 44 * fit, IM_COL32_WHITE, ui::L("Players"), title_w - 12 * fit);
        const float sub = v.team_name.empty() ? 0 : kit_text(dl, g_st.fonts.label, 16, x0, 78 * fit, kTheme.ink, v.team_name.c_str(), title_w * 0.55f) + 8 * fit;
        kit_text(dl, g_st.fonts.label, 16, x0 + sub, 78 * fit, kTheme.accent, v.formation_name.c_str(), title_w - sub - 12 * fit);
        { // the line-ups, and the key that opens them
            const ImVec2 lo(x0, 94 * fit), hi(x0 + title_w - 14 * fit, 122 * fit);
            const bool on = v.mode == TeamMode::Lineups;
            team_chip(dl, lo, hi, "", 15, on, false, IM_COL32_WHITE, v.mode == TeamMode::List ? kTeamLineupsOpen : on ? kTeamBack : -1);
            const float cy = (lo.y + hi.y) / 2, x = lo.x + U(5) + f.key(C_SELECT, lo.x + U(5), cy) + U(5);
            kit_text(dl, g_st.fonts.label, 15, x, cy, on ? kTheme.on_ink : IM_COL32_WHITE, ui::L("Line-ups"), hi.x - x - U(6), 0.5f);
        }
        if (v.compared && v.carried_player.uid && v.chosen.uid) team_versus(dl, renderer, v, card_lo, card_hi);
        else team_top(dl, renderer, v, card_lo, card_hi);
        if (wide) {
            const float x = x1 - note_w, room = note_w;
            std::snprintf(text, sizeof text, "%s %d/%d", ui::L("Team"), members, kTeamPlayers);
            team_heading(dl, "player", text, x, 22 * fit, room);
            float y = 47 * fit;
            if (walking) {
                dl->AddRectFilled(ImVec2(x, y - U(1.5f)), ImVec2(x + U(18), y + U(1.5f)), kCyan, U(1));
                kit_text(dl, g_st.fonts.text, 15, x + U(26), y, kTheme.soft, ui::L("walks with you"), room - U(26));
                y += 22 * fit;
            }
            if (!f.gamepad)
                text_at(dl, g_st.fonts.text, 15, ImVec2(x, y - U(6)), kTheme.soft, ui::L("Drag a player onto another to swap them."), room);
        }

        // The match's team on the pitch, its lines' strength, the bench.
        g_team_drag.over = -1;
        const float bench_w = 178 * fit, bench_x = x1 - bench_w, plate_h = 44 * fit;
        const float plate = std::min(152 * fit, (bench_x - x0) / 4.6f);
        team::Formation shape;
        std::copy(std::begin(v.role), std::end(v.role), shape.role.begin());
        std::copy(std::begin(v.across), std::end(v.across), shape.x.begin()), std::copy(std::begin(v.back), std::end(v.back), shape.y.begin());
        const team::PitchBox box = {x0 + plate * 0.62f + (wide ? 34 * fit : 0),
                                    bench_x - plate * 0.5f - 24 * fit,
                                    top + 40 * fit,
                                    bottom - 62 * fit,
                                    plate + 14 * fit,
                                    plate_h + 13 * fit};
        const auto spots = team::lay_pitch(shape, box);
        std::array<int, kTeamEleven> order; // the nearest last: they are in front
        for (int i = 0; i < kTeamEleven; i++) order[size_t(i)] = i;
        std::sort(order.begin(), order.end(), [&](int a, int b) { return spots[size_t(a)].y < spots[size_t(b)].y; });
        for (const int i : order) {
            const team::PitchSpot &at = spots[size_t(i)];
            if (!at.role) continue;
            const ImVec2 lo(std::floor(at.x - plate / 2), std::floor(at.y - plate_h / 2));
            team_plate(dl, renderer, v, v.slot[i], lo, ImVec2(lo.x + plate, lo.y + plate_h), free);
        }
        team_strengths(dl, spots, v.strength, v.strength_after, plate, bottom, fit);
        const ImVec2 bench_lo(bench_x, top + 6 * fit), bench_hi(x1, bottom - 6 * fit);
        theme_panel(dl, bench_lo, bench_hi, kTheme.round_line);
        team_heading(dl, "shirt", ui::L("Bench"), bench_x + 12 * fit, bench_lo.y + 18 * fit, bench_w - 24 * fit);
        for (int i = 0; i < kTeamBench; i++) {
            const ImVec2 lo(bench_x + 10 * fit, bench_lo.y + (42 + 52 * float(i)) * fit);
            team_plate(dl, renderer, v, v.slot[kTeamEleven + i], lo, ImVec2(x1 - 10 * fit, lo.y + 41 * fit), free);
        }

        // The keys on the right, then the filters in what is left.
        const float cy = bottom + bar / 2;
        dl->AddRectFilled(ImVec2(0, bottom), ImVec2(f.W, tray), kTheme.plate_bottom);
        dl->AddRectFilled(ImVec2(0, bottom), ImVec2(f.W, bottom + std::max(1.0f, 2 * fit)), kTheme.rule);
        f.action_y = cy;
        switch (v.mode) {
            case TeamMode::List:
                f.action(C_B, ui::L("Leave"), kTeamBack, true);
                f.action(C_X, ui::L("Sort and filter"), kTeamArrangeOpen, true);
                f.action(C_Y, ui::L("Options"), kTeamMenu + v.place, v.chosen.uid != 0);
                f.action(C_A, ui::L("Swap"), kTeamCarry, v.can_move);
                break;
            case TeamMode::Carry:
                f.action(C_B, ui::L("Cancel"), kTeamLetGo, true);
                f.action(C_X, ui::L("Sort and filter"), kTeamArrangeOpen, !v.dragged);
                f.action(C_A, ui::L("Put here"), kTeamPick + v.place, v.place != v.carried);
                break;
            case TeamMode::Lineups:
                f.action(C_B, ui::L("Cancel"), kTeamBack, true);
                if (v.line >= kTeamKept && v.line < kTeamUndo)
                    f.action(C_X, v.lineups[v.line].on ? ui::L("Replace") : ui::L("Save"), kTeamLineupSave + v.line - kTeamKept, true);
                f.action(C_A, ui::L("Use"), kTeamLineup + v.line, v.lineups[std::clamp(v.line, 0, int(kTeamLineups) - 1)].on);
                break;
            case TeamMode::Options:
            case TeamMode::Arrange:
            case TeamMode::Walk:
            case TeamMode::Number: f.action(C_B, ui::L("Back"), kTeamBack, true); break;
            default: break;
        }
        const bool asked = v.mode == TeamMode::Typing || !v.search.empty();
        std::snprintf(text, sizeof text, v.found == v.reserve ? "%s %d" : "%s %d/%d", ui::L("Reserve"), v.found, v.reserve);
        const std::string sort = team_sort(v.sort);
        const float reserve_w = text_size(g_st.fonts.heavy, 17, text).x + U(14),
                    sort_w = std::min(text_size(g_st.fonts.label, 14, sort.c_str()).x + U(48), U(150));
        const float need = reserve_w + 4 * U(47) + 4 * U(37) + U(16) + sort_w + U(asked ? 170 : 36), room = f.right - x0 - U(6);
        const float squeeze = std::min(1.0f, room / need), chip = U(26);
        float x = x0 + kit_text(dl, g_st.fonts.heavy, 17, x0, cy, IM_COL32_WHITE, text, (reserve_w - U(14)) * squeeze) + U(14) * squeeze;
        for (int i = 0; i < 8; i++) { // the positions by their letters, the elements by their icons
            const bool place = i < 4, on = place ? v.position == i + 1 : v.element_shown == i - 3;
            const float w = U(place ? 43 : 33) * squeeze;
            const int area = kTeamArrangeItem + (place ? kTeamArrangePosition + i : kTeamArrangeElement + i - 4);
            team_chip(dl, ImVec2(x, cy - chip / 2), ImVec2(x + w, cy + chip / 2), place ? kit_position(i + 1, false) : "", 14, on, false,
                      place ? kTheme.ink : kTheme.element[i - 3], filters ? area : -1, place ? 0 : i - 3);
            x += w + U(4) * squeeze + (i == 3 || i == 7 ? U(8) * squeeze : 0);
        }
        const ImVec2 sort_lo(x, cy - chip / 2), sort_hi(x + sort_w * squeeze, cy + chip / 2);
        team_chip(dl, sort_lo, sort_hi, "", 14, v.sort != 0, false, kTheme.ink,
                  v.mode == TeamMode::Arrange ? kTeamBack
                  : free                      ? kTeamArrangeOpen
                                              : -1);
        const ImU32 sort_ink = v.sort ? kTheme.on_ink : kTheme.ink;
        draw_icon(dl, "sort", ImVec2(x + U(14) * squeeze, cy), U(15), sort_ink, sort_ink, 0);
        kit_text(dl, g_st.fonts.label, 14, x + U(26) * squeeze, cy, sort_ink, sort.c_str(), (sort_w - U(v.sort ? 44 : 34)) * squeeze);
        if (v.sort) team_arrow(dl, sort_hi.x - U(10) * squeeze, cy, team_up(v), sort_ink);
        x = sort_hi.x + U(4);
        if (asked) {
            team_search(dl, v, ImVec2(x, cy - U(14)), ImVec2(x + U(170) * squeeze, cy + U(14)), free);
        } else {
            team_chip(dl, ImVec2(x, cy - chip / 2), ImVec2(x + U(36) * squeeze, cy + chip / 2), "", 14, false, false, kTheme.ink,
                      free ? kTeamSearch : -1);
            draw_icon(dl, "search", ImVec2(x + U(18) * squeeze, cy), U(15), kTheme.ink, kTheme.plate_bottom, 0);
        }

        // The reserve.
        dl->AddRectFilledMultiColor(ImVec2(0, tray), ImVec2(f.W, f.H), kTheme.plate_bottom, kTheme.plate_bottom, kTheme.ground, kTheme.ground);
        const float rail = 7 * fit, gap = 5 * fit, list_y = tray + 8 * fit, row = (f.H - 5 * fit - list_y) / kTeamRows;
        const float large = v.found <= kTeamColumns / 2 ? 1.8f : 1; // a few players: larger cards, the line has room
        const float col = (cw - rail - gap - gap * (kTeamColumns - 1)) / kTeamColumns * large, card = (row - gap) * large;
        const auto cell = [&](int i) {
            return ImVec2(std::floor(x0 + float(i % kTeamColumns) * (col + gap)), std::floor(list_y + row * float(i / kTeamColumns)));
        };
        for (int i = 0; i < kTeamShown; i++) {
            if (!v.shown[i].uid) continue;
            const ImVec2 lo = cell(i);
            team_card(dl, renderer, v, v.shown[i], v.shown_place[i], lo, ImVec2(lo.x + col, lo.y + card), free);
        }
        if (!v.found && v.reserve) kit_text(dl, g_st.fonts.bold, 18, x0, list_y + U(40), kTheme.soft, ui::L("No player matches."), cw, 0.5f);
        team_bar(dl, v, ImVec2(x1 - rail, list_y), ImVec2(x1, f.H - 10 * fit), free);

        // What opens over the page: the menu beside the player with everything about them, the panel, the questions.
        const ImVec2 middle(x0 + cw / 2, f.H / 2);
        const float sheet_w = std::min(U(560), cw * 0.56f);
        const ImVec2 sheet_lo(x0 + cw * 0.04f, top + 4 * fit), sheet_hi(sheet_lo.x + sheet_w, f.H - 22 * fit);
        const ImVec2 beside((sheet_hi.x + x1) / 2, f.H * 0.56f);
        const char *const options[] = {ui::L("Equipment"),     ui::L("Techniques"), ui::L("Items"),
                                       ui::L("Walk with you"), ui::L("Number"),     ui::L("Exclude")};
        const bool can[] = {true, true, true, v.can_walk, v.number > 0, v.can_exclude};
        const std::string &name = v.chosen.name;
        const int menu_before = g_kit.clicked;
        if (!free)
            dl->AddRectFilled(ImVec2(0, 0), ImVec2(f.W, f.H),
                              faded(kTheme.ground, v.mode == TeamMode::Arrange || v.mode == TeamMode::Lineups ? 0.0f : 0.6f));
        const auto sheet = [&] {
            theme_panel(dl, sheet_lo, sheet_hi);
            team_sheet(dl, renderer, v, ImVec2(sheet_lo.x + U(20), sheet_lo.y + U(18)), ImVec2(sheet_hi.x - U(20), sheet_hi.y - U(14)));
        };
        switch (v.mode) {
            case TeamMode::Arrange: {
                const ImVec2 lo(x1 - U(420), 40 * fit), hi(x1, std::min(f.H - 10 * fit, lo.y + U(478)));
                theme_panel(dl, lo, hi);
                team_arrange(dl, v, ImVec2(lo.x + U(16), lo.y + U(12)), ImVec2(hi.x - U(16), hi.y - U(10)));
                break;
            }
            case TeamMode::Lineups: team_lineups(f, v, ImVec2(x0, tray + 4 * fit), ImVec2(x1, f.H - 6 * fit)); break;
            case TeamMode::Options:
                sheet();
                kit_menu(dl, name.c_str(), options, kTeamOptions, v.option, kTeamOption, can, beside);
                break;
            case TeamMode::Walk: {
                sheet();
                const char *walkers[4];
                for (int i = 0; i < 4; i++) walkers[i] = v.walkers[i].c_str();
                kit_menu(dl, ui::L("In whose place?"), walkers, 4, v.line, kTeamWalker, v.can_replace, beside);
                break;
            }
            case TeamMode::Number:
                sheet();
                team_wear(dl, renderer, v, beside);
                break;
            case TeamMode::Confirm:
                std::snprintf(text, sizeof text, ui::L("Do you really want to exclude %s from the team?"), name.c_str());
                kit_question(dl, text, v.yes, {.yes = kTeamYes, .no = kTeamNo}, middle, cw * 0.6f);
                break;
            case TeamMode::CannotMove:
                std::snprintf(text, sizeof text, ui::L("%s cannot be moved for now."), name.c_str());
                kit_question(dl, text, false, {.ok = kTeamOk}, middle, cw * 0.6f);
                break;
            case TeamMode::TooFew: kit_question(dl, ui::L("The team needs at least 11 players."), false, {.ok = kTeamOk}, middle, cw * 0.6f); break;
            default: break;
        }
        // A click beside what is open closes it.
        if (!free && (mouse.clicked || mouse.menu) && menu_before < 0 && g_kit.clicked < 0) g_kit.clicked = kTeamBack;
        team_drag(dl, renderer, v, free, plate, ImVec2(x0, list_y), ImVec2(x1, f.H));
    }
    return f.end(v.dark);
}

} // namespace

int render_team_page(SDL_Window *window, SDL_Renderer *renderer, const TeamView &view, const PageMouse &mouse) {
    if (!g_st.initialized) return -1;
    int w = 0, h = 0;
    SDL_GetWindowSize(window, &w, &h);
    if (w <= 0 || h <= 0) return -1;
    sync_accessibility();
    ImGui_ImplSDLRenderer3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    const int area = draw_team_page(renderer, view, mouse, float(w), float(h));
    ImGui::Render();
    ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
    return area;
}

} // namespace frontend::pause_menu
