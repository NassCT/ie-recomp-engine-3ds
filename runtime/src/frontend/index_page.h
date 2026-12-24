// The game's index of players as one page (game/index_view.h), in the look of theme.h: the letters or the teams on the
// left, the faces in a grid, what is known of the chosen player below. The same drawing as in the DS games' engine.
// Included by pause_menu.cpp only, after page_parts.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

// The mark of who was not looked at yet, its upper right corner there: a dot, as beside the letters.
void index_new(ImDrawList *dl, ImVec2 corner) {
    const ImVec2 at(corner.x - U(7), corner.y + U(7));
    dl->AddCircleFilled(at, U(7), kTheme.on_ink);
    dl->AddCircleFilled(at, U(5.5f), kTheme.on);
}

void index_cell(ImDrawList *dl, SDL_Renderer *renderer, const IndexCell &cell, ImVec2 lo, ImVec2 hi, bool chosen, bool here, int area) {
    const float round = U(kTheme.round_line), h = hi.y - lo.y, band = std::max(h * 0.2f, U(20));
    const bool hover = kit_zone(lo, hi, area), known = cell.known != IndexCell::Known::No;
    theme_plate(dl, lo, hi, known ? Plate::Normal : Plate::Off);
    if (known) {
        page_face(dl, renderer, cell.who, ImVec2(lo.x + 1, lo.y + 1), ImVec2(hi.x - 1, hi.y - band), round, 1, ImDrawFlags_RoundCornersTop);
        dl->AddRectFilled(ImVec2(lo.x + 1, hi.y - band), ImVec2(hi.x - 1, hi.y - 1), kTheme.plate_bottom, round, ImDrawFlags_RoundCornersBottom);
        kit_text(dl, g_st.fonts.heavy, 15, lo.x + U(5), hi.y - band / 2, kTheme.title, cell.who.name.c_str(), hi.x - lo.x - U(10), 0.5f);
        if (cell.fresh) index_new(dl, ImVec2(hi.x - U(4), lo.y + U(4)));
    } else {
        kit_text(dl, g_st.fonts.heavy, 26, lo.x, (lo.y + hi.y) / 2, faded(kTheme.off_ink, 0.7f), "?", hi.x - lo.x, 0.5f);
    }
    if (hover && !chosen) fill_slanted(dl, lo, hi, kTheme.lean, kTheme.hover, kTheme.hover, -1, round);
    if (chosen) outline_slanted(dl, lo, hi, kTheme.lean, here ? kTheme.on : faded(kTheme.on, 0.5f), U(3.5f), -1, round);
}

// The letters, or the names of the teams: the one of the cursor is lit, the rest is a click away.
void index_groups(ImDrawList *dl, const IndexView &v, ImVec2 lo, ImVec2 hi) {
    const bool names = v.tab != kIndexClub;
    const int all = int(v.groups.size()), shown = std::min(all, names ? kIndexGroupsShown : all);
    if (!shown) return;
    const float gap = U(6), h = (hi.y - lo.y + gap) / float(shown);
    for (int i = 0; i < shown; i++) {
        const int number = v.group_scroll + i;
        if (number >= all) break;
        const IndexGroup &group = v.groups[size_t(number)];
        const ImVec2 a(lo.x, lo.y + h * float(i)), b(hi.x, a.y + h - gap);
        const bool on = number == v.group, here = on && v.mode == IndexMode::Groups;
        const bool hover = group.on && !here && kit_zone(a, b, kIndexGroup + number);
        theme_plate(dl, a, b, here ? Plate::Chosen : !group.on ? Plate::Off : hover ? Plate::Hover : Plate::Normal);
        if (on && !here) outline_slanted(dl, a, b, kTheme.lean, kTheme.on, U(2.5f), -1, U(kTheme.round_line));
        const ImU32 ink = here ? kTheme.on_ink : !group.on ? kTheme.off_ink : on ? kTheme.on : kTheme.ink;
        const float dot = group.fresh && group.on ? U(10) : 0, pad = names ? U(12) : U(4);
        kit_text(dl, g_st.fonts.heavy, names ? 16 : 20, a.x + pad, (a.y + b.y) / 2, ink, group.on ? group.name.c_str() : "?", b.x - a.x - 2 * pad - (names ? dot : 0), names ? 0 : 0.5f);
        if (dot > 0) dl->AddCircleFilled(ImVec2(b.x - U(9), names ? (a.y + b.y) / 2 : a.y + U(9)), U(4), here ? kTheme.on_ink : kTheme.on);
    }
    if (all > shown) page_scroll(dl, hi.x + U(3), lo.y, hi.y - gap, v.group_scroll, shown, all);
}

