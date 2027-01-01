// The field's menu in the looks of themes.h, over the same view and with the same areas as field_menu.h: the lists and the
// cursor are the game's, beside them the four who walk with the hero, the objective and the two points below. It covers the
// game's picture. The same layout as in the DS games' engine. Included by pause_menu.cpp only, after field_menu.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

void sheet_box(const Sheet &b, float x, float y, float w, float h, ImU32 ground, float round = 3) { // the arcade look's, with its light line
    b.box(x - 12, y - 14, w + 24, h + 28, kDsBlack, 8), b.box(x - 8, y - 10, w + 16, h + 20, kDsEdge, 6), b.box(x - 4, y - 6, w + 8, h + 12, ground, round);
}

// The lines of one list; `path` leads to it, `chosen` is its line, `last` says the cursor is in it. The third one has a
// ground of its own, over the players.
void sheet_menu_list(const Sheet &b, const std::vector<MenuLine> &all, std::vector<int> path, int chosen, bool last, float x, float y, float w, float step) {
    const float h = step - 8, high = step * float(all.size()) - 8;
    b.zone(x - 12, y - 14, w + 24, high + 28, -1); // between two lines: nothing, not back
    if (b.orange) sheet_box(b, x, y, w, high, kDsBlack);
    else if (path.size() > 1) b.panel(x - 12, y - 12, w + 24, high + 24);
    path.push_back(0);
    for (size_t i = 0; i < all.size(); i++) {
        const MenuLine &line = all[i];
        const float ry = y + step * float(i), cy = ry + h / 2 - (b.orange ? 2 : 0);
        path.back() = int(i);
        const bool hover = b.zone(x, ry, w, h, menu_area(path)), here = int(i) == chosen, on = here && last;
        b.row(x, ry, w, h, on, line.available, (hover || here) && line.available);
        if (on && !line.available) b.frame(x, ry, w, h, 3, b.orange ? b.look.chosen_edge : b.look.accent); // here, but the story has not given it
        const ImU32 ink = line.available ? b.row_ink(on, true) : on && !b.orange ? faded(b.look.on_ink, 0.65f) : b.look.off;
        const float side = std::min(h * 0.56f, 32.0f), tx = x + 16 + side + 14;
        b.mark(menu_icon(line.item), x + 18 + side / 2, cy, side, b.orange || on ? ink : line.available ? b.look.accent : b.look.off, b.row_cut(on));
        b.say(tx, cy, std::min(b.orange ? 29.0f : 28.0f, h * 0.62f), ink, line.label.c_str(), x + w - (line.lines.empty() ? 14 : 34) - tx, 0, Say::Bold);
        if (line.lines.empty()) continue;
        const ImVec2 at = b.at(x + w - 20, cy); // it opens a list
        const float r = 6 * b.s;
        b.dl->AddTriangleFilled(ImVec2(at.x - r * 0.6f, at.y - r), ImVec2(at.x + r * 0.8f, at.y), ImVec2(at.x - r * 0.6f, at.y + r), ink);
    }
}

