// The game's help in the looks of themes.h, over the same view and with the same areas as help_page.h: the two tabs and
// their subjects on the left, the page of the chosen one on the right. The same layout as in the DS games' engine. Included
// by pause_menu.cpp only, after themed_records.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

// What each element beats: the next one, clockwise.
void sheet_wheel(const Sheet &b, float x, float y, float w, float h) {
    const ImU32 ink = b.orange ? IM_COL32_WHITE : b.look.ink, strong = b.orange ? IM_COL32_WHITE : b.look.title, arrow = sheet_heading(b);
    b.say(x + 30, y + 40, 30, b.look.title, ui::L("The elements"), w - 60, 0, Say::Bold);
    const float top = b.text(x + 30, y + 66, 22, 29, ink, ui::L("Every player and every technique has an element. Each one beats the next:"), w - 60, 3) + 16;
    constexpr float side = 96, gap = 14, tip = 16;
    const float mx = x + w / 2, my = (top + y + h - 16) / 2, ax = 200, ay = std::min((y + h - 16 - top - side) / 2, 130.0f);
    constexpr int kOrder[4] = {3, 2, 1, 4}; // fire, wood, wind, earth
    const float at[4][2] = {{mx - ax, my - ay}, {mx + ax, my - ay}, {mx + ax, my + ay}, {mx - ax, my + ay}};
    for (int i = 0; i < 4; i++) {
        const float cx = at[i][0], cy = at[i][1], nx = at[(i + 1) % 4][0], ny = at[(i + 1) % 4][1];
        const bool before = i == 0 || i == 3;
        const ImU32 deep = kCard[kOrder[i]][1];
        if (b.orange) b.box(cx - side / 2, cy - side / 2, side, side, deep), b.frame(cx - side / 2, cy - side / 2, side, side, 4, IM_COL32_WHITE);
        else b.element_ground(cx - side / 2, cy - side / 2, side, side, kOrder[i], 14);
        b.mark(sheet_element(kOrder[i]), cx, cy, 58, IM_COL32_WHITE, deep);
        b.say(before ? cx - side / 2 - gap - 110 : cx + side / 2 + gap, cy, 24, strong, team_element(kOrder[i]), 110, before ? 1.0f : 0.0f, Say::Bold);
        // The arrow, between the two squares.
        const float dx = nx > cx ? 1.0f : nx < cx ? -1.0f : 0.0f, dy = ny > cy ? 1.0f : ny < cy ? -1.0f : 0.0f, clear = side / 2 + gap;
        const float fx = cx + dx * clear, fy = cy + dy * clear, tx = nx - dx * clear, ty = ny - dy * clear;
        b.dl->AddLine(b.at(fx, fy), b.at(tx - dx * tip, ty - dy * tip), arrow, 6 * b.s);
        b.dl->AddTriangleFilled(b.at(tx, ty), b.at(tx - dx * tip * 1.3f - dy * tip, ty - dy * tip * 1.3f + dx * tip), b.at(tx - dx * tip * 1.3f + dy * tip, ty - dy * tip * 1.3f - dx * tip), arrow);
    }
}

int themed_help_page(SDL_Renderer *renderer, const HelpView &v, const PageMouse &mouse) {
    Sheet b(mouse);
    b.ground(ui::L("Help"), "help");
    if (!v.ready) return b.end(v.dark);
    help_forget(v.picture_id);

    constexpr float x = 44, w = 340, y = 136, end = 620, tab = (w - 80) / 2;
    b.key(C_L, x, 109), b.key(C_R, x + w - 26, 109);
    sheet_tab(b, x + 36, 91, tab, 36, ui::L("Controls"), v.tab == 0, true, kHelpTab);
    sheet_tab(b, x + 44 + tab, 91, tab, 36, ui::L("System"), v.tab == 1, true, kHelpTab + 1);
    const float step = std::min((end - y + 4) / float(std::max(v.count, 1)), 44.0f), h = step - 4;
    if (b.orange) b.box(x - 8, y - 6, w + 16, step * float(v.count) + 8, kEmberDeep), b.box(x - 4, y - 4, w + 8, step * float(v.count) + 4, kEmberList);
    for (int i = 0; i < v.count; i++) {
        const float row = y + step * float(i);
        const bool on = i == v.subject, hover = !on && b.zone(x, row, w, h, kHelpSubject + i);
        b.row(x, row, w, h, on, v.known[i], hover);
        b.say(x + 26, row + h / 2 - (b.orange ? 2 : 0), 20, b.row_ink(on, v.known[i] || on), v.known[i] && v.name[i] ? ui::L(v.name[i]) : "?", w - 52, 0, Say::Bold);
    }

    // The page keeps the shape of the small screen, in the middle of its card.
    constexpr float cx = 416, cy = 94, cw = 820, ch = end - cy;
    const bool more = v.pages > 1;
    const float high = ch - (more ? 34 : 0);
    b.card(cx, cy, cw, ch, 12);
    if (v.count && !v.known[v.subject]) {
        b.say(cx + 30, cy + ch / 2, 23, b.orange ? IM_COL32_WHITE : b.look.soft, ui::L("The story has not explained this yet."), cw - 60, 0.5f);
    } else {
        if (v.wheel) {
            sheet_wheel(b, cx, cy, cw, high);
        } else if (SDL_Texture *const t = page_picture(renderer, v.picture_id, v.picture, v.width, v.height)) {
            const float tall = high - 24, wide = tall * 320 / 240, px = cx + (cw - wide) / 2;
            b.dl->AddImageRounded(as_texture_ref(t), b.at(px, cy + 14), b.at(px + wide, cy + 14 + tall), ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, b.orange ? 0 : b.corner(8) * b.s);
        }
        if (more) {
            b.zone(cx + 14, cy + 14, cw - 28, high - 24, kHelpNext);
            for (int i = 0; i < v.pages; i++) // where we are in the subject: a dot a page
                b.dl->AddCircleFilled(b.at(cx + cw / 2 + 24 * (float(i) - float(v.pages - 1) / 2), cy + ch - 18), (i == v.page ? 8 : 5) * b.s, i == v.page ? (b.orange ? kDsChosen : b.look.accent) : b.orange ? kEmberLine : b.look.line);
        }
    }
    b.action(C_B, ui::L("Leave"), kHelpBack);
    if (more) b.action(C_A, ui::L("Next page"), kHelpNext);
    return b.end(v.dark);
}

} // namespace
} // namespace frontend::pause_menu
