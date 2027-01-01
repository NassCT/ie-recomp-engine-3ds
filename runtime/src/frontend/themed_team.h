// The "Players" page in the looks of themes.h, over the same view and with the same areas as team_page.h: the team in a
// list, the reserve beside it, everything about the chosen player on a card. The same layout as in the DS games' engine;
// what this game has more, the shirts' numbers and who walks with the hero, opens over it. Included by pause_menu.cpp only,
// after themed_techniques.h and team_page.h, whose drag it uses.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

constexpr ImU32 kAsh = rgba(112, 84, 80), kAshCell = rgba(92, 66, 64), kAshDeep = rgba(48, 32, 32), kAshInk = rgba(236, 208, 198); // the reserve, of the arcade look
constexpr ImU32 kWalks = rgba(58, 208, 255), kHeld = rgba(255, 211, 77);

ImU32 sheet_reserve(const Sheet &b) { // the reserve's colour, of the others
    return b.theme == MenuTheme::VictoryLight ? rgba(110, 84, 196) : rgba(164, 144, 240);
}

// What a place shows beside the player: the level, what the reserve is sorted by, or what the team wins or loses there.
struct SheetNumber {
    char text[16] = "";
    int sign = 0; // of a gain
};
SheetNumber sheet_number(const TeamView &v, const TeamPlayer &p, int place) {
    SheetNumber out;
    if (p.rated && v.carried != place) out.sign = (p.gain > 0) - (p.gain < 0), std::snprintf(out.text, sizeof out.text, p.gain ? "%+d" : "=", p.gain);
    else std::snprintf(out.text, sizeof out.text, "%d", place >= kTeamPlayers && v.sort >= kTeamByFp ? p.value : p.level);
    return out;
}

// The marks of a place: chosen, carried, under the mouse, new there in a line-up, changed a moment ago.
void sheet_place_marks(const Sheet &b, const TeamView &v, const TeamPlayer &p, int place, float x, float y, float w, float h, bool hover, float round) {
    if (place < 0) return;
    const bool chosen = v.place == place, carried = v.carried == place;
    if (p.arriving) b.frame(x, y, w, h, 4, b.look.more, round);
    if (carried) b.frame(x, y, w, h, 4, kHeld, round);
    else if (chosen) b.frame(x, y, w, h, 4, b.look.chosen_edge, round);
    else if (hover && v.dragged && !p.refuses) b.frame(x, y, w, h, 4, rgba(132, 224, 248), round);
    if (v.fresh > 0 && (v.swapped[0] == place || v.swapped[1] == place)) b.box(x, y, w, h, rgba(255, 255, 255, 0.75f * v.fresh), round);
}

// The place in letters on the console's yellow plate.
void sheet_tag(const Sheet &b, float x, float cy, int position, ImU32 ink, ImU32 ground) {
    b.box(x, cy - 12, 42, 24, ink), b.box(x + 2, cy - 10, 38, 20, ground);
    b.say(x + 3, cy, 17, ink, kit_position(position, false), 36, 0.5f, Say::Bold);
}

// A line of the arcade look. `kind`: 0 on the pitch, 1 on the bench, 2 in the reserve.
void sheet_line_place(const Sheet &b, SDL_Renderer *renderer, const TeamView &v, const TeamPlayer &p, int place, float x, float y, float w, int kind, bool free) {
    constexpr ImU32 kRow[3] = {rgba(222, 82, 0), rgba(160, 56, 10), kAsh}, kCell[3] = {rgba(198, 66, 0), rgba(134, 44, 8), kAshCell};
    constexpr float h = 46, face = 88, number = 42;
    const ImU32 line = kind == 2 ? kAshDeep : b.look.line;
    const bool hover = place >= 0 && team_touch(p, place, b.at(x, y), b.at(x + w, y + h), free);
    b.box(x, y, w, h, line);
    b.box(x, y, face, h - 4, kCell[kind]), b.box(x + face + 4, y, w - face - number - 8, h - 4, kRow[kind]), b.box(x + w - number, y, number, h - 4, kCell[kind]);
    if (hover) b.box(x, y, w, h - 4, rgba(255, 255, 255, 0.16f));
    if (p.uid) {
        const float cy = y + 21, name = x + face + 11, end = x + w - number - 8;
        sheet_tag(b, x + 3, cy, p.position, kind == 2 ? kAshInk : kPale, kind == 2 ? kAshDeep : line);
        b.picture(renderer, p, x + 46, y, 42, 42);
        b.say(name, cy, 24, IM_COL32_WHITE, p.name.c_str(), end - name, 0, Say::Bold);
        if (p.captain || p.locked) b.box(x + face - 18, y, 18, 18, kSun);
        if (p.captain) b.say(x + face - 18, y + 9, 16, kNight, "C", 18, 0.5f, Say::Bold);
        else if (p.locked) b.mark("lock", x + face - 9, y + 9, 13, kNight, kSun);
        const SheetNumber n = sheet_number(v, p, place);
        if (n.sign) b.box(x + w - number, y, number, h - 4, n.sign > 0 ? rgba(24, 132, 58) : rgba(140, 16, 24));
        b.say(x + w - number + 2, cy, 23, IM_COL32_WHITE, n.text, number - 4, 0.5f, Say::Bold);
        if (p.walking) b.box(x, y + h - 8, face, 4, kWalks);
        if (p.refuses || (v.carried == place && place >= 0)) b.box(x, y, w, h - 4, rgba(16, 24, 32, 0.55f));
    }
    sheet_place_marks(b, v, p, place, x, y - 4, w, h + 4, hover, 0);
}