// One of the four who walk with the hero.
void sheet_walker(const Sheet &b, SDL_Renderer *renderer, const MenuWalker &who, float x, float y, float w, float h) {
    const TeamPlayer &p = who.player;
    const float split = y + 236, in = b.orange ? 4 : 0;
    if (b.orange) {
        b.box(x - 4, y - 4, w + 8, h + 8, kEmberList), b.box(x, y, w, h, kEmberLine);
        b.box(x + 4, y + 4, w - 8, split - y - 4, kEmberFace), b.box(x + 4, split + 4, w - 8, y + h - split - 8, kEmber);
    } else {
        b.card(x, y, w, h, 10);
        if (p.uid) b.element_ground(x, y, w, split - y, p.element, 10, ImDrawFlags_RoundCornersTop);
    }
    if (!p.uid) return;
    b.picture(renderer, p, x + in, y + 44, w - 2 * in, split - y - 44);
    const ImU32 deep = kCard[std::clamp(p.element, 0, 4)][1], ink = b.orange ? IM_COL32_WHITE : b.look.title;
    if (const char *const sign = sheet_element(p.element)) {
        if (b.orange) b.box(x + 10, y + 10, 34, 34, IM_COL32_WHITE), b.box(x + 12, y + 12, 30, 30, deep);
        b.mark(sign, x + 27, y + 27, b.orange ? 22 : 30, IM_COL32_WHITE, deep);
    }
    b.say(x + 12, split + 26, b.orange ? 29 : 28, ink, p.name.c_str(), w - 24, 0, Say::Bold);
    if (const char *const place = kit_position(p.position, false); b.orange && *place) {
        const float pw = b.wide(18, place, Say::Bold) + 14;
        b.box(x + 12, split + 49, pw, 26, kPale), b.box(x + 15, split + 52, pw - 6, 20, kDsRowLine);
        b.say(x + 12, split + 62, 18, kPale, place, pw, 0.5f, Say::Bold);
    } else {
        b.say(x + 12, split + 62, 21, b.look.soft, place, 52, 0, Say::Bold);
    }
    char text[48];
    std::snprintf(text, sizeof text, "%s %d", ui::L("Lv."), p.level);
    b.say(x + 68, split + 62, b.orange ? 21 : 23, ink, text, w - 80, 1, Say::Bold);
    for (int k = 0; k < 2; k++) {
        const int now = k ? who.tp : who.fp, most = std::max(1, k ? who.tp_max : who.fp_max);
        const float gy = split + 98 + 44 * float(k);
        const ImU32 colour = k ? b.look.tp : b.look.fp;
        b.say(x + 12, gy, 22, colour, k ? ui::L("TP") : ui::L("FP"), 44, 0, Say::Bold);
        std::snprintf(text, sizeof text, "%d", now);
        b.say(x + 58, gy, 23, ink, text, w - 70, 1, Say::Bold);
        b.box(x + 12, gy + 15, w - 24, 9, b.orange ? kEmberDeep : b.look.track, b.orange ? 0 : 4);
        if (now > 0) b.box(x + 14, gy + 17, (w - 28) * std::min(float(now) / float(most), 1.0f), 5, colour, b.orange ? 0 : 2);
    }
}

// The team of the wireless games, in the place of the four while its line is chosen.
void sheet_wireless(const Sheet &b, SDL_Renderer *renderer, const MenuTeam &team, float x, float y, float w) {
    constexpr float h = 184, side = 136;
    b.card(x, y, w, h, 10);
    const ImU32 ink = b.orange ? IM_COL32_WHITE : b.look.title, quiet = b.orange ? kEmberSoft : b.look.soft;
    if (!team.emblem.picture) sheet_band(b, x + 24, y + 24, side, side, 9); // not chosen yet
    page_emblem(b.dl, renderer, team.emblem, b.at(x + 24 + side / 2, y + 24 + side / 2), side * b.s);
    const float left = x + 24 + side + 24, room = x + w - 20 - left;
    b.say(left, y + 42, 34, ink, team.name.c_str(), room, 0, Say::Bold);
    b.say(left, y + 84, 24, quiet, team.title.c_str(), room);
    const char *const names[2] = {ui::L("Level"), ui::L("Wins")};
    const int values[2] = {team.level, team.wins};
    for (int i = 0; i < 2; i++) {
        const float at = left + room / 2 * float(i), used = b.say(at, y + 138, 22, sheet_heading(b), names[i], room * 0.32f, 0, Say::Bold) + 10;
        b.say(at + used, y + 138, 30, ink, std::to_string(values[i]).c_str(), room / 2 - used - 8, 0, Say::Bold);
    }
}

