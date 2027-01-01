// The game's "Formation" screen as one page (game/formation_view.h), in the look of theme.h: the pitch from our goal on the
// left, each player in their real place, the bench on the right, and the club's formations below, each with its own small
// pitch. A formation looked at shows on the big one, with the way each player would go. The same as in the DS games'
// engine. Included by pause_menu.cpp only, after team_page.h, whose stadium and plates it uses.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

// The mouse between two pictures: a card pressed, then dragged.
struct FormDrag {
    int place = -1, over = -1, before = -1;
    bool moving = false;
    ImVec2 from;
} g_form_drag;

ImVec2 form_at(ImVec2 lo, ImVec2 hi, FormSpot s) { return ImVec2(lo.x + (hi.x - lo.x) * s.x, lo.y + (hi.y - lo.y) * s.y); }

// The pitch of a formation's card: points alone.
void form_small(ImDrawList *dl, ImVec2 lo, ImVec2 hi, const FormSpot (&at)[kFormEleven], ImU32 edge, ImU32 dot) {
    dl->AddRect(lo, hi, edge, U(4), 0, U(1.5f));
    const float mx = (hi.x - lo.x) * 0.12f, my = (hi.y - lo.y) * 0.14f;
    for (const FormSpot &s : at) dl->AddCircleFilled(form_at(ImVec2(lo.x + mx, lo.y + my), ImVec2(hi.x - mx, hi.y - my), s), U(3), dot);
}

// A formation's name goes on several lines, never in the middle of a word.
float form_name_px(const std::string &name, float wrap) {
    float widest = 1;
    for (size_t at = 0; at < name.size();) {
        const size_t end = std::min(name.find(' ', at), name.size());
        widest = std::max(widest, text_size(g_st.fonts.heavy, 16, name.substr(at, end - at).c_str()).x);
        at = end + 1;
    }
    return std::clamp(16 * wrap / widest, 14.0f, 16.0f);
}

void form_trace(ImDrawList *dl, ImVec2 from, ImVec2 to) { // a dotted line
    const float dx = to.x - from.x, dy = to.y - from.y, length = std::hypot(dx, dy), step = U(11);
    for (float d = 0; d < length; d += step) {
        const float e = std::min(d + step * 0.55f, length);
        dl->AddLine(ImVec2(from.x + dx * d / length, from.y + dy * d / length), ImVec2(from.x + dx * e / length, from.y + dy * e / length), kTheme.accent, U(3));
    }
}

// A player, on the plate of the Players page, with what this page adds: how tired they are, and the key player's star.
void form_card(ImDrawList *dl, SDL_Renderer *renderer, const FormationView &v, const TeamView &team, int place, ImVec2 lo, ImVec2 hi) {
    const TeamPlayer &p = v.players[place];
    const bool hover = v.mode != FormMode::Options && v.mode != FormMode::Tactics && kit_hovered(lo, hi);
    if (hover) {
        g_form_drag.over = place;
        if (g_kit.mouse.menu) g_kit.clicked = kFormMenu + place;
    }
    team_plate(dl, renderer, team, place, lo, hi, false);
    if (!p.uid) return;
    if (hover && place != team.place) {
        dl->AddRectFilled(lo, hi, kTheme.hover, U(kTheme.round_player));
        if (v.dragged && !p.refuses) team_outline(dl, lo, hi, kCyan, 3);
    }
    if (v.fp[place] < v.fp_max[place]) { // only of who is tired
        const float high = U(3), w = (hi.y - lo.y) * 1.2f - U(4), left = lo.x + U(2), low = hi.y - U(1);
        dl->AddRectFilled(ImVec2(left, low - high - U(1)), ImVec2(left + w, low), kTheme.outline);
        dl->AddRectFilled(ImVec2(left, low - high), ImVec2(left + w * float(v.fp[place]) / float(v.fp_max[place]), low), kTheme.fp);
    }
    const bool held = p.locked && p.captain; // the plate shows the padlock of the others
    if ((held || v.key == place) && !p.rated) {
        const ImVec2 c(hi.x - U(4), lo.y + U(3));
        const ImU32 ground = held ? kTheme.soft : kTheme.on;
        dl->AddCircleFilled(c, U(11), kTheme.ground);
        dl->AddCircleFilled(c, U(9.5f), ground);
        draw_icon(dl, held ? "lock" : "star", c, U(13), kTheme.on_ink, ground, 0);
    }
}