// A card of the other looks.
constexpr float kSheetCardW = 112, kSheetCardH = 108;
void sheet_card_place(const Sheet &b, SDL_Renderer *renderer, const TeamView &v, const TeamPlayer &p, int place, float x, float y, bool bench, bool free) {
    constexpr float w = kSheetCardW, h = kSheetCardH;
    const bool hover = place >= 0 && team_touch(p, place, b.at(x, y), b.at(x + w, y + h), free), light = b.theme == MenuTheme::VictoryLight;
    if (!p.uid) {
        b.box(x, y, w, h, light ? rgba(214, 223, 233, 0.75f) : rgba(4, 11, 32, 0.45f), 8), b.frame(x, y, w, h, 2, b.look.line, 8);
        return sheet_place_marks(b, v, p, place, x - 4, y - 4, w + 8, h + 8, hover, 12);
    }
    b.box(x, y + 3, w, h, b.look.edge, 9), b.box(x, y, w, h, b.look.border, 9);
    b.element_ground(x + 3, y + 3, w - 6, h - 6, p.element, 6);
    b.picture(renderer, p, x + 15, y + 3, 82, 78);
    if (hover) b.box(x + 3, y + 3, w - 6, h - 6, rgba(255, 255, 255, 0.2f), 6);
    b.dl->AddRectFilled(b.at(x + 3, y + h - 30), b.at(x + w - 3, y + h - 3), rgba(13, 27, 48, 0.87f), b.corner(6) * b.s, ImDrawFlags_RoundCornersBottom);
    if (const char *const sign = sheet_element(p.element)) b.mark(sign, x + 15, y + h - 16, 16, IM_COL32_WHITE, kNight);
    b.say(x + 26, y + h - 16, 19, IM_COL32_WHITE, p.name.c_str(), w - 32, 0, Say::Bold);
    const SheetNumber n = sheet_number(v, p, place);
    const float nw = b.wide(21, n.text, Say::Bold) + 10;
    b.box(x + 3, y + 3, nw, 25, !n.sign ? rgba(13, 27, 48, 0.8f) : n.sign > 0 ? rgba(20, 130, 60) : rgba(196, 40, 34), 5);
    b.say(x + 3, y + 15, 21, IM_COL32_WHITE, n.text, nw, 0.5f, Say::Bold);
    const char *const where = kit_position(p.position, false);
    const float pw = b.wide(17, where, Say::Bold) + 9;
    b.box(x + w - 3 - pw, y + 3, pw, 22, bench ? kSun : rgba(13, 27, 48, 0.8f), 5);
    b.say(x + w - 3 - pw, y + 14, 17, bench ? kNight : IM_COL32_WHITE, where, pw, 0.5f, Say::Bold);
    if (p.captain) b.box(x + w - 25, y + 29, 20, 20, kSun, 10), b.say(x + w - 25, y + 39, 16, kNight, "C", 20, 0.5f, Say::Bold);
    else if (p.locked) b.box(x + w - 25, y + 29, 20, 20, kSun, 10), b.mark("lock", x + w - 15, y + 39, 14, kNight, kSun);
    if (p.walking) b.box(x + 3, y + h - 6, w - 6, 3, kWalks);
    if (p.refuses || (v.carried == place && place >= 0)) b.box(x, y, w, h, light ? rgba(236, 241, 247, 0.62f) : rgba(6, 14, 40, 0.62f), 9);
    sheet_place_marks(b, v, p, place, x - 4, y - 4, w + 8, h + 8, hover, 12);
}

// What the chosen player has more than the carried one, or less.
void sheet_change(const Sheet &b, int more, float x, float cy, float css, float room) {
    char text[16];
    std::snprintf(text, sizeof text, more ? "%+d" : "=", more);
    b.say(x, cy, css, !more ? b.look.soft : more > 0 ? b.look.more : b.look.less, text, room, 0, Say::Bold);
}

// The six techniques, or what is still to learn.
void sheet_known(const Sheet &b, const TeamView &v, float x, float y, float w, float step, float high) {
    const int lines = std::min(int(v.techniques.size()) + v.unknown, 6);
    const bool two = high > 40; // the cost under the name
    for (int i = 0; i < lines; i++) {
        const float ty = y + step * float(i), cy = ty + high / 2, tx = x + (two ? 46 : 42);
        if (!b.orange) b.box(x, ty, w, high, b.look.tile, 6);
        else if (i % 2 == 0) b.box(x, ty, w, high, kEmberBand);
        if (i >= int(v.techniques.size())) {
            b.say(tx, cy, 19, b.look.off, ui::L("To learn"), w - (tx - x) - 8, 0, Say::Bold);
            continue;
        }
        const TeamTechnique &t = v.techniques[size_t(i)];
        const int kind = std::clamp(t.kind, 0, 5);
        const ImU32 ink = b.orange ? IM_COL32_WHITE : b.look.ink;
        const float side = two ? 34 : 25, right = x + w - 10;
        b.box(x + 6, cy - side / 2, side, side, kKindGround[kind], b.orange ? 0 : 5);
        b.mark(kTeamKindIcons[kind], x + 6 + side / 2, cy, side * 0.72f, IM_COL32_WHITE, kKindGround[kind]);
        if (two) {
            sheet_technique(b, t, 1, tx, ty + 15, right, ink, b.look.soft);
            float at = tx;
            if (const char *const sign = sheet_element(t.element)) {
                b.mark(sign, at + 9, ty + 36, 17, kCard[t.element][b.theme == MenuTheme::VictoryLight ? 1 : 0], b.look.tile), at += 24;
            }
            char cost[24];
            std::snprintf(cost, sizeof cost, "%s %d", ui::L("TP"), t.cost);
            if (t.kind != 5 && t.cost > 0) at += b.say(at, ty + 36, 18, b.look.soft, cost, 80, 0, Say::Bold) + 12;
            b.say(at, ty + 36, 18, b.look.gold, t.grown.c_str(), right - at, 0, Say::Bold);
        } else {
            float end = sheet_cost(b, t, right, cy, b.look.tp, b.look.tp);
            if (!t.grown.empty()) {
                const float gw = std::min(b.wide(18, t.grown.c_str(), Say::Bold) + 1, 46.0f);
                b.say(end - gw, cy, 18, b.look.gold, t.grown.c_str(), gw, 0, Say::Bold), end -= gw + 8;
            }
            sheet_technique(b, t, 1, tx, cy, end, ink, b.look.soft);
        }
    }
}

