// The "Save" page in the looks of themes.h, over the same view and with the same areas as save_page.h: this game on the
// left, what is in the save on the right, and the button that puts the first in the place of the second. The same layout as
// in the DS games' engine. Included by pause_menu.cpp only, after themed_parts.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

void sheet_save(const Sheet &b, SDL_Renderer *renderer, const SaveCard &c, const char *title, const char *note, bool lit, float x) {
    constexpr float y = 98, w = 552, h = 390, side = 104;
    const float left = x + 26, room = w - 52, right = left + room;
    const ImU32 strong = b.orange ? IM_COL32_WHITE : b.look.title;
    b.card(x, y, w, h, 12);
    if (lit) b.frame(x - 3, y - 3, w + 6, h + 6, 4, b.look.chosen_edge, 14);
    const float said = std::min(b.wide(20, note), room * 0.55f);
    b.say(left, y + 33, 23, b.orange ? b.look.title : b.look.accent, title, room - said - 14, 0, Say::Bold);
    b.say(right - said, y + 33, 20, b.look.soft, note, said + 1);
    char text[64];
    std::snprintf(text, sizeof text, ui::L("Chapter %d"), std::min(c.chapter, 10));
    const float chapter = std::min(b.wide(24, text, Say::Bold) + 1, room * 0.45f);
    b.say(right - chapter, y + 82, 24, strong, text, chapter, 0, Say::Bold);
    b.say(left, y + 82, 30, strong, c.player.c_str(), room - chapter - 16, 0, Say::Bold);
    b.say(left, y + 121, 21, b.look.soft, c.team.c_str(), room);
    for (int i = 0; i < kSaveFaces; i++) {
        const float fx = left + (room - side) / 3 * float(i), fy = y + 146;
        if (b.orange) b.box(fx, fy, side, side, kEmberLine), b.box(fx + 2, fy + 2, side - 4, side - 4, kEmberFace);
        else if (c.faces[i].uid) b.element_ground(fx, fy, side, side, c.faces[i].element, 8);
        else b.box(fx, fy, side, side, b.look.tile, 8);
        if (c.faces[i].uid) b.picture(renderer, c.faces[i], fx + 2, fy + 2, side - 4, side - 4);
    }
    char time[24], level[16], members[16];
    std::snprintf(time, sizeof time, "%d h %02d", c.hours, c.minutes);
    std::snprintf(level, sizeof level, "%d", c.level);
    std::snprintf(members, sizeof members, "%d", c.members);
    const char *const lines[][2] = {{ui::L("Playing time"), time}, {ui::L("Team level"), level}, {ui::L("Players in the club"), members}};
    for (int i = 0; i < 3; i++) {
        const float cy = y + 283 + 38 * float(i);
        if (i) b.box(left, cy - 20, room, 1.5f, b.orange ? kEmberLine : b.look.line);
        b.say(left, cy, 21, b.look.ink, lines[i][0], room * 0.68f);
        b.say(left + room * 0.68f, cy, 23, strong, lines[i][1], room * 0.32f, 1, Say::Bold);
    }
}

int themed_save_page(SDL_Renderer *renderer, const SaveView &v, const PageMouse &mouse) {
    Sheet b(mouse);
    b.ground(ui::L("Save"), "save");
    if (!v.ready) return b.end(v.dark);

    // The two games, and which way it goes.
    const bool saved = v.step == SaveStep::Saved, asking = v.step == SaveStep::Asking;
    sheet_save(b, renderer, v.now, ui::L("This game"), "", false, 44);
    char note[64] = "";
    if (v.any && !v.other && v.since == 0) std::snprintf(note, sizeof note, "%s", ui::L("just now"));
    else if (v.any && !v.other && v.since > 0) std::snprintf(note, sizeof note, ui::L("%d h %02d of play since"), v.since / 60, v.since % 60);
    if (v.any) {
        sheet_save(b, renderer, v.last, ui::L("Last save"), note, saved, 684);
    } else {
        b.card(684, 98, 552, 390, 12);
        b.say(710, 293, 23, b.orange ? IM_COL32_WHITE : b.look.soft, ui::L("Nothing saved here yet"), 500, 0.5f);
    }
    b.dl->AddTriangleFilled(b.at(625, 270), b.at(625, 316), b.at(658, 293), saved ? b.look.more : b.orange ? b.look.title : b.look.accent);

    // What there is to know, then the button.
    const char *line = nullptr;
    ImU32 col = b.look.ink;
    if (saved) line = ui::L("Your game is saved."), col = b.look.more;
    else if (v.step == SaveStep::Writing) line = ui::L("Saving…");
    else if (v.step == SaveStep::Failed) line = ui::L("The game could not be saved. Try again."), col = b.look.less;
    else if (v.any && v.other) line = ui::L("The save is another player's game: it would be replaced."), col = b.look.less;
    else if (v.any && v.since < 0) line = ui::L("The save is further than this game: it would be replaced."), col = b.look.less;
    if (line) b.say(44, 517, 22, col, line, 1192, 0.5f, Say::Bold);

    const bool open = !saved && v.step != SaveStep::Writing;
    const char *const label = saved ? ui::L("Saved") : asking ? ui::L("Replace it") : ui::L("Save");
    constexpr float x = 450, y = 543, w = 380, h = 66;
    if (open) b.zone(x, y, w, h, kSaveDo);
    if (b.orange) b.box(x - 8, y - 12, w + 16, h + 20, kDsBlack);
    b.row(x, y, w, h, open, open, false);
    b.say(x + 20, y + h / 2 - (b.orange ? 3 : 0), 30, b.row_ink(open, open), label, w - 40, 0.5f, Say::Bold);

    b.action(C_B, asking ? ui::L("Cancel") : ui::L("Back"), kSaveBack, v.step != SaveStep::Writing);
    if (open) b.action(C_A, label, kSaveDo);
    return b.end(v.dark);
}

} // namespace
} // namespace frontend::pause_menu
