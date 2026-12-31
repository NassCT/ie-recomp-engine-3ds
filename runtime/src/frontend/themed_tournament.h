// The table of the tournament in the looks of themes.h, over the same view as tournament_page.h: a bracket for Asia and for
// the last four, the two groups between them. Included by pause_menu.cpp only, after themed_menu.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

ImU32 sheet_ours(const Sheet &b) { return b.orange ? kPale : b.look.gold; } // Japan, everywhere on the page

// Won, lost or a draw: a sign, the same in every language.
void sheet_result(const Sheet &b, tournament::Result r, bool fresh, float x, float y, float size) {
    using enum tournament::Result;
    const ImVec2 mid = b.at(x, y);
    if (r == None) return b.dl->AddCircleFilled(mid, size * 0.1f * b.s, b.orange ? kEmberLine : b.look.line);
    const ImU32 ground = r == Won ? rgba(28, 142, 68) : r == Lost ? rgba(200, 48, 42) : rgba(98, 112, 140);
    b.dl->AddCircleFilled(mid, size / 2 * b.s, ground, 32);
    if (fresh) b.dl->AddCircle(mid, (size / 2 + 2) * b.s, sheet_ours(b), 32, 2.5f * b.s);
    const float a = size * 0.17f * b.s, thick = std::max(size * 0.1f * b.s, 1.5f);
    if (r == Won) {
        const ImVec2 tick[] = {{mid.x - a * 1.2f, mid.y}, {mid.x - a * 0.3f, mid.y + a * 0.9f}, {mid.x + a * 1.3f, mid.y - a}};
        b.dl->AddPolyline(tick, 3, IM_COL32_WHITE, 0, thick);
    } else if (r == Lost) {
        b.dl->AddLine(ImVec2(mid.x - a, mid.y - a), ImVec2(mid.x + a, mid.y + a), IM_COL32_WHITE, thick);
        b.dl->AddLine(ImVec2(mid.x - a, mid.y + a), ImVec2(mid.x + a, mid.y - a), IM_COL32_WHITE, thick);
    } else {
        for (const float at : {mid.y - a * 0.6f, mid.y + a * 0.6f}) b.dl->AddLine(ImVec2(mid.x - a, at), ImVec2(mid.x + a, at), IM_COL32_WHITE, thick);
    }
}

void sheet_group(const Sheet &b, SDL_Renderer *renderer, const TournamentView &v, int group, float x, float y, float w, float h) {
    using namespace tournament;
    constexpr float pad = 16, head = 44;
    const float row = (h - head - 10) / kInGroup, names = 500, cell = 62, from = x + pad + names, count = (w - 2 * pad - names - cell * kInGroup) / 4;
    const ImU32 title = b.orange ? IM_COL32_WHITE : b.look.title, quiet = b.orange ? kEmberSoft : b.look.soft;
    b.card(x, y, w, h, 10);
    b.say(x + pad + 8, y + head / 2 + 2, 24, sheet_heading(b), group ? ui::L("Group B") : ui::L("Group A"), names - 20, 0, Say::Bold);
    for (int i = 0; i < kInGroup; i++) page_emblem(b.dl, renderer, v.teams[kGroups[group][i]].emblem, b.at(from + cell * (float(i) + 0.5f), y + head / 2 + 2), 34 * b.s);
    const char *const heads[4] = {ui::L("Points"), ui::L("Won"), ui::L("Lost"), ui::L("Drawn")};
    for (int i = 0; i < 4; i++) b.say(from + cell * kInGroup + count * float(i) + 3, y + head / 2 + 2, 19, quiet, heads[i], count - 6, 0.5f, Say::Bold);
    for (int i = 0; i < kInGroup; i++) {
        const Standing s = standing(v.number, group, i);
        const bool ours = s.team == kJapan;
        const float ry = y + head + row * float(i), rh = row - 4, cy = ry + rh / 2;
        sheet_band(b, x + pad - 6, ry, w - 2 * pad + 12, rh);
        if (ours) b.frame(x + pad - 6, ry, w - 2 * pad + 12, rh, 2, sheet_ours(b), b.orange ? 0 : 6);
        page_emblem(b.dl, renderer, v.teams[s.team].emblem, b.at(x + pad + 24, cy), rh * 0.9f * b.s);
        b.say(x + pad + 56, cy, 22, ours ? sheet_ours(b) : title, tournament_name(v, s.team), 250, 0, Say::Bold);
        b.say(x + pad + 316, cy, 20, quiet, tournament_country(s.team), names - 324);
        for (int k = 0; k < kInGroup; k++)
            if (k != i) sheet_result(b, s.against[k], s.fresh[k], from + cell * (float(k) + 0.5f), cy, rh * 0.72f);
        const int counts[4] = {s.points, s.won, s.lost, s.drawn};
        for (int k = 0; k < 4; k++)
            b.say(from + cell * kInGroup + count * float(k) + 3, cy, k ? 22 : 26, k ? b.orange ? IM_COL32_WHITE : b.look.ink : title, std::to_string(counts[k]).c_str(), count - 6, 0.5f, Say::Bold);
    }
}

