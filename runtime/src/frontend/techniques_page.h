// The game's "Special Moves" screen as one page (game/techniques_view.h), in the look of theme.h: the team on a line, the
// chosen player with their six techniques, and beside them the manuals of the bag, or who can be a partner; a place left free is the game's to fill. The same as in
// the DS games' engine. Included by pause_menu.cpp only, after page_parts.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

// The kind and the element of a technique, by their pictures, from the left; where its name starts.
float tech_marks(ImDrawList *dl, const TeamTechnique &t, float x, float cy, bool on, bool off) {
    const int kind = std::clamp(t.kind, 0, 5);
    const ImU32 ink = on ? kTheme.on_ink : off ? kTheme.off_ink : kTheme.kind[kind];
    draw_icon(dl, kTeamKindIcons[kind], ImVec2(x + U(13), cy), U(24), ink, on ? kTheme.on : kTheme.plate_bottom, 0);
    if (t.element >= 1 && t.element <= 4)
        team_element_icon(dl, t.element, ImVec2(x + U(41), cy), U(20), on ? kTheme.on_ink : faded(kTheme.element[t.element], off ? 0.5f : 1), on ? kTheme.on : kTheme.plate_bottom);
    return x + U(60);
}

// What it costs, against the right side; where that starts.
float tech_cost(ImDrawList *dl, const TeamTechnique &t, float right, float cy, ImU32 ink, ImU32 soft) {
    if (t.kind == 5 || t.cost <= 0) return right;
    char text[16];
    std::snprintf(text, sizeof text, "%d", t.cost);
    const float number = U(36), unit = std::min(text_size(g_st.fonts.label, 14, ui::L("TP")).x, U(30));
    kit_text(dl, g_st.fonts.heavy, 19, right - number, cy, ink, text, number, 1);
    kit_text(dl, g_st.fonts.label, 14, right - number - unit, cy, soft, ui::L("TP"), unit);
    return right - number - unit - U(10);
}

// One of the six: its name, its partners, its level, its cost.
void tech_slot(ImDrawList *dl, SDL_Renderer *renderer, const TechView &v, int i, ImVec2 lo, ImVec2 hi, bool free) {
    const TechSlot &s = v.slots[i];
    const bool chosen = i == v.slot, hover = free && kit_zone(lo, hi, kTechSlot + i);
    fill_slanted(dl, lo, hi, kTheme.lean, hover || chosen ? kTheme.hover : kTheme.band, hover || chosen ? kTheme.hover : kTheme.band, -1, U(kTheme.round_line));
    const bool active = v.mode == TechMode::Slots || v.mode == TechMode::Forget;
    if (chosen) outline_slanted(dl, lo, hi, kTheme.lean, kTheme.on, U(active ? 3 : 1.5f), -1, U(kTheme.round_line));
    if (chosen && v.fresh > 0) fill_slanted(dl, lo, hi, kTheme.lean, faded(kTheme.more, 0.4f * v.fresh), faded(kTheme.more, 0.4f * v.fresh), -1, U(kTheme.round_line));
    const float cy = (lo.y + hi.y) / 2, x = lo.x + U(14);
    if (!s.known) {
        const char *const says = i < kTechOwn ? ui::L("Not learned yet") : ui::L("Free: a manual can teach one");
        kit_text(dl, g_st.fonts.text, 17, x + U(60), cy, kTheme.off_ink, says, hi.x - U(16) - x - U(60));
        return;
    }
    const float name = tech_marks(dl, s.what, x, cy, false, false);
    float right = tech_cost(dl, s.what, hi.x - U(16), cy, kTheme.title, kTheme.soft);
    if (!s.what.grown.empty()) {
        const float w = std::min(text_size(g_st.fonts.heavy, 17, s.what.grown.c_str()).x, U(56));
        kit_text(dl, g_st.fonts.heavy, 17, right - w, cy, kTheme.accent, s.what.grown.c_str(), w);
        right -= w + U(12);
    }
    const float side = std::min(hi.y - lo.y - U(12), U(34));
    for (int k = s.needs - 1; k >= 0; k--) { // who does it with them; a "+" for a place to give
        const ImVec2 a(right - side, cy - side / 2), b(right, cy + side / 2);
        const int who = s.mate[k];
        if (who >= 0) {
            page_face(dl, renderer, v.players[who], a, b, U(kTheme.round_button), s.fits[k] ? 1.0f : 0.4f, ImDrawFlags_RoundCornersAll);
        } else {
            dl->AddRectFilled(a, b, kTheme.ground, U(kTheme.round_button));
            const ImVec2 c((a.x + b.x) / 2, cy);
            const float arm = side * 0.25f, thick = std::max(U(1.5f), 1.0f);
            dl->AddRectFilled(ImVec2(c.x - arm, c.y - thick), ImVec2(c.x + arm, c.y + thick), kTheme.accent);
            dl->AddRectFilled(ImVec2(c.x - thick, c.y - arm), ImVec2(c.x + thick, c.y + arm), kTheme.accent);
        }
        if (who < 0 || !s.fits[k]) dl->AddRect(a, b, who < 0 ? kTheme.soft : kTheme.less, U(kTheme.round_button), 0, U(2));
        right = a.x - U(6);
    }
    const float room = right - U(8) - name - (s.what.sign ? U(16) : 0);
    const float used = kit_text(dl, g_st.fonts.heavy, 20, name, cy, kTheme.title, s.what.name.c_str(), room);
    kit_sign(dl, s.what.sign, name + used, cy, 14);
}

