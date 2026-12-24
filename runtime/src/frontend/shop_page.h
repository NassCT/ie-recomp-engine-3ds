// A shop as one page (game/shop_view.h), in the look of theme.h: on the left what is sold with its price, on the right the
// team with what the chosen thing would do for each. The same drawing as in the DS games' engine. Included by
// pause_menu.cpp only, after techniques_page.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

// How many of the chosen line, between its two buttons.
float shop_amount_width() { return U(92); }
void shop_amount(ImDrawList *dl, const ShopView &v, float right, float cy, bool free) {
    const float side = U(28), room = shop_amount_width() - 2 * side;
    char text[16];
    std::snprintf(text, sizeof text, "%d", v.amount);
    for (const bool more : {true, false}) {
        const ImVec2 hi(more ? right : right - side - room, cy + side / 2), lo(hi.x - side, hi.y - side);
        const bool hover = free && kit_zone(lo, hi, more ? kShopMore : kShopLess);
        dl->AddRectFilled(lo, hi, hover ? kTheme.on_soft : kTheme.on_ink, U(kTheme.round_button));
        const float x = (lo.x + hi.x) / 2, r = U(5) * (more ? 1.0f : -1.0f);
        const ImVec2 a(x - r * 0.6f, cy - U(6)), b(x + r * 0.8f, cy), c(x - r * 0.6f, cy + U(6));
        dl->AddLine(a, b, kTheme.on, U(2.5f));
        dl->AddLine(b, c, kTheme.on, U(2.5f));
    }
    kit_text(dl, g_st.fonts.heavy, 19, right - side - room, cy, kTheme.on_ink, text, room, 0.5f);
}

void shop_line(ImDrawList *dl, const ShopView &v, int i, ImVec2 lo, ImVec2 hi, bool free) {
    const ShopItem &item = v.shown[i];
    const bool chosen = v.scroll + i == v.line, on = chosen && v.mode != ShopMode::Who;
    const bool counts = on && v.most > 0;
    const float amount_right = hi.x - U(98), amount_left = amount_right - (counts ? shop_amount_width() : 0);
    const bool hover = free && kit_zone(lo, hi, kShopPick + v.scroll + i);
    theme_plate(dl, lo, hi, on ? Plate::Chosen : hover ? Plate::Hover : Plate::Normal);
    if (chosen && !on) outline_slanted(dl, lo, hi, kTheme.lean, kTheme.on, U(2.5f), -1, U(kTheme.round_line));
    const ImU32 ink = on ? kTheme.on_ink : kTheme.title, soft = on ? kTheme.on_soft : kTheme.soft;
    const float cy = (lo.y + hi.y) / 2, h = hi.y - lo.y, x = lo.x + U(item.teaches.name.empty() ? 58 : 76);
    if (!item.teaches.name.empty()) tech_marks(dl, item.teaches, lo.x + U(14), cy, on, false);
    else draw_icon(dl, page_item_icon(item.kind), ImVec2(lo.x + U(30), cy), std::min(U(26), h * 0.6f), ink, on ? kTheme.on : kTheme.plate_bottom, 0);
    char text[96];
    std::snprintf(text, sizeof text, "%d", chosen ? v.total : item.price);
    kit_text(dl, g_st.fonts.heavy, 21, hi.x - U(94), cy, chosen && !v.most ? (on ? faded(ink, 0.55f) : kTheme.off_ink) : ink, text, U(78), 1);
    if (counts) shop_amount(dl, v, amount_right, cy, free);
    const float room = amount_left - U(12) - x;
    dl->PushClipRect(lo, ImVec2(x + room, hi.y), true); // a long name, a narrow window and the largest letters
    kit_text(dl, g_st.fonts.heavy, 19, x, item.count || item.fresh ? cy - h * 0.15f : cy, ink, item.name.c_str(), room);
    dl->PopClipRect();
    if (item.count) std::snprintf(text, sizeof text, ui::L("%d in the bag"), item.count);
    else if (item.fresh) std::snprintf(text, sizeof text, "%s", ui::L("Never had"));
    else return;
    kit_text(dl, g_st.fonts.text, 14, x, cy + h * 0.25f, soft, text, room);
}

