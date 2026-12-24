// The table of the tournament as one page (game/tournament_view.h), in the look of theme.h: a bracket for Asia and for
// the last four, the two groups between them. Included by pause_menu.cpp only, after page_parts.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

const char *tournament_country(tournament::Team team) {
    const char *const names[tournament::kTeams] = {ui::L("Japan"), ui::L("Australia"), ui::L("Thailand"), ui::L("Qatar"), ui::L("Korea"), ui::L("Uzbekistan"),
                                                   ui::L("China"), ui::L("Saudi Arabia"), ui::L("Italy"), ui::L("United States"), ui::L("England"),
                                                   ui::L("Argentina"), ui::L("Brazil"), ui::L("Spain"), ui::L("France"), ui::L("Germany"), ui::L("Côte-Victoire")};
    return names[team];
}
const char *tournament_name(const TournamentView &v, tournament::Team team) {
    if (!v.teams[team].name.empty()) return v.teams[team].name.c_str();
    switch (team) { // these never play against Japan
        case tournament::kThailand: return ui::L("Flying Garudas");
        case tournament::kUzbekistan: return ui::L("Red Vipers");
        case tournament::kChina: return ui::L("Middle Kings");
        case tournament::kSaudiArabia: return ui::L("Barracudas");
        default: return "";
    }
}

// Won, lost or a draw: a sign, the same in every language.
void tournament_result(ImDrawList *dl, tournament::Result r, bool fresh, ImVec2 mid, float size) {
    using enum tournament::Result;
    if (r == None) return dl->AddCircleFilled(mid, size * 0.09f, faded(kTheme.soft, 0.5f));
    dl->AddCircleFilled(mid, size / 2, r == Won ? kTheme.more_ground : r == Lost ? kTheme.less_ground : kTheme.same, 32);
    if (fresh) dl->AddCircle(mid, size / 2 + U(2), kTheme.on, 32, U(2.5f));
    const float a = size * 0.17f, thick = std::max(size * 0.1f, 1.5f);
    if (r == Won) {
        const ImVec2 tick[] = {{mid.x - a * 1.2f, mid.y}, {mid.x - a * 0.3f, mid.y + a * 0.9f}, {mid.x + a * 1.3f, mid.y - a}};
        dl->AddPolyline(tick, 3, IM_COL32_WHITE, 0, thick);
    } else if (r == Lost) {
        dl->AddLine(ImVec2(mid.x - a, mid.y - a), ImVec2(mid.x + a, mid.y + a), IM_COL32_WHITE, thick);
        dl->AddLine(ImVec2(mid.x - a, mid.y + a), ImVec2(mid.x + a, mid.y - a), IM_COL32_WHITE, thick);
    } else {
        for (const float y : {mid.y - a * 0.6f, mid.y + a * 0.6f}) dl->AddLine(ImVec2(mid.x - a, y), ImVec2(mid.x + a, y), IM_COL32_WHITE, thick);
    }
}

