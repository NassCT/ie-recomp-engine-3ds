// The game's "Items" screen as one page (game/items_view.h), in the look of theme.h: the bag on the left, the team on the
// right with what the chosen item would give each of them. The same as in the DS games' engine. Included by pause_menu.cpp
// only, after page_parts.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

// How much an item gives back, "" for what gives nothing.
std::string items_effect(const ItemsLine &item) {
    if (item.kind < 1 || item.kind > 3) return "";
    char text[96];
    if (item.points >= 999) return item.kind == 1 ? ui::L("All FP") : item.kind == 2 ? ui::L("All TP") : ui::L("All FP and TP");
    std::snprintf(text, sizeof text, "+%d %s", item.points, item.kind == 1 ? ui::L("FP") : item.kind == 2 ? ui::L("TP") : ui::L("FP and TP"));
    return text;
}

void items_line(ImDrawList *dl, const ItemsLine &item, ImVec2 lo, ImVec2 hi, bool chosen, bool here, int line, bool free) {
    const bool hover = free && kit_zone(lo, hi, kItemsPick + line);
    if (hover && g_kit.mouse.menu) g_kit.clicked = kItemsMenu + line;
    theme_plate(dl, lo, hi, chosen && here ? Plate::Chosen : hover ? Plate::Hover : Plate::Normal);
    if (chosen && !here) outline_slanted(dl, lo, hi, kTheme.lean, kTheme.on, U(2.5f), -1, U(kTheme.round_line));
    const bool on = chosen && here;
    const ImU32 ink = on ? kTheme.on_ink : kTheme.title;
    const float cy = (lo.y + hi.y) / 2, h = hi.y - lo.y;
    draw_icon(dl, page_item_icon(item.kind), ImVec2(lo.x + h * 0.55f, cy), std::min(U(24), h * 0.6f), ink, on ? kTheme.on : kTheme.plate_bottom, 0);
    char text[16];
    std::snprintf(text, sizeof text, "x%d", item.count);
    const float count = hi.x - U(56), effect = items_effect(item).empty() ? 0 : (hi.x - lo.x) * 0.3f;
    kit_text(dl, g_st.fonts.heavy, 20, count, cy, ink, text, U(42), 1);
    if (effect > 0) kit_text(dl, g_st.fonts.text, 17, count - effect - U(4), cy, on ? kTheme.on_soft : kTheme.soft, items_effect(item).c_str(), effect, 1);
    const float x = lo.x + h * 1.1f;
    kit_text(dl, g_st.fonts.heavy, 20, x, cy, ink, item.name.c_str(), count - effect - U(14) - x);
}

constexpr float kItemsTitle = 0.6f; // the height of a group's title, in lines

const char *items_group(int kind) {
    switch (kind) {
        case 1: return ui::L("Drinks");
        case 2: return ui::L("Food");
        case 3: return ui::L("Meals");
        default: return nullptr;
    }
}

