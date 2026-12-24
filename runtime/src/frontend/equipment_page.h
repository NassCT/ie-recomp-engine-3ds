// The game's "Equipment" screen as one page (game/equipment_view.h), in the look of theme.h: the team on a line, the chosen
// player with what they wear and their stats, and what the bag has for the chosen place, each thing with what it would
// change. The same as in the DS games' engine. Included by pause_menu.cpp only, after page_parts.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

// The pictures of the seven stats in the sheet's order, then FP and TP by their letters.
const char *equip_stat_icon(int stat) {
    const char *const names[7] = {"boot", "power", "target", "shield", "speed", "battery", "fist"};
    return stat < 7 ? names[stat] : nullptr;
}

const char *equip_slot(int slot) {
    const char *const names[kEquipSlots] = {ui::L("Boots"), ui::L("Accessory 1"), ui::L("Accessory 2"), ui::L("Gloves")};
    return names[slot];
}

void equip_mark(ImDrawList *dl, int stat, ImVec2 center, float size, ImU32 col, ImU32 cut) {
    if (const char *const name = equip_stat_icon(stat)) draw_icon(dl, name, center, size, col, cut, 0);
    else kit_text(dl, g_st.fonts.label, 14, center.x - U(14), center.y, col, stat == 7 ? ui::L("FP") : ui::L("TP"), U(28), 0.5f);
}

// What a thing changes, from the right: "+6" beside the picture of the stat. The width taken.
float equip_changes(ImDrawList *dl, const int (&change)[kEquipStats], float right, float cy, float room, bool on) {
    float x = right;
    for (int i = kEquipStats - 1; i >= 0; i--) {
        if (!change[i]) continue;
        char text[16];
        std::snprintf(text, sizeof text, "%+d", change[i]);
        const float number = std::min(text_size(g_st.fonts.heavy, 18, text).x + U(1), U(44)), each = number + U(i < 7 ? 26 : 32);
        if (right - x + each > room) break;
        const ImU32 col = on ? (change[i] > 0 ? kTheme.more_ground : kTheme.less_ground) : change[i] > 0 ? kTheme.more : kTheme.less;
        kit_text(dl, g_st.fonts.heavy, 18, x - number, cy, col, text, number, 1);
        equip_mark(dl, i, ImVec2(x - each + U(i < 7 ? 10 : 13), cy), U(20), on ? kTheme.on_ink : kTheme.soft, on ? kTheme.on : kTheme.plate_bottom);
        x -= each + U(14);
    }
    return right - x;
}

void equip_line(ImDrawList *dl, const EquipItem &item, ImVec2 lo, ImVec2 hi, bool chosen, int line, bool free, bool mouse_moved) {
    const bool hover = free && kit_zone(lo, hi, kEquipWear + line);
    if (hover && !chosen && mouse_moved && g_kit.clicked < 0) g_kit.clicked = kEquipOver + line;
    theme_plate(dl, lo, hi, chosen ? Plate::Chosen : hover ? Plate::Hover : Plate::Normal);
    const ImU32 ink = chosen ? kTheme.on_ink : kTheme.title;
    const float cy = (lo.y + hi.y) / 2, h = hi.y - lo.y, right = hi.x - U(16), x = lo.x + U(58);
    draw_icon(dl, page_item_icon(item.kind), ImVec2(lo.x + U(30), cy), std::min(U(26), h * 0.6f), ink, chosen ? kTheme.on : kTheme.plate_bottom, 0);
    const float room = right - equip_changes(dl, item.change, right, cy, (hi.x - lo.x) * 0.5f, chosen) - U(10) - x;
    if (item.count <= 1) {
        kit_text(dl, g_st.fonts.heavy, 20, x, cy, ink, item.name.c_str(), room);
        return;
    }
    char text[16];
    std::snprintf(text, sizeof text, "x%d", item.count);
    const float end = x + kit_text(dl, g_st.fonts.heavy, 20, x, cy, ink, item.name.c_str(), room - U(42)) + U(10);
    kit_text(dl, g_st.fonts.label, 16, end, cy, chosen ? kTheme.on_soft : kTheme.soft, text, U(34));
}

// What is worn there, over the list: nothing to choose.
void equip_worn(ImDrawList *dl, const EquipItem &item, ImVec2 lo, ImVec2 hi) {
    theme_plate(dl, lo, hi, Plate::Normal);
    const float cy = (lo.y + hi.y) / 2, right = hi.x - U(16), x = lo.x + U(58), says = U(110);
    draw_icon(dl, page_item_icon(item.kind), ImVec2(lo.x + U(30), cy), std::min(U(26), (hi.y - lo.y) * 0.6f), kTheme.title, kTheme.plate_bottom, 0);
    kit_text(dl, g_st.fonts.heavy, 18, right - says, cy, kCyan, ui::L("Worn"), says, 1);
    kit_text(dl, g_st.fonts.heavy, 20, x, cy, kTheme.title, item.name.c_str(), right - says - U(10) - x);
}