// Everything about the chosen player, of the arcade look.
void sheet_player_lines(const Sheet &b, SDL_Renderer *renderer, const TeamView &v) {
    constexpr float x = 852, y = 96, w = 388, h = 520;
    b.card(x, y, w, h, 0);
    const TeamPlayer &p = v.chosen;
    if (!p.uid) return;
    b.box(x, y, 136, 136, kEmberLine), b.box(x, y, 132, 132, kEmberFace);
    b.picture(renderer, p, x, y, 132, 132);
    const float left = x + 148, room = x + w - 12 - left;
    char text[96];
    b.say(left, y + 20, 27, IM_COL32_WHITE, (v.full_name.empty() ? p.name : v.full_name).c_str(), room, 0, Say::Bold);
    sheet_tag(b, left, y + 53, p.position, kPale, kDsRowLine);
    if (const char *const sign = sheet_element(p.element)) {
        const ImU32 deep = kCard[p.element][1];
        b.box(left + 56, y + 40, 26, 26, deep), b.frame(left + 56, y + 40, 26, 26, 2, IM_COL32_WHITE), b.mark(sign, left + 69, y + 53, 18, IM_COL32_WHITE, deep);
        b.say(left + 90, y + 53, 21, b.look.soft, team_element(p.element), room - 90, 0, Say::Bold);
    }
    std::snprintf(text, sizeof text, "%s %d", ui::L("Lv."), p.level);
    b.say(left, y + 84, 22, IM_COL32_WHITE, text, 100, 0, Say::Bold);
    if (v.number > 0) std::snprintf(text, sizeof text, ui::L("No. %d"), v.number), b.say(left + 110, y + 84, 21, b.look.soft, text, room - 110, 0, Say::Bold);
    for (int i = 0; i < 2; i++) {
        const float gx = left + float(i) * 116, used = b.say(gx, y + 111, 20, i ? b.look.tp : b.look.fp, i ? ui::L("TP") : ui::L("FP"), 34, 0, Say::Bold) + 6;
        const int most = i ? v.tp_max : v.fp_max;
        std::snprintf(text, sizeof text, "%d", most);
        const float at = gx + used + b.say(gx + used, y + 111, 21, IM_COL32_WHITE, text, 44, 0, Say::Bold) + 4;
        if (v.compared) sheet_change(b, most - (i ? v.other_tp : v.other_fp), at, y + 111, 18, gx + 112 - at);
        b.box(gx, y + 124, 104, 8, kEmberDeep);
        b.box(gx + 2, y + 126, 100 * std::clamp(float(i ? v.tp : v.fp) / float(std::max(1, most)), 0.0f, 1.0f), 4, i ? b.look.tp : b.look.fp);
    }
    const float top = y + 144, step = 26;
    for (int i = 0; i < 7; i++) {
        const float cy = top + step * float(i) + step / 2;
        if (i % 2 == 0) b.box(x + 6, cy - step / 2, w - 12, step, kEmberBand);
        b.say(x + 16, cy, 20, b.look.soft, kit_stat(i), 158, 0, Say::Bold);
        std::snprintf(text, sizeof text, "%d", v.stats[i]);
        b.say(x + 178, cy, 21, IM_COL32_WHITE, text, 44, 1, Say::Bold);
        if (v.compared) {
            sheet_change(b, v.stats[i] - v.other[i], x + 236, cy, 21, 60);
            continue;
        }
        b.box(x + 236, cy - 6, 138, 12, kEmberDeep);
        b.box(x + 238, cy - 4, 134 * std::clamp(float(v.stats[i]) / 99, 0.02f, 1.0f), 8, rgba(247, 165, 16));
    }
    sheet_known(b, v, x + 6, top + step * 7 + 8, w - 12, 31, 31);
}

// The seven stats around a centre, the carried player's under the chosen one's.
void sheet_radar(const Sheet &b, const TeamView &v, float cx, float cy, float r) {
    const auto corner = [&](int i, float from) {
        const float a = -IM_PI / 2 + float(i) * 2 * IM_PI / 7;
        return ImVec2(b.ox + (cx + from * std::cos(a)) * b.s, b.oy + (cy + from * std::sin(a)) * b.s);
    };
    ImVec2 at[7];
    const auto ring = [&](float from) {
        for (int i = 0; i < 7; i++) at[i] = corner(i, from);
    };
    ring(r);
    b.dl->AddConvexPolyFilled(at, 7, b.look.tile);
    for (const float part : {1.0f, 0.75f, 0.5f, 0.25f}) ring(r * part), b.dl->AddPolyline(at, 7, b.look.line, ImDrawFlags_Closed, 1.5f * b.s);
    for (int i = 0; i < 7; i++) b.dl->AddLine(corner(i, 0), corner(i, r), b.look.line, b.s);
    int most = 40; // the scale: the best of the stats seen, at least this
    for (int i = 0; i < 7; i++) most = std::max({most, v.stats[i], v.compared ? v.other[i] : 0});
    const auto shape = [&](const int(&stats)[7], ImU32 col) {
        for (int i = 0; i < 7; i++) at[i] = corner(i, r * std::clamp(float(stats[i]) / float(most), 0.04f, 1.0f));
        b.dl->AddConcavePolyFilled(at, 7, faded(col, 0.45f));
        b.dl->AddPolyline(at, 7, col, ImDrawFlags_Closed, 3 * b.s);
    };
    if (v.compared) shape(v.other, rgba(240, 130, 20));
    shape(v.stats, b.look.accent);
    char text[32];
    for (int i = 0; i < 7; i++) {
        const float a = -IM_PI / 2 + float(i) * 2 * IM_PI / 7, dx = std::cos(a), room = 92;
        const float x = cx + (r + 11) * dx, y = cy + (r + 12) * std::sin(a) + (i == 0 ? -26.0f : i == 3 || i == 4 ? 8.0f : -8.0f);
        const float left = i == 0 ? x - room / 2 : dx > 0 ? x : x - room, align = i == 0 ? 0.5f : dx > 0 ? 0.0f : 1.0f;
        b.say(left, y, 17, b.look.soft, kit_stat(i), room, align, Say::Bold);
        const int more = v.stats[i] - v.other[i];
        if (v.compared) std::snprintf(text, sizeof text, more ? "%d (%+d)" : "%d (=)", v.stats[i], more);
        else std::snprintf(text, sizeof text, "%d", v.stats[i]);
        b.say(left, y + 20, 22, !v.compared || !more ? b.look.title : more > 0 ? b.look.more : b.look.less, text, room, align, Say::Bold);
    }
}