// A player: the gauges the item fills, or both, and what they would get.
void items_player(ImDrawList *dl, SDL_Renderer *renderer, const ItemsView &v, int i, ImVec2 lo, ImVec2 hi, bool free) {
    const ItemsPlayer &p = v.players[i];
    if (!p.who.uid) return;
    const bool chosen = v.mode == ItemsMode::Who && v.player == i, off = v.usable && !p.can, heal = v.mode == ItemsMode::Heal;
    const bool hover = free && v.usable && kit_zone(lo, hi, kItemsGive + i);
    const float light = off ? 0.45f : 1.0f, h = hi.y - lo.y, round = U(kTheme.round_line);
    theme_plate(dl, lo, hi, off ? Plate::Off : hover ? Plate::Hover : Plate::Normal);
    page_face(dl, renderer, p.who, ImVec2(lo.x + 1, lo.y + 1), ImVec2(lo.x + h * 1.08f, hi.y - 1), round, light);
    if (chosen) outline_slanted(dl, lo, hi, kTheme.lean, kTheme.on, U(3), -1, round);
    const float x = lo.x + h * 1.08f + U(12), right = hi.x - U(12), w = right - x;
    const bool fp = heal || !v.usable || v.chosen.kind != 2, tp = heal || !v.usable || v.chosen.kind != 1, both = fp && tp;
    const bool tired = (fp && p.fp * 3 < p.fp_max) || (tp && p.tp * 3 < p.tp_max);
    const float name_y = lo.y + h * (both ? 0.24f : 0.32f);
    kit_text(dl, g_st.fonts.heavy, 17, x, name_y, faded(tired ? kTheme.less : kTheme.title, light), p.who.name.c_str(), w * 0.52f);
    if (off) kit_text(dl, g_st.fonts.label, 15, x + w * 0.5f, name_y, kTheme.off_ink, ui::L("Full"), w * 0.5f, 1);
    auto line = [&](float y, int now, int most, int gain, ImU32 col, const char *label) {
        char text[24];
        const float numbers = !both ? 0 : heal || v.usable ? w * 0.58f : w * 0.42f; // with what they get, or without
        const float ny = both ? y : name_y;
        float end = right;
        if (gain > 0) {
            std::snprintf(text, sizeof text, "+%d", gain);
            const float gw = std::min(text_size(g_st.fonts.heavy, 16, text).x, w * 0.2f);
            kit_text(dl, g_st.fonts.heavy, 16, end - gw, ny, kTheme.more, text, gw, 1);
            end -= gw + U(6);
        }
        if (both || !off) {
            std::snprintf(text, sizeof text, "%d/%d", now, most);
            const float nw = std::min(text_size(g_st.fonts.heavy, 15, text).x, w * 0.3f);
            kit_text(dl, g_st.fonts.heavy, 15, end - nw, ny, faded(kTheme.title, light), text, nw, 1);
        }
        const float lw = both ? kit_text(dl, g_st.fonts.label, 14, x, y, faded(col, light), label, U(26)) + U(8) : 0;
        page_gauge(dl, ImVec2(x + lw, y - U(4)), w - lw - numbers, U(8), now, gain, most, col, light);
    };
    if (both) {
        line(lo.y + h * 0.53f, p.fp, p.fp_max, v.usable ? p.gain_fp : 0, kTheme.fp, ui::L("FP"));
        line(lo.y + h * 0.80f, p.tp, p.tp_max, v.usable ? p.gain_tp : 0, kTheme.tp, ui::L("TP"));
    } else if (fp) {
        line(lo.y + h * 0.70f, p.fp, p.fp_max, p.gain_fp, kTheme.fp, ui::L("FP"));
    } else {
        line(lo.y + h * 0.70f, p.tp, p.tp_max, p.gain_tp, kTheme.tp, ui::L("TP"));
    }
    if (v.fresh > 0 && (v.given_to == p.who.uid || v.given_to == kItemsAll)) dl->AddRectFilled(lo, hi, faded(kTheme.more, 0.45f * std::max(0.0f, v.fresh * 2 - 1)), round);
}

