// The shops in the looks of themes.h, over the same view and with the same areas as shop_page.h: what is sold on the left,
// and beside it the team with what the chosen thing would do for each. The same layout as in the DS games' engine. Included
// by pause_menu.cpp only, after themed_techniques.h and themed_equipment.h.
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
    b.say(x + w - 98, cy, 22, none ? on || b.orange ? faded(ink, 0.6f) : b.look.off : ink, text, 82, 1, Say::Bold);
    const float right = on && v.most > 0 ? sheet_amount(b, v, x + w - 104, cy, free) : x + w - 104, room = right - 10 - left;
    const bool under = item.count || item.fresh;
    b.say(left, under ? cy - 8 : cy, 21, ink, item.name.c_str(), room, 0, Say::Bold);
    if (!under) return;
    if (item.count) std::snprintf(text, sizeof text, ui::L("%d in the bag"), item.count);
    else std::snprintf(text, sizeof text, "%s", ui::L("Never had"));
    b.say(left, cy + 11, 15, soft, text, room);
}

// What is left of the energy or the technique points, and what the chosen thing gives back.
void sheet_gauge(const Sheet &b, const char *label, int now, int most, int gain, ImU32 colour, float x, float cy, float w, float light) {
    char text[24];
    const ImU32 ink = b.orange ? IM_COL32_WHITE : b.look.title;
    const float used = b.say(x, cy, 16, faded(b.orange ? IM_COL32_WHITE : colour, light), label, 30, 0, Say::Bold) + 5;
    std::snprintf(text, sizeof text, gain > 0 && w < 150 ? "%d" : "%d/%d", now, most);
    const float number = b.say(x + used, cy, 18, faded(ink, light), text, w - used, 0, Say::Bold);
    if (gain > 0) {
        std::snprintf(text, sizeof text, "+%d", gain);
        b.say(x + used + number + 6, cy, 18, b.orange ? rgba(214, 255, 160) : b.look.more, text, w - used - number - 6, 0, Say::Bold);
    }
    const float full = float(std::max(1, most)), part = std::clamp(float(now) / full, 0.0f, 1.0f), then = std::clamp(float(now + gain) / full, 0.0f, 1.0f);
    b.box(x, cy + 11, w, 5, b.orange ? kDsRowLine : b.look.track, b.orange ? 0 : 2);
    if (then > part) b.box(x, cy + 11, w * then, 5, faded(b.orange ? rgba(214, 255, 160) : b.look.more, 0.6f * light), b.orange ? 0 : 2);
    if (part > 0) b.box(x, cy + 11, w * part, 5, faded(colour, light), b.orange ? 0 : 2);
}