// One of the team: what the thing would change, or whether they can learn from it.
void shop_player(ImDrawList *dl, SDL_Renderer *renderer, const ShopView &v, int i, ImVec2 lo, ImVec2 hi, bool free) {
    const ShopPlayer &p = v.players[i];
    const bool says = v.kind == ShopKind::Worn || v.kind == ShopKind::Manual, off = says && !p.can && !p.has;
    const bool hover = free && v.kind == ShopKind::Worn && v.can_wear && p.can && !p.has && kit_zone(lo, hi, kShopPlayer + i);
    const float h = hi.y - lo.y, round = U(kTheme.round_line), light = off ? 0.45f : 1.0f, cy = (lo.y + hi.y) / 2;
    theme_plate(dl, lo, hi, off ? Plate::Off : hover ? Plate::Hover : Plate::Normal);
    page_face(dl, renderer, p.who, ImVec2(lo.x + 1, lo.y + 1), ImVec2(lo.x + h * 1.08f, hi.y - 1), round, light);
    if (v.mode == ShopMode::Who && v.player == i) outline_slanted(dl, lo, hi, kTheme.lean, kTheme.on, U(3), -1, round);
    const float x = lo.x + h * 1.08f + U(12), right = hi.x - U(12), w = right - x;
    float taken = 0;
    bool under = false; // something is said under the name
    if (v.kind == ShopKind::Worn && p.can) {
        if (p.has) taken = w * 0.42f, kit_text(dl, g_st.fonts.label, 15, right - taken, cy, kCyan, ui::L("Worn"), taken, 1);
        else taken = equip_changes(dl, p.change, right, cy, w * 0.62f, false);
    } else if (v.kind == ShopKind::Manual) {
        const char *const what = p.has ? ui::L("Knows it") : p.can ? ui::L("Can learn it") : nullptr;
        if (what) under = true, kit_text(dl, g_st.fonts.label, 15, x, cy + h * 0.22f, p.has ? kCyan : kTheme.more, what, w);
    }
    kit_text(dl, g_st.fonts.heavy, 17, x, under ? cy - h * 0.18f : cy, faded(kTheme.title, light), p.who.name.c_str(), w - taken - (taken > 0 ? U(10) : 0));
}

