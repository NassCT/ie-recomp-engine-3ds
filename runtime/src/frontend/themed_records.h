// The game's records in the looks of themes.h, over the same view and with the same areas as records_page.h: the totals
// on the left, the best scorers and the most used beside them. The same layout as in the DS games' engine. Included by
// pause_menu.cpp only, after themed_blog.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

// A ranking: each line's ground is as long as its count beside the first one's.
void sheet_ranking(const Sheet &b, SDL_Renderer *renderer, const RecordsLine (&lines)[kRecordsRanked], const char *title, const char *one, const char *many, float x, float y, float w, float h) {
    b.card(x, y, w, h, 12);
    b.say(x + 18, y + 27, 22, sheet_heading(b), title, w - 36, 0, Say::Bold);
    if (!lines[0].count) b.say(x + 18, y + 70, 20, b.orange ? IM_COL32_WHITE : b.look.soft, ui::L("Nobody."), w - 36);
    const float step = (h - 56) / kRecordsRanked, high = step - 5, in = x + 14, wide = w - 28;
    for (int i = 0; i < kRecordsRanked && lines[i].count; i++) {
        const RecordsLine &line = lines[i];
        const float top = y + 48 + step * float(i), cy = top + high / 2;
        const ImU32 ink = b.orange ? IM_COL32_WHITE : b.look.title;
        sheet_band(b, in, top, wide, high, 5);
        b.box(in, top, std::max(12.0f, wide * float(line.count) / float(lines[0].count)), high, b.orange ? faded(kDsRow, i ? 0.4f : 0.7f) : faded(kSun, i ? 0.36f : 0.62f), b.orange ? 0 : 5);
        char text[32];
        std::snprintf(text, sizeof text, "%d", line.rank);
        b.say(in + 4, cy, 20, ink, text, 30, 0.5f, Say::Bold);
        sheet_face(b, renderer, line.who, in + 40, top + 2, high - 4, high - 4);
        std::snprintf(text, sizeof text, line.count == 1 ? one : many, line.count);
        const float said = std::min(b.wide(18, text, Say::Bold) + 1, wide * 0.32f), from = in + 40 + high + 8;
        b.say(from, cy, 21, ink, line.who.name.c_str(), in + wide - 12 - said - 10 - from, 0, Say::Bold);
        b.say(in + wide - 10 - said, cy, 18, ink, text, said, 1, Say::Bold);
    }
}

int themed_records_page(SDL_Renderer *renderer, const RecordsView &v, const PageMouse &mouse) {
    Sheet b(mouse);
    b.ground(ui::L("Records"), "star");
    if (!v.ready) return b.end(v.dark);
    const ImU32 ink = b.orange ? IM_COL32_WHITE : b.look.ink, strong = b.orange ? IM_COL32_WHITE : b.look.title;

    constexpr float x = 44, y = 96, w = 348, in = x + 18, wide = w - 36, all = 524;
    char text[64];
    const auto box = [&](float top, float h, const char *title) {
        b.card(x, top, w, h, 12);
        b.say(in, top + 27, 22, sheet_heading(b), title, wide, 0, Say::Bold);
    };
    box(y, 100, ui::L("Playing time"));
    std::snprintf(text, sizeof text, "%d h %02d", v.hours, v.minutes);
    b.say(in, y + 67, 36, strong, text, wide, 0, Say::Bold);

    const struct {
        const char *label;
        int value;
        bool part = false;
    } totals[] = {{ui::L("Friendly matches played"), v.friendlies}, {ui::L("Challenges played"), v.challenges}, {ui::L("Battles won"), v.won, true},
                  {ui::L("Players recruited in all"), v.recruited}, {ui::L("Players in the club"), v.members}};
    constexpr float second = y + 120, third = second + 244;
    box(second, 224, ui::L("Matches and team"));
    for (int i = 0; i < 5; i++) {
        const float cy = second + 62 + 34 * float(i);
        std::snprintf(text, sizeof text, totals[i].part ? "%d %%" : "%d", totals[i].value);
        b.say(in, cy, 20, ink, totals[i].label, wide - 84);
        b.say(in + wide - 80, cy, 22, strong, text, 80, 1, Say::Bold);
    }
    box(third, y + all - third, ui::L("Collections"));
    const struct {
        const char *label;
        int value;
    } parts[] = {{ui::L("Players index"), v.index}, {ui::L("Shirts"), v.shirts}};
    for (int i = 0; i < 2; i++) {
        const float cy = third + 58 + 50 * float(i);
        std::snprintf(text, sizeof text, "%d %%", parts[i].value);
        b.say(in, cy, 20, ink, parts[i].label, wide - 84);
        b.say(in + wide - 80, cy, 22, strong, text, 80, 1, Say::Bold);
        sheet_part(b, in, cy + 16, wide, 9, float(parts[i].value) / 100);
    }

    constexpr float left = x + w + 20, each = (1236 - left - 20) / 2;
    sheet_ranking(b, renderer, v.scorers, ui::L("Best scorers"), ui::L("%d goal"), ui::L("%d goals"), left, y, each, all);
    sheet_ranking(b, renderer, v.players, ui::L("Most used"), ui::L("%d time"), ui::L("%d times"), left + each + 20, y, each, all);
    b.action(C_B, ui::L("Leave"), kRecordsBack);
    return b.end(v.dark);
}

} // namespace
} // namespace frontend::pause_menu
