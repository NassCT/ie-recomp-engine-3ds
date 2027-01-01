// The "Items" page in the looks of themes.h, over the same view and with the same areas as items_page.h: the bag by kinds
// on the left, the team on the right, the most tired first, with what the chosen item gives each of them. The same layout
// as in the DS games' engine. Included by pause_menu.cpp only, before themed_shop.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

// A line of the bag: its picture, its name, what it gives, how many there are.
void sheet_item(const Sheet &b, const ItemsLine &item, float x, float y, float w, float h, bool here, bool lit, bool hover) {
    const bool on = here && lit;
    b.row(x, y, w, h, on, true, hover);
    if (here && !on) b.frame(x, y, w, h, 3, b.orange ? b.look.chosen_edge : b.look.accent, 5); // the player to give it to is being chosen
    const ImU32 ink = b.row_ink(on, true), soft = on || b.orange ? ink : b.look.soft;
    const float cy = y + h / 2 - (b.orange ? 2 : 0);
    b.mark(page_item_icon(item.kind), x + 28, cy, h * 0.6f, on || b.orange ? IM_COL32_WHITE : b.look.accent, b.row_cut(on));
    char count[16];
    std::snprintf(count, sizeof count, "x%d", item.count);
    const float cw = b.wide(22, count, Say::Bold) + 1;
    b.say(x + w - 16 - cw, cy, 22, ink, count, cw, 0, Say::Bold);
    const std::string effect = items_effect(item);
    const float right = x + w - 32 - std::max(cw, 34.0f), ew = effect.empty() ? 0 : std::min(b.wide(22, effect.c_str()) + 1, w * 0.4f);
    b.say(right - ew, cy, 22, soft, effect.c_str(), ew);
    b.say(x + 54, cy, 22, ink, item.name.c_str(), right - ew - 12 - x - 54, 0, Say::Bold);
}

// What is left of the energy or the technique points, and what the chosen thing gives back.
void sheet_gauge(const Sheet &b, const char *label, int now, int most, int gain, ImU32 colour, float x, float cy, float w, float light) {
    char text[24];
    const ImU32 ink = b.orange ? IM_COL32_WHITE : b.look.title;
    const float used = b.say(x, cy, 17, faded(b.orange ? IM_COL32_WHITE : colour, light), label, 30, 0, Say::Bold) + 5;
    std::snprintf(text, sizeof text, "%d", now);
    const float number = b.say(x + used, cy, 19, faded(now * 3 < most ? b.orange ? rgba(255, 240, 90) : b.look.less : ink, light), text, w - used, 0, Say::Bold);
    if (gain > 0) {
        std::snprintf(text, sizeof text, "+%d", gain);
        b.say(x + used + number + 6, cy, 19, b.orange ? rgba(214, 255, 160) : b.look.more, text, w - used - number - 6, 0, Say::Bold);
    }
    const float full = float(std::max(1, most)), part = std::clamp(float(now) / full, 0.0f, 1.0f), then = std::clamp(float(now + gain) / full, 0.0f, 1.0f);
    b.box(x, cy + 11, w, 5, b.orange ? kDsRowLine : b.look.track, b.orange ? 0 : 2);
    if (then > part) b.box(x, cy + 11, w * then, 5, faded(b.orange ? rgba(214, 255, 160) : b.look.more, 0.6f * light), b.orange ? 0 : 2);
    if (part > 0) b.box(x, cy + 11, w * part, 5, faded(colour, light), b.orange ? 0 : 2);
}

// How far one line of the team is from the next in `high`: more room for each when they are fewer.
float sheet_team_step(long members, float high) { return std::min(high / float(std::max(1L, (members + 1) / 2)), 82.0f); }

