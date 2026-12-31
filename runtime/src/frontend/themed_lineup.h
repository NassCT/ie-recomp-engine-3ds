// The line-up in the looks of themes.h (game/lineup_view.h): the team, all the players in two columns beside it, and the
// sheet of the chosen one. Included by pause_menu.cpp only, after themed_transfer.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

// Needed by the story.
void sheet_key(const Sheet &b, float x, float cy, ImU32 col) { // 18 wide
    b.dl->AddCircle(b.at(x + 5, cy), 4 * b.s, col, 20, 2.5f * b.s);
    b.box(x + 9, cy - 1.5f, 9, 3, col), b.box(x + 12, cy, 2.5f, 5, col), b.box(x + 15.5f, cy, 2.5f, 5, col);
}

void sheet_lineup_player(const Sheet &b, SDL_Renderer *renderer, const LineupPlayer &p, float x, float y, float w, float h, bool on, bool hover) {
    const float cy = y + h / 2 - (b.orange ? 2 : 0), face = b.orange ? h - 4 : h;
    const bool dim = p.refuses && !p.held && (p.who.uid || p.taken);
    b.row(x, y, w, h, on, !dim || on, hover);
    if (p.held) b.frame(x, y, w, b.orange ? h - 4 : h, 3, kHeld, b.orange ? 0 : 4);
    if (!p.who.uid) {
        b.say(x + 46, cy, 20, on ? b.row_ink(on, true) : b.look.off, "-", 20);
        return;
    }
    const ImU32 ink = b.row_ink(on, !dim || on);
    sheet_face(b, renderer, p.who, x + 12, y, face, face, dim && !on ? 0.6f : 1);
    float end = x + w - 10;
    char level[16];
    std::snprintf(level, sizeof level, "%d", p.who.level);
    b.say(end - 28, cy, 18, ink, level, 28, 1, Say::Bold), end -= 34;
    b.say(end - 38, cy, 17, ink, kit_position(p.who.position, false), 38, 0.5f, Say::Bold), end -= 44;
    const ImU32 lit = on || dim ? ink : b.look.gold;
    if (p.taken || p.who.locked || p.star) b.mark(p.taken ? "check" : p.who.locked ? "lock" : "star", end - 8, cy, 16, lit, b.row_cut(on)), end -= 20;
    if (p.who.key) sheet_key(b, end - 18, cy, lit), end -= 22;
    if (p.who.walking) b.box(x + 46, y + face - 3, w - 60, 3, kWalks);
    b.say(x + 46, cy, 20, ink, p.who.name.c_str(), end - x - 48, 0, Say::Bold);
}

// Who the chosen player is, from top to bottom.
void sheet_lineup_chosen(const Sheet &b, SDL_Renderer *renderer, const TeamView &s, float x, float y, float w, float h) {
    constexpr float head = 88, step = 29, high = 30;
    const ImU32 ink = b.orange ? IM_COL32_WHITE : b.look.title, quiet = b.orange ? kEmberSoft : b.look.soft;
    b.card(x, y, w, h, 10);
    const float after = sheet_head(b, renderer, s.chosen, x, y, w, head) + 14;
    b.say(after, y + head * 0.72f, 19, IM_COL32_WHITE, s.full_name.c_str(), x + w - 14 - after);
    const float column = (w - 48) / 2, top = y + head + 24;
    for (int i = 0; i < 9; i++) {
        const float cx = x + 16 + (column + 16) * float(i / 5), cy = top + step * float(i % 5);
        const int value = i < 7 ? s.stats[i] : i == 7 ? s.fp_max : s.tp_max;
        b.say(cx, cy, 19, quiet, train_stat(i), column - 48, 0, Say::Bold);
        b.say(cx + column - 44, cy, 20, ink, std::to_string(value).c_str(), 44, 1, Say::Bold);
    }
    const float from = top + step * 5 - 6;
    const int rows = std::min(int(s.techniques.size()) + s.unknown, 6);
    sheet_known(b, s, x + 12, from, w - 24, high + 3, high);
    const float words = from + (high + 3) * float(rows) + 4, room = y + h - 10 - words;
    if (room > 24) b.lines(x + 16, words + room / 2, 19, 23, quiet, on_one_line(s.profile), w - 32, std::min(3, int(room / 23)));
}