void index_search(ImDrawList *dl, const IndexView &v, ImVec2 lo, ImVec2 hi) {
    const bool typing = v.mode == IndexMode::Typing;
    const float cy = (lo.y + hi.y) / 2, h = hi.y - lo.y, x = lo.x + U(14);
    const bool clear = !v.search.empty() && kit_zone(ImVec2(hi.x - h, lo.y), hi, kTeamSearchClear);
    const bool hover = !clear && !typing && kit_zone(lo, hi, kTeamSearch);
    theme_plate(dl, lo, hi, hover ? Plate::Hover : Plate::Normal, kTheme.round_button);
    if (typing) outline_slanted(dl, lo, hi, kTheme.lean, kTheme.on, U(2.5f), -1, U(kTheme.round_button));
    float w = 0;
    if (!v.search.empty()) w = kit_text(dl, g_st.fonts.label, 17, x, cy, kTheme.title, v.search.c_str(), hi.x - h - x);
    else if (!typing) kit_text(dl, g_st.fonts.text, 16, x, cy, kTheme.soft, ui::L("Search a name"), hi.x - x - U(8));
    if (typing && std::fmod(ImGui::GetTime(), 1.0) < 0.6) dl->AddRectFilled(ImVec2(x + w + U(2), cy - U(10)), ImVec2(x + w + U(4), cy + U(10)), kTheme.on);
    if (!v.search.empty()) kit_text(dl, g_st.fonts.heavy, 17, hi.x - h, cy, clear ? kTheme.title : kTheme.soft, "x", h, 0.5f);
}

// How the player joins the club, on the right of the line of their name.
void index_ways(ImDrawList *dl, const IndexView &v, float x, float cy, float right) {
    const struct { const char *label; const std::string &text; } said[] = {
        {ui::L("Joins by:"), v.way}, {ui::L("Met at:"), v.place}, {ui::L("Capsule machine:"), v.machine}, {ui::L("Coin:"), v.coin}};
    float wide = 0; // smaller in a narrow window
    for (const auto &[label, text] : said)
        if (!text.empty()) wide += text_size(g_st.fonts.label, 16, label).x + U(6) + text_size(g_st.fonts.heavy, 16, text.c_str()).x + U(20);
    if (wide <= 0) return;
    const float size = std::max(16 * std::min((right - x) / wide, 1.0f), 10.0f);
    for (const auto &[label, text] : said) {
        if (text.empty()) continue;
        if (right - x < U(60)) return; // no room left in a very narrow window
        x += kit_text(dl, g_st.fonts.label, size, x, cy, kTheme.soft, label, right - x) + U(6);
        x += kit_text(dl, g_st.fonts.heavy, size, x, cy, kTheme.ink, text.c_str(), right - x) + U(size * 1.2f);
    }
}

// The player under the cursor.
void index_sheet(ImDrawList *dl, SDL_Renderer *renderer, const IndexView &v, ImVec2 lo, ImVec2 hi) {
    theme_panel(dl, lo, hi);
    const bool met = v.chosen.known != IndexCell::Known::No, whole = v.chosen.known == IndexCell::Known::Whole;
    const float pad = U(18), h = hi.y - lo.y;
    float x = lo.x + pad;
    if (met) {
        page_portrait(dl, renderer, v.chosen.who, lo, ImVec2(lo.x + h * 1.12f, hi.y), U(18), U(kTheme.round_panel));
        x += h * 1.12f;
    }
    const float w = hi.x - pad - x, top = lo.y + h * 0.26f;
    if (!met) {
        const char *const text = v.count ? v.tab == kIndexRivals ? ui::L("You have not played against them yet.") : ui::L("You have not met this player yet.") : ui::L("Nobody.");
        kit_text(dl, g_st.fonts.text, 19, x, (lo.y + hi.y) / 2, kTheme.soft, text, w);
        return;
    }
    const std::string &name = v.full_name.empty() ? v.chosen.who.name : v.full_name;
    float at = x + kit_text(dl, g_st.fonts.heavy, 25, x, top, kTheme.title, name.c_str(), w * 0.45f) + U(18);
    const int element = v.chosen.who.element;
    if (element >= 1 && element <= 4) {
        team_element_icon(dl, element, ImVec2(at + U(11), top), U(24), kTheme.element[element], kTheme.panel_top);
        at += U(36);
    }
    at += kit_text(dl, g_st.fonts.label, 18, at, top, kTheme.soft, kit_position(v.chosen.who.position, true), w * 0.2f) + U(24);
    index_ways(dl, v, at, top, x + w);
    const char *const about = whole ? v.about.c_str() : ui::L("Recruit this player to know more.");
    text_at(dl, g_st.fonts.text, 18, ImVec2(x, lo.y + h * 0.46f), kTheme.ink, about, w);
}

