// The shops in the looks of themes.h, over the same view and with the same areas as shop_page.h: what is sold on the left,
// and beside it the team with what the chosen thing would do for each. The same layout as in the DS games' engine. Included
// by pause_menu.cpp only, after themed_techniques.h, themed_equipment.h and themed_items.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

// How many, between two arrows; where that starts.
float sheet_amount(const Sheet &b, const ShopView &v, float right, float cy, bool free) {
    constexpr float side = 30, room = 42;
    for (const bool more : {true, false}) {
        const float x = more ? right - side : right - 2 * side - room, cx = x + side / 2, r = more ? 5.0f : -5.0f;
        const bool hover = free && b.zone(x, cy - side / 2, side, side, more ? kShopMore : kShopLess);
        b.box(x, cy - side / 2, side, side, rgba(255, 255, 255, hover ? 0.5f : 0.26f), b.orange ? 0 : 5);
        b.dl->AddTriangleFilled(b.at(cx - r, cy - 8), b.at(cx + r * 1.4f, cy), b.at(cx - r, cy + 8), IM_COL32_WHITE);
    }
    char text[16];
    std::snprintf(text, sizeof text, "%d", v.amount);
    b.say(right - side - room, cy, 22, IM_COL32_WHITE, text, room, 0.5f, Say::Bold);
    return right - 2 * side - room;
}

void sheet_article(const Sheet &b, const ShopView &v, int i, float x, float y, float w, float h, bool free) {
    const ShopItem &item = v.shown[i];
    const bool chosen = v.scroll + i == v.line, on = chosen && v.mode != ShopMode::Who, hover = free && b.zone(x, y, w, h, kShopPick + v.scroll + i);
    b.row(x, y, w, h, on, true, hover);
    if (chosen && !on) b.frame(x, y, w, h, 3, b.orange ? b.look.chosen_edge : b.look.accent, 5); // the player to give it to is being chosen
    const ImU32 ink = b.row_ink(on, true), soft = on || b.orange ? ink : b.look.soft;
    const float cy = y + h / 2 - (b.orange ? 2 : 0);
    float left = x + 58;
    if (!item.teaches.name.empty()) left = sheet_marks(b, item.teaches, x + 18, cy, 30, on, false);
    else b.mark(page_item_icon(item.kind), x + 35, cy, 25, on || b.orange ? IM_COL32_WHITE : b.look.accent, b.row_cut(on));
    char text[96];
    std::snprintf(text, sizeof text, "%d", chosen ? v.total : item.price);
    const bool none = chosen && !v.most;
    b.say(x + w - 98, cy, 24, none ? on || b.orange ? faded(ink, 0.6f) : b.look.off : ink, text, 82, 1, Say::Bold);
    const float right = on && v.most > 0 ? sheet_amount(b, v, x + w - 104, cy, free) : x + w - 104, room = right - 10 - left;
    const bool under = item.count || item.fresh;
    b.say(left, under ? cy - (b.orange ? 8 : 10) : cy, 22, ink, item.name.c_str(), room, 0, Say::Bold);
    if (!under) return;
    if (item.count) std::snprintf(text, sizeof text, ui::L("%d in the bag"), item.count);
    else std::snprintf(text, sizeof text, "%s", ui::L("Never had"));
    b.say(left, cy + 10, 16, soft, text, room);
}