// The same of the others: their card.
void sheet_player_card(const Sheet &b, SDL_Renderer *renderer, const TeamView &v, const std::string &words) {
    constexpr float x = 712, y = 92, w = 532, h = 540, head = 104;
    b.card(x, y, w, h, 10);
    const TeamPlayer &p = v.chosen;
    if (!p.uid) return;
    b.element_ground(x, y, w, head, p.element, 10, ImDrawFlags_RoundCornersTop);
    b.picture(renderer, p, x + 10, y + 2, 102, 102);
    char text[96];
    std::snprintf(text, sizeof text, "%s %d", ui::L("Lv."), p.level);
    const float level = b.wide(26, text, Say::Bold) + 1, left = x + 128;
    b.say(x + w - 18 - level, y + 34, 26, IM_COL32_WHITE, text, level, 0, Say::Bold);
    b.say(left, y + 34, 31, IM_COL32_WHITE, (v.full_name.empty() ? p.name : v.full_name).c_str(), x + w - 30 - level - left, 0, Say::Bold);
    float at = left;
    if (const char *const sign = sheet_element(p.element)) {
        b.mark(sign, at + 12, y + 74, 25, IM_COL32_WHITE, kCard[p.element][1]);
        at += 32 + b.say(at + 32, y + 74, 21, IM_COL32_WHITE, team_element(p.element), 90, 0, Say::Bold) + 14;
    }
    const char *const where = kit_position(p.position, true);
    const float pw = std::min(b.wide(20, where, Say::Bold) + 20, 170.0f);
    b.box(at, y + 60, pw, 29, rgba(13, 27, 48, 0.67f), 5), b.say(at + 6, y + 74, 20, IM_COL32_WHITE, where, pw - 12, 0.5f, Say::Bold);
    at += pw + 14;
    if (v.number > 0) std::snprintf(text, sizeof text, ui::L("No. %d"), v.number), b.say(at, y + 74, 21, IM_COL32_WHITE, text, x + w - 18 - at, 0, Say::Bold);
    for (int i = 0; i < 2; i++) {
        const float gx = x + 20 + float(i) * 146, gy = y + head + 22, used = b.say(gx, gy, 21, i ? b.look.tp : b.look.fp, i ? ui::L("TP") : ui::L("FP"), 40, 0, Say::Bold) + 7;
        const int most = i ? v.tp_max : v.fp_max;
        std::snprintf(text, sizeof text, "%d/%d", i ? v.tp : v.fp, most);
        const float shown = used + b.say(gx + used, gy, 21, b.look.title, text, 92, 0, Say::Bold) + 6;
        if (v.compared) sheet_change(b, most - (i ? v.other_tp : v.other_fp), gx + shown, gy, 18, 140 - shown);
    }
    sheet_radar(b, v, x + 158, y + 286, 58);
    sheet_known(b, v, x + 314, y + head + 10, w - 328, 53, 48);
    b.box(x + 20, y + 440, w - 40, 2, b.look.line);
    b.lines(x + 20, y + 490, 20, 25, b.look.ink, words, w - 40, 3);
}

// What sorts and filters, over the team: the reserve changes as the choices do.
void sheet_arrange(const Sheet &b, const TeamView &v) {
    constexpr float x = 40, y = 92, w = 540, h = 472, cell = 122, gap = 8, high = 36, step = cell + gap;
    b.panel(x, y, w, h);
    float at = y + 12;
    const auto title = [&](const char *text) { b.say(x + 14, at + 14, 23, b.look.title, text, w - 28, 0, Say::Bold), at += 34; };
    const auto chip = [&](int i, float cx, float cw, const char *label, bool on, int element) {
        const bool hover = b.zone(cx, at, cw, high, kTeamArrangeItem + i);
        const float round = b.orange ? 0 : 6;
        b.box(cx, at, cw, high, on ? b.look.chosen : hover ? b.look.cell : b.look.row, round);
        if (v.line == i) b.frame(cx - 3, at - 3, cw + 6, high + 6, 3, b.look.chosen_edge, round + 2);
        const char *const sign = sheet_element(element);
        if (sign) b.mark(sign, cx + 18, at + high / 2, 20, on ? b.look.on_ink : b.look.ink, on ? b.look.chosen : b.look.row);
        const bool arrow = i && i < kTeamSorts && on;
        const float from = sign ? 34.0f : 6.0f;
        b.say(cx + from, at + high / 2, 20, on ? b.look.on_ink : b.look.ink, label, cw - from - 6 - (arrow ? 12 : 0), 0.5f, Say::Bold);
        if (arrow) team_arrow(b.dl, b.at(cx + cw - 11, 0).x, b.at(0, at + high / 2).y, team_up(v), b.look.on_ink);
    };
    const auto chips = [&](int first, int count, auto &&label, auto &&on, bool elements) {
        for (int i = 0; i < count; i++) {
            chip(first + i, x + 14 + float(i % 4) * step, cell, label(i), on(i), elements ? i + 1 : 0);
            if (i % 4 == 3 || i == count - 1) at += high + gap;
        }
        at += 5;
    };
    title(ui::L("Sort the reserve"));
    chips(0, kTeamSorts, team_sort, [&](int i) { return v.sort == i; }, false);
    title(ui::L("Position"));
    chips(kTeamArrangePosition, 4, [](int i) { return kit_position(i + 1, false); }, [&](int i) { return v.position == i + 1; }, false);
    title(ui::L("Element"));
    chips(kTeamArrangeElement, 4, [](int i) { return team_element(i + 1); }, [&](int i) { return v.element_shown == i + 1; }, true);
    chip(kTeamArrangeAll, x + 14, 2 * cell + gap, ui::L("Show everyone"), false, 0);
}

