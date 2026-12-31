// The game's help as one page (game/help_view.h), in the look of theme.h: the subjects on the left, the one chosen beside
// them. What each element beats is drawn, the other pages are the cartridge's pictures. The same drawing as in the DS
// games' engine. Included by pause_menu.cpp only, after page_parts.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

// What each element beats: the next one, clockwise.
void help_wheel(ImDrawList* dl, ImVec2 lo, ImVec2 hi, float fit) {
    const float pad = 30 * fit, wide = hi.x - lo.x - 2 * pad;
    kit_text(dl, g_st.fonts.heavy, 28, lo.x + pad, lo.y + 42 * fit, kTheme.title, ui::L("The elements"), wide * 0.8f);
    const char* const said = ui::L("Every player and every technique has an element. Each one beats the next:");
    text_at(dl, g_st.fonts.text, 21, ImVec2(lo.x + pad, lo.y + 70 * fit), kTheme.ink, said, wide);
    const float top = lo.y + 80 * fit + text_size(g_st.fonts.text, 21, said, wide).y, side = 96 * fit;
    const ImVec2 mid((lo.x + hi.x) / 2, (top + hi.y - 20 * fit) / 2), away(std::min(wide * 0.3f, 200 * fit), std::min((hi.y - top) * 0.28f, 130 * fit));
    constexpr int kOrder[4] = {3, 2, 1, 4};  // fire, wood, wind, earth
    const ImVec2 at[4] = {{mid.x - away.x, mid.y - away.y}, {mid.x + away.x, mid.y - away.y}, {mid.x + away.x, mid.y + away.y}, {mid.x - away.x, mid.y + away.y}};
    for (int i = 0; i < 4; i++) {
        const ImVec2 a = at[i], b = at[(i + 1) % 4], c(a.x - side / 2, a.y - side / 2), d(a.x + side / 2, a.y + side / 2);
        const ImU32 col = kTheme.element[kOrder[i]];
        dl->AddRectFilled(c, d, col, 16 * fit);
        team_element_icon(dl, kOrder[i], a, side * 0.58f, IM_COL32_WHITE, col);
        const char* const name = team_element(kOrder[i]);
        const float room = side * 1.1f;
        kit_text(dl, g_st.fonts.heavy, 22, i == 0 || i == 3 ? c.x - 14 * fit - room : d.x + 14 * fit, a.y, kTheme.title, name, room, i == 0 || i == 3 ? 1.0f : 0.0f);
        // The arrow, between the two squares.
        const float reach = std::max(std::fabs(b.x - a.x), std::fabs(b.y - a.y)), clear = side / 2 + 14 * fit, tip = 16 * fit;
        const ImVec2 way((b.x - a.x) / reach, (b.y - a.y) / reach), from(a.x + way.x * clear, a.y + way.y * clear), to(b.x - way.x * clear, b.y - way.y * clear);
        dl->AddLine(from, ImVec2(to.x - way.x * tip, to.y - way.y * tip), kTheme.on, 6 * fit);
        dl->AddTriangleFilled(to, ImVec2(to.x - way.x * tip * 1.3f - way.y * tip, to.y - way.y * tip * 1.3f + way.x * tip),
                              ImVec2(to.x - way.x * tip * 1.3f + way.y * tip, to.y - way.y * tip * 1.3f - way.x * tip), kTheme.on);
    }
}

// The page before is large, and made again when it comes back.
void help_forget(uint32_t shown) {
    static uint32_t last = 0;
    if (last == shown) return;
    if (const auto old = g_kit.pictures.find(last); old != g_kit.pictures.end()) SDL_DestroyTexture(old->second), g_kit.pictures.erase(old);
    last = shown;
}

int draw_help_page(SDL_Renderer* renderer, const HelpView& v, const PageMouse& mouse, float width, float height) {
    KitFrame f(width, height, mouse);
    ImDrawList* dl = f.dl;
    const float fit = f.fit, x0 = f.x0, x1 = f.x1, top = 92 * fit, bottom = f.H - 62 * fit;
    float x = page_title(f, ui::L("Help"));
    if (!v.ready) return f.end(v.dark);
    help_forget(v.picture_id);

    x += f.key(C_L, x, 50 * fit) + U(10);
    x = page_tab(dl, x, 50 * fit, ui::L("Controls"), v.tab == 0, true, kHelpTab);
    x = page_tab(dl, x, 50 * fit, ui::L("System"), v.tab == 1, true, kHelpTab + 1);
    f.key(C_R, x + U(2), 50 * fit);

    const float side = f.cw * 0.28f, gap = 7 * fit, h = (bottom - top + gap) / kHelpSubjects;
    for (int i = 0; i < v.count; i++) {
        const ImVec2 lo(x0, top + h * float(i)), hi(x0 + side, lo.y + h - gap);
        const bool on = i == v.subject, hover = !on && kit_zone(lo, hi, kHelpSubject + i);
        theme_plate(dl, lo, hi, on ? Plate::Chosen : hover ? Plate::Hover : v.known[i] ? Plate::Normal : Plate::Off);
        kit_text(dl, g_st.fonts.heavy, 19, lo.x + 18 * fit, (lo.y + hi.y) / 2, on ? kTheme.on_ink : v.known[i] ? kTheme.title : kTheme.off_ink,
                 v.known[i] && v.name[i] ? ui::L(v.name[i]) : "?", side - 36 * fit);
    }

    // The page keeps the shape of the touch screen, in the middle of its frame.
    const ImVec2 lo(x0 + side + 24 * fit, top), hi(x1, bottom);
    theme_panel(dl, lo, hi);
    const bool more = v.pages > 1;
    if (v.count && !v.known[v.subject]) {
        const char* const said = ui::L("The story has not explained this yet.");
        kit_text(dl, g_st.fonts.text, 21, lo.x + 20 * fit, (lo.y + hi.y) / 2, kTheme.soft, said, hi.x - lo.x - 40 * fit, 0.5f);
    } else {
        const ImVec2 in(lo.x + 14 * fit, lo.y + 14 * fit), out(hi.x - 14 * fit, hi.y - (more ? 40 : 14) * fit);
        if (v.wheel) {
            help_wheel(dl, lo, ImVec2(hi.x, out.y), fit);
        } else {
            const float s = std::min((out.x - in.x) / 320, (out.y - in.y) / 240), w = 320 * s, tall = 240 * s;
            const ImVec2 a(std::floor((in.x + out.x - w) / 2), std::floor((in.y + out.y - tall) / 2)), b(a.x + w, a.y + tall);
            if (SDL_Texture* const t = page_picture(renderer, v.picture_id, v.picture, v.width, v.height))
                dl->AddImageRounded(as_texture_ref(t), a, b, ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, U(kTheme.round_line));
        }
        if (more) kit_zone(in, out, kHelpNext);
        if (more) {  // where we are in the subject: a dot a page
            const float cy = hi.y - 20 * fit, step = 22 * fit;
            for (int i = 0; i < v.pages; i++)
                dl->AddCircleFilled(ImVec2((lo.x + hi.x) / 2 + step * (float(i) - float(v.pages - 1) / 2), cy), (i == v.page ? 7 : 5) * fit, i == v.page ? kTheme.on : kTheme.gauge);
        }
    }

    f.action(C_B, ui::L("Leave"), kHelpBack, true);
    if (more) f.action(C_A, ui::L("Next page"), kHelpNext, true);
    return f.end(v.dark);
}

}  // namespace
}  // namespace frontend::pause_menu