// One of the team: what the chosen thing would change for them, or teach them.
void sheet_customer(const Sheet &b, SDL_Renderer *renderer, const ShopView &v, int i, float x, float y, float w, float h, bool free) {
    const ShopPlayer &p = v.players[i];
    const bool says = v.kind != ShopKind::Other, off = says && !p.can && !p.has;
    const bool hover = free && v.kind == ShopKind::Worn && v.can_wear && p.can && !p.has && b.zone(x, y, w, h, kShopPlayer + i);
    const float light = off ? 0.5f : 1;
    sheet_person(b, renderer, p.who, x, y, w, h, off, hover);
    const float left = x + h + 12, right = x + w - 14, room = right - left, up = y + h * (b.orange ? 0.27f : 0.3f), low = y + h * (b.orange ? 0.7f : 0.72f);
    const ImU32 ink = faded(b.orange ? IM_COL32_WHITE : b.look.title, light), fine = b.orange ? rgba(214, 255, 160) : b.look.more, has = b.orange ? kPale : b.look.accent;
    const char *what = v.kind == ShopKind::Worn ? p.has ? ui::L("Worn") : "" : v.kind == ShopKind::Manual ? p.has ? ui::L("Knows it") : p.can ? ui::L("Can learn it") : "" : "";
    const bool changes = v.kind == ShopKind::Worn && p.can && !p.has;
    b.say(left, changes || *what ? up : y + h / 2, 22, ink, p.who.name.c_str(), room, 0, Say::Bold);
    if (changes) sheet_changes(b, p.change, right, low, room, false);
    else b.say(left, low, 18, p.has ? has : fine, what, room, 0, Say::Bold);
    if (v.mode == ShopMode::Who && v.player == i) b.frame(x - 4, y - 4, w + 8, h + (b.orange ? 4 : 8), 4, b.look.chosen_edge, 11);
}