// What the mouse does with a card between two pictures. True: the carried player follows it.
bool form_dragging(const FormationView &v) {
    FormDrag &d = g_form_drag;
    const PageMouse &m = g_kit.mouse;
    if (!m.inside) return false;
    const int over = std::exchange(d.over, -1);
    if ((m.clicked || m.grab) && !m.lost) { // before the button's end: a quick click can hold both
        if (v.mode == FormMode::Carry && over >= 0 && !m.grab) g_kit.clicked = kFormPick + over;
        d.place = v.mode == FormMode::Team || v.mode == FormMode::Shapes ? over : -1;
        d.moving = false;
        d.from = ImVec2(m.x, m.y);
    }
    if (m.lost || !m.held) {
        if (d.place >= 0 && d.moving) g_kit.clicked = !m.lost && over >= 0 && over != d.place ? kFormDrop + over : int(kFormLetGo);
        else if (d.place >= 0 && !m.lost && over == d.place) g_kit.clicked = kFormPick + over; // pressed and let go: a click
        d.place = -1;
        d.moving = false;
        return false;
    }
    if (d.place < 0) return false;
    if (!d.moving) {
        if (std::hypot(m.x - d.from.x, m.y - d.from.y) < U(6)) return false;
        d.moving = true;
        d.before = d.place;
        g_kit.clicked = kFormDrag + d.place;
        return false;
    }
    if (!v.dragged || v.carried < 0) return false; // not yet, or refused
    if (over >= 0 && over != d.before) g_kit.clicked = kFormOver + (d.before = over);
    return true;
}

void form_drag(ImDrawList *dl, SDL_Renderer *renderer, const FormationView &v, float side) {
    if (!form_dragging(v)) return;
    const PageMouse &m = g_kit.mouse;
    const float high = side * 0.31f; // a plate that follows the mouse
    const ImVec2 lo(m.x - side * 0.3f, m.y - high * 0.6f), hi(lo.x + side, lo.y + high);
    TeamView held;
    held.team[0] = v.players[v.carried];
    held.place = -1;
    glow(dl, lo, hi, 0, kTheme.lift, U(18), U(8));
    team_plate(dl, renderer, held, 0, lo, hi, false);
    team_outline(dl, lo, hi, kOrange, 3);
}

const char *form_tactic_kind(int kind) { return kind == 2 ? ui::L("Attack") : kind == 3 ? ui::L("Defense") : kind == 4 ? ui::L("Kick") : ""; }

