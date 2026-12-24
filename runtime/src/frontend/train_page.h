// The two screens of a training spot as one page (game/train_view.h), in the look of theme.h: the team with what the
// training costs each and how far they can still go, then what it gave. The same drawing as in the DS games' engine.
// Included by pause_menu.cpp only, after shop_page.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

const char *train_stat(int i) { return i < 7 ? kit_stat(i) : i == 7 ? ui::L("FP") : ui::L("TP"); }

void train_player(ImDrawList *dl, SDL_Renderer *renderer, const TrainView &v, int i, ImVec2 lo, ImVec2 hi, bool free) {
    const TrainPlayer &p = v.players[i];
    const bool on = v.player == i, off = p.why == TrainWhy::Full, hover = free && !off && kit_zone(lo, hi, kTrainPick + i);
    const float h = hi.y - lo.y, round = U(kTheme.round_line), light = off ? 0.45f : 1.0f, cy = (lo.y + hi.y) / 2, face = lo.x + h * 1.08f;
    theme_plate(dl, lo, hi, on ? Plate::Chosen : off ? Plate::Off : hover ? Plate::Hover : Plate::Normal);
    page_face(dl, renderer, p.who, ImVec2(lo.x + 1, lo.y + 1), ImVec2(face, hi.y - 1), round, light);
    const ImU32 ink = faded(on ? kTheme.on_ink : kTheme.title, light), soft = faded(on ? kTheme.on_soft : kTheme.soft, off && on ? 0.7f : 1.0f);
    const float right = hi.x - U(16), w = right - face - U(12), x = face + U(12), price = w * 0.24f, stat = w * 0.36f, name = w - price - stat - U(12);
    char text[64];
    kit_text(dl, g_st.fonts.heavy, 18, x, cy - h * 0.16f, ink, p.who.name.c_str(), name);
    std::snprintf(text, sizeof text, ui::L("Level %d"), p.who.level);
    kit_text(dl, g_st.fonts.text, 14, x, cy + h * 0.24f, soft, text, name);
    // The stat, and how far it can still go.
    const float sx = x + name + U(6);
    std::snprintf(text, sizeof text, "%d", p.stat);
    const float after = sx + kit_text(dl, g_st.fonts.heavy, 24, sx, cy, ink, text, stat * 0.45f) + U(8);
    if (off) std::snprintf(text, sizeof text, "%s", ui::L("At their best"));
    else std::snprintf(text, sizeof text, ui::L("up to +%d"), p.room);
    kit_text(dl, g_st.fonts.label, 14, after, cy + U(1), off ? soft : on ? kTheme.more_ground : kTheme.more, text, sx + stat - after - U(4));
    if (off) return;
    std::snprintf(text, sizeof text, "%d", p.price);
    kit_text(dl, g_st.fonts.heavy, 20, right - price, cy, p.why == TrainWhy::Money ? (on ? kTheme.less_ground : kTheme.less) : ink, text, price, 1);
}

// What the training gave: the player, the trained stat in large, then all of them.
void train_given(const KitFrame &f, SDL_Renderer *renderer, const TrainView &v, float top, float bottom) {
    ImDrawList *const dl = f.dl;
    const float fit = f.fit, split = f.x0 + f.cw * 0.42f, pad = 26 * fit, name_h = 74 * fit;
    char text[64];
    const ImVec2 lo(f.x0, top), hi(split - 10 * fit, bottom);
    theme_panel(dl, lo, hi);
    page_portrait(dl, renderer, v.who, lo, ImVec2(hi.x, hi.y - name_h), 0, U(kTheme.round_panel));
    kit_text(dl, g_st.fonts.heavy, 28, lo.x + pad, hi.y - name_h * 0.62f, kTheme.title, v.who.name.c_str(), hi.x - lo.x - 2 * pad);
    std::snprintf(text, sizeof text, ui::L("Level %d"), v.who.level);
    kit_text(dl, g_st.fonts.text, 16, lo.x + pad, hi.y - name_h * 0.24f, kTheme.soft, text, hi.x - lo.x - 2 * pad);

    const ImVec2 a(split + 10 * fit, top), b(f.x1, bottom);
    theme_panel(dl, a, b);
    const float x = a.x + pad, right = b.x - pad, w = right - x, big = top + 92 * fit;
    const int before = v.before[v.stat], after = v.after[v.stat];
    kit_text(dl, g_st.fonts.heavy, 22, x, top + 36 * fit, kTheme.accent, train_stat(v.stat), w * 0.5f);
    if (v.full) kit_text(dl, g_st.fonts.label, 16, right - w * 0.48f, top + 36 * fit, kTheme.soft, ui::L("At their best"), w * 0.48f, 1);
    std::snprintf(text, sizeof text, "%d", before);
    float at = x + kit_text(dl, g_st.fonts.heavy, 52, x, big, kTheme.soft, text, w * 0.28f) + U(20);
    const float r = U(9);
    dl->AddLine(ImVec2(at, big - r), ImVec2(at + r, big), kTheme.on, U(4));
    dl->AddLine(ImVec2(at + r, big), ImVec2(at, big + r), kTheme.on, U(4));
    at += r + U(20);
    std::snprintf(text, sizeof text, "%d", after);
    at += kit_text(dl, g_st.fonts.heavy, 52, at, big, kTheme.title, text, w * 0.28f) + U(18);
    std::snprintf(text, sizeof text, "%+d", after - before);
    kit_text(dl, g_st.fonts.heavy, 28, at, big + U(6), after > before ? kTheme.more : kTheme.soft, text, right - at);

    const float first = top + 142 * fit, step = (bottom - 16 * fit - first) / kTrainStats, number = U(40), change = U(52), says = w * 0.28f;
    for (int i = 0; i < kTrainStats; i++) {
        const float cy = first + step * (float(i) + 0.5f);
        const int more = v.after[i] - v.before[i];
        if (i == v.stat) dl->AddRectFilled(ImVec2(x - U(12), cy - step * 0.46f), ImVec2(right + U(12), cy + step * 0.46f), kTheme.band, U(kTheme.round_line));
        kit_text(dl, g_st.fonts.label, 17, x, cy, i == v.stat ? kTheme.title : kTheme.soft, train_stat(i), says - U(8));
        const float gx = x + says, room = right - change - number - U(12) - gx;
        page_gauge(dl, ImVec2(gx, cy - U(4)), room, U(8), std::min(v.before[i], v.after[i]), std::max(more, 0), i < 7 ? 99 : 999, i == v.stat ? kTheme.on : kTheme.level);
        std::snprintf(text, sizeof text, "%d", v.after[i]);
        kit_text(dl, g_st.fonts.heavy, 19, right - change - number, cy, kTheme.title, text, number, 1);
        if (!more) continue;
        std::snprintf(text, sizeof text, "%+d", more);
        kit_text(dl, g_st.fonts.heavy, 17, right - change + U(6), cy, more > 0 ? kTheme.more : kTheme.less, text, change - U(6), 1);
    }
}

