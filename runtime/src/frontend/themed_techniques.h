// The "Special Moves" page in the looks of themes.h, over the same view and with the same areas as techniques_page.h: the
// team on a line, the chosen player's card with their six techniques, and beside it the manuals of the bag, or who can be a
// partner. The same layout as in the DS games' engine. Included by pause_menu.cpp only, after themed_parts.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

constexpr ImU32 kKindGround[6] = {rgba(96, 112, 150), rgba(36, 126, 196), rgba(44, 146, 72), rgba(200, 58, 74), rgba(192, 128, 30), rgba(126, 88, 196)}; // of a technique: none, dribble, block, shot, save, skill

// The kind and the element of a technique, from the left; where its name starts.
float sheet_marks(const Sheet &b, const TeamTechnique &t, float x, float cy, float side, bool on, bool off) {
    const int kind = std::clamp(t.kind, 0, 5);
    const float light = off ? 0.55f : 1, round = b.orange ? 0 : 5;
    b.box(x, cy - side / 2, side, side, faded(kKindGround[kind], light), round);
    b.mark(kTeamKindIcons[kind], x + side / 2, cy, side * 0.72f, faded(IM_COL32_WHITE, light), kKindGround[kind]);
    const float ex = x + side + 8;
    if (const char *const sign = sheet_element(t.element)) {
        const ImU32 colour = kCard[t.element][b.theme == MenuTheme::VictoryLight ? 1 : 0];
        if (b.orange) b.box(ex, cy - 13, 26, 26, kCard[t.element][1]), b.frame(ex, cy - 13, 26, 26, 2, faded(IM_COL32_WHITE, light)), b.mark(sign, ex + 13, cy, 18, IM_COL32_WHITE, kCard[t.element][1]);
        else b.mark(sign, ex + 12, cy, 23, on ? IM_COL32_WHITE : faded(colour, light), on ? b.look.chosen : b.look.tile);
    }
    return ex + 34;
}

// What it costs, against the right side; where that starts.
float sheet_cost(const Sheet &b, const TeamTechnique &t, float right, float cy, ImU32 ink, ImU32 soft) {
    if (t.kind == 5 || t.cost <= 0) return right;
    char text[16];
    std::snprintf(text, sizeof text, "%d", t.cost);
    const float unit = std::min(b.wide(17, ui::L("TP"), Say::Bold), 34.0f);
    b.say(right - 38, cy, 20, ink, text, 38, 1, Say::Bold), b.say(right - 38 - unit, cy, 17, soft, ui::L("TP"), unit + 1, 0, Say::Bold);
    return right - 38 - unit - 10;
}

// Its name, the game's letter after it, how many there are.
void sheet_technique(const Sheet &b, const TeamTechnique &t, int count, float x, float cy, float right, ImU32 ink, ImU32 soft) {
    char many[16] = "";
    if (count > 1) std::snprintf(many, sizeof many, "x%d", count);
    float at = x + b.say(x, cy, 21, ink, t.name.c_str(), right - x - (t.sign ? 16 : 0) - (*many ? 40 : 0), 0, Say::Bold);
    if (t.sign) {
        const char sign[2] = {t.sign, 0};
        b.say(at + 3, cy - 6, 15, soft, sign, 13, 0, Say::Bold), at += 16;
    }
    if (*many) b.say(at + 8, cy, 19, soft, many, 32);
}

