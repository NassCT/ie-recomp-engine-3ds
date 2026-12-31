// The list of all the techniques in the looks of themes.h, over the same view and with the same areas as binder_page.h: the
// techniques by kind on the left, the one under the cursor and who knows it on the right. Included by pause_menu.cpp only,
// after themed_shirts.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

int themed_binder_page(SDL_Renderer *renderer, const BinderView &v, const PageMouse &mouse) {
    Sheet b(mouse);
    b.ground(ui::L("Techniques"), "book");
    if (!v.ready) return b.end(v.dark);
    const ImU32 ink = b.orange ? IM_COL32_WHITE : b.look.ink, strong = b.orange ? IM_COL32_WHITE : b.look.title, quiet = b.orange ? kEmberSoft : b.look.soft;
    char text[96];
    std::snprintf(text, sizeof text, ui::L("%d known out of %d"), v.known, v.count);
    sheet_aside(b, text);

    // The kinds, between the keys that turn them.
    constexpr float x = 44, w = 680, tab = (w - 80 - 4 * 8) / kBinderTabs;
    const char *const tabs[kBinderTabs] = {ui::L("SHOT"), ui::L("DRIBBLE"), ui::L("BLOCK"), ui::L("CATCH"), ui::L("SKILL")};
    b.key(C_L, x, 108), b.key(C_R, x + w - 26, 108);
    for (int i = 0; i < kBinderTabs; i++) sheet_tab(b, x + 40 + (tab + 8) * float(i), 90, tab, 36, tabs[i], v.tab == i, true, kBinderTab + i);

    // The list, its columns named above it.
    constexpr float y = 162, step = 45.8f, h = 40, right = x + w - 40, column = 84;
    const bool cost = v.tab != kBinderTabs - 1;
    const char *const columns[3] = {ui::L("Manuals"), ui::L("Players"), ui::L("TP")};
    for (int i = 0; i < (cost ? 3 : 2); i++) b.say(right - column * float(i + 1) + 6, b.orange ? 138 : 146, 17, quiet, columns[i], column - 6, 1, Say::Bold);
    if (b.orange) b.box(x - 8, y - 8, w + 8, step * kBinderLines + 8, kEmberDeep), b.box(x - 4, y - 4, w, step * kBinderLines, kEmberList);
    for (int i = 0; i < kBinderLines && v.scroll + i < v.count; i++) {
        const BinderLine &line = v.shown[i];
        const float row = y + step * float(i), cy = row + h / 2 - (b.orange ? 2 : 0);
        const bool on = v.scroll + i == v.line, hover = !on && b.zone(x, row, w - 20, h, kBinderLine + i);
        b.row(x, row, w - 20, h, on, line.known, hover);
        if (!line.known) {
            b.say(x + 60, cy, 21, on ? b.look.on_ink : b.look.off, "?????", 200, 0, Say::Bold);
            continue;
        }
        const ImU32 name = b.row_ink(on, true);
        if (const char *const sign = sheet_element(line.element)) {
            const ImU32 deep = kCard[line.element][1];
            if (b.orange) b.box(x + 20, cy - 13, 26, 26, deep), b.frame(x + 20, cy - 13, 26, 26, 2, IM_COL32_WHITE), b.mark(sign, x + 33, cy, 18, IM_COL32_WHITE, deep);
            else b.mark(sign, x + 34, cy, 24, on ? IM_COL32_WHITE : kCard[line.element][b.theme == MenuTheme::VictoryLight ? 1 : 0], b.row_cut(on));
        }
        TeamTechnique what;
        what.name = line.name, what.sign = line.sign;
        sheet_technique(b, what, 1, x + 60, cy, right - column * (cost ? 3.0f : 2.0f) + 10, name, on || b.orange ? name : b.look.accent);
        const auto number = [&](int place, int value, const char *before) {
            std::snprintf(text, sizeof text, "%s%d", before, value);
            b.say(right - column * float(place + 1) + 6, cy, 21, faded(name, value ? 1 : 0.45f), text, column - 6, 1, Say::Bold);
        };
        number(0, line.manuals, "x"), number(1, line.players, "");
        if (cost) number(2, line.cost, "");
    }
    if (v.count > kBinderLines) b.scroll(x + w - 12, y, step * kBinderLines - 6, v.scroll, kBinderLines, v.count);

    // The technique under the cursor.
    constexpr float left = 748, top = 94, wide = 488, high = 526, in = left + 20, room = wide - 40;
    b.card(left, top, wide, high, 12);
    if (!v.chosen.known) {
        if (v.count) b.text(in, top + 22, 21, 27, quiet, ui::L("Neither known by one of your players nor in one of your manuals yet."), room, 5);
    } else {
        const BinderLine &t = v.chosen;
        const char *const sign = sheet_element(t.element);
        std::snprintf(text, sizeof text, "%d %s", t.cost, ui::L("TP"));
        const float cw = t.cost ? b.wide(23, text, Say::Bold) + 1 : 0, mark = sign ? 36.0f : 0.0f, cy = top + 36;
        if (sign) b.mark(sign, in + 13, cy, 27, kCard[t.element][b.theme == MenuTheme::VictoryLight ? 1 : 0], b.orange ? kEmber : b.look.border);
        b.say(in + mark, cy, 29, strong, t.name.c_str(), room - cw - mark - 14, 0, Say::Bold);
        if (t.cost) b.say(in + room - cw, cy, 23, b.look.tp, text, cw, 0, Say::Bold);
        b.text(in, top + 62, 21, 27, ink, on_one_line(v.about), room, 4);
        b.say(in, top + 192, 21, sheet_heading(b), ui::L("They know it"), room * 0.7f, 0, Say::Bold);
        if (v.pages > 1) {
            std::snprintf(text, sizeof text, "%d / %d", v.page + 1, v.pages);
            b.say(in + room - 100, top + 192, 19, quiet, text, 100, 1, Say::Bold);
        }
        if (v.people.empty()) b.say(in, top + 230, 20, quiet, ui::L("Nobody."), room);
        constexpr float each = (room - 10) / 2, line = 62, tall = 54;
        for (size_t i = 0; i < v.people.size(); i++) {
            const TeamPlayer &p = v.people[i];
            const float px = in + (each + 10) * float(i % 2), py = top + 212 + line * float(i / 2), at = px + tall + 10, end = px + each - 8;
            sheet_band(b, px, py, each, tall);
            sheet_face(b, renderer, p, px, py, tall, tall);
            b.say(at, py + 17, 21, strong, p.name.c_str(), end - at, 0, Say::Bold);
            const float used = b.say(at, py + 39, 17, sheet_heading(b), kit_position(p.position, false), 60, 0, Say::Bold) + 10;
            std::snprintf(text, sizeof text, "%s %d", ui::L("Lv."), p.level);
            b.say(at + used, py + 39, 17, quiet, text, end - at - used, 0, Say::Bold);
        }
    }

    const char *const sorts[kBinderSorts] = {ui::L("TP"), ui::L("Name"), ui::L("Element")};
    std::snprintf(text, sizeof text, ui::L("Sort: %s"), sorts[std::clamp(v.sort, 0, kBinderSorts - 1)]);
    b.action(C_B, ui::L("Leave"), kBinderBack);
    b.action(C_Y, text, kBinderSortNext);
    if (v.pages > 1) b.action(C_A, ui::L("More players"), kBinderMore);
    return b.end(v.dark);
}

} // namespace
} // namespace frontend::pause_menu
