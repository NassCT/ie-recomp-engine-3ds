// The "Formation" page in the looks of themes.h, over the same view and with the same areas as formation_page.h: the pitch
// from our goal on the left, the bench beside it, the club's formations below. The same layout as in the DS games' engine.
// Included by pause_menu.cpp only, after themed_parts.h and formation_page.h, whose drag it uses.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

constexpr float kSheetPlateW = 158, kSheetPlateH = 46;

// The field seen from above, our goal on the left.
void sheet_pitch(const Sheet &b, float x, float y, float w, float h) {
    constexpr ImU32 kGrass[2] = {rgba(36, 142, 66), rgba(30, 128, 58)}, kChalk = rgba(255, 255, 255, 0.62f);
    const float round = b.orange || b.glass ? 0 : 10;
    b.box(x, y, w, h, kGrass[0], round);
    const float stripe = w / 12;
    for (int i = 1; i < 11; i += 2) b.box(x + stripe * float(i), y, stripe, h, kGrass[1]);
    const float l = x + 14, t = y + 12, r = x + w, low = y + h - 12, cy = (t + low) / 2;
    b.dl->PushClipRect(b.at(x, y), b.at(x + w, y + h), true);
    const auto line = [&](float x0, float y0, float x1, float y1) { b.box(x0, y0, std::max(2.0f, x1 - x0), std::max(2.0f, y1 - y0), kChalk); };
    line(l, t, r, t), line(l, low, r, low), line(l, t, l, low);
    for (const auto [deep, half] : {std::pair(134.0f, 116.0f), std::pair(50.0f, 58.0f)})
        line(l, cy - half, l + deep, cy - half), line(l, cy + half, l + deep, cy + half), line(l + deep, cy - half, l + deep, cy + half);
    const float half_way = x + w * 0.62f;
    line(half_way, t, half_way, low);
    b.dl->AddCircle(b.at(half_way, cy), 66 * b.s, kChalk, 0, std::max(1.0f, 2 * b.s));
    b.dl->PopClipRect();
    if (b.orange) b.frame(x - 4, y - 4, w + 8, h + 8, 4, kDsEdge);
    else if (b.glass) b.frame(x, y, w, h, 1, rgba(120, 190, 255, 0.5f));
}