void sheet_receiver(const Sheet &b, SDL_Renderer *renderer, const ItemsView &v, int i, float x, float y, float w, float h, bool free) {
    const ItemsPlayer &p = v.players[i];
    if (!p.who.uid) return;
    const bool off = v.usable && !p.can && v.mode != ItemsMode::Heal, hover = free && v.usable && b.zone(x, y, w, h, kItemsGive + i);
    const float light = off ? 0.5f : 1, left = x + h + 12, right = x + w - 14, room = right - left, up = y + h * (b.orange ? 0.27f : 0.3f) - 2, low = y + h * (b.orange ? 0.7f : 0.72f) - 5;
    sheet_person(b, renderer, p.who, x, y, w, h, off, hover && !off);
    const char *const full = off ? ui::L("Full") : "";
    const float fw = off ? std::min(b.wide(19, full) + 1, 80.0f) : 0, each = (room - 14) / 2;
    b.say(left, up, 22, faded(b.orange ? IM_COL32_WHITE : b.look.title, light), p.who.name.c_str(), room - fw - 8, 0, Say::Bold);
    if (off) b.say(right - fw, up, 19, faded(b.orange ? IM_COL32_WHITE : b.look.soft, 0.7f), full, fw);
    const bool gains = v.usable || v.mode == ItemsMode::Heal;
    sheet_gauge(b, ui::L("FP"), p.fp, p.fp_max, gains ? p.gain_fp : 0, b.look.fp, left, low, each, light);
    sheet_gauge(b, ui::L("TP"), p.tp, p.tp_max, gains ? p.gain_tp : 0, b.look.tp, left + each + 14, low, each, light);
    if (v.mode == ItemsMode::Who && v.player == i) b.frame(x - 4, y - 4, w + 8, h + (b.orange ? 4 : 8), 4, b.look.chosen_edge, 11);
    if (v.fresh > 0 && (v.given_to == p.who.uid || v.given_to == kItemsAll)) b.box(x, y, w, h, rgba(255, 255, 255, 0.75f * std::max(0.0f, v.fresh * 2 - 1)), b.orange ? 0 : 8);
}