int themed_shop_page(SDL_Renderer *renderer, const ShopView &v, const PageMouse &mouse) {
    Sheet b(mouse);
    if (!v.ready) {
        b.ground("", "bottle");
        return b.end(v.dark);
    }
    b.ground(v.name.empty() ? ui::L("Shop") : v.name.c_str(), "bottle");
    const bool orange = b.orange, free = v.mode != ShopMode::Sure;
    char text[256];
    std::snprintf(text, sizeof text, "%d", v.money);
    const float line = orange ? 29 : 38, number = b.wide(30, text, Say::Bold) + 1;
    b.say(1246 - number, line, 30, IM_COL32_WHITE, text, number, 0, Say::Bold);
    b.say(1234 - number - 260, line, 22, orange ? kEmberSoft : rgba(214, 228, 255), v.money_word.c_str(), 260, 1);

    // What is sold.
    constexpr float x = 44, w = 580, top = 126, step = 49, high = 44;
    const float title_y = orange ? 96 : 104; // above the list's box
    b.say(x, title_y, 25, b.look.title, v.selling ? ui::L("Sell") : ui::L("Buy"), w - 40, 0, Say::Bold);
    sheet_list(b, x, top, w, kShopLines * step);
    for (int i = 0; i < kShopLines; i++)
        if (v.shown[i].item) sheet_article(b, v, i, x, top + step * float(i), w - 16, high, free);
    if (!v.count) b.say(x + 8, top + 26, 22, orange ? IM_COL32_WHITE : b.look.soft, v.selling ? ui::L("Nothing to sell.") : ui::L("Nothing here."), w - 40);
    if (v.count > kShopLines) b.scroll(x + w - 8, top, step * kShopLines - 6, v.scroll, kShopLines, v.count);
    if (v.chosen.item) sheet_words(b, x, 584, w, orange ? 40 : 52, v.about);

    // The team.
    constexpr float px = 652, pw = 584, gap = 12, each = (pw + gap) / kShopColumns;
    const float row = sheet_team_step(std::count_if(std::begin(v.players), std::end(v.players), [](const ShopPlayer &p) { return p.who.uid != 0; }), 504), tall = row - (orange ? 8.5f : 9);
    const char *const title = v.kind == ShopKind::Gauge ? ui::L("What it would give them") : v.kind == ShopKind::Worn ? ui::L("If they wear it") : v.kind == ShopKind::Manual ? ui::L("Who can learn it") : ui::L("Team");
    const float after = px + b.say(px, title_y, 25, orange ? IM_COL32_WHITE : b.look.title, title, pw * 0.5f, 0, Say::Bold) + 20;
    if (v.kind == ShopKind::Manual && !v.chosen.teaches.name.empty()) {
        const ImU32 ink = orange ? IM_COL32_WHITE : b.look.title;
        const float cost = sheet_cost(b, v.chosen.teaches, px + pw, title_y, ink, orange ? ink : b.look.soft);
        const float nw = std::min(b.wide(21, v.chosen.teaches.name.c_str(), Say::Bold) + 18, cost - after - 80), at = std::max(after, cost - nw - 74);
        const float name = sheet_marks(b, v.chosen.teaches, at, title_y, 28, false, false);
        sheet_technique(b, v.chosen.teaches, 1, name, title_y, cost, ink, orange ? ink : b.look.soft);
    } else if (v.kind == ShopKind::Gauge) {
        ItemsLine item;
        item.kind = v.chosen.kind, item.points = v.points;
        b.say(after, title_y, 20, orange ? IM_COL32_WHITE : b.look.soft, items_effect(item).c_str(), px + pw - after, 1, Say::Bold);
    }
    ItemsView gauges; // the Items page's own cards, for what is drunk or eaten
    gauges.usable = true;
    for (int i = 0; i < kShopPlayers; i++) {
        if (!v.players[i].who.uid) continue;
        const float at_x = px + each * float(i % kShopColumns), at_y = top + row * float(i / kShopColumns);
        if (v.kind != ShopKind::Gauge) {
            sheet_customer(b, renderer, v, i, at_x, at_y, each - gap, tall, free);
            continue;
        }
        const ShopPlayer &p = v.players[i];
        gauges.players[i] = {.who = p.who, .fp = p.fp, .fp_max = p.fp_max, .tp = p.tp, .tp_max = p.tp_max, .gain_fp = p.gain_fp, .gain_tp = p.gain_tp, .can = p.can};
        sheet_receiver(b, renderer, gauges, i, at_x, at_y, each - gap, tall, false);
    }

    // The keys, and what opens over the page.
    b.action(C_B, v.mode == ShopMode::List ? ui::L("Leave") : ui::L("Back"), kShopBack);
    if (v.mode == ShopMode::List) {
        b.action(C_A, v.selling ? ui::L("Sell") : ui::L("Buy"), kShopOk, v.most > 0);
        if (v.most > 1) b.action(C_RIGHT, ui::L("Quantity"), kShopMore);
        if (v.can_wear) b.action(C_Y, ui::L("Put on"), kShopWear);
    } else if (v.mode == ShopMode::Who) {
        b.action(C_A, ui::L("Put on"), kShopOk, v.players[v.player].can && !v.players[v.player].has);
    }

    // What the deal leaves, or why there is none; the last one for a moment.
    const float low = orange ? 666 : 675, room = b.right - 16 - x;
    if (v.fresh > 0) {
        if (v.done_count) std::snprintf(text, sizeof text, v.selling ? ui::L("Sold: %d x %s") : ui::L("Bought: %d x %s"), v.done_count, v.done.c_str());
        else std::snprintf(text, sizeof text, ui::L("Put on: %s"), v.done.c_str());
        b.say(x, low, 22, faded(b.look.more, std::min(1.0f, v.fresh * 4)), text, room, 0, Say::Bold);
    } else if (v.chosen.item && v.why != ShopWhy::Fine) {
        b.say(x, low, 22, b.look.less, v.why == ShopWhy::Full ? ui::L("99 already: no more of it") : ui::L("Not enough points"), room);
    } else if (v.chosen.item) {
        std::snprintf(text, sizeof text, "%d", v.selling ? std::min(v.money + v.total, 999999) : v.money - v.total);
        const float at = x + b.say(x, low, 22, b.look.soft, v.selling ? ui::L("You will have") : ui::L("You will have left"), room - 100) + 10;
        b.say(at, low, 24, orange ? IM_COL32_WHITE : b.look.title, text, 100, 0, Say::Bold);
    }
    if (v.mode == ShopMode::Sure) {
        std::snprintf(text, sizeof text, v.selling ? ui::L("Sell %d x %s for %d?") : ui::L("Buy %d x %s for %d?"), v.amount, v.chosen.name.c_str(), v.total);
        const int before = g_kit.clicked;
        b.question(text, px + pw / 2, v.yes, {.yes = kShopYes, .no = kShopNo});
        if ((mouse.clicked || mouse.menu) && before < 0 && g_kit.clicked < 0) g_kit.clicked = kShopBack;
    }
    return b.end(v.dark);
}

} // namespace
} // namespace frontend::pause_menu