// The line-ups, beside the team: its list shows the one under the marker.
void sheet_lineups(const Sheet &b, const TeamView &v) {
    constexpr float x = 588, y = 96, w = 656, h = 326, half = 310, high = 50;
    b.panel(x, y, w, h);
    const float second = x + w - 14 - half;
    b.say(x + 16, y + 26, 23, b.look.title, ui::L("Best team"), half - 10, 0, Say::Bold), b.say(second + 2, y + 26, 23, b.look.title, ui::L("Your line-ups"), half - 10, 0, Say::Bold);
    const char *const kinds[3] = {ui::L("Balanced"), ui::L("Attack first"), ui::L("Defense first")};
    static ImVec2 mouse; // the marker follows it only when it moves: the arrows may have gone elsewhere
    const bool moved = g_kit.mouse.inside && (mouse.x != g_kit.mouse.x || mouse.y != g_kit.mouse.y);
    if (g_kit.mouse.inside) mouse = ImVec2(g_kit.mouse.x, g_kit.mouse.y);
    for (int i = 0; i < kTeamLineups; i++) {
        const bool kept = i >= kTeamKept && i < kTeamUndo, here = v.line == i, on = v.lineups[i].on || kept;
        const float rx = kept ? second : x + 14, ry = y + 48 + 57 * float(i == kTeamUndo ? 3 : i % 3), save = kept ? 134.0f : 0, rw = half - save;
        const bool over = b.over(rx, ry, rw, high);
        if (over && !here && g_kit.clicked < 0 && moved) g_kit.clicked = kTeamLineupOver + i;
        b.row(rx, ry, rw, high, here, on, over, true);
        char text[96];
        if (kept) std::snprintf(text, sizeof text, ui::L("Line-up %d"), i - kTeamKept + 1);
        const char *const label = kept ? text : i == kTeamUndo ? ui::L("As it was before") : kinds[i];
        const float cy = ry + high / 2 - (b.orange ? 2 : 0), room = rw - 40;
        if (kept) {
            b.say(rx + 22, cy - 10, 20, b.row_ink(here, true), label, room, 0, Say::Bold);
            b.say(rx + 22, cy + 11, 17, here ? b.look.on_ink : b.look.soft, v.lineups[i].on ? v.lineups[i].formation.c_str() : ui::L("Empty"), room);
            const float bx = rx + rw + 6;
            const bool saves = b.zone(bx, ry + 5, save - 6, high - 10, kTeamLineupSave + i - kTeamKept);
            b.box(bx, ry + 5, save - 6, high - 10, saves ? b.look.chosen : b.look.cell, b.orange ? 0 : 6);
            b.say(bx + 5, ry + high / 2, 19, saves ? b.look.on_ink : b.look.ink, v.lineups[i].on ? ui::L("Replace") : ui::L("Save"), save - 16, 0.5f, Say::Bold);
        } else {
            b.say(rx + 22, cy, 21, b.row_ink(here, on), label, room, 0, Say::Bold);
        }
        if (over && g_kit.mouse.clicked) g_kit.clicked = kTeamLineup + i;
    }
    char text[128];
    if (v.missing) std::snprintf(text, sizeof text, ui::L("Players who cannot take their place: %d"), v.missing), b.lines(second + 2, y + 246, 18, 22, b.look.less, text, half - 4, 2);
    b.say(x + 16, y + h - 22, 18, b.look.soft, ui::L("These numbers are our own reckoning, not the game's."), w - 32);
}

// The shirts' numbers, with who wears each.
void sheet_wear(const Sheet &b, SDL_Renderer *renderer, const TeamView &v, float x, float y) {
    constexpr int kRows = kTeamNumbers / kTeamNumberColumns;
    constexpr float w = 98, h = 82, gap = 8;
    const float all_w = (w + gap) * kTeamNumberColumns - gap + 32, all_h = (h + gap) * float(kRows) - gap + 68;
    b.panel(x, y, all_w, all_h);
    b.say(x + 16, y + 28, 24, b.look.title, ui::L("Which number?"), all_w - 32, 0, Say::Bold);
    for (int i = 0; i < kTeamNumbers; i++) {
        const float cx = x + 16 + (w + gap) * float(i % kTeamNumberColumns), cy = y + 52 + (h + gap) * float(i / kTeamNumberColumns);
        const bool hover = b.zone(cx, cy, w, h, kTeamWear + i), here = v.line == i;
        const float round = b.orange ? 0 : 7;
        b.box(cx, cy, w, h, here ? b.look.chosen : hover ? b.look.cell : b.look.row, round);
        if (here) b.frame(cx - 3, cy - 3, w + 6, h + 6, 3, b.look.chosen_edge, round + 2);
        char number[8];
        std::snprintf(number, sizeof number, "%d", i + 1);
        const ImU32 ink = here ? b.look.on_ink : b.look.ink;
        const int who = v.wearer[i];
        if (who < 0 || who >= kTeamPlayers) {
            b.say(cx, cy + h / 2, 28, ink, number, w, 0.5f, Say::Bold);
            continue;
        }
        b.picture(renderer, v.team[who], cx + w - 60, cy + 2, 58, 56);
        b.say(cx + 8, cy + 20, 25, ink, number, 34, 0, Say::Bold);
        b.say(cx + 5, cy + h - 13, 17, here || b.orange ? ink : b.look.soft, v.team[who].name.c_str(), w - 10, 0.5f, Say::Bold);
    }
}

