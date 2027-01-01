// The "Equipment" page in the looks of themes.h, over the same view and with the same areas as equipment_page.h: the team
// on a line, the chosen player's card with what they wear and their stats, and what the bag has for the chosen place. The
// same layout as in the DS games' engine. Included by pause_menu.cpp only, after themed_parts.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

// What a thing changes, from the right: "+6" beside the picture of the stat. The width taken.
float sheet_changes(const Sheet &b, const int (&change)[kEquipStats], float right, float cy, float room, bool on) {
    float x = right, all = 0;
    for (int i = 0; i < kEquipStats; i++) {
        char text[16];
        std::snprintf(text, sizeof text, "%+d", change[i]);
        if (change[i]) all += b.wide(20, text, Say::Bold) + 1 + (i < 7 ? 28 : 34) + 14;
    }
    const float k = all - 14 > room ? std::max(0.6f, room / (all - 14)) : 1; // smaller rather than one left out
    const ImU32 ink = b.orange || on ? IM_COL32_WHITE : b.look.soft;
    for (int i = kEquipStats - 1; i >= 0; i--) {
        if (!change[i]) continue;
        char text[16];
        std::snprintf(text, sizeof text, "%+d", change[i]);
        const float number = b.wide(20 * k, text, Say::Bold) + 1, each = number + (i < 7 ? 28 : 34) * k;
        if (right - x + each > room + 2) break;
        const ImU32 more = b.orange ? rgba(214, 255, 160) : on ? rgba(150, 255, 184) : b.look.more, less = b.orange ? rgba(255, 224, 210) : on ? rgba(255, 196, 188) : b.look.less;
        b.say(x - number, cy, 20 * k, change[i] > 0 ? more : less, text, number, 0, Say::Bold);
        if (const char *const sign = equip_stat_icon(i)) b.mark(sign, x - each + 12 * k, cy, 21 * k, ink, b.row_cut(on));
        else b.say(x - each, cy, 17 * k, ink, i == 7 ? ui::L("FP") : ui::L("TP"), 30 * k, 0.5f, Say::Bold);
        x -= each + 14 * k;
    }
    return right - x;
}

// What is worn in a place, or that nothing is.
void sheet_slot(const Sheet &b, const EquipView &v, int i, float x, float y, float w, float h, bool free) {
    const EquipItem &worn = v.worn[i];
    const bool here = i == v.slot, cursor = here && v.mode != EquipMode::List, hover = free && b.zone(x, y, w, h, kEquipSlot + i);
    sheet_line(b, x, y, w, h, here, cursor, hover, v.fresh);
    constexpr int kinds[kEquipSlots] = {22, 24, 25, 23};
    const bool lit = cursor || b.orange;
    const ImU32 ink = lit ? IM_COL32_WHITE : worn.item ? b.look.title : b.look.soft, quiet = lit ? IM_COL32_WHITE : b.look.soft;
    const float cy = y + h / 2 - (b.orange ? 2 : 0), split = w * 0.39f;
    b.mark(page_item_icon(worn.item ? worn.kind : kinds[i]), x + 28, cy, 25, lit ? IM_COL32_WHITE : worn.item ? b.look.accent : b.look.soft, b.orange ? b.row_cut(here) : cursor ? b.look.chosen : b.look.tile);
    b.say(x + 54, cy, 20, quiet, equip_slot(i), split - 60);
    b.say(x + split, cy, 20, ink, worn.item ? worn.name.c_str() : ui::L("Nothing"), w - split - 16, 0, Say::Bold);
}