int draw_index_page(SDL_Renderer *renderer, const IndexView &v, const PageMouse &mouse, float width, float height) {
    KitFrame f(width, height, mouse);
    ImDrawList *dl = f.dl;
    const float fit = f.fit, x0 = f.x0, x1 = f.x1, head = 46 * fit;
    float x = page_title(f, ui::L("Index"));
    if (!v.ready) return f.end(v.dark);

    const char *const tabs[kIndexTabs] = {ui::L("Players"), ui::L("Rival teams"), ui::L("By place")};
    x = std::max(x, x0 + f.cw * 0.13f);
    for (int i = 0; i < kIndexTabs; i++)
        if (v.tabs[i]) x = page_tab(dl, x, head, tabs[i], v.tab == i, true, kIndexTab + i);

    // On the right, how many are known, and the search beside it, or in its place while it is used in a narrow window.
    const float count_w = std::min(f.cw * 0.2f, x1 - x - U(12)), count_x = x1 - count_w;
    const float search_w = std::min(count_x - x - U(28), U(230));
    const bool beside = search_w > U(90), over = !beside && (v.mode == IndexMode::Typing || !v.search.empty());
    if (beside) index_search(dl, v, ImVec2(count_x - U(20) - search_w, head - U(21)), ImVec2(count_x - U(20), head + U(21)));
    if (over) index_search(dl, v, ImVec2(count_x, head - U(21)), ImVec2(x1, head + U(21)));
    if (!over) {
        char text[96];
        std::snprintf(text, sizeof text, ui::L("%d players out of %d"), v.seen, v.all);
        kit_text(dl, g_st.fonts.heavy, 18, count_x, head - U(10), kTheme.title, text, count_w, 1);
        page_gauge(dl, ImVec2(count_x, head + U(8)), count_w, U(8), v.seen, 0, v.all, kTheme.on);
    }

    const float top = 92 * fit, bottom = f.H - 62 * fit, sheet = (f.H > f.cw * 1.1f ? 160 : 112) * fit, end = bottom - sheet - 14 * fit;
    const float side = v.tab == kIndexClub ? 46 * fit : f.cw * 0.17f, gap = 8 * fit;
    index_groups(dl, v, ImVec2(x0, top), ImVec2(x0 + side, end));

    const int columns = index_columns(v.tab), rows = (v.count + columns - 1) / columns;
    const float left = x0 + side + 16 * fit, right = x1 - (rows > kIndexRows ? 12 * fit : 0);
    const float cw = (right - left + gap) / float(columns);
    const float ch = std::min((end - top + gap) / float(std::clamp(rows, 1, kIndexRows)), std::clamp((end - top + gap) / kIndexRows, cw * 1.15f, cw * 1.6f)); // a team alone: larger, never a thin column
    for (int i = 0; i < columns * kIndexRows; i++) {
        const int number = v.scroll * columns + i;
        if (number >= v.count) break;
        const ImVec2 lo(left + cw * float(i % columns), top + ch * float(i / columns));
        index_cell(dl, renderer, v.shown[i], lo, ImVec2(lo.x + cw - gap, lo.y + ch - gap), number == v.line, v.mode != IndexMode::Groups, kIndexCell + i);
    }
    if (rows > kIndexRows) page_scroll(dl, x1 - U(4), top, end, v.scroll, kIndexRows, rows);
    index_sheet(dl, renderer, v, ImVec2(x0, bottom - sheet), ImVec2(x1, bottom));

    const bool typing = v.mode == IndexMode::Typing;
    f.action(C_B, v.only_new || !v.search.empty() || typing ? ui::L("Back") : ui::L("Leave"), typing ? int(kTeamSearchEnd) : int(kIndexBack), true);
    if (!typing) {
        f.action(C_Y, v.only_new ? ui::L("Everyone") : ui::L("New ones only"), kIndexNew, true);
        f.action(C_X, ui::L("Search"), kTeamSearch, true);
    }
    return f.end(v.dark);
}

} // namespace
} // namespace frontend::pause_menu
