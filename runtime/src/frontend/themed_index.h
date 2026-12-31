// The index of the players in the looks of themes.h, over the same view and with the same areas as index_page.h: the
// letters, the teams or the places on the left, the faces beside them, the chosen player under them. Included by
// pause_menu.cpp only, after themed_binder.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

// Who was not looked at yet: a dot in the corner.
void sheet_dot(const Sheet &b, float cx, float cy, float r) {
    b.dl->AddCircleFilled(b.at(cx, cy), (r + 2) * b.s, b.orange ? kDsBlack : b.look.border);
    b.dl->AddCircleFilled(b.at(cx, cy), r * b.s, kSun);
}

// `here`: the cursor is in the grid.
void sheet_cell(const Sheet &b, SDL_Renderer *renderer, const IndexCell &cell, float x, float y, float w, float h, bool chosen, bool here, int area) {
    constexpr float band = 24;
    const float round = b.orange ? 0 : 7;
    const bool hover = b.zone(x, y, w, h, area), light = b.theme == MenuTheme::VictoryLight;
    if (cell.known == IndexCell::Known::No) {
        b.box(x, y, w, h, b.orange ? kEmberList : light ? rgba(214, 223, 233, 0.75f) : rgba(4, 11, 32, 0.5f), round);
        b.frame(x, y, w, h, 2, b.orange ? kEmberLine : faded(b.look.line, 0.6f), round);
        b.say(x, y + h / 2, 27, b.look.off, "?", w, 0.5f, Say::Bold);
    } else {
        if (b.orange) b.box(x, y, w, h, kDsRowLine), b.box(x + 2, y + 2, w - 4, h - band - 2, kEmberFace);
        else b.element_ground(x, y, w, h, cell.who.element, 7);
        const float side = std::min(w - 4, h - band), wide = std::min(w - 4, side * 1.12f); // the whole face
        b.picture(renderer, cell.who, x + (w - wide) / 2, y + 2, wide, h - band - 2);
        b.dl->AddRectFilled(b.at(x, y + h - band), b.at(x + w, y + h), b.orange ? kDsRow : rgba(13, 27, 48, 0.9f), b.orange ? 0 : b.corner(7) * b.s, ImDrawFlags_RoundCornersBottom);
        b.say(x + 5, y + h - band / 2, 17, IM_COL32_WHITE, cell.who.name.c_str(), w - 10, 0.5f, Say::Bold);
        if (cell.fresh) sheet_dot(b, x + w - 10, y + 10, 6);
    }
    if (hover && !chosen) b.box(x, y, w, h, rgba(255, 255, 255, 0.18f), round);
    if (chosen) b.frame(x - 3, y - 3, w + 6, h + 6, 4, here ? b.look.chosen_edge : faded(b.look.chosen_edge, 0.5f), round + 2);
}

// The letters, or the names of the teams: the one of the cursor is lit, the rest is a click away.
void sheet_groups(const Sheet &b, const IndexView &v, float x, float y, float w, float h) {
    const bool names = v.tab != kIndexClub;
    const int all = int(v.groups.size()), shown = names ? std::min(all, kIndexGroupsShown) : all;
    if (!shown) return;
    const float step = std::min((h + 4) / float(shown), names ? 60.0f : 200.0f), high = step - 4;
    if (b.orange) b.box(x - 6, y - 6, w + 12, step * float(shown) + 8, kEmberDeep);
    for (int i = 0; i < shown; i++) {
        const int number = v.group_scroll + i;
        if (number >= all) break;
        const IndexGroup &group = v.groups[size_t(number)];
        const float top = y + step * float(i), cy = top + high / 2;
        const bool on = number == v.group, here = on && v.mode == IndexMode::Groups, hover = group.on && !here && b.zone(x, top, w, high, kIndexGroup + number);
        const ImU32 plate = here ? b.look.chosen : hover ? b.look.card_lit : b.orange ? group.on ? kDsRow : rgba(140, 62, 20) : group.on ? b.look.border : faded(b.look.border, 0.5f);
        b.box(x, top, w, high, plate, b.orange ? 0 : 6);
        if (on) b.frame(x, top, w, high, 3, here ? b.look.chosen_edge : b.orange ? kEmberSoft : b.look.accent, b.orange ? 0 : 6);
        const bool dot = group.fresh && group.on;
        const float pad = names ? 12.0f : 4.0f;
        b.say(x + pad, cy, names ? 18 : 21, here || (b.orange && group.on) ? IM_COL32_WHITE : !group.on ? b.look.off : b.look.ink, group.on ? group.name.c_str() : "?", w - 2 * pad - (names && dot ? 10 : 0), names ? 0 : 0.5f, Say::Bold);
        if (dot) sheet_dot(b, x + w - 10, names ? cy : top + 9, 4);
    }
    if (all > shown) b.scroll(x + w + 3, y, step * float(shown) - 4, v.group_scroll, shown, all);
}