int themed_items_page(SDL_Renderer *renderer, const ItemsView &v, const PageMouse &mouse) {
    Sheet b(mouse);
    b.ground(ui::L("Items"), "bottle");
    if (!v.ready) return b.end(v.dark);
    const bool orange = b.orange, who = v.mode == ItemsMode::Who, free = v.mode == ItemsMode::List || who;

    // The bag.
    constexpr float x = 44, w = 508, top = 142, step = 42, title = 26, tab = w / 2;
    sheet_tab(b, x, 90, tab, 38, ui::L("To use"), v.tab == kItemsToUse, free, kItemsTab + kItemsToUse);
    sheet_tab(b, x + tab, 90, tab, 38, ui::L("Important"), v.tab == kItemsKept, free, kItemsTab + kItemsKept);
    if (orange) b.box(x - 8, top - 10, w + 12, 434, kEmberDeep), b.box(x - 4, top - 6, w + 4, 426, kEmberList);
    float y = top + (orange ? 0 : 2);
    for (int i = 0; i < kItemsLines; i++) {
        const ItemsLine &item = v.shown[i];
        if (!item.item) continue;
        const char *const group = v.tab == kItemsToUse && (!i || item.kind != v.shown[i - 1].kind) ? items_group(item.kind) : nullptr;
        if (group) b.say(x + 6, y + title / 2 - (orange ? 2 : 0), 20, orange ? b.look.gold : b.look.accent, group, w - 12, 0, Say::Bold), y += title;
        const int line = v.scroll + i;
        const bool hover = free && b.zone(x, y, w - 14, step - 5, kItemsPick + line);
        if (hover && mouse.menu) g_kit.clicked = kItemsMenu + line;
        sheet_item(b, item, x, y, w - 14, step - 5, line == v.line, !who, hover);
        y += step;
    }
    if (!v.count) b.say(x + 8, top + 26, 22, orange ? IM_COL32_WHITE : b.look.soft, ui::L("Nothing here."), w - 40);
    if (v.count > kItemsLines) b.scroll(x + w - 8, top, 412, v.scroll, kItemsLines, v.count);
    if (v.chosen.item) sheet_words(b, x, orange ? 582 : 578, w, orange ? 42 : 56, v.about);

    // The team, two by two.
    constexpr float px = 592, pw = 644, gap = 12, each = (pw + gap) / kItemsColumns, first = 130;
    const float row = sheet_team_step(std::count_if(std::begin(v.players), std::end(v.players), [](const ItemsPlayer &p) { return p.who.uid != 0; }), 500), high = row - (orange ? 8.5f : 10);
    b.say(px, orange ? 97 : 106, 25, orange ? IM_COL32_WHITE : b.look.title, v.usable ? ui::L("Give it to whom?") : ui::L("Team"), 280, 0, Say::Bold);
    if (v.fresh > 0) {
        char text[160], got[64];
        if (v.given_fp && v.given_tp) std::snprintf(got, sizeof got, "+%d %s, +%d %s", v.given_fp, ui::L("FP"), v.given_tp, ui::L("TP"));
        else std::snprintf(got, sizeof got, "+%d %s", v.given_fp ? v.given_fp : v.given_tp, v.given_fp ? ui::L("FP") : ui::L("TP"));
        std::snprintf(text, sizeof text, "%s  %s", v.given_to == kItemsAll ? ui::L("The whole team") : v.given_name.c_str(), got);
        const float gw = std::min(b.wide(21, text, Say::Bold) + 28, 340.0f), light = std::min(1.0f, v.fresh * 4), gy = orange ? 82 : 90;
        b.box(px + pw - gw, gy, gw, 30, faded(rgba(24, 132, 58), light), orange ? 0 : 8);
        b.say(px + pw - gw + 8, gy + 15, 21, faded(IM_COL32_WHITE, light), text, gw - 16, 0.5f, Say::Bold);
    }
    for (int i = 0; i < kItemsPlayers; i++) sheet_receiver(b, renderer, v, i, px + each * float(i % kItemsColumns), first + row * float(i / kItemsColumns), each - gap, high, free);

    // The keys, and what opens over the page.
    b.action(C_B, v.mode == ItemsMode::List ? ui::L("Leave") : ui::L("Back"), kItemsBack);
    if (free) {
        b.action(C_Y, ui::L("Options"), kItemsOptionsOpen);
        if (v.tab == kItemsToUse) b.action(C_X, ui::L("Heal the whole team"), kItemsHeal, v.can_heal);
        if (v.can_use) b.action(C_A, ui::L("Use"), kItemsOk);
        else if (v.tab == kItemsToUse) b.action(C_A, who ? ui::L("Give") : ui::L("Choose a player"), kItemsOk, who ? v.players[v.player].can : v.usable);
        return b.end(v.dark);
    }
    const int before = g_kit.clicked;
    if (v.mode == ItemsMode::Options) {
        const char *const options[kItemsOptions] = {ui::L("Throw away"), ui::L("Equipment"), ui::L("Techniques"), ui::L("Formation")};
        const bool can[kItemsOptions] = {v.can_discard, true, true, true};
        b.veil();
        b.menu(v.chosen.item ? v.chosen.name.c_str() : ui::L("Items"), options, kItemsOptions, v.option, kItemsOption, can, x + w / 2, 350);
    } else if (v.mode == ItemsMode::Discard) {
        char text[256];
        std::snprintf(text, sizeof text, ui::L("Throw away one %s?"), v.chosen.name.c_str());
        b.question(text, x + w / 2, v.yes, {.yes = kItemsYes, .no = kItemsNo});
    } else { // beside the team, which shows what each gets
        const int n = int(v.spent.size());
        const float line = std::min(34.0f, 400.0f / float(std::max(n, 1))), css = std::min(22.0f, line * 0.8f), h = 140 + line * float(n), py = 356 - h / 2;
        b.box(x - 12, 82, w + 24, 556, b.look.veil, orange ? 0 : 12);
        b.panel(x, py, w, h);
        b.say(x + 22, py + 32, 24, b.look.title, ui::L("Heal the whole team with this?"), w - 44, 0, Say::Bold);
        for (int i = 0; i < n; i++) {
            const ItemsLine &item = v.spent[size_t(i)];
            const float cy = py + 58 + line * (float(i) + 0.5f);
            b.mark(page_item_icon(item.kind), x + 38, cy, css, orange ? IM_COL32_WHITE : b.look.accent, b.look.panel);
            b.say(x + 62, cy, css, b.look.ink, item.name.c_str(), w - 160, 0, Say::Bold);
            b.say(x + w - 90, cy, css, b.look.ink, ("x" + std::to_string(item.count)).c_str(), 66, 1, Say::Bold);
        }
        b.answers(x + w / 2, py + h - 66, v.yes, {.yes = kItemsYes, .no = kItemsNo});
    }
    if ((mouse.clicked || mouse.menu) && before < 0 && g_kit.clicked < 0) g_kit.clicked = kItemsBack;
    return b.end(v.dark);
}

} // namespace
} // namespace frontend::pause_menu