// A player on the pitch or the bench: the face, the name, the place, the level, or what the team would win or lose.
void sheet_plate(const Sheet &b, SDL_Renderer *renderer, const FormationView &v, int place, float x, float y, float w, float h, bool held = false) {
    const TeamPlayer &p = v.players[place];
    const bool free = !held && v.mode != FormMode::Options && v.mode != FormMode::Tactics, hover = free && b.over(x, y, w, h);
    const bool chosen = !held && v.mode != FormMode::Shapes && v.place == place, carried = !held && v.carried == place;
    const float round = b.orange ? 0 : 6;
    if (hover) {
        g_form_drag.over = place;
        if (g_kit.mouse.menu) g_kit.clicked = kFormMenu + place;
    }
    const ImU32 ring = b.look.chosen_edge;
    if (!p.uid) {
        b.box(x, y, w, h, b.orange ? kEmberDeep : b.theme == MenuTheme::VictoryLight ? rgba(214, 223, 233) : rgba(4, 11, 32, 0.6f), round);
        b.frame(x, y, w, h, 2, v.carried >= 0 && !v.refuses[place] ? rgba(132, 224, 248) : b.orange ? kEmberFace : b.look.line, round);
        if (chosen) b.frame(x - 3, y - 3, w + 6, h + 6, 4, ring, round + 2);
        return;
    }
    const bool light = b.theme == MenuTheme::VictoryLight;
    const ImU32 ground = b.orange ? b.look.row : light ? IM_COL32_WHITE : b.glass ? rgba(13, 28, 72) : rgba(18, 38, 88);
    if (!b.orange) b.box(x, y + 3, w, h, rgba(0, 20, 10, 0.35f), round);
    b.box(x, y, w, h, ground, round);
    if (b.orange) b.box(x, y, h, h, rgba(150, 48, 6)), b.box(x, y + h - 4, w, 4, b.look.line);
    else b.element_ground(x, y, h, h, p.element, round, ImDrawFlags_RoundCornersLeft);
    b.picture(renderer, p, x + 1, y + 1, h - 2, h - (b.orange ? 5 : 2));
    if (hover && !carried) b.box(x, y, w, h, light ? rgba(10, 95, 226, 0.14f) : rgba(255, 255, 255, 0.16f), round);

    const float left = x + h + 8, right = x + w - 7, up = y + h * 0.29f, low = y + h * 0.7f;
    const ImU32 ink = b.orange ? IM_COL32_WHITE : b.look.title, soft = b.orange ? kPale : b.look.soft;
    char number[16];
    const bool gains = p.rated && !carried;
    if (gains) std::snprintf(number, sizeof number, p.gain ? "%+d" : "=", p.gain);
    else std::snprintf(number, sizeof number, "%d", p.level);
    const float nw = b.wide(20, number, Say::Bold) + 1;
    float end = right - nw;
    if (gains && p.gain) {
        b.box(end - 6, low - 11, nw + 12, 22, p.gain > 0 ? rgba(20, 130, 60) : rgba(196, 40, 34), b.orange ? 0 : 5);
        b.say(end, low, 18, IM_COL32_WHITE, number, nw, 0.5f, Say::Bold), end -= 6;
    } else {
        b.say(end, low, 20, ink, number, nw, 0, Say::Bold);
    }
    b.say(left, up, 20, ink, p.name.c_str(), right - left, 0, Say::Bold);
    float at = left;
    if (const char *const sign = sheet_element(p.element)) {
        const ImU32 *const colour = kCard[p.element];
        if (b.orange) b.box(at, low - 9, 18, 18, colour[1]);
        b.mark(sign, at + 9, low, b.orange ? 15 : 17, b.orange ? IM_COL32_WHITE : colour[light ? 1 : 0], b.orange ? colour[1] : ground), at += 23;
    }
    at += b.say(at, low, b.orange ? 16 : 17, soft, kit_position(p.position, false), end - at - 4, 0, Say::Bold) + 4;
    float corner = x + 1; // the captain's armband, the story's padlock, the key player's star: after the place, then on the face
    bool beside = !b.orange && end - at >= 24; // the console's letters are wide
    const auto badge = [&](const char *sign) {
        const float bx = beside ? at : corner, by = beside ? low - 9 : y + 1;
        if (!beside) corner = x + h - 19;
        beside = false;
        b.box(bx, by, 18, 18, kSun, b.orange ? 0 : 9);
        if (sign) b.mark(sign, bx + 9, by + 9, 13, kNight, kSun);
        else b.say(bx, by + 9, 14, kNight, "C", 18, 0.5f, Say::Bold);
    };
    if (p.captain) badge(nullptr);
    if (p.locked) badge("lock");
    if (v.key == place) badge("star");
    if (v.fp[place] < v.fp_max[place]) { // only of who is tired
        b.box(x, y + h - 5, h, 5, rgba(10, 16, 30));
        b.box(x + 1, y + h - 4, (h - 2) * std::clamp(float(v.fp[place]) / float(v.fp_max[place]), 0.0f, 1.0f), 3, rgba(255, 176, 60));
    }
    if (carried || (!held && v.refuses[place])) b.box(x, y, w, h, rgba(10, 14, 26, 0.6f), round);
    if (held || carried) b.frame(x - 3, y - 3, w + 6, h + 6, 4, kPale, round + 2);
    else if (chosen) b.frame(x - 3, y - 3, w + 6, h + 6, 4, ring, round + 2);
    else if (hover && v.dragged && !v.refuses[place]) b.frame(x - 3, y - 3, w + 6, h + 6, 4, rgba(132, 224, 248), round + 2);
    if (v.moved > 0 && (v.swapped[0] == place || v.swapped[1] == place)) b.box(x, y, w, h, rgba(255, 255, 255, 0.75f * v.moved), round);
}

// How strong each line is, under it.
void sheet_strengths(const Sheet &b, const FormationView &v, const std::array<team::PitchSpot, kFormEleven> &spots, float cy) {
    const char *const lines[3] = {ui::L("Defense"), ui::L("Midfield"), ui::L("Attack")};
    for (int k = 0; k < 3; k++) {
        float sum = 0;
        int n = 0;
        for (const team::PitchSpot &at : spots)
            if (at.role == k + 2) sum += at.x, n++;
        if (!n) continue;
        constexpr float w = 178;
        const float x = sum / float(n) - w / 2;
        b.box(x, cy - 13, w, 26, rgba(6, 26, 26, 0.78f), 5);
        const int now = v.strength_after[k], more = now - v.strength[k];
        char text[16], by[16] = "";
        std::snprintf(text, sizeof text, "%d", now);
        if (more) std::snprintf(by, sizeof by, "%+d", more);
        const float nw = b.wide(20, text, Say::Bold) + 1, bw = more ? b.wide(18, by, Say::Bold) + 6 : 0;
        const float room = w - 28 - nw - bw, used = std::min(room, b.wide(18, lines[k], Say::Bold) + 1), left = x + (w - used - 8 - nw - bw) / 2;
        b.say(left, cy, 18, IM_COL32_WHITE, lines[k], used, 0, Say::Bold);
        b.say(left + used + 8, cy, 20, IM_COL32_WHITE, text, nw, 0, Say::Bold);
        if (more) b.say(left + used + 13 + nw, cy, 18, more > 0 ? rgba(130, 240, 150) : rgba(255, 150, 140), by, bw, 0, Say::Bold);
    }
}