// How strong each line is, by our own reckoning.
void sheet_line_strengths(const Sheet &b, const TeamView &v, float x, float cy, float w) {
    const char *const lines[3] = {ui::L("Defense"), ui::L("Midfield"), ui::L("Attack")};
    constexpr float beside = 78; // the number, and what it gains
    float names[3], all = 0, widest = 0;
    for (int k = 0; k < 3; k++) names[k] = b.wide(19, lines[k], Say::Bold) + 1, all += names[k], widest = std::max(widest, names[k]);
    // In thirds, or one after the other when a name needs more than its own; the three in the same size.
    const bool thirds = widest <= w / 3 - beside;
    const float small = std::min(1.0f, (w - 3 * beside) / all), gap = (w - 3 * beside - all * small) / 3;
    for (float next = x; const int k : {0, 1, 2}) {
        const float at = thirds ? x + w / 3 * float(k) : next, room = thirds ? w / 3 - beside : names[k] * small;
        next += room + beside + gap;
        const float used = b.say(at, cy, 19 * (thirds ? 1 : small), b.look.soft, lines[k], room, 0, Say::Bold) + 7;
        char text[16];
        std::snprintf(text, sizeof text, "%d", v.strength_after[k]);
        const float number = used + b.say(at + used, cy, 21, b.orange ? IM_COL32_WHITE : b.look.title, text, 34, 0, Say::Bold) + 5;
        if (const int more = v.strength_after[k] - v.strength[k]) sheet_change(b, more, at + number, cy, 19, room + beside - number - 4);
    }
}