void tech_manual(ImDrawList *dl, const TechManual &m, ImVec2 lo, ImVec2 hi, bool chosen, int line, bool free, bool mouse_moved) {
    const bool can = m.can == TechCan::Yes, hover = free && kit_zone(lo, hi, kTechLearn + line);
    if (hover && !chosen && mouse_moved && g_kit.clicked < 0) g_kit.clicked = kTechOver + line;
    theme_plate(dl, lo, hi, chosen ? Plate::Chosen : !can ? Plate::Off : hover ? Plate::Hover : Plate::Normal);
    const ImU32 ink = chosen ? (can ? kTheme.on_ink : faded(kTheme.on_ink, 0.6f)) : can ? kTheme.title : kTheme.off_ink, soft = chosen ? kTheme.on_soft : can ? kTheme.soft : kTheme.off_ink;
    const float cy = (lo.y + hi.y) / 2, x = tech_marks(dl, m.what, lo.x + U(14), cy, chosen, !can);
    float right = hi.x - U(16);
    if (can) {
        right = tech_cost(dl, m.what, right, cy, ink, soft);
    } else {
        const char *const why = m.can == TechCan::Known ? ui::L("Already known") : ui::L("Cannot learn it");
        const float w = std::min(text_size(g_st.fonts.text, 15, why).x, (hi.x - lo.x) * 0.32f);
        kit_text(dl, g_st.fonts.text, 15, right - w, cy, soft, why, w, 1);
        right -= w + U(10);
    }
    char text[16] = "";
    if (m.count > 1) std::snprintf(text, sizeof text, "x%d", m.count);
    float used = kit_text(dl, g_st.fonts.heavy, 19, x, cy, ink, m.what.name.c_str(), right - x - (*text ? U(34) : 0) - (m.what.sign ? U(16) : 0));
    used += kit_sign(dl, m.what.sign, x + used, cy, 13);
    if (*text) kit_text(dl, g_st.fonts.label, 15, x + used + U(8), cy, soft, text, U(28));
}

