// The two screens of a training spot in the looks of themes.h, over the same view and with the same areas as train_page.h:
// the team with what the training costs each and how far they can still go, then what it gave. Included by
// pause_menu.cpp only, after themed_tournament.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

void sheet_trainee(const Sheet &b, SDL_Renderer *renderer, const TrainView &v, int i, float x, float y, float w, float h, bool free) {
    const TrainPlayer &p = v.players[i];
    const bool on = v.player == i, off = p.why == TrainWhy::Full, hover = free && !off && b.zone(x, y, w, h, kTrainPick + i);
    const float cy = y + h / 2 - (b.orange ? 2 : 0), face = h - 6, name = x + 16 + face + 14, stat = x + w * 0.52f, right = x + w - 22;
    b.row(x, y, w, h, on, !off, hover);
    sheet_face(b, renderer, p.who, x + 16, y + 3, face, b.orange ? face - 4 : face, off ? 0.5f : 1);
    const ImU32 ink = off && on && !b.orange ? faded(b.look.on_ink, 0.7f) : b.row_ink(on, !off), more = on || b.orange ? IM_COL32_WHITE : b.look.more, less = b.orange ? rgba(84, 14, 0) : on ? rgba(255, 214, 208) : b.look.less;
    char text[96];
    b.say(name, cy, 23, ink, p.who.name.c_str(), stat - name - 74, 0, Say::Bold);
    std::snprintf(text, sizeof text, "%s %d", ui::L("Lv."), p.who.level);
    b.say(stat - 68, cy, 19, ink, text, 56, 1);
    const float after = stat + 12 + b.say(stat + 12, cy, 27, ink, std::to_string(p.stat).c_str(), 56, 0, Say::Bold) + 12;
    if (off) std::snprintf(text, sizeof text, "%s", ui::L("At their best"));
    else std::snprintf(text, sizeof text, ui::L("up to +%d"), p.room);
    b.say(after, cy, 19, off ? ink : more, text, right - (off ? 0 : 74) - after, 0, Say::Bold);
    if (off) return;
    b.say(right - 66, cy, 23, p.why == TrainWhy::Money ? less : ink, std::to_string(p.price).c_str(), 66, 1, Say::Bold);
}

// What the training gave: the player, the trained stat in large, then all of them.
void sheet_trained(const Sheet &b, SDL_Renderer *renderer, const TrainView &v) {
    constexpr float y = 96, h = 528, left = 400, x = 468, w = 776;
    const ImU32 title = b.orange ? IM_COL32_WHITE : b.look.title, quiet = b.orange ? kEmberSoft : b.look.soft;
    char text[64];
    b.card(44, y, left, h, 10);
    if (b.orange) b.box(44, y, left, h - 92, kEmberFace);
    else b.element_ground(44, y, left, h - 92, v.who.element, 10, ImDrawFlags_RoundCornersTop);
    b.picture(renderer, v.who, 44, y + 36, left, h - 92 - 36);
    b.say(66, y + h - 58, 32, title, v.who.name.c_str(), left - 44, 0, Say::Bold);
    std::snprintf(text, sizeof text, ui::L("Level %d"), v.who.level);
    b.say(66, y + h - 24, 22, quiet, text, left - 44);

    b.card(x, y, w, h, 10);
    const int before = v.before[v.stat], after = v.after[v.stat];
    const float in = x + 28, right = x + w - 28, big = y + 92;
    b.say(in, y + 34, 26, sheet_heading(b), train_stat(v.stat), 380, 0, Say::Bold);
    if (v.full) b.say(right - 300, y + 34, 21, quiet, ui::L("At their best"), 300, 1, Say::Bold);
    float at = in + b.say(in, big, 58, quiet, std::to_string(before).c_str(), 170, 0, Say::Bold) + 24;
    const ImVec2 arrow[] = {b.at(at, big - 11), b.at(at + 11, big), b.at(at, big + 11)};
    b.dl->AddPolyline(arrow, 3, sheet_heading(b), 0, 5 * b.s);
    at += 36;
    at += b.say(at, big, 58, title, std::to_string(after).c_str(), 170, 0, Say::Bold) + 22;
    std::snprintf(text, sizeof text, "%+d", after - before);
    b.say(at, big + 6, 34, after > before ? b.look.more : quiet, text, right - at, 0, Say::Bold);

    constexpr float first = y + 140, step = (h - 152) / kTrainStats;
    for (int i = 0; i < kTrainStats; i++) {
        const float cy = first + step * (float(i) + 0.5f);
        const int more = v.after[i] - v.before[i], most = i < 7 ? 99 : 999;
        const bool here = i == v.stat;
        if (here) sheet_band(b, in - 12, cy - step / 2 + 2, right - in + 24, step - 4), b.frame(in - 12, cy - step / 2 + 2, right - in + 24, step - 4, 2, sheet_heading(b), b.orange ? 0 : 6);
        b.say(in, cy, 21, here ? title : quiet, train_stat(i), 190, 0, Say::Bold);
        const float gx = in + 204, room = right - 130 - gx, now = std::min(float(std::min(v.before[i], v.after[i])) / float(most), 1.0f);
        sheet_part(b, gx, cy - 5, room, 10, float(v.after[i]) / float(most));
        if (more > 0) b.box(gx + room * now, cy - 5, std::clamp(room * float(more) / float(most), 4.0f, std::max(room * (1 - now), 4.0f)), 10, b.look.more, b.orange ? 0 : 3);
        b.say(right - 118, cy, 23, title, std::to_string(v.after[i]).c_str(), 58, 1, Say::Bold);
        if (!more) continue;
        std::snprintf(text, sizeof text, "%+d", more);
        b.say(right - 54, cy, 21, more > 0 ? b.look.more : b.look.less, text, 54, 1, Say::Bold);
    }
}