int themed_team_page(SDL_Renderer *renderer, const TeamView &v, const PageMouse &mouse) {
    Sheet b(mouse);
    const bool orange = b.orange;
    b.ground(ui::L("Players"), "player");
    if (!v.ready) return b.end(v.dark);
    const bool free = v.mode == TeamMode::List || v.mode == TeamMode::Carry || v.mode == TeamMode::Typing;
    const bool filters = free || v.mode == TeamMode::Arrange;
    char text[256];
    int members = 0;
    for (const TeamPlayer &p : v.team) members += p.uid != 0;
    g_team_drag.over = -1;

    // The title's bar: the formation, the line-ups.
    {
        const float cy = orange ? 29 : 38, title_x = orange ? 30 : b.glass ? 122 : 160;
        const float key = b.key(C_SELECT, 0, 0, false), w = b.wide(23, ui::L("Line-ups"), Say::Bold), x = 1236 - w, box = x - key - 20;
        const bool on = v.mode == TeamMode::Lineups, hover = b.zone(box, cy - 20, w + key + 30, 40, v.mode == TeamMode::List ? int(kTeamLineupsOpen) : on ? int(kTeamBack) : -1);
        if (hover || on) b.box(box, cy - 20, w + key + 30, 40, rgba(255, 255, 255, 0.18f), 6);
        b.key(C_SELECT, x - key - 9, cy);
        b.say(x, cy, 23, IM_COL32_WHITE, ui::L("Line-ups"), w + 1, 0, Say::Bold);
        float at = title_x + b.wide(b.glass ? 38 : 34, ui::L("Players"), orange ? Say::Plain : Say::Bold) + 44;
        at += b.say(at, cy, 25, orange || b.glass ? b.look.gold : IM_COL32_WHITE, v.formation_name.c_str(), 300, 0, Say::Bold) + 24;
        b.say(at, cy, 20, IM_COL32_WHITE, v.team_name.c_str(), box - 20 - at);
    }

    // The two lists, and what is over them.
    const TeamGrid &g = v.grid;
    const int lines = kTeamPlayers / std::max(1, g.across);
    const float step = orange ? 46 : 122, list_x = orange ? 572 : 556, list_y = orange ? 142 : 126, list_w = orange ? 238 : kSheetCardW, head = orange ? 117 : 102;
    const float list_b = list_y + step * float(g.rows);
    if (orange) b.box(36, 92, 792, 472, kEmberDeep), b.box(40, 96, 784, 464, kEmberList);
    const auto place_xy = [&](int i) {
        const int row = g.down ? i % lines : i / g.across, column = g.down ? i / lines : i % g.across;
        return orange ? ImVec2(48 + 260 * float(column), list_y + step * float(row)) : ImVec2(44 + 123 * float(column), list_y + step * float(row));
    };
    {
        const float first = orange ? 52 : 44;
        std::snprintf(text, sizeof text, "%s %d/%d", ui::L("Team"), members, kTeamPlayers);
        float x = first + b.say(first, head, 23, b.look.title, text, 180, 0, Say::Bold) + 26;
        b.box(x, head - 8, 16, 16, orange ? rgba(160, 56, 10) : kSun, 3), x += 24;
        x += b.say(x, head, 19, orange ? IM_COL32_WHITE : b.look.soft, ui::L("Bench"), 90, 0, Say::Bold) + 22;
        if (std::any_of(std::begin(v.team), std::end(v.team), [](const TeamPlayer &p) { return p.walking; })) {
            b.box(x, head - 2, 18, 4, kWalks), x += 26;
            b.say(x, head, 19, orange ? IM_COL32_WHITE : b.look.soft, ui::L("walks with you"), (orange ? 560 : 530) - x, 0, Say::Bold);
        }
    }
    const TeamPlayer nobody;
    for (int i = 0; i < kTeamPlayers; i++) {
        const int place = v.slot[i];
        const ImVec2 at = place_xy(i);
        const TeamPlayer &p = place >= 0 ? v.team[place] : nobody;
        if (orange) sheet_line_place(b, renderer, v, p, place, at.x, at.y, 254, i >= kTeamEleven, free);
        else sheet_card_place(b, renderer, v, p, place, at.x, at.y, i >= kTeamEleven, free);
    }
    if (!orange) b.box(list_x - 12, list_y - 8, list_w + 32, list_b - list_y + 2, faded(sheet_reserve(b), 0.16f), 12);
    for (int i = 0; i < g.rows * g.columns; i++) {
        const bool some = v.shown[i].uid != 0;
        const float y = list_y + step * float(i / g.columns);
        if (orange) sheet_line_place(b, renderer, v, some ? v.shown[i] : nobody, some ? v.shown_place[i] : -1, list_x, y, list_w, 2, free);
        else if (some) sheet_card_place(b, renderer, v, v.shown[i], v.shown_place[i], list_x, y, false, free);
    }
    team_bar(b.dl, v, b.at(orange ? 814 : 676, list_y), b.at(orange ? 821 : 684, list_b - 14), free);

    // The reserve's title, or the search in its place.
    const float head_w = orange ? 248 : 144, head_x = orange ? list_x : list_x - 12;
    const ImU32 purple = orange ? kAshInk : sheet_reserve(b);
    if (v.mode == TeamMode::Typing || !v.search.empty()) {
        const bool typing = v.mode == TeamMode::Typing;
        const ImU32 ink = orange ? IM_COL32_WHITE : b.look.ink;
        b.box(head_x, head - 15, head_w, 30, orange ? kAshDeep : b.look.border, orange ? 0 : 6), b.frame(head_x, head - 15, head_w, 30, 2, typing ? kSun : purple, orange ? 0 : 6);
        const bool clear = free && !v.search.empty() && b.zone(head_x + head_w - 30, head - 15, 30, 30, kTeamSearchClear);
        if (free && !clear) b.zone(head_x, head - 15, head_w, 30, kTeamSearch);
        const float used = b.say(head_x + 8, head, 20, ink, v.search.c_str(), head_w - 42);
        if (typing && std::fmod(ImGui::GetTime(), 1.0) < 0.6) b.box(head_x + 10 + used, head - 10, 3, 20, ink);
        if (!v.search.empty()) b.say(head_x + head_w - 28, head, 21, purple, "x", 24, 0.5f, Say::Bold);
    } else {
        const float sx = head_x + head_w - 30, used = b.say(head_x, head, orange ? 23 : 20, orange ? IM_COL32_WHITE : purple, ui::L("Reserve"), head_w - 74, 0, Say::Bold) + 6;
        std::snprintf(text, sizeof text, v.found == v.reserve || !orange ? "%d" : "%d/%d", v.found, v.reserve); // the cards' list is narrow
        b.say(head_x + used, head, 20, purple, text, sx - 4 - head_x - used, 0, Say::Bold);
        if (free && b.zone(sx, head - 15, 30, 30, kTeamSearch)) b.box(sx, head - 15, 30, 30, faded(purple, 0.35f), 4);
        b.mark("search", sx + 15, head, 19, purple, orange ? kEmberList : b.look.border);
    }
    if (!v.found) b.lines(list_x + 2, list_y + 50, 20, 24, orange ? IM_COL32_WHITE : b.look.soft, v.reserve ? ui::L("No player matches.") : ui::L("Nobody in the reserve."), list_w - 4, 4, 0.5f);

    // Under the lists: what the team is worth, how the reserve is sorted.
    const float under = orange ? 536 : 628;
    sheet_line_strengths(b, v, orange ? 52 : 44, under, orange ? 520 : 480);
    {
        const float x = orange ? list_x : list_x - 12, w = orange ? 248 : 144;
        const bool sorted = v.sort || v.position || v.element_shown, hover = filters && b.zone(x, under - 17, w, 34, v.mode == TeamMode::Arrange ? int(kTeamBack) : int(kTeamArrangeOpen));
        b.box(x, under - 17, w, 34, orange ? sorted || hover ? kAshCell : kAshDeep : sorted || hover ? rgba(110, 84, 196) : b.look.border, orange ? 0 : 6);
        const ImU32 ink = orange || sorted || hover ? IM_COL32_WHITE : purple;
        const float key = b.key(C_X, x + 7, under) + 13;
        const char *const words = v.sort ? team_sort(v.sort) : ui::L("Sort and filter");
        const float css = orange ? 20 : 18, room = w - key - (v.sort ? 22 : 6);
        if (b.wide(css, words, Say::Bold) <= room * 1.1f) b.say(x + key, under, css, ink, words, room, 0, Say::Bold);
        else b.lines(x + key, under, 16, 15, ink, words, room, 2, 0, Say::Bold);
        if (v.sort) team_arrow(b.dl, b.at(x + w - 12, 0).x, b.at(0, under).y, team_up(v), ink);
    }

    // The chosen player, and what is said of them: the profile, what they wear, who they are beside.
    std::string words = v.profile;
    if (v.mode == TeamMode::Options) {
        words = v.boots;
        for (const std::string &a : v.accessories)
            if (!a.empty()) words += (words.empty() ? "" : ", ") + a;
        std::snprintf(text, sizeof text, "%s %u", ui::L("Experience"), unsigned(v.experience));
        words += (words.empty() ? "" : "  ·  ") + std::string(text);
    } else if (v.compared) {
        std::snprintf(text, sizeof text, ui::L("compared with %s"), v.carried_name.c_str());
        words = v.chosen.name + ", " + text;
        for (size_t i = 0; i < v.other_techniques.size(); i++) words += (i ? ", " : ".  " + v.carried_name + " : ") + v.other_techniques[i].name;
    }
    if (orange) sheet_player_lines(b, renderer, v), sheet_words(b, 48, 580, 772, 44, v.chosen.uid ? words : "");
    else sheet_player_card(b, renderer, v, words);

    // The keys, and what opens over the page.
    switch (v.mode) {
        case TeamMode::List:
            b.action(C_B, ui::L("Leave"), kTeamBack);
            b.action(C_Y, ui::L("Options"), kTeamMenu + v.place, v.chosen.uid != 0);
            b.action(C_A, ui::L("Swap"), kTeamCarry, v.can_move);
            break;
        case TeamMode::Carry:
            b.action(C_B, ui::L("Cancel"), kTeamLetGo);
            b.action(C_A, ui::L("Put here"), kTeamPick + v.place, v.place != v.carried);
            break;
        case TeamMode::Lineups:
            b.action(C_B, ui::L("Cancel"), kTeamBack);
            if (v.line >= kTeamKept && v.line < kTeamUndo) b.action(C_X, v.lineups[v.line].on ? ui::L("Replace") : ui::L("Save"), kTeamLineupSave + v.line - kTeamKept);
            b.action(C_A, ui::L("Use"), kTeamLineup + v.line, v.lineups[std::clamp(v.line, 0, int(kTeamLineups) - 1)].on);
            break;
        case TeamMode::Options: case TeamMode::Arrange: case TeamMode::Walk: case TeamMode::Number: b.action(C_B, ui::L("Back"), kTeamBack); break;
        case TeamMode::Typing: // on the keyboard its key is a letter: Enter ends it
            if (active_ui_family() != UiFamily::Keyboard) b.action(C_A, ui::L("OK"), kTeamSearchEnd);
            break;
        default: break;
    }
    if (v.mode == TeamMode::List && active_ui_family() == UiFamily::Keyboard) {
        const char *const says = ui::L("Drag a player onto another to swap them.");
        const float room = b.right - 12 - 44;
        if (b.wide(19, says) <= room) b.say(44, orange ? 666 : 675, 19, b.look.soft, says, room);
    }

    const int before = g_kit.clicked;
    const char *const options[] = {ui::L("Equipment"), ui::L("Techniques"), ui::L("Items"), ui::L("Walk with you"), ui::L("Number"), ui::L("Exclude")};
    const bool can[] = {true, true, true, v.can_walk, v.number > 0, v.can_exclude};
    const auto veil = [&](bool left) { // over one side: the other shows the choice
        const float middle = orange ? 838 : 700;
        if (left) b.box(orange ? 36 : 32, 84, middle - 36, 562, b.look.veil, b.orange ? 0 : 10);
        else if (orange) b.box(566, 92, middle - 566, 472, b.look.veil), b.box(middle, 84, 418, 548, b.look.veil); // not the words under the lists
        else b.box(538, 84, 718, 562, b.look.veil, 10);
    };
    constexpr float menu_x = 366, menu_y = 350;
    switch (v.mode) {
        case TeamMode::Arrange: sheet_arrange(b, v); break;
        case TeamMode::Lineups: veil(false), sheet_lineups(b, v); break;
        case TeamMode::Options: veil(true), b.menu(v.chosen.name.c_str(), options, kTeamOptions, v.option, kTeamOption, can, menu_x, menu_y); break;
        case TeamMode::Walk: {
            const char *walkers[4];
            for (int i = 0; i < 4; i++) walkers[i] = v.walkers[i].c_str();
            veil(true), b.menu(ui::L("In whose place?"), walkers, 4, v.line, kTeamWalker, v.can_replace, menu_x, menu_y);
            break;
        }
        case TeamMode::Number: veil(true), sheet_wear(b, renderer, v, 78, 124); break;
        case TeamMode::Confirm:
            std::snprintf(text, sizeof text, ui::L("Do you really want to exclude %s from the team?"), v.chosen.name.c_str());
            b.question(text, 940, v.yes, {.yes = kTeamYes, .no = kTeamNo});
            break;
        case TeamMode::CannotMove:
            std::snprintf(text, sizeof text, ui::L("%s cannot be moved for now."), v.chosen.name.c_str());
            b.question(text, 940, false, {.ok = kTeamOk});
            break;
        case TeamMode::TooFew: b.question(ui::L("The team needs at least 11 players."), 940, false, {.ok = kTeamOk}); break;
        default: break;
    }
    // A click beside what is open closes it.
    if (!free && (mouse.clicked || mouse.menu) && before < 0 && g_kit.clicked < 0) g_kit.clicked = kTeamBack;
    team_drag(v, free, b.at(list_x, list_y), b.at(list_x + list_w + 20, list_b), [&](const TeamPlayer &who, ImVec2 m) {
        TeamPlayer held = who;
        held.rated = held.refuses = held.walking = false;
        TeamView alone;
        alone.place = alone.carried = -2;
        const float x = (m.x - b.ox) / b.s, y = (m.y - b.oy) / b.s;
        if (orange) sheet_line_place(b, renderer, alone, held, -1, x - 80, y - 30, 254, 0, false), b.frame(x - 80, y - 34, 254, 50, 4, IM_COL32_WHITE);
        else sheet_card_place(b, renderer, alone, held, -1, x - 56, y - 60, false, false), b.frame(x - 60, y - 64, 120, 116, 4, kHeld, 12);
    });
    return b.end(v.dark);
}

} // namespace
} // namespace frontend::pause_menu
