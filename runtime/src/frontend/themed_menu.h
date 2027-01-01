// The field's menu in the looks of themes.h, over the same view and with the same areas as field_menu.h: the lists and the
// cursor are the game's, beside them the chosen line, large, and a note of who walks with the hero; the objective
// and the two points below. It covers the game's picture. The same layout as in the DS games' engine. Included by pause_menu.cpp
// only, after field_menu.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

void sheet_box(const Sheet &b, float x, float y, float w, float h, ImU32 ground, float round = 3) { // the arcade look's, with its light line
    b.box(x - 12, y - 14, w + 24, h + 28, kDsBlack, 8), b.box(x - 8, y - 10, w + 16, h + 20, kDsEdge, 6), b.box(x - 4, y - 6, w + 8, h + 12, ground, round);
}

// The lines of one list; `path` leads to it, `chosen` is its line, `last` says the cursor is in it.
void sheet_menu_list(const Sheet &b, const std::vector<MenuLine> &all, std::vector<int> path, int chosen, bool last, float x, float y, float w, float step) {
    const float h = step - 8, high = step * float(all.size()) - 8;
    b.zone(x - 12, y - 14, w + 24, high + 28, -1); // between two lines: nothing, not back
    if (b.orange) sheet_box(b, x, y, w, high, kDsBlack);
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

// The chosen line, large: its sign and its name.
void sheet_menu_sign(const Sheet &b, const MenuLine &line, float x, float y, float w, float h) {
    if (b.orange) sheet_box(b, x, y, w, h, b.look.row);
    else if (b.glass) b.card(x, y, w, h, 10);
    else b.box(x, y + 4, w, h, b.look.edge, 10), b.dl->AddRectFilledMultiColor(b.at(x, y), b.at(x + w, y + h), kBar[0], kBar[0], kBar[1], kBar[1]);
    b.mark(menu_icon(line.item), x + w / 2, y + h * 0.43f, std::min(w, h) * 0.52f, IM_COL32_WHITE, b.orange ? b.look.row : b.glass ? b.look.border : kBar[1]);
    b.say(x + 12, y + h - 40, 32, IM_COL32_WHITE, line.label.c_str(), w - 24, 0.5f, Say::Bold);
}

// The team of the wireless games, while its line is chosen.
void sheet_wireless(const Sheet &b, SDL_Renderer *renderer, const MenuTeam &team, float x, float y, float w, float h) {
    constexpr float side = 150;
    const float cx = x + w / 2;
    b.card(x, y, w, h, 10);
    const ImU32 ink = b.orange ? IM_COL32_WHITE : b.look.title, quiet = b.orange ? kEmberSoft : b.look.soft;
    if (!team.emblem.picture) sheet_band(b, cx - side / 2, y + 28, side, side, 9); // not chosen yet
    page_emblem(b.dl, renderer, team.emblem, b.at(cx, y + 28 + side / 2), side * b.s);
    b.say(x + 20, y + 216, 34, ink, team.name.c_str(), w - 40, 0.5f, Say::Bold);
    b.say(x + 20, y + 256, 24, quiet, team.title.c_str(), w - 40, 0.5f);
    const std::string level = std::string(ui::L("Level")) + " " + std::to_string(team.level), wins = std::string(ui::L("Wins")) + " " + std::to_string(team.wins);
    b.say(x + 20, y + 314, 26, ink, level.c_str(), w - 40, 0.5f, Say::Bold);
    b.say(x + 20, y + 354, 26, ink, wins.c_str(), w - 40, 0.5f, Say::Bold);
}

// The four who walk with the hero, as a note: no card, no frame, nothing that looks like a button.
void sheet_menu_walkers(const Sheet &b, SDL_Renderer *renderer, const FieldMenuView &v, float x, float y, float w) {
    const ImU32 ink = b.orange ? IM_COL32_WHITE : b.look.ink, quiet = b.orange ? kEmberSoft : b.look.soft;
    b.zone(x, y, w, 46 + 62 * 4, -1); // a click on them does nothing: not back
    b.say(x, y + 12, 22, quiet, ui::L("Walks with you"), w);
    b.box(x, y + 32, w, 2, b.orange ? kEmberLine : b.look.line);
    for (int i = 0; i < 4; i++) {
        const MenuWalker &who = v.walkers[i];
        if (!who.player.uid) continue;
        const float ry = y + 46 + 62 * float(i), cy = ry + 28;
        b.picture(renderer, who.player, x, ry, 56, 56);
        b.say(x + 72, cy, 24, ink, who.player.name.c_str(), 116, 0, Say::Bold);
        for (int k = 0; k < 2; k++) {
            const float end = x + w - 112 * float(1 - k);
            b.say(end - 74, cy, 20, quiet, k ? ui::L("TP") : ui::L("FP"), 36);
            b.say(end - 46, cy, 22, ink, std::to_string(k ? who.tp : who.fp).c_str(), 46, 1);
        }
    }
}

int themed_field_menu(SDL_Renderer *renderer, const FieldMenuView &v, const PageMouse &mouse) {
    Sheet b(mouse);
    kit_zone(ImVec2(0, 0), b.size, menu_area({})); // a click beside the lines goes back
    b.ground(ui::L("Menu"), "player");

    // The main list, then those of the chosen lines; a click on any of them is played on the game's.
    const float top = b.orange ? 104 : 112;
    constexpr float main_w = 368, second = 444, second_w = 376, third = 856, third_w = 388, tall = 400, room = 408;
    const float step = std::min(68.0f, room / float(std::max<size_t>(v.lines.size(), 1)));
    const int chosen = v.cursor.empty() ? -1 : v.cursor[0];
    sheet_menu_list(b, v.lines, {}, chosen, v.cursor.size() == 1, 44, top, main_w, step);
    const std::vector<MenuLine> *lines = &v.lines;
    std::vector<int> path;
    const MenuLine *last = nullptr;
    bool over = false, listed = false; // a third list; a second one
    float y = top;
    for (size_t level = 0; level < v.cursor.size(); level++) {
        const int at = v.cursor[level], next = level + 1 < v.cursor.size() ? v.cursor[level + 1] : -1;
        if (at < 0 || at >= int(lines->size())) break;
        last = &(*lines)[size_t(at)];
        if (last->lines.empty() || !last->available) break;
        path.push_back(at);
        const float high = std::min(68.0f, room / float(last->lines.size()));
        sheet_menu_list(b, last->lines, path, next, level + 2 == v.cursor.size(), level ? third : second, y, level ? third_w : second_w, high);
        listed = true, over = over || level;
        if (next < 0) break;
        y = std::min(y + high * float(next), top + 176); // the next one beside its line
        lines = &last->lines;
    }
    // Beside them: the team of the wireless games while its line is chosen, else the chosen line, large, where no list opens, and the four.
    if (v.team.shown) {
        sheet_wireless(b, renderer, v.team, third, top, third_w, tall);
        b.zone(third, top, third_w, tall, -1); // shows, opens nothing
    } else if (!over) {
        if (last && !listed) {
            sheet_menu_sign(b, *last, second, top, second_w, tall);
            b.zone(second, top, second_w, tall, last->available ? menu_area(v.cursor) : -1); // taken for a button: it is one
        }
        sheet_menu_walkers(b, renderer, v, third + 8, top, third_w - 8);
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
