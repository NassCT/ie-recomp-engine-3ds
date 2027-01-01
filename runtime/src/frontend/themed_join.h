// The new member in the looks of themes.h (game/join_view.h): who joins on the left, compared with the member under the
// cursor, the whole club on the right. The same layout as in the DS games' engine. Included by pause_menu.cpp only, after
// themed_lineup.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

void sheet_join_new(const Sheet &b, SDL_Renderer *renderer, const TeamView &s, float x, float y, float w, float h) {
    constexpr float head = 96, step = 32, high = 32;
    const ImU32 ink = b.orange ? IM_COL32_WHITE : b.look.title, quiet = b.orange ? kEmberSoft : b.look.soft;
    b.card(x, y, w, h, 10);
    const float after = sheet_head(b, renderer, s.chosen, x, y, w, head) + 14;
    b.say(after, y + head * 0.72f, 20, IM_COL32_WHITE, s.full_name.c_str(), x + w - 14 - after);
    char text[96];
    std::snprintf(text, sizeof text, ui::L("compared with %s"), s.carried_name.c_str());
    if (s.compared) b.say(x + 16, y + head + 18, 19, quiet, text, w - 32);
    const float column = (w - 52) / 2, top = y + head + 46;
    for (int i = 0; i < 9; i++) {
        const float cx = x + 16 + (column + 20) * float(i / 5), cy = top + step * float(i % 5);
        const int value = i < 7 ? s.stats[i] : i == 7 ? s.fp_max : s.tp_max, other = i < 7 ? s.other[i] : i == 7 ? s.other_fp : s.other_tp;
        b.say(cx, cy, 20, quiet, train_stat(i), column - 104, 0, Say::Bold);
        b.say(cx + column - 100, cy, 21, ink, std::to_string(value).c_str(), 44, 1, Say::Bold);
        if (s.compared) sheet_change(b, value - other, cx + column - 50, cy, 19, 50);
    }
    const float from = top + step * 5 - 6, each = (y + h - 10 - from) / 6;
    sheet_known(b, s, x + 12, from, w - 24, each, std::min(high, each - 2));
}

void sheet_join_place(const Sheet &b, SDL_Renderer *renderer, const TeamPlayer &p, float x, float y, float w, float h, bool chosen, bool free, int area) {
    constexpr float foot = 26;
    const bool hover = free && b.zone(x, y, w, h, area), orange = b.orange;
    const ImU32 ink = orange ? IM_COL32_WHITE : chosen ? b.look.on_ink : b.look.title;
    if (orange) b.box(x, y, w, h, kEmberLine), b.box(x + 2, y + 2, w - 4, h - foot - 2, p.uid ? kEmberFace : kEmberDeep), b.box(x + 2, y + h - foot, w - 4, foot - 2, chosen || hover ? b.look.chosen : b.look.row);
    else b.card(x, y, w, h, 7);
    if (!orange && (chosen || hover)) b.box(x, y, w, h, chosen ? b.look.chosen : b.look.card_lit, 7);
    const float cy = y + h - foot / 2 - (orange ? 1 : 0), high = h - foot - (orange ? 2 : 0);
    if (!p.uid) {
        const float cx = x + w / 2, my = y + high / 2, r = 20;
        const ImU32 plus = chosen && !orange ? b.look.on_ink : b.look.more;
        b.box(cx - r, my - 3.5f, 2 * r, 7, plus), b.box(cx - 3.5f, my - r, 7, 2 * r, plus);
        b.say(x + 4, cy, 18, ink, ui::L("Free place"), w - 8, 0.5f, Say::Bold);
    } else {
        const float side = std::min(w - 8, high - 2);
        const ImU32 deep = rgba(8, 14, 34, 0.78f);
        if (!orange) b.element_ground(x, y, w, high, p.element, 7, ImDrawFlags_RoundCornersTop);
        b.picture(renderer, p, x + (w - side) / 2, y + 2, side, side);
        if (p.locked) b.box(x, y, w, high, rgba(8, 14, 34, 0.6f), orange ? 0 : 7), b.mark("lock", x + w / 2, y + high / 2, 30, IM_COL32_WHITE, rgba(8, 14, 34));
        b.say(x + 4, cy, 18, p.locked && !chosen && !orange ? b.look.soft : ink, p.name.c_str(), w - 8, 0.5f, Say::Bold);
        const std::string level = std::to_string(p.level);
        const float lw = b.wide(17, level.c_str(), Say::Bold) + 10;
        b.box(x + w - lw - 2, y + 2, lw, 21, deep, 4), b.say(x + w - lw - 2, y + 12, 17, IM_COL32_WHITE, level.c_str(), lw, 0.5f, Say::Bold);
        const char *const where = kit_position(p.position, false);
        const float ww = b.wide(15, where, Say::Bold) + 8;
        b.box(x + 2, y + high - 19, ww, 19, deep, 4), b.say(x + 2, y + high - 10, 15, IM_COL32_WHITE, where, ww, 0.5f, Say::Bold);
    }
    if (chosen) b.frame(x - 3, y - 3, w + 6, h + 6, 4, b.look.chosen_edge, orange ? 0 : 9);
}