void tournament_group(ImDrawList *dl, SDL_Renderer *renderer, const TournamentView &v, int group, ImVec2 lo, ImVec2 hi, float fit) {
    using namespace tournament;
    const float pad = 18 * fit, head = 46 * fit, row = (hi.y - lo.y - head - 8 * fit) / kInGroup, w = hi.x - lo.x - 2 * pad, x = lo.x + pad;
    const float names = w * 0.43f, cell = w * 0.07f, count = (w - names - cell * kInGroup) / 4;
    theme_panel(dl, lo, hi);
    kit_text(dl, g_st.fonts.heavy, 20, x, lo.y + head / 2 + 2 * fit, kTheme.accent, group ? ui::L("Group B") : ui::L("Group A"), names);
    for (int i = 0; i < kInGroup; i++)
        page_emblem(dl, renderer, v.teams[kGroups[group][i]].emblem, ImVec2(x + names + cell * (float(i) + 0.5f), lo.y + head / 2 + 2 * fit), head * 0.76f);
    const char *const heads[4] = {ui::L("Points"), ui::L("Won"), ui::L("Lost"), ui::L("Drawn")};
    for (int i = 0; i < 4; i++)
        kit_text(dl, g_st.fonts.label, 15, x + names + cell * kInGroup + count * float(i), lo.y + head / 2 + 2 * fit, kTheme.soft, heads[i], count - U(4), 0.5f);
    for (int i = 0; i < kInGroup; i++) {
        const Standing s = standing(v.number, group, i);
        const TournamentTeam &t = v.teams[s.team];
        const bool ours = s.team == kJapan;
        const ImVec2 a(x - 6 * fit, lo.y + head + row * float(i)), b(hi.x - pad + 6 * fit, a.y + row - 4 * fit);
        const float cy = (a.y + b.y) / 2;
        dl->AddRectFilled(a, b, ours ? faded(kTheme.on, 0.2f) : kTheme.band, U(6));
        page_emblem(dl, renderer, t.emblem, ImVec2(x + row * 0.45f, cy), (b.y - a.y) * 0.88f);
        const float from = x + row, room = names - row, first = room * 0.6f;
        kit_text(dl, g_st.fonts.heavy, 19, from, cy, ours ? kTheme.accent : kTheme.title, tournament_name(v, s.team), first - U(8));
        kit_text(dl, g_st.fonts.text, 17, from + first, cy, kTheme.soft, tournament_country(s.team), room - first - U(8));
        for (int k = 0; k < kInGroup; k++) {
            const ImVec2 mid(x + names + cell * (float(k) + 0.5f), cy);
            if (k != i) tournament_result(dl, s.against[k], s.fresh[k], mid, (b.y - a.y) * 0.68f);
        }
        const int counts[4] = {s.points, s.won, s.lost, s.drawn};
        for (int k = 0; k < 4; k++) {
            char text[8];
            std::snprintf(text, sizeof text, "%d", counts[k]);
            kit_text(dl, g_st.fonts.heavy, k ? 19 : 23, x + names + cell * kInGroup + count * float(k), cy, k ? kTheme.ink : kTheme.title, text, count - U(4), 0.5f);
        }
    }
}