int themed_lineup_page(SDL_Renderer *renderer, const LineupView &v, const PageMouse &mouse) {
    Sheet b(mouse);
    char text[160];
    std::snprintf(text, sizeof text, "%s : %s", v.title.c_str(), v.name.c_str());
    b.ground(text, "swap");
    if (!v.ready) return b.end(v.dark);

    constexpr float x = 44, y = 128, w = 262, gap = 12, wide = 14, step = 31, high = 28;
    const float row = b.orange ? step : high, bar = b.orange ? 95 : 107, px = x + w + gap + wide, sx = px + 2 * w + gap + wide;
    const bool chooses = v.free && !v.asks;
    b.say(x + 4, bar, 22, sheet_heading(b), ui::L("Team"), w - 8, 0, Say::Bold);
    // What the line under some of them, or their star, means.
    const bool walk = std::any_of(std::begin(v.team), std::end(v.team), [](const LineupPlayer &p) { return p.who.walking; });
    if (walk || v.copies) {
        const char *const walks = walk ? ui::L("walks with you") : v.main.c_str();
        const float lw = std::min(b.wide(18, walks, Say::Bold) + 1, 150.0f), lx = x + w - 6 - lw;
        if (walk) b.box(lx - 24, bar - 2, 18, 4, kWalks);
        else b.mark("star", lx - 14, bar, 17, b.look.gold, b.look.border);
        b.say(lx, bar, 18, b.orange ? IM_COL32_WHITE : b.look.soft, walks, lw, 0, Say::Bold);
    }
    sheet_list(b, x, y, w, step * kLineupRows);
    for (int i = 0; i < kLineupRows; i++) {
        const float ry = y + step * float(i);
        const bool hover = chooses && b.zone(x, ry, w, row, kLineupTeam + i);
        sheet_lineup_player(b, renderer, v.team[i], x, ry, w, row, !v.among && v.line == i, hover);
    }

    b.say(px + 4, bar, 22, sheet_heading(b), ui::L("Players"), w - 8, 0, Say::Bold);
    const float turn = px + 2 * w + gap - 170;
    std::snprintf(text, sizeof text, "%d / %d", v.first / kLineupShown + 1, (v.all + kLineupShown - 1) / kLineupShown);
    b.key(C_L, turn, bar), b.key(C_R, turn + 136, bar);
    b.say(turn + 40, bar, 21, b.orange ? IM_COL32_WHITE : b.look.title, text, 92, 0.5f, Say::Bold);
    if (chooses) b.zone(turn - 4, bar - 18, 84, 36, kLineupBefore), b.zone(turn + 84, bar - 18, 90, 36, kLineupAfter);
    for (int c = 0; c < 2; c++) sheet_list(b, px + (w + gap) * float(c), y, w, step * kLineupRows);
    for (int i = 0; i < int(v.players.size()); i++) {
        const float rx = px + (w + gap) * float(i / kLineupRows), ry = y + step * float(i % kLineupRows);
        const bool hover = chooses && b.zone(rx, ry, w, row, kLineupPlayer + v.first + i);
        sheet_lineup_player(b, renderer, v.players[size_t(i)], rx, ry, w, row, v.among && v.line == v.first + i, hover);
    }

    const float sy = 94, sw = 1244 - sx, sh = y + step * kLineupRows - 3 - sy;
    if (v.known) sheet_lineup_chosen(b, renderer, v.sheet, sx, sy, sw, sh);
    else b.card(sx, sy, sw, sh, 10);

    const LineupPlayer &chosen = v.among ? v.players[size_t(v.line - v.first)] : v.team[v.line];
    b.action(C_B, v.holds || v.asks ? ui::L("Cancel") : ui::L("Leave"), kLineupBack, v.free);
    if (v.copies && !v.holds && !v.asks) b.action(C_Y, ui::L("Copy the main team"), kLineupCopy, v.free);
    b.action(C_A, v.asks ? ui::L("OK") : v.holds ? ui::L("Put here") : ui::L("Swap"), kLineupOk, v.free && (v.asks || !chosen.refuses));
    if (v.asks) b.question(ui::L("Replace this team with the main one?"), 640, v.yes, {.yes = kLineupYes, .no = kLineupNo});
    return b.end(v.dark);
}

} // namespace
} // namespace frontend::pause_menu
