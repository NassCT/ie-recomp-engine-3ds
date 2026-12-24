// The game's records as one page (game/records_view.h), in the look of theme.h: the totals on the left, the best scorers and
// the most used beside them. The same drawing as in the DS games' engine. Included by pause_menu.cpp only, after
// page_parts.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

// A ranking: each line's ground is as long as its count beside the first one's.
void records_ranking(ImDrawList* dl, SDL_Renderer* renderer, const RecordsLine (&lines)[kRecordsRanked], const char* title, const char* one,
                     const char* many, ImVec2 lo, ImVec2 hi, float fit, ImU32 bar) {
    const float pad = 18 * fit, head = 46 * fit, h = std::min((hi.y - lo.y - head - 10 * fit) / kRecordsRanked, 56 * fit);
    hi.y = std::min(hi.y, lo.y + head + h * kRecordsRanked + 10 * fit);
    theme_panel(dl, lo, hi);
    kit_text(dl, g_st.fonts.heavy, 20, lo.x + pad, lo.y + 26 * fit, kTheme.accent, title, hi.x - lo.x - 2 * pad);
    if (!lines[0].count) kit_text(dl, g_st.fonts.text, 18, lo.x + pad, lo.y + head + U(18), kTheme.soft, ui::L("Nobody."), hi.x - lo.x - 2 * pad);
    for (int i = 0; i < kRecordsRanked && lines[i].count; i++) {
        const RecordsLine& line = lines[i];
        const ImVec2 a(lo.x + pad, lo.y + head + h * float(i)), b(hi.x - pad, a.y + h - 6 * fit);
        const float cy = (a.y + b.y) / 2, round = U(6), w = b.x - a.x, face = std::min(b.y - a.y, w * 0.22f);
        dl->AddRectFilled(a, b, kTheme.band, round);
        dl->AddRectFilled(a, ImVec2(a.x + std::max(w * float(line.count) / float(lines[0].count), 2 * round), b.y), faded(bar, i ? 0.3f : 0.55f), round);
        char text[24];
        std::snprintf(text, sizeof text, "%d", line.rank);
        kit_text(dl, g_st.fonts.heavy, 17, a.x + U(4), cy, i ? kTheme.title : kTheme.accent, text, U(26), 0.5f);
        const float from = a.x + U(36);
        page_face(dl, renderer, line.who, ImVec2(from, a.y + 2 * fit), ImVec2(from + face - 4 * fit, b.y - 2 * fit), U(5), 1, ImDrawFlags_RoundCornersAll);
        std::snprintf(text, sizeof text, line.count == 1 ? one : many, line.count);
        const float said = std::min(text_size(g_st.fonts.heavy, 16, text).x, w * 0.36f), at = from + face + U(8);
        kit_text(dl, g_st.fonts.heavy, 18, at, cy, kTheme.title, line.who.name.c_str(), b.x - U(18) - said - at);
        kit_text(dl, g_st.fonts.heavy, 16, b.x - U(8) - said, cy, kTheme.ink, text, said, 1);
    }
}

int draw_records_page(SDL_Renderer* renderer, const RecordsView& v, const PageMouse& mouse, float width, float height) {
    KitFrame f(width, height, mouse);
    ImDrawList* dl = f.dl;
    const float fit = f.fit, x0 = f.x0, x1 = f.x1, top = 92 * fit, bottom = f.H - 62 * fit, gap = 16 * fit;
    page_title(f, ui::L("Records"));
    if (!v.ready) return f.end(v.dark);

    const float side = f.cw * 0.29f, pad = 18 * fit, wide = side - 2 * pad, row = 40 * fit;
    auto box = [&](float y, float h, const char* title) {
        theme_panel(dl, ImVec2(x0, y), ImVec2(x0 + side, y + h));
        kit_text(dl, g_st.fonts.heavy, 18, x0 + pad, y + 26 * fit, kTheme.accent, title, wide);
    };
    char text[64];
    float y = top;
    box(y, 108 * fit, ui::L("Playing time"));
    std::snprintf(text, sizeof text, "%d h %02d", v.hours, v.minutes);
    kit_text(dl, g_st.fonts.heavy, 36, x0 + pad, y + 70 * fit, kTheme.title, text, wide);
    y += 108 * fit + gap;

    const struct {
        const char* label;
        int value;
        bool part = false;
    } totals[] = {{ui::L("Friendly matches played"), v.friendlies}, {ui::L("Challenges played"), v.challenges}, {ui::L("Battles won"), v.won, true},
                  {ui::L("Players recruited in all"), v.recruited}, {ui::L("Players in the club"), v.members}};
    box(y, 54 * fit + 5 * row, ui::L("Matches and team"));
    for (int i = 0; i < 5; i++) {
        const float cy = y + 62 * fit + row * float(i);
        std::snprintf(text, sizeof text, totals[i].part ? "%d %%" : "%d", totals[i].value);
        kit_text(dl, g_st.fonts.text, 17, x0 + pad, cy, kTheme.ink, totals[i].label, wide * 0.76f);
        kit_text(dl, g_st.fonts.heavy, 20, x0 + pad + wide * 0.76f, cy, kTheme.title, text, wide * 0.24f, 1);
    }
    y += 54 * fit + 5 * row + gap;

    const struct {
        const char* label;
        int value;
    } parts[] = {{ui::L("Players index"), v.index}, {ui::L("Shirts"), v.shirts}};
    box(y, 164 * fit, ui::L("Collections"));
    for (int i = 0; i < 2; i++) {
        const float cy = y + 62 * fit + 54 * fit * float(i);
        std::snprintf(text, sizeof text, "%d %%", parts[i].value);
        kit_text(dl, g_st.fonts.text, 17, x0 + pad, cy, kTheme.ink, parts[i].label, wide * 0.7f);
        kit_text(dl, g_st.fonts.heavy, 18, x0 + pad + wide * 0.7f, cy, kTheme.title, text, wide * 0.3f, 1);
        page_gauge(dl, ImVec2(x0 + pad, cy + 16 * fit), wide, 9 * fit, parts[i].value, 0, 100, kTheme.on);
    }

    const float left = x0 + side + gap, half = (x1 - left - gap) / 2;
    records_ranking(dl, renderer, v.scorers, ui::L("Best scorers"), ui::L("%d goal"), ui::L("%d goals"), ImVec2(left, top), ImVec2(left + half, bottom), fit, kTheme.on);
    records_ranking(dl, renderer, v.players, ui::L("Most used"), ui::L("%d time"), ui::L("%d times"), ImVec2(left + half + gap, top), ImVec2(x1, bottom), fit, kTheme.level);

    f.action(C_B, ui::L("Leave"), kRecordsBack, true);
    return f.end(v.dark);
}

}  // namespace
}  // namespace frontend::pause_menu