int themed_equipment_page(SDL_Renderer *renderer, const EquipView &v, const PageMouse &mouse) {
    Sheet b(mouse);
    b.ground(ui::L("Equipment"), "boot");
    static float mouse_x = 0, mouse_y = 0; // the mouse chooses a line when it moves, not when the list does
    const bool moved = mouse.inside && (mouse.x != mouse_x || mouse.y != mouse_y);
    if (mouse.inside) mouse_x = mouse.x, mouse_y = mouse.y;
    if (!v.ready) return b.end(v.dark);
    if (!v.count) {
        b.action(C_B, ui::L("Leave"), kEquipBack);
        return b.end(v.dark);
    }
    const bool orange = b.orange, list = v.mode == EquipMode::List, free = v.mode == EquipMode::Slots || list;
    const TeamPlayer &who = v.players[v.player];
    sheet_team(b, renderer, v.players, v.count, v.player, v.alone, free, kEquipPlayer, kEquipPlayerBefore, kEquipPlayerAfter);

    // The player's card: what they wear, then the stats and what the chosen thing would do to them.
    constexpr float x = 44, y = 172, w = 556, h = 390, head = 92, inner = 12;
    b.card(x, y, w, h, 12);
    sheet_head(b, renderer, who, x, y, w, head);
    const int slots = v.keeper ? kEquipSlots : kEquipSlots - 1;
    for (int i = 0; i < slots; i++) sheet_slot(b, v, i, x + inner, y + head + 8 + 48 * float(i), w - 2 * inner, 42, free);
    constexpr float sy = y + head + 8 + 48 * 4 + 2, sh = y + h - 10 - sy, sw = (w - 2 * inner + 5) / kEquipStats;
    const char *named = nullptr; // the stat under the mouse, said in the place of the words
    for (int i = 0; i < kEquipStats; i++) {
        const float cx = x + inner + sw * float(i), cw = sw - 5;
        b.box(cx, sy, cw, sh, b.look.tile, 5);
        const ImU32 sign = orange ? rgba(255, 224, 190) : b.look.accent;
        if (const char *const icon = equip_stat_icon(i)) b.mark(icon, cx + cw / 2, sy + 17, 22, sign, b.look.tile);
        else b.say(cx, sy + 17, 18, sign, i == 7 ? ui::L("FP") : ui::L("TP"), cw, 0.5f, Say::Bold);
        char text[16];
        std::snprintf(text, sizeof text, "%d", v.stats[i]);
        b.say(cx, sy + 43, 21, orange ? IM_COL32_WHITE : b.look.title, text, cw, 0.5f, Say::Bold);
        if (v.change[i]) std::snprintf(text, sizeof text, "%+d", v.change[i]), b.say(cx, sy + 68, 18, v.change[i] > 0 ? b.look.more : b.look.less, text, cw, 0.5f, Say::Bold);
        if (i < 7 && b.over(cx, sy, cw, sh)) named = kit_stat(i);
    }
    sheet_words(b, x, orange ? 574 : 578, w, orange ? 46 : 56, named ? named : v.about);

    // What the bag has for this place, under what is worn there.
    constexpr float lx = 628, lw = 608, top = 212, step = 52, high = 44;
    const EquipItem &worn = v.worn[v.slot];
    sheet_list(b, lx, top, lw, 8 * step);
    b.say(lx, orange ? 180 : 186, 24, b.look.title, v.slot == kEquipSlots - 1 ? ui::L("Gloves (the whole team's)") : equip_slot(v.slot), lw, 0, Say::Bold);
    constexpr float rw = lw - 20;
    float ry = top;
    const auto name = [&](const EquipItem &item, float right, ImU32 ink) {
        const float room = right - lx - 56;
        char many[16];
        std::snprintf(many, sizeof many, "x%d", item.count);
        const float used = b.say(lx + 56, ry + high / 2 - (orange ? 2 : 0), 22, ink, item.name.c_str(), room - (item.count > 1 ? 42 : 0), 0, Say::Bold);
        if (item.count > 1) b.say(lx + 56 + used + 10, ry + high / 2 - (orange ? 2 : 0), 19, ink, many, 34);
    };
    if (worn.item) {
        const char *const says = ui::L("Worn");
        const float sw2 = b.wide(20, says, Say::Bold), cy = ry + high / 2 - (orange ? 2 : 0);
        b.box(lx, ry, rw, high, orange ? kEmber : b.look.border, 5);
        b.mark(page_item_icon(worn.kind), lx + 30, cy, 25, orange ? IM_COL32_WHITE : b.look.accent, orange ? kEmber : b.look.border);
        b.say(lx + rw - 18 - sw2, cy, 20, orange ? b.look.title : b.look.accent, says, sw2 + 2, 0, Say::Bold);
        name({worn.item, worn.name, worn.kind, 1, {}}, lx + rw - 18 - sw2 - 12, orange ? IM_COL32_WHITE : b.look.ink);
        ry += step;
    }
    const float from = ry;
    for (int i = 0; i < kEquipLines; i++) {
        const EquipItem &item = v.shown[i];
        if (!item.item) continue;
        const int line = v.scroll + i;
        const bool chosen = list && line == v.line, hover = free && b.zone(lx, ry, rw, high, kEquipWear + line);
        if (hover && !chosen && moved && g_kit.clicked < 0) g_kit.clicked = kEquipOver + line;
        b.row(lx, ry, rw, high, chosen, true, hover);
        const float cy = ry + high / 2 - (orange ? 2 : 0), right = lx + rw - 18;
        b.mark(page_item_icon(item.kind), lx + 30, cy, 25, orange || chosen ? IM_COL32_WHITE : b.look.accent, b.row_cut(chosen));
        name(item, right - sheet_changes(b, item.change, right, cy, rw * 0.5f, chosen), b.row_ink(chosen, true));
        ry += step;
    }
    if (!v.lines) b.say(lx + 8, from + 26, 22, orange ? IM_COL32_WHITE : b.look.soft, ui::L("Nothing in the bag for this place."), rw - 16);
    if (v.lines > kEquipLines) b.scroll(lx + lw - 12, from, step * kEquipLines - 8, v.scroll, kEquipLines, v.lines);

    // The keys, and what opens over the page.
    if (free) {
        b.action(C_B, list ? ui::L("Back") : ui::L("Leave"), kEquipBack);
        b.action(C_Y, ui::L("Options"), kEquipOptionsOpen);
        b.action(C_X, ui::L("Best equipment"), kEquipBest, v.can_best);
        b.action(C_A, list ? ui::L("Put on") : ui::L("Change"), kEquipOk, list || v.lines > 0);
        if (mouse.menu && g_kit.clicked < 0) g_kit.clicked = kEquipOptionsOpen;
        return b.end(v.dark);
    }
    b.action(C_B, ui::L("Back"), kEquipBack);
    const int before = g_kit.clicked;
    if (v.mode == EquipMode::Best) { // over the bag: the card beside it shows what changes
        char text[160];
        std::snprintf(text, sizeof text, ui::L("Put this on %s?"), who.name.c_str());
        int n = 0;
        for (const EquipItem &item : v.best) n += item.item != 0;
        const float ph = 140 + 40 * float(n), px = lx - 4, pw = lw + 4, py = 400 - ph / 2;
        b.box(lx - 12, 166, lw + 24, 468, b.look.veil, orange ? 0 : 12);
        b.panel(px, py, pw, ph);
        b.say(px + 24, py + 34, 24, b.look.title, text, pw - 48, 0, Say::Bold);
        float iy = py + 78;
        for (const EquipItem &item : v.best) {
            if (!item.item) continue;
            b.mark(page_item_icon(item.kind), px + 40, iy, 24, orange ? IM_COL32_WHITE : b.look.accent, b.look.panel);
            const float right = px + pw - 24;
            const float taken = sheet_changes(b, item.change, right, iy, pw * 0.5f, false);
            b.say(px + 66, iy, 22, b.look.ink, item.name.c_str(), right - taken - px - 78, 0, Say::Bold);
            iy += 40;
        }
        b.answers(px + pw / 2, py + ph - 64, v.yes, {.yes = kEquipYes, .no = kEquipNo});
    } else {
        const char *const options[kEquipOptions] = {ui::L("Take off"), ui::L("Items"), ui::L("Techniques"), ui::L("Formation")};
        const bool can[kEquipOptions] = {v.can_take_off, !v.alone, !v.alone, !v.alone};
        b.veil();
        b.menu(who.name.c_str(), options, kEquipOptions, v.option, kEquipOption, can, x + w / 2, y + h / 2);
    }
    if ((mouse.clicked || mouse.menu) && before < 0 && g_kit.clicked < 0) g_kit.clicked = kEquipBack;
    return b.end(v.dark);
}

} // namespace
} // namespace frontend::pause_menu