// The team's special tactics, and what the chosen one does: they are used in a match.
void form_tactics(ImDrawList *dl, const FormationView &v, ImVec2 center, float most) {
    constexpr int kShown = 8;
    const int all = int(v.tactics.size()), lines = std::min(all, kShown), first = std::clamp(v.tactic - kShown / 2, 0, all - lines);
    const float w = std::min(most, U(520)), item_h = U(36), h = U(48) + item_h * float(lines) + U(64);
    const ImVec2 lo(std::floor(center.x - w / 2), std::floor(center.y - h / 2)), hi(lo.x + w, lo.y + h);
    theme_panel(dl, lo, hi);
    kit_text(dl, g_st.fonts.heavy, 19, lo.x + U(20), lo.y + U(25), kTheme.accent, ui::L("Special tactics"), w - U(40));
    for (int i = 0; i < lines; i++) {
        const FormTactic &t = v.tactics[size_t(first + i)];
        const bool on = first + i == v.tactic;
        const ImVec2 a(lo.x + U(14), lo.y + U(46) + item_h * float(i)), b(hi.x - U(all > kShown ? 26 : 14), a.y + item_h - U(4));
        const bool hover = kit_zone(a, b, kFormTactic + first + i);
        theme_plate(dl, a, b, on ? Plate::Chosen : hover ? Plate::Hover : Plate::Normal, 6);
        const float cy = (a.y + b.y) / 2, tag = U(78);
        constexpr ImU32 kKind[5] = {0, 0, kTheme.position[4], kTheme.position[3], kTheme.position[1]};
        if (t.kind == 1) { // both
            kit_tag(dl, a.x + U(10), cy, tag / 2 - U(1), 13, kKind[2], ui::L("Attack"));
            kit_tag(dl, a.x + U(10) + tag / 2 + U(1), cy, tag / 2 - U(1), 13, kKind[3], ui::L("Defense"));
        } else if (t.kind) {
            kit_tag(dl, a.x + U(10), cy, tag, 13, kKind[t.kind], form_tactic_kind(t.kind));
        }
        char cost[24];
        std::snprintf(cost, sizeof cost, "%d %s", t.cost, ui::L("TP"));
        kit_text(dl, g_st.fonts.heavy, 18, a.x + U(20) + tag, cy, on ? kTheme.on_ink : kTheme.title, t.name.c_str(), b.x - a.x - tag - U(110));
        kit_text(dl, g_st.fonts.label, 16, b.x - U(84), cy, on ? kTheme.on_soft : kTheme.soft, cost, U(72), 1);
    }
    if (all > kShown) page_scroll(dl, hi.x - U(16), lo.y + U(46), lo.y + U(46) + item_h * float(lines), first, kShown, all);
    const std::string &words = v.tactics[size_t(v.tactic)].words;
    const float wrap = w - U(40);
    text_at(dl, g_st.fonts.text, 16, ImVec2(lo.x + U(20), hi.y - U(56)), kTheme.title, words.c_str(), wrap);
}