int draw_train_page(SDL_Renderer *renderer, const TrainView &v, const PageMouse &mouse, float width, float height) {
    KitFrame f(width, height, mouse);
    ImDrawList *dl = f.dl;
    const float fit = f.fit, x0 = f.x0, x1 = f.x1, gap = 8 * fit;
    if (!v.ready) {
        page_title(f, "");
        return f.end(v.dark);
    }
    char text[256];
    const float says = page_title(f, ui::L("Training")), money = f.cw * 0.28f;
    kit_text(dl, g_st.fonts.label, 22, says - U(8), 48 * fit, kTheme.accent, train_stat(v.stat), x1 - money - says);
    const float top = 88 * fit, bottom = f.H - 62 * fit;
    if (v.mode == TrainMode::Done) {
        train_given(f, renderer, v, top, bottom);
        f.action(C_A, ui::L("OK"), kTrainOk, true);
        return f.end(v.dark);
    }
    std::snprintf(text, sizeof text, "%d", v.money);
    const float number = std::min(text_size(g_st.fonts.heavy, 28, text).x + U(2), money * 0.6f);
    kit_text(dl, g_st.fonts.heavy, 28, x1 - number, 46 * fit, kTheme.title, text, number, 1);
    kit_text(dl, g_st.fonts.label, 18, x1 - money, 48 * fit, kTheme.soft, v.money_word.c_str(), money - number - U(12), 1);

    const bool sure = v.mode == TrainMode::Sure;
    const float row = (bottom - top + gap) / float(kTrainPlayers / kTrainColumns), column = (f.cw + 14 * fit) / kTrainColumns;
    for (int i = 0; i < kTrainPlayers; i++) {
        if (!v.players[i].who.uid) continue;
        const ImVec2 lo(x0 + column * float(i % kTrainColumns), top + row * float(i / kTrainColumns));
        train_player(dl, renderer, v, i, lo, ImVec2(lo.x + column - 14 * fit, lo.y + row - gap), !sure);
    }

    const TrainPlayer &p = v.players[v.player];
    const float left = f.cw * 0.5f;
    if (p.why != TrainWhy::Fine) std::snprintf(text, sizeof text, "%s", p.why == TrainWhy::Full ? ui::L("This stat cannot go any higher.") : ui::L("Not enough points"));
    else if (p.lowers >= 0) std::snprintf(text, sizeof text, ui::L("In exchange, this goes down: %s"), train_stat(p.lowers));
    else text[0] = 0;
    kit_text(dl, g_st.fonts.label, 17, x0, f.action_y, p.why == TrainWhy::Fine ? kTheme.soft : kTheme.less, text, left);
    f.action(C_B, sure ? ui::L("Back") : ui::L("Leave"), kTrainBack, true);
    if (!sure) {
        f.action(C_A, ui::L("Train"), kTrainOk, p.why == TrainWhy::Fine);
    } else {
        std::snprintf(text, sizeof text, ui::L("Train %s's %s for %d?"), p.who.name.c_str(), train_stat(v.stat), p.price);
        const int before = g_kit.clicked;
        kit_question(dl, text, v.yes, {.yes = kTrainYes, .no = kTrainNo}, ImVec2(f.W / 2, (top + bottom) / 2), f.cw);
        if ((mouse.clicked || mouse.menu) && before < 0 && g_kit.clicked < 0) g_kit.clicked = kTrainBack;
    }
    return f.end(v.dark);
}

} // namespace
} // namespace frontend::pause_menu