// One of the club's formations, with its own small pitch.
void sheet_shape(const Sheet &b, const FormShape &shape, float x, float y, float w, float h, bool chosen, bool taken, bool hover) {
    b.row(x, y, w, h, chosen, true, hover);
    if (taken && !chosen) b.frame(x, y, w, b.orange ? h - 4 : h, 3, b.orange ? kPale : b.look.accent, 5);
    const float ph = h - 24, pw = ph * 1.5f, px = x + 16, py = y + (b.orange ? 10 : 12);
    const ImU32 dot = chosen || b.orange ? IM_COL32_WHITE : taken ? b.look.accent : b.look.title;
    b.frame(px, py, pw, ph, 1.5f, faded(dot, 0.55f), 4);
    for (const FormSpot &s : std::span(shape.at).first(size_t(shape.players))) b.dl->AddCircleFilled(b.at(px + pw * (0.1f + 0.8f * s.x), py + ph * (0.13f + 0.74f * s.y)), 3 * b.s, dot);
    const float left = px + pw + 10;
    b.lines(left, y + h / 2 - (b.orange ? 2 : 0), 20, 23, b.row_ink(chosen, true), shape.name, x + w - (b.orange ? 6 : 12) - left, 2, 0, Say::Bold);
}

// The team's special tactics, and what the chosen one does: they are used in a match.
void sheet_tactics(const Sheet &b, const FormationView &v) {
    constexpr int kShown = 8;
    const int all = int(v.tactics.size()), lines = std::min(all, kShown), first = std::clamp(v.tactic - kShown / 2, 0, all - lines);
    constexpr float w = 660, step = 46;
    const float h = 56 + step * float(lines) + 76, x = 640 - w / 2, y = 350 - h / 2;
    b.panel(x, y, w, h);
    b.say(x + 20, y + 28, 24, b.look.title, ui::L("Special tactics"), w - 40, 0, Say::Bold);
    if (!all) return;
    for (int i = 0; i < lines; i++) {
        const FormTactic &t = v.tactics[size_t(first + i)];
        const bool on = first + i == v.tactic;
        const float ry = y + 52 + step * float(i), rw = w - (all > kShown ? 40 : 24), rh = step - 6, cy = ry + rh / 2 - (b.orange ? 2 : 0);
        const bool hover = b.zone(x + 12, ry, rw, rh, kFormTactic + first + i);
        b.row(x + 12, ry, rw, rh, on, true, hover, true);
        const ImU32 ink = b.row_ink(on, true), kinds[2] = {kKindGround[3], kKindGround[2]}; // attack, defense
        float at = x + 30;
        const auto tag = [&](const char *word, ImU32 ground, float room) {
            b.box(at, cy - 12, room - 4, 24, ground, b.orange ? 0 : 4), b.say(at + 4, cy, 16, IM_COL32_WHITE, word, room - 12, 0.5f, Say::Bold);
            at += room;
        };
        if (t.kind == 1) tag(ui::L("Attack"), kinds[0], 78), tag(ui::L("Defense"), kinds[1], 78);
        else if (t.kind) tag(form_tactic_kind(t.kind), t.kind == 2 ? kinds[0] : t.kind == 3 ? kinds[1] : kKindGround[4], 156);
        char cost[24];
        std::snprintf(cost, sizeof cost, "%d %s", t.cost, ui::L("TP"));
        const float name = x + 194, end = x + 12 + rw - 18, cw = std::min(b.wide(20, cost, Say::Bold) + 1, 90.0f);
        b.say(end - cw, cy, 20, on || b.orange ? ink : b.look.soft, cost, cw, 0, Say::Bold);
        b.say(name, cy, 21, ink, t.name.c_str(), end - cw - 10 - name, 0, Say::Bold);
    }
    if (all > kShown) b.scroll(x + w - 20, y + 52, step * float(lines) - 6, first, kShown, all);
    std::string words = v.tactics[size_t(v.tactic)].words;
    std::replace(words.begin(), words.end(), '\n', ' ');
    b.lines(x + 24, y + h - 38, 20, 24, b.look.ink, words, w - 48, 2);
}