int themed_train_page(SDL_Renderer *renderer, const TrainView &v, const PageMouse &mouse) {
    Sheet b(mouse);
    char text[256];
    std::snprintf(text, sizeof text, "%s : %s", ui::L("Training"), train_stat(v.stat));
    b.ground(v.ready ? text : ui::L("Training"), "star");
    if (!v.ready) return b.end(v.dark);
    if (v.mode == TrainMode::Done) {
        sheet_trained(b, renderer, v);
        b.action(C_A, ui::L("OK"), kTrainOk);
        return b.end(v.dark);
    }
    std::snprintf(text, sizeof text, "%s  %d", v.money_word.c_str(), v.money);
    sheet_aside(b, text);

    const bool sure = v.mode == TrainMode::Sure;
    constexpr float x = 44, y = 96, gap = 16, w = (1200 - gap) / kTrainColumns, step = 66;
    for (int c = 0; c < kTrainColumns; c++) sheet_list(b, x + (w + gap) * float(c), y, w - (b.orange ? 4 : 0), step * 8 - 6);
    for (int i = 0; i < kTrainPlayers; i++)
        if (v.players[i].who.uid) sheet_trainee(b, renderer, v, i, x + (w + gap) * float(i % kTrainColumns), y + step * float(i / kTrainColumns), w - (b.orange ? 4 : 0), step - 6, !sure);

    b.action(C_B, sure ? ui::L("Back") : ui::L("Leave"), kTrainBack);
    const TrainPlayer &p = v.players[v.player];
    const bool fine = p.why == TrainWhy::Fine;
    if (!sure) b.action(C_A, ui::L("Train"), kTrainOk, fine);
    if (!fine) std::snprintf(text, sizeof text, "%s", p.why == TrainWhy::Full ? ui::L("This stat cannot go any higher.") : ui::L("Not enough points"));
    else if (p.lowers >= 0) std::snprintf(text, sizeof text, ui::L("In exchange, this goes down: %s"), train_stat(p.lowers));
    else text[0] = 0;
    b.say(56, b.orange ? 666 : 675, 22, !fine ? b.look.less : b.orange ? IM_COL32_WHITE : b.look.ink, text, b.right - 80);
    if (sure) {
        std::snprintf(text, sizeof text, ui::L("Train %s's %s for %d?"), p.who.name.c_str(), train_stat(v.stat), p.price);
        const int before = g_kit.clicked;
        b.question(text, 640, v.yes, {.yes = kTrainYes, .no = kTrainNo});
        if ((mouse.clicked || mouse.menu) && before < 0 && g_kit.clicked < 0) g_kit.clicked = kTrainBack;
    }
    return b.end(v.dark);
}

} // namespace
} // namespace frontend::pause_menu