// One of the six: its name, its partners, its level, its cost.
void sheet_move(const Sheet &b, SDL_Renderer *renderer, const TechView &v, int i, float x, float y, float w, float h, bool free) {
    const TechSlot &s = v.slots[i];
    const bool here = i == v.slot, cursor = here && (v.mode == TechMode::Slots || v.mode == TechMode::Forget), hover = free && b.zone(x, y, w, h, kTechSlot + i);
    sheet_line(b, x, y, w, h, here, cursor, hover, v.fresh);
    const bool lit = cursor || b.orange;
    const ImU32 ink = lit ? IM_COL32_WHITE : b.look.title, soft = lit ? IM_COL32_WHITE : b.look.soft;
    const float cy = y + h / 2 - (b.orange ? 2 : 0);
    if (!s.known) {
        b.say(x + 90, cy, 19, lit ? IM_COL32_WHITE : b.look.off, i < kTechOwn ? ui::L("Not learned yet") : ui::L("Free: a manual can teach one"), w - 106);
        return;
    }
    const float name = sheet_marks(b, s.what, x + 14, cy, 32, cursor, false);
    float right = sheet_cost(b, s.what, x + w - 16, cy, ink, soft);
    if (!s.what.grown.empty()) {
        const float gw = std::min(b.wide(19, s.what.grown.c_str(), Say::Bold) + 1, 60.0f);
        b.say(right - gw, cy, 19, lit ? rgba(255, 244, 170) : b.look.gold, s.what.grown.c_str(), gw, 0, Say::Bold);
        right -= gw + 10;
    }
    constexpr float side = 34;
    for (int k = s.needs - 1; k >= 0; k--) { // who does it with them; a "+" for a place to give
        const float px = right - side, py = cy - side / 2;
        const int who = s.mate[k];
        if (who >= 0) {
            b.element_ground(px, py, side, side, v.players[who].element, b.orange ? 0 : 5);
            b.picture(renderer, v.players[who], px + 1, py + 1, side - 2, side - 2, s.fits[k] ? 1 : 0.4f);
        } else {
            b.box(px, py, side, side, b.orange ? kEmberDeep : b.look.track, 5);
            const ImU32 col = b.orange ? kPale : b.look.accent;
            b.box(px + 9, cy - 1.5f, side - 18, 3, col), b.box(px + side / 2 - 1.5f, py + 9, 3, side - 18, col);
        }
        if (who < 0 || !s.fits[k]) b.frame(px, py, side, side, 2, who < 0 ? b.orange ? kEmberSoft : b.look.soft : b.look.less, b.orange ? 0 : 5);
        right = px - 6;
    }
    sheet_technique(b, s.what, 1, name, cy, right - 4, ink, soft);
}

void sheet_manual(const Sheet &b, const TechManual &m, float x, float y, float w, float h, bool chosen, int line, bool free, bool moved) {
    const bool can = m.can == TechCan::Yes, hover = free && b.zone(x, y, w, h, kTechLearn + line);
    if (hover && !chosen && moved && g_kit.clicked < 0) g_kit.clicked = kTechOver + line;
    b.row(x, y, w, h, chosen, can, hover && can);
    const ImU32 ink = chosen ? faded(IM_COL32_WHITE, can ? 1 : 0.7f) : b.row_ink(false, can), soft = chosen || b.orange ? ink : can ? b.look.soft : b.look.off;
    const float cy = y + h / 2 - (b.orange ? 2 : 0), name = sheet_marks(b, m.what, x + 18, cy, 32, chosen, !can);
    float right = x + w - 18;
    if (can) {
        right = sheet_cost(b, m.what, right, cy, ink, soft);
    } else {
        const char *const why = m.can == TechCan::Known ? ui::L("Already known") : ui::L("Cannot learn it");
        const float ww = std::min(b.wide(18, why) + 1, w * 0.34f);
        b.say(right - ww, cy, 18, soft, why, ww);
        right -= ww + 10;
    }
    sheet_technique(b, m.what, m.count, name, cy, right, ink, soft);
}

// One who could take the place, or "Random": the face, the name.
void sheet_mate(const Sheet &b, SDL_Renderer *renderer, const TeamPlayer *who, float x, float y, float w, float h, bool chosen, bool can, bool here, bool fits, int area) {
    const bool hover = area >= 0 && can && b.zone(x, y, w, h, area);
    b.row(x, y, w, h, chosen, can, hover);
    const ImU32 ink = !fits ? b.look.less : b.row_ink(chosen, can || chosen);
    const float cy = y + h / 2 - (b.orange ? 2 : 0), side = h - 8;
    float left = x + 22, right = x + w - 16;
    if (who) {
        b.element_ground(left - 4, cy - side / 2, side, side, who->element, b.orange ? 0 : 5);
        b.picture(renderer, *who, left - 3, cy - side / 2 + 1, side - 2, side - 2, can ? 1 : 0.5f);
        left += side + 8;
    }
    if (here) b.dl->AddCircleFilled(b.at(right - 5, cy), 5 * b.s, chosen || b.orange ? IM_COL32_WHITE : b.look.accent), right -= 18;
    b.say(left, cy, 21, ink, who ? who->name.c_str() : ui::L("Random"), right - left, 0, Say::Bold);
}