int themed_formation_page(SDL_Renderer *renderer, const FormationView &v, const PageMouse &mouse) {
    Sheet b(mouse);
    const std::string title = v.title.empty() ? ui::L("Formation") : std::string(ui::L("Formation")) + " : " + v.title;
    b.ground(title.c_str(), "pitch");
    static float mouse_x = 0, mouse_y = 0; // the mouse looks at a formation when it moves
    const bool moved = mouse.inside && (mouse.x != mouse_x || mouse.y != mouse_y);
    if (mouse.inside) mouse_x = mouse.x, mouse_y = mouse.y;
    if (!v.ready) return b.end(v.dark);
    const bool orange = b.orange, free = v.mode == FormMode::Team || v.mode == FormMode::Shapes;

    // After the title: the formation shown, the team's own TP.
    char text[64];
    const float title_x = orange ? 30 : b.glass ? 122 : 160, title_css = orange || !b.glass ? 34 : 38, line = orange ? 29 : 38;
    float x = title_x + b.wide(title_css, title.c_str(), orange ? Say::Plain : Say::Bold) + 44;
    if (v.four) text[0] = 0; // their battles have no team TP
    else std::snprintf(text, sizeof text, "%s %d/%d", ui::L("Team TP"), v.team_tp, v.team_tp_max);
    const float tp_w = std::min(b.wide(21, text, Say::Bold) + 1, 260.0f), tp_x = 1236 - tp_w;
    b.say(tp_x, line, 21, orange || b.glass ? b.look.tp : IM_COL32_WHITE, text, tp_w, 0, Say::Bold);
    x += b.say(x, line, 26, orange || b.glass ? b.look.gold : IM_COL32_WHITE, v.name.c_str(), std::min(300.0f, tp_x - x - 20), 0, Say::Bold) + 20;
    std::string about = v.about; // on one line
    std::replace(about.begin(), about.end(), '\n', ' ');
    for (size_t i; (i = about.find(" - ")) != std::string::npos && i && std::isdigit(uint8_t(about[i - 1]));) about.replace(i, 3, "-"); // "4 - 4 - 2" stays whole
    const bool two = b.wide(20, about.c_str()) > tp_x - 24 - x; // under the clock and the pictures per second, at the top
    b.lines(x, orange ? 39 : two ? 45 : line, orange ? (two ? 15 : 18) : two ? 18 : 20, !two ? 23 : orange ? 16 : 19, IM_COL32_WHITE, about, tp_x - 24 - x, 2);

    // The pitch, the way each player would go, the players, the bench.
    constexpr float px = 44, py = 92, ph = 346, bench = 1040, bench_w = 196;
    const float pw = v.four ? 1192 : 976, plate_w = v.four ? 212 : kSheetPlateW, plate_h = v.four ? 60 : kSheetPlateH; // room for the four of a battle
    if (orange) b.box(px - 8, py - 8, pw + 16, ph + 16, kEmberDeep);
    sheet_pitch(b, px, py, pw, ph);
    const team::PitchBox box = {px + 16 + plate_w / 2, px + pw - 16 - plate_w / 2, py + 12 + plate_h / 2, py + ph - (v.four ? 12 : 42) - plate_h / 2, plate_w + 10, plate_h + 8};
    const auto spots = team::lay_pitch(v.next, box);
    const size_t players = v.four ? team::kFour : kFormEleven;
    if (!v.four) sheet_strengths(b, v, spots, py + ph - 19);
    if (v.changes) {
        const auto before = team::lay_pitch(v.now, box);
        for (size_t i = 0; i < players; i++) {
            const float dx = spots[i].x - before[i].x, dy = spots[i].y - before[i].y, length = std::hypot(dx, dy);
            if (length < 6) continue;
            for (float d = 0; d < length; d += 11) {
                const float e = std::min(d + 6, length);
                b.dl->AddLine(b.at(before[i].x + dx * d / length, before[i].y + dy * d / length), b.at(before[i].x + dx * e / length, before[i].y + dy * e / length), kPale, 3 * b.s);
            }
            b.dl->AddCircleFilled(b.at(before[i].x, before[i].y), 7 * b.s, kPale);
        }
    }
    std::array<int, kFormEleven> order; // the nearest last: they are in front
    for (int i = 0; i < kFormEleven; i++) order[size_t(i)] = i;
    std::sort(order.begin(), order.end(), [&](int a, int c) { return spots[size_t(a)].y < spots[size_t(c)].y; });
    for (const int i : order)
        if (size_t(i) < players) sheet_plate(b, renderer, v, i, spots[size_t(i)].x - plate_w / 2, spots[size_t(i)].y - plate_h / 2, plate_w, plate_h);
    if (!v.four) {
        b.card(bench, py, bench_w, ph, 10);
        b.say(bench + 16, py + 24, 24, orange ? b.look.gold : b.look.accent, ui::L("Bench"), bench_w - 32, 0, Say::Bold);
        for (int i = kFormEleven; i < kFormPlaces; i++)
            sheet_plate(b, renderer, v, i, bench + 14, py + 48 + 59 * float(i - kFormEleven), bench_w - 28, kSheetPlateH);
    }

    // The club's formations.
    constexpr float list = 454, gap = 10, each = (1172 + gap) / kFormColumns;
    const float high = orange ? 80 : 86;
    for (int i = 0; i < kFormShown; i++) {
        if (!v.shown[i].item) continue;
        const int at = v.scroll + i;
        const float sx = 44 + each * float(i % kFormColumns), sy = list + high * float(i / kFormColumns), w = each - gap, h = high - 8;
        const bool on = v.mode == FormMode::Shapes && at == v.line, hover = free && b.zone(sx, sy, w, h, kFormSet + at);
        if (hover && !on && moved && g_kit.clicked < 0 && g_form_drag.place < 0) g_kit.clicked = kFormLook + at;
        sheet_shape(b, v.shown[i], sx, sy, w, h, on, at == v.current, hover);
    }
    if (v.count > kFormShown) b.scroll(1228, list, high * kFormRows - 8, v.scroll, kFormShown, (v.count + kFormColumns - 1) / kFormColumns * kFormColumns);

    if (form_dragging(v)) { // a plate that follows the mouse
        const float at_x = (mouse.x - b.ox) / b.s, at_y = (mouse.y - b.oy) / b.s;
        sheet_plate(b, renderer, v, v.carried, at_x - plate_w * 0.3f, at_y - plate_h * 0.6f, plate_w, plate_h, true);
    }

    // The keys, and what opens over the page.
    const TeamPlayer &who = v.players[v.place];
    b.action(C_B, v.mode == FormMode::Team ? ui::L("Leave") : ui::L("Back"), kFormBack);
    switch (v.mode) {
        case FormMode::Team:
            b.action(C_Y, ui::L("Options"), kFormOptionsOpen);
            b.action(C_X, ui::L("Formations"), kFormShapes, v.count > 0);
            b.action(C_A, ui::L("Move"), kFormOk, who.uid && !v.locked[v.place]);
            break;
        case FormMode::Carry: b.action(C_A, ui::L("Put here"), kFormOk, !v.refuses[v.place]); break;
        case FormMode::Shapes: b.action(C_A, ui::L("Choose"), kFormOk); break;
        case FormMode::Options: {
            const char *const options[kFormOptions] = {ui::L("Formations"), ui::L("Special tactics"), ui::L("Key player"), ui::L("Equipment"), ui::L("Techniques"), ui::L("Items")};
            bool can[kFormOptions];
            std::copy_n(v.can, kFormOptions, can);
            can[0] = can[0] && v.count > 0, can[1] = can[1] && !v.tactics.empty(), can[2] = can[2] && who.uid;
            const int before = g_kit.clicked;
            b.veil();
            b.menu(who.uid ? who.name.c_str() : ui::L("Formation"), options, kFormOptions, v.option, kFormOption, can, 640, 350);
            if ((mouse.clicked || mouse.menu) && before < 0 && g_kit.clicked < 0) g_kit.clicked = kFormBack;
            break;
        }
        case FormMode::Tactics: {
            const int before = g_kit.clicked;
            b.veil();
            sheet_tactics(b, v);
            if ((mouse.clicked || mouse.menu) && before < 0 && g_kit.clicked < 0) g_kit.clicked = kFormBack;
        }
    }
    const bool pad = active_ui_family() != UiFamily::Keyboard;
    const char *const says = v.refused ? ui::L("This team cannot play like this.") : v.mode == FormMode::Team && !pad ? ui::L("Drag a player onto another to swap them.") : "";
    const float room = b.right - 12 - 44;
    if (v.refused || b.wide(19, says) <= room) // the hint goes when the keys take its place
        b.say(44, orange ? 666 : 675, 19, v.refused ? b.look.less : b.look.soft, says, room);
    return b.end(v.dark);
}

} // namespace
} // namespace frontend::pause_menu
