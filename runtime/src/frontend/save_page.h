// The page in the place of the game's "Save" screen (game/save_view.h), in the look of theme.h: this game on the left, what
// is in the save on the right, and the button that puts the first in the place of the second. The same drawing as in the DS
// games' engine. Included by pause_menu.cpp only, after page_parts.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

using namespace game;

void save_card(ImDrawList *dl, SDL_Renderer *renderer, const SaveCard &c, const char *title, const char *note, bool lit, ImVec2 lo, ImVec2 hi, float fit) {
    const float pad = 24 * fit, w = hi.x - lo.x - 2 * pad, x = lo.x + pad;
    theme_panel(dl, lo, hi);
    if (lit) outline_slanted(dl, lo, hi, kTheme.lean, kTheme.on, U(3), -1, U(kTheme.round_panel));
    const float said = std::min(text_size(g_st.fonts.text, 16, note).x, w * 0.6f);
    kit_text(dl, g_st.fonts.heavy, 20, x, lo.y + 30 * fit, kTheme.accent, title, w - said - U(12));
    kit_text(dl, g_st.fonts.text, 16, x + w - said, lo.y + 30 * fit, kTheme.soft, note, said, 1);
    char text[64];
    std::snprintf(text, sizeof text, ui::L("Chapter %d"), std::min(c.chapter, 10));
    const float chapter = std::min(text_size(g_st.fonts.heavy, 22, text).x, w * 0.45f);
    kit_text(dl, g_st.fonts.heavy, 32, x, lo.y + 76 * fit, kTheme.title, c.player.c_str(), w - chapter - U(16));
    kit_text(dl, g_st.fonts.heavy, 22, x + w - chapter, lo.y + 76 * fit, kTheme.title, text, chapter, 1);
    kit_text(dl, g_st.fonts.label, 18, x, lo.y + 110 * fit, kTheme.soft, c.team.c_str(), w);

    const float gap = 10 * fit, side = std::min((w - 3 * gap) / kSaveFaces, 92 * fit), top = lo.y + 134 * fit;
    for (int i = 0; i < kSaveFaces; i++) {
        const ImVec2 a(x + (side + gap) * float(i), top), b(a.x + side, a.y + side);
        if (c.faces[i].uid) page_face(dl, renderer, c.faces[i], a, b, U(kTheme.round_button), 1, ImDrawFlags_RoundCornersAll);
        else theme_plate(dl, a, b, Plate::Off, kTheme.round_button);
    }

    char time[24], level[16], members[16];
    std::snprintf(time, sizeof time, "%d h %02d", c.hours, c.minutes);
    std::snprintf(level, sizeof level, "%d", c.level);
    std::snprintf(members, sizeof members, "%d", c.members);
    const char *const lines[][2] = {{ui::L("Playing time"), time}, {ui::L("Team level"), level}, {ui::L("Players in the club"), members}};
    const float from = top + side + 34 * fit, row = std::min(40 * fit, (hi.y - 12 * fit - from) / 2.5f);
    for (int i = 0; i < 3; i++) {
        const float cy = from + row * float(i);
        kit_text(dl, g_st.fonts.text, 18, x, cy, kTheme.ink, lines[i][0], w * 0.62f);
        kit_text(dl, g_st.fonts.heavy, 21, x + w * 0.62f, cy, kTheme.title, lines[i][1], w * 0.38f, 1);
    }
}

int draw_save_page(SDL_Renderer *renderer, const SaveView &v, const PageMouse &mouse, float width, float height) {
    KitFrame f(width, height, mouse);
    ImDrawList *dl = f.dl;
    const float fit = f.fit, x0 = f.x0, x1 = f.x1, top = 92 * fit, bottom = 492 * fit;
    page_title(f, ui::L("Save"));
    if (!v.ready) return f.end(v.dark);

    // The two games, and which way it goes.
    const bool saved = v.step == SaveStep::Saved, asking = v.step == SaveStep::Asking;
    const float way = 76 * fit, wide = (f.cw - way) / 2;
    save_card(dl, renderer, v.now, ui::L("This game"), "", false, ImVec2(x0, top), ImVec2(x0 + wide, bottom), fit);
    const ImVec2 lo(x1 - wide, top), hi(x1, bottom);
    char note[64] = "";
    if (v.any && !v.other && v.since == 0) std::snprintf(note, sizeof note, "%s", ui::L("just now"));
    else if (v.any && !v.other && v.since > 0) std::snprintf(note, sizeof note, ui::L("%d h %02d of play since"), v.since / 60, v.since % 60);
    if (v.any) {
        save_card(dl, renderer, v.last, ui::L("Last save"), note, saved, lo, hi, fit);
    } else {
        theme_panel(dl, lo, hi);
        kit_text(dl, g_st.fonts.text, 20, lo.x + 24 * fit, (lo.y + hi.y) / 2, kTheme.soft, ui::L("Nothing saved here yet"), wide - 48 * fit, 0.5f);
    }
    const float cx = (x0 + x1) / 2, cy = (top + bottom) / 2, r = 15 * fit;
    dl->AddTriangleFilled(ImVec2(cx - r * 0.7f, cy - r), ImVec2(cx - r * 0.7f, cy + r), ImVec2(cx + r, cy), saved ? kTheme.on : kTheme.accent);

    // What there is to know, then the button.
    const char *line = nullptr;
    ImU32 col = kTheme.ink;
    if (saved) line = ui::L("Your game is saved."), col = kTheme.accent;
    else if (v.step == SaveStep::Writing) line = ui::L("Saving...");
    else if (v.step == SaveStep::Failed) line = ui::L("The game could not be saved. Try again."), col = kTheme.less;
    else if (v.any && v.other) line = ui::L("The save is another player's game: it would be replaced."), col = kTheme.less;
    else if (v.any && v.since < 0) line = ui::L("The save is further than this game: it would be replaced."), col = kTheme.less;
    if (line) kit_text(dl, g_st.fonts.text, 20, x0, 522 * fit, col, line, f.cw, 0.5f);

    const bool open = !saved && v.step != SaveStep::Writing;
    const float half = std::min(190 * fit, f.cw * 0.25f);
    const ImVec2 a(cx - half, 548 * fit), b(cx + half, 610 * fit);
    const char *const label = saved ? ui::L("Saved") : asking ? ui::L("Replace it") : ui::L("Save");
    if (open) kit_zone(a, b, kSaveDo);
    theme_plate(dl, a, b, open ? Plate::Chosen : Plate::Off, kTheme.round_button);
    kit_text(dl, g_st.fonts.heavy, 26, a.x + U(12), (a.y + b.y) / 2, open ? kTheme.on_ink : kTheme.off_ink, label, b.x - a.x - U(24), 0.5f);

    if (open) f.action(C_A, label, kSaveDo, true);
    f.action(C_B, asking ? ui::L("Cancel") : ui::L("Back"), kSaveBack, v.step != SaveStep::Writing);
    return f.end(v.dark);
}

} // namespace
} // namespace frontend::pause_menu