// One who could take the place: the face, the name.
void tech_mate(ImDrawList *dl, SDL_Renderer *renderer, const TeamPlayer *who, ImVec2 lo, ImVec2 hi, bool chosen, bool can, bool here, int area) {
    const bool hover = can && kit_zone(lo, hi, area);
    theme_plate(dl, lo, hi, chosen ? Plate::Chosen : !can ? Plate::Off : hover ? Plate::Hover : Plate::Normal);
    const ImU32 ink = chosen ? (can ? kTheme.on_ink : faded(kTheme.on_ink, 0.6f)) : can ? kTheme.title : kTheme.off_ink;
    const float cy = (lo.y + hi.y) / 2, h = hi.y - lo.y;
    float x = lo.x + U(16), right = hi.x - U(12);
    if (who) {
        page_face(dl, renderer, *who, ImVec2(lo.x + 1, lo.y + 1), ImVec2(lo.x + h, hi.y - 1), U(kTheme.round_line), can ? 1.0f : 0.4f);
        x = lo.x + h + U(10);
    }
    if (here) {
        dl->AddCircleFilled(ImVec2(right - U(5), cy), U(5), chosen ? kTheme.on_ink : kTheme.on);
        right -= U(18);
    }
    kit_text(dl, g_st.fonts.heavy, 18, x, cy, ink, who ? who->name.c_str() : ui::L("Random"), right - x);
}

