// The knock-out tournaments in the looks of themes.h (game/cup_view.h): a new one or a saved one, the table of the eight
// teams with the match to play under it, and where it is saved. Included by pause_menu.cpp only, after themed_capsule.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

std::string cup_level(int level) { return std::string(ui::L("Lv.")) + " " + std::to_string(level); }

// A new one, or a saved one.
void sheet_cup_menu(const Sheet &b, const CupView &v, float x, float y, float w, float h) {
    constexpr const char *kSigns[] = {"trophy", "save"};
    const char *const names[] = {ui::L("New tournament"), ui::L("Saved tournaments")};
    const float gap = 24, cw = (w - gap) / 2;
    for (int i = 0; i < 2; i++) {
        const float cx = x + (cw + gap) * float(i), mid = cx + cw / 2;
        const bool on = i == v.line, hover = v.free && b.zone(cx, y, cw, h, kCupLine + i);
        b.row(cx, y, cw, h, on, true, hover, true);
        const ImU32 ink = b.row_ink(on, true);
        b.mark(kSigns[i], mid, y + h * 0.36f, 132, ink, b.row_cut(on));
        b.say(cx + 24, y + h * 0.66f, 34, ink, names[i], cw - 48, 0.5f, Say::Bold);
        b.lines(cx + 40, y + h * 0.82f, 21, 28, ink, on_one_line(v.notes[i]), cw - 80, 2, 0.5f);
    }
}

// The table: four teams on each side, the last match in the middle.
void sheet_cup_table(const Sheet &b, SDL_Renderer *renderer, const CupView &v, float x, float y, float w, float h) {
    constexpr int kSide = kCupTeams / 2;
    constexpr float card = 372, half = 92;
    const float each = h / kSide, high = std::min(each - 16, 96.0f), middle = x + w / 2, step = (w / 2 - half - card) / kCupRounds, cy = y + h / 2;
    const ImU32 idle = b.orange ? kEmberLine : faded(b.look.soft, 0.45f), past = b.orange ? rgba(196, 128, 84) : b.look.soft, title = b.orange ? IM_COL32_WHITE : b.look.title;
    for (const bool won : {false, true}) // the lines of who went through over the others
        for (int s = 0; s < 2; s++)
            for (int level = 0; level < kCupRounds; level++) {
                const int size = 1 << level;
                for (int k = 0; k < kSide >> level; k++) {
                    int through = -1;
                    for (int i = 0; i < size; i++)
                        if (const int place = s * kSide + k * size + i; v.teams[place].wins > level) through = place;
                    if ((through >= 0) != won) continue;
                    const bool ours = !through;
                    const float way = s ? -1.0f : 1.0f, lx = (s ? x + w - card : x + card) + way * step * float(level), ly = y + each * float(size) * (float(k) + 0.5f);
                    const float to = level == kCupRounds - 1 ? cy : y + each * float(size * 2) * (float(k / 2) + 0.5f), turn = lx + way * step;
                    const ImVec2 line[] = {b.at(lx, ly), b.at(turn, ly), b.at(turn, to)};
                    b.dl->AddPolyline(line, level == kCupRounds - 1 ? 2 : 3, ours ? sheet_ours(b) : won ? past : idle, 0, (ours ? 5.0f : won ? 4.0f : 3.0f) * b.s);
                }
            }
    for (int i = 0; i < kCupTeams; i++) {
        const CupTeam &t = v.teams[i];
        const bool right = i >= kSide, ours = !i, next = i == v.next;
        const float cx = right ? x + w - card : x, ty = y + each * (float(i % kSide) + 0.5f) - high / 2, mid = ty + high / 2, band = high;
        if (b.orange) b.box(cx, ty, card, high, t.out ? kEmber : kEmberFace), b.frame(cx, ty, card, high, 4, kEmberLine);
        else b.card(cx, ty, card, high, 9);
        if (ours || next) b.frame(cx, ty, card, high, 3, ours ? sheet_ours(b) : b.orange ? IM_COL32_WHITE : b.look.accent, b.orange ? 0 : 9);
        page_emblem(b.dl, renderer, t.emblem, b.at(right ? cx + card - band / 2 : cx + band / 2, mid), high * 0.74f * b.s, t.out ? 0.4f : 1);
        const float tx = right ? cx + 14 : cx + band, room = card - band - 14, align = right ? 1.0f : 0.0f;
        const ImU32 off = b.orange ? rgba(196, 150, 120) : b.look.soft;
        b.say(tx, mid - 14, 25, t.out ? off : ours ? sheet_ours(b) : title, t.name.c_str(), room, align, Say::Bold);
        b.say(tx, mid + 17, 20, t.out ? off : b.orange ? kEmberSoft : b.look.soft, cup_level(t.level).c_str(), room, align);
    }
    b.card(middle - half, cy - 80, 2 * half, 160, 10);
    if (v.won) {
        b.frame(middle - half, cy - 80, 2 * half, 160, 3, sheet_ours(b), b.orange ? 0 : 10);
        page_emblem(b.dl, renderer, v.teams[0].emblem, b.at(middle, cy - 18), 92 * b.s);
    } else {
        b.mark("trophy", middle, cy - 18, 76, b.orange ? kEmberLine : b.look.off, b.orange ? kEmber : b.look.border);
    }
    b.say(middle - half + 10, cy + 54, 22, v.won ? sheet_ours(b) : b.orange ? kEmberSoft : b.look.soft, ui::L("Champion"), 2 * half - 20, 0.5f, Say::Bold);
}