int themed_field_menu(SDL_Renderer *renderer, const FieldMenuView &v, const PageMouse &mouse) {
    Sheet b(mouse);
    kit_zone(ImVec2(0, 0), b.size, menu_area({})); // a click beside the lines goes back
    b.ground(ui::L("Menu"), "player");

    // The four, or the team of the wireless games.
    constexpr float x = 640, w = 604, gap = 12, card = (w - 3 * gap) / 4;
    const float top = b.orange ? 104 : 112, box_top = b.orange ? 94 : 104;
    if (v.team.shown) sheet_wireless(b, renderer, v.team, x, box_top, w);
    else
        for (int i = 0; i < 4; i++) sheet_walker(b, renderer, v.walkers[i], x + float(i) * (card + gap), box_top, card, 424);

    // The main list, then those of the chosen lines; a click on any of them is played on the game's. The third one goes
    // over the four.
    const float tall = 408, step = std::min(68.0f, tall / float(std::max<size_t>(v.lines.size(), 1)));
    sheet_menu_list(b, v.lines, {}, v.cursor.empty() ? -1 : v.cursor[0], v.cursor.size() == 1, 44, top, 280, step);
    const std::vector<MenuLine> *lines = &v.lines;
    std::vector<int> path;
    const MenuLine *last = nullptr;
    float left = 354, y = top;
    for (size_t level = 0; level < v.cursor.size(); level++) {
        const int at = v.cursor[level], next = level + 1 < v.cursor.size() ? v.cursor[level + 1] : -1;
        if (at < 0 || at >= int(lines->size())) break;
        last = &(*lines)[size_t(at)];
        if (last->lines.empty() || !last->available) break;
        path.push_back(at);
        const float high = std::min(58.0f, tall / float(last->lines.size()));
        sheet_menu_list(b, last->lines, path, next, level + 2 == v.cursor.size(), left, y, 250, high);
        if (next < 0) break;
        left += 274, y = std::min(y + high * float(next), top + 176);
        lines = &last->lines;
    }
    if (v.cursor.size() == 1 && last && last->lines.empty()) { // nothing opens beside it: what it is, large
        constexpr float side = 250;
        if (b.orange) sheet_box(b, left, top, side, side, b.look.row);
        else if (b.glass) b.card(left, top, side, side, 10);
        else b.box(left, top + 4, side, side, b.look.edge, 10), b.dl->AddRectFilledMultiColor(b.at(left, top), b.at(left + side, top + side), kBar[0], kBar[0], kBar[1], kBar[1]);
        b.mark(menu_icon(last->item), left + side / 2, top + 106, 132, IM_COL32_WHITE, b.orange ? b.look.row : b.glass ? b.look.border : kBar[1]);
        b.say(left + 12, top + side - 34, 30, IM_COL32_WHITE, last->label.c_str(), side - 24, 0.5f, Say::Bold);
    }

    // Below: the objective, the two points.
    const float line_y = b.orange ? 556 : 560, line_h = b.orange ? 52 : 60, cy = line_y + line_h / 2;
    b.card(44, line_y, 1200, line_h, 9);
    const ImU32 name_ink = b.orange ? b.look.title : b.look.soft, ink = b.orange ? IM_COL32_WHITE : b.look.ink;
    float end = 1222;
    const uint32_t points[2] = {v.prestige, v.friendship};
    for (int i = 1; i >= 0; i--) {
        const std::string number = std::to_string(points[i]);
        const float nw = b.wide(24, number.c_str(), Say::Bold), lw = b.wide(24, v.points[i].c_str());
        b.say(end - nw, cy, 24, b.orange ? IM_COL32_WHITE : b.look.accent, number.c_str(), nw + 2, 0, Say::Bold);
        b.say(end - nw - 10 - lw, cy, 24, name_ink, v.points[i].c_str(), lw + 2);
        end -= nw + lw + 38;
    }
    if (!v.objective.empty()) {
        const float used = b.say(64, cy, 24, sheet_heading(b), ui::L("Objective"), 170, 0, Say::Bold) + 16;
        b.say(64 + used, cy, 24, ink, on_one_line(v.objective).c_str(), end - 64 - used);
    }
    b.action(C_B, ui::L("Back"), menu_area({}));
    if (last && last->available && !v.team.shown) b.action(C_A, ui::L("Open"), menu_area(v.cursor));
    return b.end(1 - v.light); // to black with the game: its own menu is under this one
}

} // namespace
} // namespace frontend::pause_menu