// One of the team: what the chosen thing would change for them, give them back, or teach them.
void sheet_customer(const Sheet &b, SDL_Renderer *renderer, const ShopView &v, int i, float x, float y, float w, float h, bool free) {
    const ShopPlayer &p = v.players[i];
    const bool gauge = v.kind == ShopKind::Gauge, says = v.kind != ShopKind::Other, off = says && !p.can && !p.has;
    const bool hover = free && v.kind == ShopKind::Worn && v.can_wear && p.can && !p.has && b.zone(x, y, w, h, kShopPlayer + i);
    const float light = off ? 0.5f : 1, round = b.orange ? 0 : 8;
    if (b.orange) {
        b.box(x, y, w, h, off ? rgba(140, 62, 20) : hover ? b.look.chosen : b.look.row), b.box(x, y + h - 4, w, 4, b.look.line);
        b.box(x, y, h, h - 4, rgba(150, 48, 6));
    } else {
        b.card(x, y, w, h, 8);
        if (hover) b.box(x, y, w, h, b.look.card_lit, round);
        b.element_ground(x, y, h, h, p.who.element, 8, ImDrawFlags_RoundCornersLeft);
    }
    b.picture(renderer, p.who, x + 1, y + 1, h - 2, h - (b.orange ? 5 : 2));
    if (off) b.box(x, y, h, h - (b.orange ? 4 : 0), faded(b.orange ? rgba(140, 62, 20) : b.look.border, 0.5f), round);
    const float left = x + h + 12, right = x + w - 14, room = right - left, up = y + h * (b.orange ? 0.27f : 0.3f), low = y + h * (b.orange ? 0.7f : 0.72f);
    const ImU32 ink = faded(b.orange ? IM_COL32_WHITE : b.look.title, light), fine = b.orange ? rgba(214, 255, 160) : b.look.more, has = b.orange ? kPale : b.look.accent;
    if (gauge) {
        const bool fp = v.chosen.kind != 2, tp = v.chosen.kind != 1; // the one it does nothing for is not in the way
        const char *const full = off ? ui::L("Full") : "";
        const float fw = off ? std::min(b.wide(17, full) + 1, 70.0f) : 0, each = fp && tp ? (room - 14) / 2 : room;
        const bool tired = (fp && p.fp * 3 < p.fp_max) || (tp && p.tp * 3 < p.tp_max);
        b.say(left, up - 2, 21, tired && !b.orange ? b.look.less : ink, p.who.name.c_str(), room - fw - 8, 0, Say::Bold);
        if (off) b.say(right - fw, up - 2, 17, faded(b.orange ? IM_COL32_WHITE : b.look.soft, 0.7f), full, fw);
        if (fp) sheet_gauge(b, ui::L("FP"), p.fp, p.fp_max, p.gain_fp, b.look.fp, left, low - 5, each, light);
        if (tp) sheet_gauge(b, ui::L("TP"), p.tp, p.tp_max, p.gain_tp, b.look.tp, fp ? left + each + 14 : left, low - 5, each, light);
    } else {
        const char *what = v.kind == ShopKind::Worn ? p.has ? ui::L("Worn") : "" : v.kind == ShopKind::Manual ? p.has ? ui::L("Knows it") : p.can ? ui::L("Can learn it") : ui::L("Cannot learn it") : "";
        const bool changes = v.kind == ShopKind::Worn && p.can && !p.has;
        b.say(left, changes || *what ? up : y + h / 2, 21, ink, p.who.name.c_str(), room, 0, Say::Bold);
        if (changes) sheet_changes(b, p.change, right, low, room, false);
        else b.say(left, low, 18, off ? faded(b.orange ? IM_COL32_WHITE : b.look.soft, 0.7f) : p.has ? has : fine, what, room, 0, Say::Plain);
    }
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
    const float line = orange ? 29 : 38, number = b.wide(28, text, Say::Bold) + 1;
    b.say(1236 - number, line, 28, IM_COL32_WHITE, text, number, 0, Say::Bold);
    b.say(1224 - number - 260, line, 21, orange ? kEmberSoft : rgba(214, 228, 255), v.money_word.c_str(), 260, 1);

    // What is sold.
    constexpr float x = 44, w = 580, top = 124, step = 49, high = 43;
    const float title_y = orange ? 94 : 101; // above the list's box
    b.say(x, title_y, 23, b.look.title, v.selling ? ui::L("Sell") : ui::L("Buy"), w - 40, 0, Say::Bold);
    sheet_list(b, x, top, w, kShopLines * step);
    for (int i = 0; i < kShopLines; i++)
        if (v.shown[i].item) sheet_article(b, v, i, x, top + step * float(i), w - 20, high, free);
    if (!v.count) b.say(x + 8, top + 26, 22, orange ? IM_COL32_WHITE : b.look.soft, v.selling ? ui::L("Nothing to sell.") : ui::L("Nothing here."), w - 40);
    if (v.count > kShopLines) b.scroll(x + w - 12, top, step * kShopLines - 6, v.scroll, kShopLines, v.count);
    if (v.chosen.item) sheet_words(b, x, orange ? 582 : 580, w, orange ? 42 : 54, v.about);

    // The team.
    constexpr float px = 652, pw = 584, gap = 12, each = (pw + gap) / kShopColumns, row = 63.5f;
    const char *const title = v.kind == ShopKind::Gauge ? ui::L("What it would give them") : v.kind == ShopKind::Worn ? ui::L("If they wear it") : v.kind == ShopKind::Manual ? ui::L("Who can learn it") : ui::L("Team");
    const float after = px + b.say(px, title_y, 23, b.look.title, title, pw * 0.5f, 0, Say::Bold) + 20;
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
    for (int i = 0; i < kShopPlayers; i++) {
        if (!v.players[i].who.uid) continue;
        sheet_customer(b, renderer, v, i, px + each * float(i % kShopColumns), top + row * float(i / kShopColumns), each - gap, 55, free);
    }

    // The keys, and what opens over the page.
    b.action(C_B, v.mode == ShopMode::List ? ui::L("Leave") : ui::L("Back"), kShopBack);
    if (v.mode == ShopMode::List) {
        if (v.kind == ShopKind::Worn) b.action(C_Y, ui::L("Put on"), kShopWear, v.can_wear);
        b.action(C_A, v.selling ? ui::L("Sell") : ui::L("Buy"), kShopOk, v.most > 0);
        if (v.most > 1) b.action(C_RIGHT, ui::L("Quantity"), kShopMore);
    } else if (v.mode == ShopMode::Who) {
        b.action(C_A, ui::L("Put on"), kShopOk, v.players[v.player].can && !v.players[v.player].has);
    }

    // What the deal leaves, or why there is none; the last one for a moment.
    const float low = orange ? 666 : 675, room = b.right - 16 - x;
    if (v.fresh > 0) {
        if (v.done_count) std::snprintf(text, sizeof text, v.selling ? ui::L("Sold: %d x %s") : ui::L("Bought: %d x %s"), v.done_count, v.done.c_str());
        else std::snprintf(text, sizeof text, ui::L("Put on: %s"), v.done.c_str());
        b.say(x, low, 21, faded(b.look.more, std::min(1.0f, v.fresh * 4)), text, room, 0, Say::Bold);
    } else if (v.chosen.item && v.why != ShopWhy::Fine) {
        b.say(x, low, 21, b.look.less, v.why == ShopWhy::Full ? ui::L("99 already: no more of it") : ui::L("Not enough points"), room);
    } else if (v.chosen.item) {
        std::snprintf(text, sizeof text, "%d", v.selling ? std::min(v.money + v.total, 999999) : v.money - v.total);
        const float at = x + b.say(x, low, 20, b.look.soft, v.selling ? ui::L("You will have") : ui::L("You will have left"), room - 100) + 10;
        b.say(at, low, 22, orange ? IM_COL32_WHITE : b.look.title, text, 100, 0, Say::Bold);
    }
    if (v.mode == ShopMode::Sure) {
        std::snprintf(text, sizeof text, v.selling ? ui::L("Sell %d x %s for %d?") : ui::L("Buy %d x %s for %d?"), v.amount, v.chosen.name.c_str(), v.total);
        const int before = g_kit.clicked;
        b.veil();
        b.panel(330, 260, 620, 190);
        b.lines(360, 318, 24, 32, b.look.ink, text, 560, 2, 0.5f, Say::Bold);
        b.answers(640, 380, v.yes, {.yes = kShopYes, .no = kShopNo});
        if ((mouse.clicked || mouse.menu) && before < 0 && g_kit.clicked < 0) g_kit.clicked = kShopBack;
    }
    return b.end(v.dark);
}

} // namespace
} // namespace frontend::pause_menu