int themed_join_page(SDL_Renderer *renderer, const JoinView &v, const PageMouse &mouse) {
    Sheet b(mouse);
    b.ground(ui::L("New member"), "shirt");
    if (!v.ready) return b.end(v.dark);
    const bool free = v.question.empty();
    char text[32];
    std::snprintf(text, sizeof text, "%d/%d", v.members, v.most);
    sheet_aside(b, text);

    constexpr float x = 44, y = 94, h = 528, w = 480, left = x + w + 24, right = 1236;
    if (v.known) sheet_join_new(b, renderer, v.sheet, x, y, w, h);
    else b.card(x, y, w, h, 10);

    // The club.
    const int all = int(v.places.size()), rows = (all + kJoinColumns - 1) / kJoinColumns;
    b.say(left, y + 12, 24, v.room ? sheet_heading(b) : b.orange ? IM_COL32_WHITE : b.look.less, v.room ? ui::L("Your club") : ui::L("The club is full: choose who leaves"), right - left, 0, Say::Bold);
    constexpr float top = y + 36, foot = 46, gap = 10;
    const float cw = (right - left - (rows > kJoinRows ? 16 : 0) + gap) / kJoinColumns, ch = (y + h - foot - top) / kJoinRows;
    for (int i = v.first_row * kJoinColumns; i < std::min(all, (v.first_row + kJoinRows) * kJoinColumns); i++)
        sheet_join_place(b, renderer, v.places[size_t(i)], left + cw * float(i % kJoinColumns), top + ch * float(i / kJoinColumns - v.first_row), cw - gap, ch - gap, i == v.place, free, kJoinPlace + i);
    if (rows > kJoinRows) b.scroll(right - 8, top, y + h - foot - gap - top, v.first_row, kJoinRows, rows);

    // What the cursor is on.
    const TeamPlayer nobody, &here = v.place < all ? v.places[size_t(v.place)] : nobody;
    const std::string says = here.uid ? here.name + "  -  " + (here.locked ? ui::L("Cannot leave the club") : v.playing ? ui::L("Plays in your team") : ui::L("In the reserve")) : std::string(ui::L("There is room in the club: nobody has to leave."));
    sheet_band(b, left, y + h - foot + 4, right - left, foot - 4);
    b.say(left + 16, y + h - foot / 2 + 2, 21, here.locked ? b.look.less : b.orange ? IM_COL32_WHITE : b.look.ink, says.c_str(), right - left - 32, 0, Say::Bold);

    if (free) {
        if (v.can_refuse) b.action(C_B, ui::L("Refuse"), kJoinBack);
        b.action(C_A, here.uid ? ui::L("Replace this player") : ui::L("Add to the club"), kJoinOk, !here.locked);
        return b.end(v.dark);
    }
    b.action(C_B, ui::L("Back"), kJoinBack);
    b.question(v.question, 640, v.yes, {.yes = kJoinYes, .no = kJoinNo});
    return b.end(v.dark);
}

} // namespace
} // namespace frontend::pause_menu