int themed_techniques_page(SDL_Renderer *renderer, const TechView &v, const PageMouse &mouse) {
    Sheet b(mouse);
    b.ground(ui::L("Techniques"), "technique");
    static float mouse_x = 0, mouse_y = 0; // the mouse chooses a line when it moves, not when the list does
    const bool moved = mouse.inside && (mouse.x != mouse_x || mouse.y != mouse_y);
    if (mouse.inside) mouse_x = mouse.x, mouse_y = mouse.y;
    if (!v.ready) return b.end(v.dark);
    if (!v.count && !v.alone) {
        b.action(C_B, ui::L("Leave"), kTechBack);
        return b.end(v.dark);
    }
    const bool orange = b.orange, asks = v.mode == TechMode::Options || v.mode == TechMode::Sure, forget = v.mode == TechMode::Forget;
    const bool mates = v.mode == TechMode::Places || v.mode == TechMode::Mates;
    const TeamPlayer &who = v.players[v.player];
    sheet_team(b, renderer, v.alone ? &who : v.players, v.alone ? 1 : v.count, v.alone ? 0 : v.player, v.alone, !asks && !forget, kTechPlayer, kTechPlayerBefore, kTechPlayerAfter);

    // The player's card: what they have to do them with, then the six.
    constexpr float x = 44, y = 172, w = 578, h = 390, head = 92, inner = 12;
    b.card(x, y, w, h, 12);
    char text[256];
    std::snprintf(text, sizeof text, "%d/%d", v.tp, v.tp_max);
    const float free_x = sheet_head(b, renderer, who, x, y, w, head) + 24, gauge_y = y + head * 0.72f, tw = std::min(b.wide(21, text, Say::Bold) + 1, 100.0f);
    const float unit = b.say(free_x, gauge_y, 20, IM_COL32_WHITE, ui::L("TP"), 36, 0, Say::Bold) + 10, gauge = x + w - 18 - tw - 12 - free_x - unit;
    b.say(x + w - 18 - tw, gauge_y, 21, IM_COL32_WHITE, text, tw, 0, Say::Bold);
    if (gauge > 0) {
        b.box(free_x + unit, gauge_y - 4, gauge, 8, rgba(0, 0, 0, 0.35f), orange ? 0 : 4);
        if (v.tp > 0 && v.tp_max > 0) b.box(free_x + unit, gauge_y - 4, gauge * std::min(1.0f, float(v.tp) / float(v.tp_max)), 8, orange ? b.look.tp : IM_COL32_WHITE, orange ? 0 : 4);
    }
    for (int i = 0; i < kTechSlots; i++) sheet_move(b, renderer, v, i, x + inner, y + head + 8 + 48 * float(i), w - 2 * inner, 42, !asks && (!forget || i >= kTechOwn));
    sheet_words(b, x, orange ? 574 : 578, w, orange ? 46 : 56, v.about);

    constexpr float lx = 652, lw = 584, rw = lw - 20, top = 212, step = 52, high = 44;
    const float title_y = orange ? 180 : 186;
    sheet_list(b, lx, top, lw, kTechLines * step);
    if (mates) {
        // Who does it with them, when they are two; then who could take the chosen place: nobody, and the team two by two.
        const TechSlot &s = v.slots[v.slot];
        std::snprintf(text, sizeof text, ui::L("Partners: %s"), s.what.name.c_str());
        b.say(lx, title_y, 24, b.look.title, text, rw, 0, Say::Bold);
        constexpr float each = (rw - 10) / 2;
        const bool two = s.needs > 1;
        const float row = 8 * step / float(kTechPlayers / 2 + (two ? 2 : 1));
        for (int k = 0; two && k < s.needs; k++) {
            const int player = s.mate[k];
            const float px = lx + float(k) * (each + 10);
            sheet_mate(b, renderer, player >= 0 ? &v.players[player] : nullptr, px, top, each, row - 6, k == v.place && v.mode == TechMode::Places, true, false, player < 0 || s.fits[k], kTechPlace + k);
            if (k == v.place && v.mode == TechMode::Mates) b.frame(px - 2, top - 2, each + 4, row - 2, 3, orange ? b.look.chosen_edge : b.look.accent, 5);
        }
        const float from = top + (two ? row + 6 : 0), then = (top + 8 * step - from) / float(kTechPlayers / 2 + 1);
        for (int i = 0; i <= v.count; i++) {
            const bool here = i ? s.mate[v.place] == i - 1 : s.mate[v.place] < 0;
            sheet_mate(b, renderer, i ? &v.players[i - 1] : nullptr, i && i % 2 == 0 ? lx + each + 10 : lx, from + then * float((i + 1) / 2), i ? each : rw, then - 6,
                       v.mode == TechMode::Mates && i == v.mate, v.can_mate[i], here, true, kTechMate + i);
        }
    } else {
        b.say(lx, title_y, 24, b.look.title, ui::L("Manuals"), rw, 0, Say::Bold);
        for (int i = 0; i < kTechLines; i++) {
            if (!v.shown[i].there) continue;
            const bool on = v.mode != TechMode::Slots && v.mode != TechMode::Options && v.scroll + i == v.line;
            sheet_manual(b, v.shown[i], lx, top + step * float(i), rw, high, on && !forget, v.scroll + i, !asks && !forget, moved);
            if (on && forget) b.frame(lx, top + step * float(i), rw, high, 3, orange ? b.look.chosen_edge : b.look.accent, 5);
        }
        if (!v.lines) b.say(lx + 8, top + 26, 22, orange ? IM_COL32_WHITE : b.look.soft, ui::L("No manual in the bag."), rw - 16);
        if (v.lines > kTechLines) b.scroll(lx + lw - 12, top, step * kTechLines - 8, v.scroll, kTechLines, v.lines);
    }

    // The keys, and what opens over the page.
    switch (v.mode) {
        case TechMode::Slots: {
            const bool empty = v.slot >= kTechOwn && !v.slots[v.slot].known;
            b.action(C_B, ui::L("Leave"), kTechBack);
            b.action(C_Y, ui::L("Options"), kTechOptionsOpen);
            b.action(C_A, empty ? ui::L("Learn") : ui::L("Partners"), kTechOk, empty ? v.lines > 0 && !v.no_learning : v.slots[v.slot].needs && v.slots[v.slot].can_set);
            if (mouse.menu && g_kit.clicked < 0) g_kit.clicked = kTechOptionsOpen;
            break;
        }
        case TechMode::Manuals: {
            const int line = v.line - v.scroll;
            b.action(C_B, ui::L("Back"), kTechBack);
            b.action(C_A, ui::L("Learn"), kTechOk, line >= 0 && line < kTechLines && v.shown[line].there && v.shown[line].can == TechCan::Yes);
            break;
        }
        case TechMode::Forget:
            b.action(C_B, ui::L("Back"), kTechBack);
            b.action(C_A, ui::L("Forget"), kTechOk);
            std::snprintf(text, sizeof text, ui::L("Which one goes, for %s?"), v.learning.c_str());
            b.say(x, orange ? 666 : 675, 22, b.look.title, text, b.right - x - 12, 0, Say::Bold);
            break;
        case TechMode::Places: case TechMode::Mates:
            b.action(C_B, ui::L("Back"), kTechBack);
            b.action(C_A, ui::L("Choose"), kTechOk, v.mode == TechMode::Places || v.can_mate[v.mate]);
            break;
        case TechMode::Sure:
            b.action(C_B, ui::L("Back"), kTechBack);
            if (v.forgetting.empty()) std::snprintf(text, sizeof text, ui::L("Teach %s to %s?"), v.learning.c_str(), who.name.c_str());
            else std::snprintf(text, sizeof text, ui::L("Forget %s and learn %s?"), v.forgetting.c_str(), v.learning.c_str());
            b.veil();
            b.panel(330, 260, 620, 190);
            b.lines(360, 318, 24, 32, b.look.ink, text, 560, 2, 0.5f, Say::Bold);
            b.answers(640, 380, v.yes, {.yes = kTechYes, .no = kTechNo});
            break;
        case TechMode::Options: {
            b.action(C_B, ui::L("Back"), kTechBack);
            const char *const options[kTechOptions] = {ui::L("Learn"), ui::L("Items"), ui::L("Equipment"), ui::L("Formation")};
            const bool can[kTechOptions] = {v.lines > 0 && !v.no_learning, !v.alone, !v.alone, !v.alone};
            const int before = g_kit.clicked;
            b.veil();
            b.menu(who.name.c_str(), options, kTechOptions, v.option, kTechOption, can, x + w / 2, y + h / 2);
            if ((mouse.clicked || mouse.menu) && before < 0 && g_kit.clicked < 0) g_kit.clicked = kTechBack;
        }
    }
    return b.end(v.dark);
}

} // namespace
} // namespace frontend::pause_menu