// Under it: who plays whom, or what was won.
void sheet_cup_foot(const Sheet &b, SDL_Renderer *renderer, const CupView &v, float x, float y, float w, float h) {
    const ImU32 ink = b.orange ? IM_COL32_WHITE : b.look.title;
    const float cy = y + h / 2, middle = x + w / 2;
    if (!v.won && v.next < 0) return;
    b.card(x, y, w, h, 10);
    if (v.won) {
        std::string won;
        for (const std::string &p : v.prizes)
            if (!p.empty()) won += (won.empty() ? "" : ",  ") + p;
        b.say(x + 24, won.empty() ? cy : cy - 17, 26, sheet_ours(b), ui::L("You won the tournament!"), w - 48, 0.5f, Say::Bold);
        if (!won.empty()) b.say(x + 24, cy + 19, 22, ink, (std::string(ui::L("Reward")) + "  -  " + won).c_str(), w - 48, 0.5f);
        return;
    }
    constexpr float words = 250, side = 64;
    b.say(middle - words / 2, cy, 25, sheet_heading(b), on_one_line(v.words).c_str(), words, 0.5f, Say::Bold);
    const float room = w / 2 - words / 2 - side - 44;
    page_emblem(b.dl, renderer, v.teams[0].emblem, b.at(middle - words / 2 - 12 - side / 2, cy), side * b.s);
    b.say(x + 20, cy, 26, sheet_ours(b), v.teams[0].name.c_str(), room, 1, Say::Bold);
    page_emblem(b.dl, renderer, v.teams[v.next].emblem, b.at(middle + words / 2 + 12 + side / 2, cy), side * b.s);
    b.say(middle + words / 2 + side + 24, cy, 26, ink, v.teams[v.next].name.c_str(), room, 0, Say::Bold);
}