int draw_items_page(SDL_Renderer *renderer, const ItemsView &v, const PageMouse &mouse, float width, float height) {
    KitFrame f(width, height, mouse);
    ImDrawList *dl = f.dl;
    const float fit = f.fit, x0 = f.x0, x1 = f.x1;
    float x = page_title(f, ui::L("Items"));
    if (v.ready) {
        const bool free = v.mode == ItemsMode::List || v.mode == ItemsMode::Who;
        x = std::max(x, x0 + f.cw * 0.17f);
        x = page_tab(dl, x, 46 * fit, ui::L("To use"), v.tab == kItemsToUse, free, kItemsTab + kItemsToUse);
        page_tab(dl, x, 46 * fit, ui::L("Important"), v.tab == kItemsKept, free, kItemsTab + kItemsKept);

        const float top = 92 * fit, bottom = f.H - 62 * fit, split = x0 + f.cw * 0.40f, words = 74 * fit;
        const float list_end = bottom - words - 10 * fit, gap = 7 * fit;
        const float row = (list_end - top) / (kItemsLines + 3 * kItemsTitle); // room for the titles of the three groups
        float y = top;
        for (int i = 0; i < kItemsLines; i++) {
            if (!v.shown[i].item) continue;
            const char *const group = v.tab == kItemsToUse && (!i || v.shown[i].kind != v.shown[i - 1].kind) ? items_group(v.shown[i].kind) : nullptr;
            if (group) {
                kit_text(dl, g_st.fonts.heavy, 18, x0, y + row * kItemsTitle / 2 - gap / 2, kTheme.accent, group, split - 14 * fit - x0);
                y += row * kItemsTitle;
            }
            const ImVec2 lo(x0, y);
            y += row;
            items_line(dl, v.shown[i], lo, ImVec2(split - 14 * fit, lo.y + row - gap), v.scroll + i == v.line, v.mode != ItemsMode::Who, v.scroll + i, free);
        }
        if (!v.count) kit_text(dl, g_st.fonts.bold, 18, x0, top + U(40), kTheme.soft, ui::L("Nothing here."), split - x0, 0.5f);
        if (v.count > kItemsLines) page_scroll(dl, split - 9 * fit, top, list_end - gap, v.scroll, kItemsLines, v.count);
        if (v.chosen.item) {
            const ImVec2 lo(x0, bottom - words), hi(split - 14 * fit, bottom);
            theme_panel(dl, lo, hi, kTheme.round_line);
            const float wrap = hi.x - lo.x - U(36);
            const ImVec2 ts = text_size(g_st.fonts.text, 17, v.about.c_str(), wrap);
            text_at(dl, g_st.fonts.text, 17, ImVec2(lo.x + U(18), (lo.y + hi.y - ts.y) / 2), kTheme.ink, v.about.c_str(), wrap);
        }

        const ImVec2 lo(split + 6 * fit, top - 4 * fit), hi(x1, bottom);
        theme_panel(dl, lo, hi);
        const float head = 44 * fit, pad = 14 * fit, cy = lo.y + head / 2 + 2 * fit;
        kit_text(dl, g_st.fonts.heavy, 19, lo.x + pad + U(4), cy, kTheme.accent, v.usable ? ui::L("Give it to whom?") : ui::L("Team"), (hi.x - lo.x) * 0.42f);
        if (v.fresh > 0) {
            char text[160], got[64];
            if (v.given_fp && v.given_tp) std::snprintf(got, sizeof got, "+%d %s, +%d %s", v.given_fp, ui::L("FP"), v.given_tp, ui::L("TP"));
            else std::snprintf(got, sizeof got, "+%d %s", v.given_fp ? v.given_fp : v.given_tp, v.given_fp ? ui::L("FP") : ui::L("TP"));
            std::snprintf(text, sizeof text, "%s  %s", v.given_to == kItemsAll ? ui::L("The whole team") : v.given_name.c_str(), got);
            const float w = (hi.x - lo.x) * 0.5f;
            kit_text(dl, g_st.fonts.heavy, 18, hi.x - pad - w, cy, faded(kTheme.more, std::min(1.0f, v.fresh * 4)), text, w, 1);
        }
        const int rows = kItemsPlayers / kItemsColumns;
        const float ph = (hi.y - lo.y - head - pad + gap) / float(rows), pw = (hi.x - lo.x - 2 * pad + gap) / kItemsColumns;
        for (int i = 0; i < kItemsPlayers; i++) {
            const ImVec2 a(lo.x + pad + pw * float(i % kItemsColumns), lo.y + head + ph * float(i / kItemsColumns));
            items_player(dl, renderer, v, i, a, ImVec2(a.x + pw - gap, a.y + ph - gap), free);
        }

        const bool who = v.mode == ItemsMode::Who;
        if (free) {
            f.action(C_B, who ? ui::L("Back") : ui::L("Leave"), kItemsBack, true);
            f.action(C_Y, ui::L("Options"), kItemsOptionsOpen, true);
            if (v.tab == kItemsToUse) f.action(C_X, ui::L("Heal the whole team"), kItemsHeal, v.can_heal);
            if (v.can_use) f.action(C_A, ui::L("Use"), kItemsOk, true);
            if (v.tab == kItemsToUse) f.action(C_A, who ? ui::L("Give") : ui::L("Choose a player"), kItemsOk, who ? v.players[v.player].can : v.usable);
        } else {
            f.action(C_B, ui::L("Back"), kItemsBack, true);
        }
        const ImVec2 middle((x0 + split) / 2, (top + bottom) / 2);
        const int before = g_kit.clicked;
        if (v.mode == ItemsMode::Options) {
            const char *const options[kItemsOptions] = {ui::L("Throw away"), ui::L("Equipment"), ui::L("Techniques"), ui::L("Formation")};
            const bool can[kItemsOptions] = {v.can_discard, true, true, true};
            kit_menu(dl, v.chosen.item ? v.chosen.name.c_str() : ui::L("Items"), options, kItemsOptions, v.option, kItemsOption, can, middle);
        } else if (v.mode == ItemsMode::Discard) {
            char text[256];
            std::snprintf(text, sizeof text, ui::L("Throw away one %s?"), v.chosen.name.c_str());
            kit_question(dl, text, v.yes, {.yes = kItemsYes, .no = kItemsNo}, ImVec2(f.W / 2, f.H / 2), f.cw * 0.5f);
        } else if (v.mode == ItemsMode::Heal) {
            std::string text = ui::L("Heal the whole team with this?");
            const bool many = v.spent.size() > 8; // one after the other, for the question to stay in a small window
            for (size_t i = 0; i < v.spent.size(); i++) text += (many && i ? ", " : "\n") + v.spent[i].name + (many ? " x" : "  x") + std::to_string(v.spent[i].count);
            kit_question(dl, text, v.yes, {.yes = kItemsYes, .no = kItemsNo}, middle, split - x0);
        }
        if (!free && (mouse.clicked || mouse.menu) && before < 0 && g_kit.clicked < 0) g_kit.clicked = kItemsBack;
    }
    return f.end(v.dark);
}

} // namespace
} // namespace frontend::pause_menu