int draw_shop_page(SDL_Renderer *renderer, const ShopView &v, const PageMouse &mouse, float width, float height) {
    KitFrame f(width, height, mouse);
    ImDrawList *dl = f.dl;
    const float fit = f.fit, x0 = f.x0, x1 = f.x1, gap = 7 * fit;
    if (!v.ready) {
        page_title(f, "");
        return f.end(v.dark);
    }
    char text[256];
    if (!g_high_contrast) theme_ground(dl, ImVec2(f.W, f.H));
    const float money = f.cw * 0.28f, name = f.cw * 0.5f;
    const float says = x0 + kit_text(dl, g_st.fonts.heavy, 36, x0, 46 * fit, kTheme.title, v.name.empty() ? ui::L("Shop") : v.name.c_str(), name) + U(20);
    kit_text(dl, g_st.fonts.label, 20, says, 48 * fit, kTheme.accent, v.selling ? ui::L("Sell") : ui::L("Buy"), x1 - money - U(16) - says);
    std::snprintf(text, sizeof text, "%d", v.money);
    const float number = std::min(text_size(g_st.fonts.heavy, 28, text).x + U(2), money * 0.6f);
    kit_text(dl, g_st.fonts.heavy, 28, x1 - number, 46 * fit, kTheme.title, text, number, 1);
    kit_text(dl, g_st.fonts.label, 18, x1 - money, 48 * fit, kTheme.soft, v.money_word.c_str(), money - number - U(12), 1);

    const bool free = v.mode != ShopMode::Sure;
    const float top = 88 * fit, bottom = f.H - 62 * fit, split = x0 + f.cw * 0.47f, row = (bottom - top + gap) / kShopLines;
    for (int i = 0; i < kShopLines; i++) {
        if (!v.shown[i].item) continue;
        const ImVec2 lo(x0, top + row * float(i));
        shop_line(dl, v, i, lo, ImVec2(split - 14 * fit, lo.y + row - gap), free);
    }
    if (!v.count) kit_text(dl, g_st.fonts.bold, 18, x0, top + U(40), kTheme.soft, v.selling ? ui::L("Nothing to sell.") : ui::L("Nothing here."), split - x0, 0.5f);
    if (v.count > kShopLines) page_scroll(dl, split - 8 * fit, top, bottom, v.scroll, kShopLines, v.count);

    const ImVec2 lo(split + 6 * fit, top), hi(x1, bottom);
    theme_panel(dl, lo, hi);
    const float pad = 14 * fit, head = 44 * fit, words = v.chosen.item ? 66 * fit : pad, cy = lo.y + head / 2 + 2 * fit, w = hi.x - lo.x - 2 * pad;
    const char *const title = v.kind == ShopKind::Gauge ? ui::L("What it would give them") : v.kind == ShopKind::Worn ? ui::L("If they wear it") : v.kind == ShopKind::Manual ? ui::L("Who can learn it") : ui::L("Team");
    const float after = lo.x + pad + kit_text(dl, g_st.fonts.heavy, 19, lo.x + pad, cy, kTheme.accent, title, w * 0.46f) + U(18);
    if (v.kind == ShopKind::Manual && !v.chosen.teaches.name.empty()) {
        const float cost = tech_cost(dl, v.chosen.teaches, hi.x - pad, cy, kTheme.title, kTheme.soft), at = tech_marks(dl, v.chosen.teaches, after, cy, false, false);
        kit_text(dl, g_st.fonts.heavy, 17, at, cy, kTheme.title, v.chosen.teaches.name.c_str(), cost - U(8) - at);
    } else if (v.kind == ShopKind::Gauge) {
        ItemsLine item;
        item.kind = v.chosen.kind, item.points = v.points;
        kit_text(dl, g_st.fonts.label, 17, after, cy, kTheme.soft, items_effect(item).c_str(), hi.x - pad - after, 1);
    }
    ItemsView gauges; // the Items page's own lines, for what is drunk or eaten
    gauges.usable = true, gauges.chosen.kind = v.chosen.kind;
    const float ph = (hi.y - lo.y - head - words + gap) / float(kShopPlayers / kShopColumns), pw = (w + gap) / kShopColumns;
    for (int i = 0; i < kShopPlayers; i++) {
        const ShopPlayer &p = v.players[i];
        if (!p.who.uid) continue;
        const ImVec2 a(lo.x + pad + pw * float(i % kShopColumns), lo.y + head + ph * float(i / kShopColumns)), b(a.x + pw - gap, a.y + ph - gap);
        if (v.kind == ShopKind::Gauge) {
            gauges.players[i] = {p.who, p.fp, p.fp_max, p.tp, p.tp_max, p.gain_fp, p.gain_tp, p.can};
            items_player(dl, renderer, gauges, i, a, b, false);
        } else {
            shop_player(dl, renderer, v, i, a, b, free);
        }
    }
    if (v.chosen.item) {
        const ImVec2 ts = text_size(g_st.fonts.text, 16, v.about.c_str(), w - U(8));
        text_at(dl, g_st.fonts.text, 16, ImVec2(lo.x + pad + U(4), hi.y - words + (words - ts.y) / 2 - 2 * fit), kTheme.ink, v.about.c_str(), w - U(8));
    }

   // What the deal leaves, or why there is none; the last one for a moment.
    const float left = f.cw * 0.4f;
    if (v.fresh > 0) {
        if (v.done_count) std::snprintf(text, sizeof text, v.selling ? ui::L("Sold: %d x %s") : ui::L("Bought: %d x %s"), v.done_count, v.done.c_str());
        else std::snprintf(text, sizeof text, ui::L("Put on: %s"), v.done.c_str());
        kit_text(dl, g_st.fonts.heavy, 18, x0, f.action_y, faded(kTheme.more, std::min(1.0f, v.fresh * 4)), text, left);
    } else if (v.chosen.item && v.why != ShopWhy::Fine) {
        kit_text(dl, g_st.fonts.label, 17, x0, f.action_y, kTheme.less, v.why == ShopWhy::Full ? ui::L("99 already: no more of it") : ui::L("Not enough points"), left);
    } else if (v.chosen.item) {
        const int after_it = v.selling ? std::min(v.money + v.total, 999999) : v.money - v.total;
        const float at = x0 + kit_text(dl, g_st.fonts.label, 17, x0, f.action_y, kTheme.soft, v.selling ? ui::L("You will have") : ui::L("You will have left"), left * 0.65f) + U(10);
        std::snprintf(text, sizeof text, "%d", after_it);
        kit_text(dl, g_st.fonts.heavy, 20, at, f.action_y, kTheme.title, text, U(100));
    }

    const bool who = v.mode == ShopMode::Who;
    f.action(C_B, v.mode == ShopMode::List ? ui::L("Leave") : ui::L("Back"), kShopBack, true);
    if (v.mode == ShopMode::List) {
        if (v.kind == ShopKind::Worn) f.action(C_Y, ui::L("Put on"), kShopWear, v.can_wear);
        f.action(C_A, v.selling ? ui::L("Sell") : ui::L("Buy"), kShopOk, v.most > 0);
        if (v.most > 1) f.action(C_RIGHT, ui::L("Quantity"), kShopMore, true);
    } else if (who) {
        f.action(C_A, ui::L("Put on"), kShopOk, v.players[v.player].can && !v.players[v.player].has);
    } else {
        std::snprintf(text, sizeof text, v.selling ? ui::L("Sell %d x %s for %d?") : ui::L("Buy %d x %s for %d?"), v.amount, v.chosen.name.c_str(), v.total);
        const int before = g_kit.clicked;
        kit_question(dl, text, v.yes, {.yes = kShopYes, .no = kShopNo}, ImVec2((lo.x + hi.x) / 2, (lo.y + hi.y) / 2), hi.x - lo.x);
        if ((mouse.clicked || mouse.menu) && before < 0 && g_kit.clicked < 0) g_kit.clicked = kShopBack;
    }
    return f.end(v.dark);
}

} // namespace
} // namespace frontend::pause_menu