void sheet_cup_saved(const Sheet &b, SDL_Renderer *renderer, const CupView &v, bool free, float x, float y, float w, float h) {
    constexpr float list = 440, gap = 24, step = 84, high = 72;
    sheet_list(b, x, y, list, step * kCupSlots - (step - high));
    for (int i = 0; i < kCupSlots; i++) {
        const float ry = y + step * float(i), cy = ry + high / 2 - (b.orange ? 2 : 0);
        const bool on = i == v.line, some = v.used[i] || v.saving, hover = free && b.zone(x, ry, list, high, kCupLine + i);
        b.row(x, ry, list, high, on, some || on, hover);
        const ImU32 ink = on || b.orange ? faded(IM_COL32_WHITE, some || on ? 1 : 0.45f) : b.row_ink(false, some);
        b.say(x + 24, cy, 22, ink, std::to_string(i + 1).c_str(), 30, 0, Say::Bold);
        b.say(x + 62, cy, 25, ink, v.used[i] ? v.saved[i].c_str() : ui::L("Empty"), list - 86, 0, Say::Bold);
    }
    const float px = x + list + gap, pw = w - list - gap, head = 64, each = (h - head - 16) / (kCupTeams / 2), cw = (pw - 48) / 2;
    b.card(px, y, pw, h, 10);
    if (!v.known) return void(b.say(px + 24, y + h / 2, 25, b.orange ? kEmberSoft : b.look.soft, ui::L("No tournament is saved here."), pw - 48, 0.5f));
    b.say(px + 24, y + head / 2 + 4, 27, sheet_heading(b), v.name.c_str(), pw - 48, 0, Say::Bold);
    for (int i = 0; i < kCupTeams; i++) {
        const CupTeam &t = v.teams[i];
        const float tx = px + 20 + (cw + 8) * float(i / (kCupTeams / 2)), ty = y + head + each * float(i % (kCupTeams / 2)), cy = ty + (each - 8) / 2;
        sheet_band(b, tx, ty, cw, each - 8);
        page_emblem(b.dl, renderer, t.emblem, b.at(tx + 40, cy), 60 * b.s);
        b.say(tx + 80, cy - 14, 22, i ? b.orange ? IM_COL32_WHITE : b.look.title : sheet_ours(b), t.name.c_str(), cw - 90, 0, Say::Bold);
        b.say(tx + 80, cy + 15, 19, b.orange ? kEmberSoft : b.look.soft, cup_level(t.level).c_str(), cw - 90);
    }
}

int themed_cup_page(SDL_Renderer *renderer, const CupView &v, const PageMouse &mouse) {
    Sheet b(mouse);
    b.ground(v.step == CupStep::Table && !v.name.empty() ? v.name.c_str() : ui::L("Tournament"), "trophy");
    if (!v.ready) return b.end(v.dark);
    constexpr float x = 44, y = 96, w = 1200;
    const bool asked = !v.question.empty(), free = v.free && !asked;
    if (v.step == CupStep::Menu) {
        sheet_cup_menu(b, v, x, y + 40, w, 420);
        b.action(C_B, ui::L("Leave"), kCupBack), b.action(C_A, ui::L("Open"), kCupOk);
    } else if (v.step == CupStep::Saved) {
        if (v.saving) sheet_aside(b, ui::L("Choose where to save it"));
        sheet_cup_saved(b, renderer, v, free, x, y, w, 528);
        if (!asked) b.action(C_B, ui::L("Back"), kCupBack), b.action(C_A, v.saving ? ui::L("Save") : ui::L("Open"), kCupOk, v.saving || v.used[v.line]);
    } else {
        sheet_cup_table(b, renderer, v, x, y, w, 424);
        sheet_cup_foot(b, renderer, v, x, y + 436, w, 92);
        if (!asked && v.won) b.action(C_A, ui::L("OK"), kCupOk, v.free);
        else if (!asked && v.next >= 0) b.action(C_B, ui::L("Leave"), kCupBack, v.free), b.action(C_A, ui::L("Play"), kCupOk, v.free);
    }
    if (asked && v.asks) b.action(C_B, ui::L("Back"), kCupBack), b.question(v.question, 640, v.yes, {.yes = kCupYes, .no = kCupNo});
    else if (asked) b.question(v.question, 640, false, {.ok = kCupOk});
    return b.end(v.dark);
}

} // namespace
} // namespace frontend::pause_menu