void tournament_bracket(ImDrawList *dl, SDL_Renderer *renderer, const TournamentView &v, ImVec2 lo, ImVec2 hi, float fit) {
    using namespace tournament;
    const Stage now = stage(v.number);
    const Bracket &b = bracket(v.number);
    const int side = teams(now) / 2, levels = rounds(now) - 1; // before the last match
    const float card = (hi.x - lo.x) * 0.31f, each = (hi.y - lo.y) / float(side), high = std::min(each - 18 * fit, 118 * fit);
    const float middle = (lo.x + hi.x) / 2, half = U(92), reach = middle - half - lo.x - card, step = reach / float(levels + 1), cy = (lo.y + hi.y) / 2;
    int champion = -1;
    // The lines: those of a team on its way over those of the others.
    for (const bool won : {false, true})
        for (int s = 0; s < 2; s++)
            for (int level = 0; level <= levels; level++) {
                const int size = 1 << level, nodes = side >> level;
                for (int k = 0; k < nodes; k++) {
                    int through = -1;
                    for (int i = 0; i < size; i++)
                        if (const int place = s * side + k * size + i; b.wins[place] > level) through = place;
                    if ((through >= 0) != won) continue;
                    if (level == levels && won) champion = through;
                    const bool alive = won && !out(b, now, through);
                    const ImU32 col = alive ? kTheme.on : won ? kTheme.same : kTheme.chalk;
                    const float thick = won ? U(5) : U(2), way = s ? -1.0f : 1.0f, edge = s ? hi.x - card : lo.x + card;
                    const float x = edge + way * step * float(level), y = lo.y + each * float(size) * (float(k) + 0.5f);
                    const float to = level == levels ? cy : lo.y + each * float(size * 2) * (float(k / 2) + 0.5f), turn = x + way * step;
                    const ImVec2 line[] = {{x, y}, {turn, y}, {turn, to}};
                    dl->AddPolyline(line, level == levels ? 2 : 3, col, 0, thick);
                }
            }
    for (int i = 0; i < side * 2; i++) {
        const Team who = tournament::team(now, i);
        const TournamentTeam &t = v.teams[who];
        const bool right = i >= side, gone = out(b, now, i), ours = who == kJapan, next = who == b.next;
        const float y = lo.y + each * (float(i % side) + 0.5f), light = gone ? 0.4f : 1;
        const ImVec2 a(right ? hi.x - card : lo.x, y - high / 2), z(a.x + card, y + high / 2);
        theme_plate(dl, a, z, gone ? Plate::Off : Plate::Normal, kTheme.round_line);
        if (ours || next) dl->AddRect(a, z, ours ? kTheme.on : kTheme.level, U(kTheme.round_line), 0, U(2.5f));
        const float band = high * 0.86f, x = a.x + (right ? 0 : band), room = card - band - U(16);
        page_emblem(dl, renderer, t.emblem, ImVec2(right ? z.x - band / 2 : a.x + band / 2, y), high * 0.68f, light);
        const float text_x = right ? x + U(16) : x, align = right ? 1.0f : 0.0f, up = next ? high * 0.06f : 0;
        kit_text(dl, g_st.fonts.heavy, 22, text_x, y - high * 0.13f - up, gone ? kTheme.off_ink : ours ? kTheme.accent : kTheme.title, tournament_name(v, who), room, align);
        kit_text(dl, g_st.fonts.text, 18, text_x, y + high * 0.13f - up, gone ? kTheme.off_ink : kTheme.soft, tournament_country(who), room, align);
        if (next) kit_text(dl, g_st.fonts.label, 15, text_x, z.y - U(15), kTheme.level, ui::L("Next opponent"), room, align);
    }
    const ImVec2 a(middle - half, cy - U(76)), z(middle + half, cy + U(76));
    theme_panel(dl, a, z);
    if (champion >= 0) {
        const TournamentTeam &t = v.teams[tournament::team(now, champion)];
        dl->AddRect(a, z, kTheme.on, U(kTheme.round_panel), 0, U(3));
        page_emblem(dl, renderer, t.emblem, ImVec2(middle, cy - U(14)), U(84));
    } else {
        draw_icon(dl, "trophy", ImVec2(middle, cy - U(14)), U(66), kTheme.same, kTheme.panel_bottom, 0);
    }
    kit_text(dl, g_st.fonts.heavy, 19, a.x + U(8), cy + U(50), champion >= 0 ? kTheme.accent : kTheme.soft, ui::L("Champion"), 2 * half - U(16), 0.5f);
}

int draw_tournament_page(SDL_Renderer *renderer, const TournamentView &v, const PageMouse &mouse, float width, float height) {
    KitFrame f(width, height, mouse);
    const float fit = f.fit, top = 92 * fit, bottom = f.H - 62 * fit, gap = 14 * fit;
    const float after = page_title(f, ui::L("Tournament"));
    if (!v.ready) return f.end(v.dark);
    using tournament::Stage;
    const Stage now = tournament::stage(v.number);
    const char *const stage = now == Stage::Asia ? ui::L("Asian qualifiers") : now == Stage::Groups ? ui::L("Group stage") : ui::L("Final stage");
    kit_text(f.dl, g_st.fonts.heavy, 22, after, 48 * fit, kTheme.accent, stage, f.x1 - after);
    if (now == Stage::Groups) {
        const float high = (bottom - top - gap) / 2;
        for (int g = 0; g < 2; g++)
            tournament_group(f.dl, renderer, v, g, ImVec2(f.x0, top + (high + gap) * float(g)), ImVec2(f.x1, top + (high + gap) * float(g) + high), fit);
    } else {
        tournament_bracket(f.dl, renderer, v, ImVec2(f.x0, top), ImVec2(f.x1, bottom), fit);
    }
    f.action(C_B, ui::L("Leave"), kTournamentBack, true);
    return f.end(v.dark);
}

} // namespace
} // namespace frontend::pause_menu