int draw_equipment_page(SDL_Renderer *renderer, const EquipView &v, const PageMouse &mouse, float width, float height) {
    KitFrame f(width, height, mouse);
    ImDrawList *dl = f.dl;
    const float fit = f.fit, x0 = f.x0, x1 = f.x1, gap = 8 * fit;
    static float mouse_x = 0, mouse_y = 0; // the mouse chooses a line when it moves, not when the list does
    const bool moved = mouse.inside && (mouse.x != mouse_x || mouse.y != mouse_y);
    if (mouse.inside) mouse_x = mouse.x, mouse_y = mouse.y;
    page_title(f, ui::L("Equipment"));
    if (v.ready && v.count) {
        const bool free = v.mode == EquipMode::Slots || v.mode == EquipMode::List;
       // The team, all on one line, the chosen one framed.
        const float strip = 84 * fit, side = page_team(f, renderer, v.players, v.count, v.player, v.alone, free, kEquipPlayer, strip);

        const float top = strip + side + 18 * fit, bottom = f.H - 62 * fit, split = x0 + f.cw * 0.52f;
        const ImVec2 lo(x0, top), hi(split - 14 * fit, bottom);
        theme_panel(dl, lo, hi);
        const float w = hi.x - lo.x, h = hi.y - lo.y, face = std::min(h * 0.60f, w * 0.38f), words = std::min(U(66), h * 0.15f);
        const TeamPlayer &who = v.players[v.player];
        page_portrait(dl, renderer, who, ImVec2(lo.x + 1, lo.y + 1), ImVec2(lo.x + face + 8 * fit, lo.y + h * 0.60f), 34 * fit, U(kTheme.round_panel));

       // Their name, then the places.
        const float x = lo.x + face + 18 * fit, room = hi.x - 14 * fit - x, name_y = lo.y + 28 * fit;
        float at = x + kit_text(dl, g_st.fonts.heavy, 26, x, name_y, kTheme.title, who.name.c_str(), room * 0.5f) + U(12);
        if (who.element >= 1 && who.element <= 4) {
            team_element_icon(dl, who.element, ImVec2(at + U(11), name_y), U(22), kTheme.element[who.element], kTheme.panel_top);
            at += U(32);
        }
        char text[160];
        std::snprintf(text, sizeof text, "%s  %s %d", kit_position(who.position, false), ui::L("Lv."), who.level);
        kit_text(dl, g_st.fonts.label, 17, at, name_y, kTheme.soft, text, hi.x - 14 * fit - at);
        const int slots = v.keeper ? kEquipSlots : kEquipSlots - 1;
        const float first = lo.y + 54 * fit, sh = (h * 0.60f - 54 * fit) / float(kEquipSlots);
        for (int i = 0; i < slots; i++) {
            const ImVec2 a(x, first + sh * float(i)), b(x + room, a.y + sh - 7 * fit);
            const bool on = i == v.slot, hover = free && kit_zone(a, b, kEquipSlot + i);
            fill_slanted(dl, a, b, kTheme.lean, hover || on ? kTheme.hover : kTheme.band, hover || on ? kTheme.hover : kTheme.band, -1, U(kTheme.round_line));
            if (on) outline_slanted(dl, a, b, kTheme.lean, kTheme.on, U(v.mode == EquipMode::Slots ? 3 : 1.5f), -1, U(kTheme.round_line));
            if (on && v.fresh > 0) fill_slanted(dl, a, b, kTheme.lean, faded(kTheme.more, 0.4f * v.fresh), faded(kTheme.more, 0.4f * v.fresh), -1, U(kTheme.round_line));
            const float mid = (a.y + b.y) / 2, bh = b.y - a.y, tx = a.x + U(56);
            const int kinds[kEquipSlots] = {22, 24, 25, 23};
            draw_icon(dl, page_item_icon(v.worn[i].item ? v.worn[i].kind : kinds[i]), ImVec2(a.x + U(29), mid), std::min(U(26), bh * 0.6f), v.worn[i].item ? kTheme.title : kTheme.off_ink, kTheme.plate_bottom, 0);
            kit_text(dl, g_st.fonts.text, 14, tx, mid - bh * 0.24f, kTheme.soft, i == kEquipSlots - 1 ? ui::L("Gloves (the whole team's)") : equip_slot(i), b.x - tx - U(10));
            kit_text(dl, g_st.fonts.heavy, 19, tx, mid + bh * 0.17f, v.worn[i].item ? kTheme.title : kTheme.off_ink, v.worn[i].item ? v.worn[i].name.c_str() : ui::L("Nothing"), b.x - tx - U(10));
        }

       // The stats, and what the chosen thing would do to them.
        const float sy = lo.y + h * 0.60f + 12 * fit, sb = hi.y - words, sw = (w - 24 * fit) / kEquipStats;
        for (int i = 0; i < kEquipStats; i++) {
            const ImVec2 a(lo.x + 12 * fit + sw * float(i), sy), b(a.x + sw - 5 * fit, sb);
            const float cx = (a.x + b.x) / 2, bh = b.y - a.y;
            dl->AddRectFilled(a, b, kTheme.ground, U(kTheme.round_button));
            equip_mark(dl, i, ImVec2(cx, a.y + bh * 0.22f), std::min(U(22), bh * 0.3f), kTheme.accent, kTheme.ground);
            std::snprintf(text, sizeof text, "%d", v.stats[i]);
            kit_text(dl, g_st.fonts.heavy, 20, a.x, a.y + bh * 0.53f, kTheme.title, text, b.x - a.x, 0.5f);
            if (v.change[i]) {
                std::snprintf(text, sizeof text, "%+d", v.change[i]);
                kit_text(dl, g_st.fonts.heavy, 16, a.x, a.y + bh * 0.82f, v.change[i] > 0 ? kTheme.more : kTheme.less, text, b.x - a.x, 0.5f);
            }
            if (i < 7 && kit_hovered(a, b)) { // its name, in the place of the words
                const float ty = (sb + hi.y) / 2;
                kit_text(dl, g_st.fonts.bold, 17, lo.x + U(18), ty, kTheme.accent, kit_stat(i), w - U(36));
            }
        }
        bool named = false;
        for (int i = 0; i < 7; i++) named = named || kit_hovered(ImVec2(lo.x + 12 * fit + sw * float(i), sy), ImVec2(lo.x + 12 * fit + sw * float(i + 1) - 5 * fit, sb));
        if (!named) {
            const float wrap = w - U(36);
            const ImVec2 ts = text_size(g_st.fonts.text, 16, v.about.c_str(), wrap);
            text_at(dl, g_st.fonts.text, 16, ImVec2(lo.x + U(18), (sb + hi.y - ts.y) / 2), kTheme.ink, v.about.c_str(), wrap);
        }

       // What the bag has for this place.
        const float lx = split + 6 * fit, head = 40 * fit;
        kit_text(dl, g_st.fonts.heavy, 20, lx, top + head / 2 - 4 * fit, kTheme.accent, equip_slot(v.slot), x1 - lx);
        const float row = (bottom - top - head) / float(kEquipLines + 1), list = top + head + (v.worn[v.slot].item ? row : 0);
        if (v.worn[v.slot].item) equip_worn(dl, v.worn[v.slot], ImVec2(lx, top + head), ImVec2(x1 - 12 * fit, top + head + row - gap));
        for (int i = 0; i < kEquipLines; i++) {
            if (!v.shown[i].item) continue;
            const ImVec2 a(lx, list + row * float(i)), b(x1 - 12 * fit, a.y + row - gap);
            equip_line(dl, v.shown[i], a, b, v.mode == EquipMode::List && v.scroll + i == v.line, v.scroll + i, free, moved);
        }
        if (!v.lines) kit_text(dl, g_st.fonts.bold, 18, lx, list + U(30), kTheme.soft, ui::L("Nothing in the bag for this place."), x1 - lx);
        if (v.lines > kEquipLines) page_scroll(dl, x1 - 6 * fit, list, list + row * kEquipLines - gap, v.scroll, kEquipLines, v.lines);

        if (v.mode == EquipMode::Slots) {
            f.action(C_B, ui::L("Leave"), kEquipBack, true);
            f.action(C_Y, ui::L("Options"), kEquipOptionsOpen, true);
            f.action(C_X, ui::L("Best equipment"), kEquipBest, v.can_best);
            f.action(C_A, ui::L("Change"), kEquipOk, v.lines > 0);
        } else if (v.mode == EquipMode::List) {
            f.action(C_B, ui::L("Back"), kEquipBack, true);
            f.action(C_X, ui::L("Best equipment"), kEquipBest, v.can_best);
            f.action(C_A, ui::L("Put on"), kEquipOk, true);
        } else if (v.mode == EquipMode::Best) {
            f.action(C_B, ui::L("Back"), kEquipBack, true);
            std::snprintf(text, sizeof text, ui::L("Put this on %s?"), who.name.c_str());
            std::string all = text;
            for (const EquipItem &item : v.best)
                if (item.item) all += "\n" + item.name;
            const int before = g_kit.clicked;
            kit_question(dl, all, v.yes, {.yes = kEquipYes, .no = kEquipNo}, ImVec2((lx + x1) / 2, (top + bottom) / 2), x1 - lx);
            if ((mouse.clicked || mouse.menu) && before < 0 && g_kit.clicked < 0) g_kit.clicked = kEquipBack;
        } else {
            f.action(C_B, ui::L("Back"), kEquipBack, true);
            const char *const options[kEquipOptions] = {ui::L("Take off"), ui::L("Items"), ui::L("Techniques"), ui::L("Formation")};
            const bool can[kEquipOptions] = {v.can_take_off, !v.alone, !v.alone, !v.alone};
            const int before = g_kit.clicked;
            kit_menu(dl, who.name.c_str(), options, kEquipOptions, v.option, kEquipOption, can, ImVec2(split, (top + bottom) / 2));
            if ((mouse.clicked || mouse.menu) && before < 0 && g_kit.clicked < 0) g_kit.clicked = kEquipBack;
        }
    }
    if (v.ready && !v.count) f.action(C_B, ui::L("Leave"), kEquipBack, true);
    return f.end(v.dark);
}

} // namespace
} // namespace frontend::pause_menu