void sheet_bracket(const Sheet &b, SDL_Renderer *renderer, const TournamentView &v, float x, float y, float w, float h) {
    using namespace tournament;
    const Stage now = stage(v.number);
    const Bracket &table = bracket(v.number);
    const int side = teams(now) / 2, levels = rounds(now) - 1; // before the last match
    constexpr float card = 372, half = 96;
    const float each = h / float(side), high = std::min(each - 20, 122.0f), middle = x + w / 2, step = (w / 2 - half - card) / float(levels + 1), cy = y + h / 2;
    const ImU32 idle = b.orange ? kEmberLine : faded(b.look.soft, 0.45f), past = b.orange ? rgba(196, 128, 84) : b.look.soft, title = b.orange ? IM_COL32_WHITE : b.look.title;
    int champion = -1;
    // The lines: those of a team on its way over those of the others.
    for (const bool won : {false, true})
        for (int s = 0; s < 2; s++)
            for (int level = 0; level <= levels; level++) {
                const int size = 1 << level;
                for (int k = 0; k < side >> level; k++) {
                    int through = -1;
                    for (int i = 0; i < size; i++)
                        if (const int place = s * side + k * size + i; table.wins[place] > level) through = place;
                    if ((through >= 0) != won) continue;
                    if (level == levels && won) champion = through;
                    const bool alive = won && !out(table, now, through);
                    const float way = s ? -1.0f : 1.0f, lx = (s ? x + w - card : x + card) + way * step * float(level), ly = y + each * float(size) * (float(k) + 0.5f);
                    const float to = level == levels ? cy : y + each * float(size * 2) * (float(k / 2) + 0.5f), turn = lx + way * step;
                    const ImVec2 line[] = {b.at(lx, ly), b.at(turn, ly), b.at(turn, to)};
                    b.dl->AddPolyline(line, level == levels ? 2 : 3, alive ? sheet_ours(b) : won ? past : idle, 0, (alive ? 5.0f : won ? 4.0f : 3.0f) * b.s);
                }
            }
    for (int i = 0; i < side * 2; i++) {
        const Team who = tournament::team(now, i);
        const bool right = i >= side, gone = out(table, now, i), ours = who == kJapan, next = who == table.next;
        const float cx = right ? x + w - card : x, ty = y + each * (float(i % side) + 0.5f) - high / 2, mid = ty + high / 2, band = high * 0.9f;
        if (b.orange) b.box(cx, ty, card, high, gone ? kEmber : kEmberFace), b.frame(cx, ty, card, high, 4, kEmberLine);
        else b.card(cx, ty, card, high, 9);
        if (ours || next) b.frame(cx, ty, card, high, 3, ours ? sheet_ours(b) : b.orange ? IM_COL32_WHITE : b.look.accent, b.orange ? 0 : 9);
        page_emblem(b.dl, renderer, v.teams[who].emblem, b.at(right ? cx + card - band / 2 : cx + band / 2, mid), high * 0.72f * b.s, gone ? 0.4f : 1);
        const float tx = right ? cx + 14 : cx + band, room = card - band - 14, align = right ? 1.0f : 0.0f, up = next ? 18 : 0;
        const ImU32 off = b.orange ? rgba(196, 150, 120) : b.look.soft;
        b.say(tx, mid - 15 - up, 25, gone ? off : ours ? sheet_ours(b) : title, tournament_name(v, who), room, align, Say::Bold);
        b.say(tx, mid + 15 - up, 21, gone ? off : b.orange ? kEmberSoft : b.look.soft, tournament_country(who), room, align);
        if (next) b.say(tx, mid + 31, 19, b.orange ? IM_COL32_WHITE : b.look.accent, ui::L("Next opponent"), room, align, Say::Bold);
    }
    b.card(middle - half, cy - 84, 2 * half, 168, 10);
    const ImU32 ground = b.orange ? kEmber : b.look.border;
    if (champion >= 0) {
        b.frame(middle - half, cy - 84, 2 * half, 168, 3, sheet_ours(b), b.orange ? 0 : 10);
        page_emblem(b.dl, renderer, v.teams[tournament::team(now, champion)].emblem, b.at(middle, cy - 18), 96 * b.s);
    } else {
        b.mark("trophy", middle, cy - 18, 78, b.orange ? kEmberLine : b.look.off, ground);
    }
    b.say(middle - half + 10, cy + 56, 23, champion >= 0 ? sheet_ours(b) : b.orange ? kEmberSoft : b.look.soft, ui::L("Champion"), 2 * half - 20, 0.5f, Say::Bold);
}

int themed_tournament_page(SDL_Renderer *renderer, const TournamentView &v, const PageMouse &mouse) {
    Sheet b(mouse);
    b.ground(ui::L("Tournament"), "trophy");
    if (!v.ready) return b.end(v.dark);
    using tournament::Stage;
    const Stage now = tournament::stage(v.number);
    sheet_aside(b, now == Stage::Asia ? ui::L("Asian qualifiers") : now == Stage::Groups ? ui::L("Group stage") : ui::L("Final stage"));
    if (now == Stage::Groups) {
        sheet_group(b, renderer, v, 0, 44, 94, 1200, 260), sheet_group(b, renderer, v, 1, 44, b.orange ? 372 : 366, 1200, b.orange ? 256 : 260);
    } else {
        sheet_bracket(b, renderer, v, 44, 96, 1200, 530);
    }
    b.action(C_B, ui::L("Leave"), kTournamentBack);
    return b.end(v.dark);
}

} // namespace
} // namespace frontend::pause_menu