int draw_techniques_page(SDL_Renderer *renderer, const TechView &v, const PageMouse &mouse, float width, float height) {
    KitFrame f(width, height, mouse);
    ImDrawList *dl = f.dl;
    const float fit = f.fit, x0 = f.x0, x1 = f.x1, gap = 8 * fit;
    static float mouse_x = 0, mouse_y = 0; // the mouse chooses a line when it moves, not when the list does
    const bool moved = mouse.inside && (mouse.x != mouse_x || mouse.y != mouse_y);
    if (mouse.inside) mouse_x = mouse.x, mouse_y = mouse.y;
    page_title(f, ui::L("Techniques"));
    if (v.ready && (v.count || v.alone)) {
        const bool asks = v.mode == TechMode::Options || v.mode == TechMode::Sure, forget = v.mode == TechMode::Forget;
        const bool mates = v.mode == TechMode::Places || v.mode == TechMode::Mates;
        const float strip = 84 * fit, side = page_team(f, renderer, v.alone ? v.players + v.player : v.players, v.alone ? 1 : v.count, v.alone ? 0 : v.player, v.alone, !asks && !forget, kTechPlayer, strip);

        const float top = strip + side + 18 * fit, bottom = f.H - 62 * fit, split = x0 + f.cw * 0.54f;
        const ImVec2 lo(x0, top), hi(split - 14 * fit, bottom);
        theme_panel(dl, lo, hi);
        const float w = hi.x - lo.x, h = hi.y - lo.y, head = h * 0.235f, words = std::min(U(62), h * 0.14f);
        const TeamPlayer &who = v.players[v.player];
        page_portrait(dl, renderer, who, ImVec2(lo.x + 1, lo.y + 1), ImVec2(lo.x + head * 1.5f, lo.y + head), 24 * fit, U(kTheme.round_panel));

      // Who, and what they have to do them with.
        const float x = lo.x + head * 1.5f + 14 * fit, name_y = lo.y + head * 0.32f, gauge_y = lo.y + head * 0.7f, end = hi.x - 16 * fit;
        float at = x + kit_text(dl, g_st.fonts.heavy, 26, x, name_y, kTheme.title, who.name.c_str(), (end - x) * 0.5f) + U(12);
        if (who.element >= 1 && who.element <= 4) {
            team_element_icon(dl, who.element, ImVec2(at + U(11), name_y), U(22), kTheme.element[who.element], kTheme.panel_top);
            at += U(32);
        }
        char text[160];
        std::snprintf(text, sizeof text, "%s  %s %d", kit_position(who.position, false), ui::L("Lv."), who.level);
        kit_text(dl, g_st.fonts.label, 17, at, name_y, kTheme.soft, text, end - at);
        std::snprintf(text, sizeof text, "%d / %d", v.tp, v.tp_max);
        const float unit = kit_text(dl, g_st.fonts.label, 16, x, gauge_y, kTheme.accent, ui::L("TP"), U(34)) + U(10), says = U(92);
        page_gauge(dl, ImVec2(x + unit, gauge_y - U(4)), end - says - x - unit, U(8), v.tp, 0, v.tp_max, kCyan);
        kit_text(dl, g_st.fonts.heavy, 17, end - says, gauge_y, kTheme.title, text, says, 1);

        const float first = lo.y + head + 10 * fit, sh = (hi.y - words - first) / float(kTechSlots);
        for (int i = 0; i < kTechSlots; i++) {
            const ImVec2 a(lo.x + 12 * fit, first + sh * float(i)), b(hi.x - 12 * fit, a.y + sh - 6 * fit);
            tech_slot(dl, renderer, v, i, a, b, !asks && (!forget || i >= kTechOwn));
        }
        const float wrap = w - U(36);
        const ImVec2 ts = text_size(g_st.fonts.text, 16, v.about.c_str(), wrap);
        text_at(dl, g_st.fonts.text, 16, ImVec2(lo.x + U(18), hi.y - words + (words - ts.y) / 2 - 2 * fit), kTheme.ink, v.about.c_str(), wrap);

        const float lx = split + 6 * fit, rx = x1 - 12 * fit, title = 40 * fit;
        if (mates) {
          // The places on the title's line, then who could take the chosen one: nobody, and the team two by two.
            const TechSlot &s = v.slots[v.slot];
            std::snprintf(text, sizeof text, ui::L("Partners: %s"), s.what.name.c_str());
            kit_text(dl, g_st.fonts.heavy, 20, lx, top + title / 2 - 4 * fit, kTheme.accent, text, rx - lx);
            const float all = bottom - top - title, tall = s.needs > 1 ? all * 0.15f : 0, list = top + title + tall;
            for (int k = 0; k < s.needs && tall > 0; k++) {
                const float each = (rx - lx - gap) / 2;
                const ImVec2 a(lx + float(k) * (each + gap), top + title), b(a.x + each, a.y + tall - 2 * gap);
                const bool on = k == v.place;
                const int player = s.mate[k];
                fill_slanted(dl, a, b, kTheme.lean, kit_zone(a, b, kTechPlace + k) || on ? kTheme.hover : kTheme.band, on ? kTheme.hover : kTheme.band, -1, U(kTheme.round_line));
                if (on) outline_slanted(dl, a, b, kTheme.lean, kTheme.on, U(v.mode == TechMode::Places ? 3 : 1.5f), -1, U(kTheme.round_line));
                const float bh = b.y - a.y, tx = a.x + bh + U(10);
                if (player >= 0) page_face(dl, renderer, v.players[player], ImVec2(a.x + 2, a.y + 2), ImVec2(a.x + bh, b.y - 2), U(kTheme.round_line), s.fits[k] ? 1.0f : 0.4f);
                kit_text(dl, g_st.fonts.heavy, 18, tx, (a.y + b.y) / 2, player < 0 ? kTheme.off_ink : s.fits[k] ? kTheme.title : kTheme.less,
                         player >= 0 ? v.players[player].name.c_str() : ui::L("Random"), b.x - tx - U(8));
            }
            const float row = (bottom - list) / float(kTechPlayers / 2 + 1), each = (rx - lx - gap) / 2;
            for (int i = 0; i <= v.count; i++) {
                const int line = i ? (i + 1) / 2 : 0;
                const ImVec2 a(i && i % 2 == 0 ? lx + each + gap : lx, list + row * float(line)), b(i ? a.x + each : rx, a.y + row - 6 * fit);
                const bool here = i ? s.mate[v.place] == i - 1 : s.mate[v.place] < 0;
                tech_mate(dl, renderer, i ? &v.players[i - 1] : nullptr, a, b, v.mode == TechMode::Mates && i == v.mate, v.can_mate[i], here, kTechMate + i);
            }
        } else {
            kit_text(dl, g_st.fonts.heavy, 20, lx, top + title / 2 - 4 * fit, kTheme.accent, ui::L("Manuals"), rx - lx);
            const float list = top + title, row = (bottom - list) / float(kTechLines);
            for (int i = 0; i < kTechLines; i++) {
                if (!v.shown[i].there) continue;
                const ImVec2 a(lx, list + row * float(i)), b(rx, a.y + row - gap);
                const bool on = v.mode != TechMode::Slots && v.mode != TechMode::Options && v.scroll + i == v.line;
                tech_manual(dl, v.shown[i], a, b, on, v.scroll + i, !asks && !forget, moved);
            }
            if (!v.lines) kit_text(dl, g_st.fonts.bold, 18, lx, list + U(30), kTheme.soft, ui::L("No manual in the bag."), rx - lx);
            if (v.lines > kTechLines) page_scroll(dl, x1 - 6 * fit, list, bottom - gap, v.scroll, kTechLines, v.lines);
        }

        const bool can_learn = v.mode == TechMode::Manuals && v.shown[v.line - v.scroll].there && v.shown[v.line - v.scroll].can == TechCan::Yes;
        switch (v.mode) {
            case TechMode::Slots: {
                const bool empty = v.slot >= kTechOwn && !v.slots[v.slot].known;
                f.action(C_B, ui::L("Leave"), kTechBack, true);
                f.action(C_Y, ui::L("Options"), kTechOptionsOpen, true);
                f.action(C_A, empty ? ui::L("Learn") : ui::L("Partners"), kTechOk, empty ? v.lines > 0 && !v.no_learning : v.slots[v.slot].needs && v.slots[v.slot].can_set);
                break;
            }
            case TechMode::Manuals:
                f.action(C_B, ui::L("Back"), kTechBack, true);
                f.action(C_A, ui::L("Learn"), kTechOk, can_learn);
                break;
            case TechMode::Forget:
                f.action(C_B, ui::L("Back"), kTechBack, true);
                f.action(C_A, ui::L("Forget"), kTechOk, true);
                std::snprintf(text, sizeof text, ui::L("Which one goes, for %s?"), v.learning.c_str());
                kit_text(dl, g_st.fonts.bold, 18, x0, f.action_y, kTheme.accent, text, std::max(0.0f, f.right - x0));
                break;
            case TechMode::Places: case TechMode::Mates:
                f.action(C_B, ui::L("Back"), kTechBack, true);
                f.action(C_A, ui::L("Choose"), kTechOk, v.mode == TechMode::Places || v.can_mate[v.mate]);
                break;
            case TechMode::Sure: {
                f.action(C_B, ui::L("Back"), kTechBack, true);
                if (v.forgetting.empty()) std::snprintf(text, sizeof text, ui::L("Teach %s to %s?"), v.learning.c_str(), who.name.c_str());
                else std::snprintf(text, sizeof text, ui::L("Forget %s and learn %s?"), v.forgetting.c_str(), v.learning.c_str());
                kit_question(dl, text, v.yes, {.yes = kTechYes, .no = kTechNo}, ImVec2(f.W / 2, (top + bottom) / 2), f.cw * 0.6f);
                break;
            }
            case TechMode::Options: {
                f.action(C_B, ui::L("Back"), kTechBack, true);
                const char *const options[kTechOptions] = {ui::L("Learn"), ui::L("Items"), ui::L("Equipment"), ui::L("Formation")};
                const bool can[kTechOptions] = {v.lines > 0 && !v.no_learning, !v.alone, !v.alone, !v.alone};
                const int before = g_kit.clicked;
                kit_menu(dl, who.name.c_str(), options, kTechOptions, v.option, kTechOption, can, ImVec2(split, (top + bottom) / 2));
                if ((mouse.clicked || mouse.menu) && before < 0 && g_kit.clicked < 0) g_kit.clicked = kTechBack;
            }
        }
    }
    if (v.ready && !v.count) f.action(C_B, ui::L("Leave"), kTechBack, true);
    return f.end(v.dark);
}

} // namespace
} // namespace frontend::pause_menu