int draw_formation_page(SDL_Renderer *renderer, const FormationView &v, const PageMouse &mouse, float width, float height) {
    KitFrame f(width, height, mouse);
    ImDrawList *dl = f.dl;
    const float fit = f.fit, x0 = f.x0, x1 = f.x1;
    static float mouse_x = 0, mouse_y = 0; // the mouse looks at a formation when it moves
    const bool moved = mouse.inside && (mouse.x != mouse_x || mouse.y != mouse_y);
    if (mouse.inside) mouse_x = mouse.x, mouse_y = mouse.y;
    const float top = 84 * fit, bottom = 452 * fit;
    team_stadium(dl, f.W, top, bottom, fit);
    float x = x0 + kit_text(dl, g_st.fonts.heavy, 40, x0, 46 * fit, kTheme.title, ui::L("Formation"), f.cw * 0.3f) + U(28);
    if (v.ready) {
        const bool free = v.mode == FormMode::Team || v.mode == FormMode::Shapes;
        const float cy = 46 * fit;
        x += kit_text(dl, g_st.fonts.heavy, 24, x, cy, kTheme.accent, v.name.c_str(), (x1 - x) * 0.4f) + U(18);
        const std::string about = [&] { // on one line
            std::string s = v.about;
            std::replace(s.begin(), s.end(), '\n', ' ');
            return s;
        }();
        char tp[32]; // of the team, for its tactics
        std::snprintf(tp, sizeof tp, "%s %d / %d", ui::L("Team TP"), v.team_tp, v.team_tp_max);
        const float tp_w = text_size(g_st.fonts.label, 17, tp).x;
        kit_text(dl, g_st.fonts.label, 17, x1 - tp_w, cy + U(1), kTheme.tp, tp, tp_w);
        kit_text(dl, g_st.fonts.text, 16, x, cy + U(2), kTheme.soft, about.c_str(), x1 - tp_w - U(24) - x);

       // The pitch, the strength of the lines, the bench: those of the Players page.
        TeamView team;
        std::copy(std::begin(v.players), std::end(v.players), team.team);
        team.place = v.mode == FormMode::Shapes ? -1 : v.place, team.carried = v.carried, team.dragged = v.dragged;
        std::copy(std::begin(v.swapped), std::end(v.swapped), team.swapped), team.fresh = v.moved;
        const float bench_w = 178 * fit, bench_x = x1 - bench_w, plate_h = 44 * fit;
        const float plate = std::min(152 * fit, (bench_x - x0) / 4.6f);
        const team::PitchBox box = {x0 + plate * 0.62f + (f.cw > 1100 * fit ? 34 * fit : 0), bench_x - plate * 0.5f - 24 * fit, top + 40 * fit, bottom - 62 * fit, plate + 14 * fit, plate_h + 13 * fit};
        const auto spots = team::lay_pitch(v.next, box);
        if (v.changes) {
            const auto before = team::lay_pitch(v.now, box);
            for (size_t i = 0; i < spots.size(); i++) {
                const ImVec2 from(before[i].x, before[i].y), to(spots[i].x, spots[i].y);
                if (std::hypot(from.x - to.x, from.y - to.y) < U(6)) continue;
                form_trace(dl, from, to);
                dl->AddCircleFilled(from, U(7), kTheme.accent);
            }
        }
        std::array<int, kFormEleven> order; // the nearest last: they are in front
        for (int i = 0; i < kFormEleven; i++) order[size_t(i)] = i;
        std::sort(order.begin(), order.end(), [&](int a, int b) { return spots[size_t(a)].y < spots[size_t(b)].y; });
        for (const int i : order) {
            const team::PitchSpot&at = spots[size_t(i)];
            const ImVec2 lo(std::floor(at.x - plate / 2), std::floor(at.y - plate_h / 2));
            form_card(dl, renderer, v, team, i, lo, ImVec2(lo.x + plate, lo.y + plate_h));
        }
        team_strengths(dl, spots, v.strength, v.strength_after, plate, bottom, fit);
        const ImVec2 bench_lo(bench_x, top + 6 * fit), bench_hi(x1, bottom - 6 * fit);
        theme_panel(dl, bench_lo, bench_hi, kTheme.round_line);
        team_heading(dl, "shirt", ui::L("Bench"), bench_x + 12 * fit, bench_lo.y + 18 * fit, bench_w - 24 * fit);
        const float each = (bench_hi.y - bench_lo.y - 48 * fit) / float(kFormPlaces - kFormEleven);
        for (int i = kFormEleven; i < kFormPlaces; i++) {
            const float cy = bench_lo.y + 40 * fit + each * (float(i - kFormEleven) + 0.5f);
            form_card(dl, renderer, v, team, i, ImVec2(bench_x + 10 * fit, cy - 20.5f * fit), ImVec2(x1 - 10 * fit, cy + 20.5f * fit));
        }

       // The club's formations.
        const float list = bottom + 18 * fit, end = f.H - 58 * fit, gap = 8 * fit;
        const float w = (x1 - 14 * fit - x0 + gap) / kFormColumns, h = (end - list + gap) / kFormRows;
        for (int i = 0; i < kFormShown; i++) {
            const FormShape&s = v.shown[i];
            if (!s.item) continue;
            const int line = v.scroll + i;
            const ImVec2 a(x0 + w * float(i % kFormColumns), list + h * float(i / kFormColumns)), b(a.x + w - gap, a.y + h - gap);
            const bool on = v.mode == FormMode::Shapes && line == v.line, taken = line == v.current;
            const bool hover = free && kit_zone(a, b, kFormSet + line);
            if (hover && !on && moved && g_kit.clicked < 0 && g_form_drag.place < 0) g_kit.clicked = kFormLook + line;
            theme_plate(dl, a, b, on ? Plate::Chosen : hover ? Plate::Hover : Plate::Normal);
            if (taken && !on) outline_slanted(dl, a, b, 0, kTheme.on, U(2), -1, U(kTheme.round_line));
            const float pw = std::min((b.y - a.y - 14 * fit) * 1.45f, (b.x - a.x) * 0.36f), ph = pw / 1.45f, py = (a.y + b.y - ph) / 2, tx = a.x + pw + 18 * fit;
            form_small(dl, ImVec2(a.x + 8 * fit, py), ImVec2(a.x + 8 * fit + pw, py + ph), s.at,
                       on ? kTheme.on_soft : kTheme.edge, on ? kTheme.on_ink : taken ? kTheme.accent : kTheme.title);
            const float wrap = b.x - tx - U(8);
            const float px = form_name_px(s.name, wrap);
            const ImVec2 ts = text_size(g_st.fonts.heavy, px, s.name.c_str(), wrap);
            text_at(dl, g_st.fonts.heavy, px, ImVec2(tx, (a.y + b.y - ts.y) / 2), on ? kTheme.on_ink : kTheme.title, s.name.c_str(), wrap);
        }
        if (v.count > kFormShown) page_scroll(dl, x1 - 5 * fit, list, end, v.scroll, kFormShown, (v.count + kFormColumns - 1) / kFormColumns * kFormColumns);

        form_drag(dl, renderer, v, plate);
        const TeamPlayer &who = v.players[v.place];
        switch (v.mode) {
            case FormMode::Team:
                f.action(C_B, ui::L("Leave"), kFormBack, true);
                f.action(C_Y, ui::L("Options"), kFormOptionsOpen, true);
                f.action(C_X, ui::L("Formations"), kFormShapes, v.count > 0);
                f.action(C_A, ui::L("Move"), kFormOk, who.uid && !v.locked[v.place]);
                break;
            case FormMode::Carry:
                f.action(C_B, ui::L("Back"), kFormBack, true);
                f.action(C_A, ui::L("Put here"), kFormOk, !v.refuses[v.place]);
                break;
            case FormMode::Shapes:
                f.action(C_B, ui::L("Back"), kFormBack, true);
                f.action(C_A, ui::L("Choose"), kFormOk, true);
                break;
            case FormMode::Options: {
                f.action(C_B, ui::L("Back"), kFormBack, true);
                const char *const options[kFormOptions] = {ui::L("Formations"), ui::L("Special tactics"), ui::L("Key player"),
                                                           ui::L("Equipment"),  ui::L("Techniques"),      ui::L("Items")};
                bool can[kFormOptions];
                std::copy_n(v.can, kFormOptions, can);
                can[0] = can[0] && v.count > 0, can[1] = can[1] && !v.tactics.empty(), can[2] = can[2] && who.uid;
                const int before = g_kit.clicked;
                kit_menu(dl, who.uid ? who.name.c_str() : ui::L("Formation"), options, kFormOptions, v.option, kFormOption, can, ImVec2((x0 + x1) / 2, (top + bottom) / 2));
                if ((mouse.clicked || mouse.menu) && before < 0 && g_kit.clicked < 0) g_kit.clicked = kFormBack;
                break;
            }
            case FormMode::Tactics: {
                f.action(C_B, ui::L("Back"), kFormBack, true);
                const int before = g_kit.clicked;
                form_tactics(dl, v, ImVec2((x0 + x1) / 2, (top + bottom) / 2), f.cw * 0.7f);
                if ((mouse.clicked || mouse.menu) && before < 0 && g_kit.clicked < 0) g_kit.clicked = kFormBack;
                break;
            }
        }
        const char *const says = v.refused ? ui::L("This team cannot play like this.")
                                 : v.mode == FormMode::Team && !f.gamepad ? ui::L("Drag a player onto another to swap them.") : "";
        if (v.refused || text_size(g_st.fonts.text, 15, says).x <= f.right - x0) // the hint goes when the keys take its place
            kit_text(dl, g_st.fonts.text, 15, x0, f.H - 30 * fit, v.refused ? kTheme.less : kTheme.soft, says, f.right - x0);
    }
    return f.end(v.dark);
}

} // namespace
} // namespace frontend::pause_menu