// The player under the cursor.
void sheet_known_as(const Sheet &b, SDL_Renderer *renderer, const IndexView &v, float x, float y, float w, float h) {
    b.card(x, y, w, h, 10);
    const ImU32 ink = b.orange ? IM_COL32_WHITE : b.look.ink, strong = b.orange ? IM_COL32_WHITE : b.look.title, quiet = b.orange ? kEmberSoft : b.look.soft;
    if (v.chosen.known == IndexCell::Known::No) {
        const char *const text = !v.count ? ui::L("Nobody.") : v.tab == kIndexRivals ? ui::L("You have not played against them yet.") : ui::L("You have not met this player yet.");
        return void(b.say(x + 24, y + h / 2, 22, quiet, text, w - 48));
    }
    const TeamPlayer &p = v.chosen.who;
    if (b.orange) b.box(x, y, h, h, kEmberFace);
    else b.element_ground(x, y, h, h, p.element, 10, ImDrawFlags_RoundCornersLeft);
    b.picture(renderer, p, x + 2, y + 2, h - 4, h - 4);
    const float left = x + h + 18, end = x + w - 20, cy = y + 27;
    float at = left + b.say(left, cy, 27, strong, (v.full_name.empty() ? p.name : v.full_name).c_str(), 380, 0, Say::Bold) + 18;
    if (const char *const sign = sheet_element(p.element)) b.mark(sign, at + 12, cy, 25, kCard[p.element][b.theme == MenuTheme::VictoryLight ? 1 : 0], b.orange ? kEmber : b.look.border), at += 36;
    at += b.say(at, cy, 20, quiet, kit_position(p.position, true), 170, 0, Say::Bold) + 26;

    // How the player joins the club.
    const struct {
        const char *label;
        const std::string &text;
    } said[] = {{ui::L("Joins by:"), v.way}, {ui::L("Met at:"), v.place}, {ui::L("Capsule machine:"), v.machine}, {ui::L("Coin:"), v.coin}};
    float wide = 0;
    int parts = 0;
    for (const auto &[label, text] : said)
        if (!text.empty()) wide += b.wide(18, label) + 6 + b.wide(18, text.c_str(), Say::Bold) + 22, parts++;
    const bool under = wide > end - at + 22; // on a line of its own
    const float low = y + 55, size = 18 * std::min(1.0f, (end - left + 22) / std::max(wide, 1.0f));
    if (under) at = left;
    for (const auto &[label, text] : said) {
        if (text.empty()) continue;
        at += b.say(at, under ? low : cy, size, quiet, label, end - at) + 6;
        at += b.say(at, under ? low : cy, size, ink, text.c_str(), end - at, 0, Say::Bold) + 22;
    }
    const char *const about = v.chosen.known == IndexCell::Known::Whole ? v.about.c_str() : ui::L("Recruit this player to know more.");
    b.text(left, y + (under ? 68.0f : 50.0f), 20, 24, ink, on_one_line(about), end - left, under ? 1 : 2);
}

int themed_index_page(SDL_Renderer *renderer, const IndexView &v, const PageMouse &mouse) {
    Sheet b(mouse);
    b.ground(ui::L("Index"), "folder");
    if (!v.ready) return b.end(v.dark);
    char text[96];
    std::snprintf(text, sizeof text, ui::L("%d players out of %d"), v.seen, v.all);
    sheet_aside(b, text);

    // The tabs between the keys that turn them, the search on the right.
    constexpr float x = 44, right = 1236, tab = 190;
    const char *const tabs[kIndexTabs] = {ui::L("Players"), ui::L("Rival teams"), ui::L("By place")};
    b.key(C_L, x, 108);
    float at = x + 40;
    for (int i = 0; i < kIndexTabs; i++)
        if (v.tabs[i]) sheet_tab(b, at, 90, tab, 36, tabs[i], v.tab == i, true, kIndexTab + i), at += tab + 8;
    b.key(C_R, at + 6, 108);
    const bool typing = v.mode == IndexMode::Typing;
    sheet_search(b, v.search, typing, right - 330, 90, 330, 36);

    const bool club = v.tab == kIndexClub;
    constexpr float y = 142, end = 498;
    const float side = club ? 46 : 206;
    sheet_groups(b, v, x, y, side, end - y);
    const int columns = index_columns(v.tab), rows = (v.count + columns - 1) / columns;
    const float left = x + side + (club ? 16.0f : 24.0f), gap = 8, last = rows > kIndexRows ? right - 16 : right, cw = (last - left + gap) / float(columns);
    const float ch = std::min((end - y + gap) / float(std::clamp(rows, 1, kIndexRows)), std::clamp((end - y + gap) / kIndexRows, cw * 1.15f, cw * 1.6f)); // a team alone: larger, never a thin column
    for (int i = 0; i < columns * kIndexRows; i++) {
        const int number = v.scroll * columns + i;
        if (number >= v.count) break;
        sheet_cell(b, renderer, v.shown[i], left + cw * float(i % columns), y + ch * float(i / columns), cw - gap, ch - gap, number == v.line, v.mode != IndexMode::Groups, kIndexCell + i);
    }
    if (rows > kIndexRows) b.scroll(right - 8, y, end - y, v.scroll, kIndexRows, rows);
    sheet_known_as(b, renderer, v, x, b.orange ? 516 : 514, right - x, b.orange ? 104 : 112);

    if (typing) { // on the keyboard its key is a letter: Enter ends it
        if (active_ui_family() != UiFamily::Keyboard) b.action(C_A, ui::L("OK"), kTeamSearchEnd);
        return b.end(v.dark);
    }
    b.action(C_B, v.only_new || !v.search.empty() ? ui::L("Back") : ui::L("Leave"), kIndexBack);
    b.action(C_Y, v.only_new ? ui::L("Everyone") : ui::L("New ones only"), kIndexNew);
    b.action(C_X, ui::L("Search"), kTeamSearch);
    return b.end(v.dark);
}

} // namespace
} // namespace frontend::pause_menu
