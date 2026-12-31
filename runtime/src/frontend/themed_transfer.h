// The transfers in the looks of themes.h (game/transfer_view.h): the teams in columns, then the players of one of them with
// the sheet of the chosen one, and what the game says or asks under them. Included by pause_menu.cpp only, after
// themed_capsule.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

// What the game says, and its question: `note` under it, `x` to `x + w`.
void sheet_said(const Sheet &b, const TransferView &v, float x, float y, float w, float h, const char *note = "", bool enough = true) {
    const bool asks = v.step == TransferStep::TeamSure || v.step == TransferStep::Invite || v.step == TransferStep::Pay;
    const ImU32 ink = b.orange ? IM_COL32_WHITE : b.look.title;
    b.card(x, y, w, h, 10);
    const float room = w - 48 - (asks ? 400 : 0), cy = y + h / 2;
    std::string words = on_one_line(v.words);
    if (v.step == TransferStep::Teams) // then it says that B leaves, as the last line does
        for (const char *const mark : {"？", "?"})
            if (const size_t at = words.find(mark); at != std::string::npos) words.resize(at + std::strlen(mark));
    b.lines(x + 24, cy - (*note ? 17 : 0), 23, 29, ink, words, room, 2, 0, Say::Bold);
    if (*note) b.say(x + 24, y + h - 26, 21, enough ? sheet_heading(b) : b.look.less, note, room, 0, Say::Bold);
    if (asks) b.answers(x + w - 214, cy - 25, v.yes, {.yes = kTransferYes, .no = kTransferNo});
}

void sheet_transfer_team(const Sheet &b, SDL_Renderer *renderer, const TransferTeam &t, float x, float y, float w, float h, bool on, bool hover) {
    const float cy = y + h / 2 - (b.orange ? 2 : 0), light = t.open ? 1 : 0.4f;
    b.row(x, y, w, h, on, t.open, hover);
    if (t.emblem.picture) page_emblem(b.dl, renderer, t.emblem, b.at(x + 52, cy), (h - 12) * b.s, light);
    else b.mark("shield", x + 52, cy, h * 0.55f, b.row_ink(on, t.open), b.row_cut(on));
    b.say(x + 94, cy, 24, b.row_ink(on, t.open), t.name.c_str(), w - 94 - 20, 0, Say::Bold);
}

// The chosen player: who they are, their stats, their techniques.
void sheet_transferred(const Sheet &b, SDL_Renderer *renderer, const TeamView &s, float x, float y, float w, float h) {
    constexpr float head = 92, step = 30;
    const ImU32 ink = b.orange ? IM_COL32_WHITE : b.look.title, quiet = b.orange ? kEmberSoft : b.look.soft;
    b.card(x, y, w, h, 10);
    const float after = sheet_head(b, renderer, s.chosen, x, y, w, head) + 18;
    b.say(after, y + head * 0.72f, 20, IM_COL32_WHITE, s.full_name.c_str(), x + w - 18 - after);
    const float in = x + 20, left = 300, top = y + head + 24;
    for (int i = 0; i < 9; i++) {
        const float cy = top + step * float(i);
        const int value = i < 7 ? s.stats[i] : i == 7 ? s.fp_max : s.tp_max, most = i < 7 ? 99 : 255;
        b.say(in, cy, 20, quiet, train_stat(i), 116, 0, Say::Bold);
        sheet_part(b, in + 126, cy - 4, left - 126 - 54, 8, float(value) / float(most));
        b.say(in + left - 46, cy, 21, ink, std::to_string(value).c_str(), 46, 1, Say::Bold);
    }
    const float tx = in + left + 24, tw = x + w - 16 - tx, high = 32;
    const int rows = std::min(int(s.techniques.size()) + s.unknown, 6);
    sheet_known(b, s, tx, y + head + 10, tw, high + 4, high);
    const float from = y + head + 10 + (high + 4) * float(rows) + 4, room = y + h - 12 - from;
    if (room > 40) b.lines(tx + 4, from + room / 2, 19, 24, quiet, on_one_line(s.profile), tw - 8, std::min(3, int(room / 24)));
}

int themed_transfer_page(SDL_Renderer *renderer, const TransferView &v, const PageMouse &mouse) {
    Sheet b(mouse);
    char text[160];
    if (v.players && !v.from.name.empty()) std::snprintf(text, sizeof text, "%s : %s", ui::L("Transfers"), v.from.name.c_str());
    else std::snprintf(text, sizeof text, "%s", ui::L("Transfers"));
    b.ground(text, "swap");
    if (!v.ready) return b.end(v.dark);
    std::snprintf(text, sizeof text, "%s: %d", ui::L("Friendship"), v.friendship);
    sheet_aside(b, text);
    constexpr float x = 44, y = 96, w = 1200, h = 528;
    const bool said = v.step == TransferStep::Said;

    if (!v.players) {
        constexpr float gap = 16, step = 70, high = 62, below = y + step * kTransferRows + 6;
        const int columns = std::max(3, (int(v.teams.size()) + kTransferRows - 1) / kTransferRows);
        const float each = (w - gap * float(columns - 1)) / float(columns), row = each - (b.orange ? 4 : 0);
        for (int c = 0; c < columns; c++) sheet_list(b, x + (each + gap) * float(c), y, row, step * kTransferRows - 8);
        for (int i = 0; i < int(v.teams.size()); i++) {
            const float rx = x + (each + gap) * float(i / kTransferRows), ry = y + step * float(i % kTransferRows);
            const bool hover = v.step == TransferStep::Teams && v.free && v.teams[size_t(i)].open && b.zone(rx, ry, row, high, kTransferLine + i);
            sheet_transfer_team(b, renderer, v.teams[size_t(i)], rx, ry, row, high, i == v.line, hover);
        }
        sheet_said(b, v, x, below, w, y + h - below);
        const bool open = v.line >= 0 && v.line < int(v.teams.size()) && v.teams[size_t(v.line)].open;
        if (said) return b.action(C_A, ui::L("OK"), kTransferOk), b.end(v.dark);
        const bool sure = v.step == TransferStep::TeamSure;
        b.action(C_B, sure ? ui::L("Back") : ui::L("Leave"), kTransferBack, v.free);
        b.action(C_A, sure ? ui::L("OK") : ui::L("Choose"), kTransferOk, v.free && (sure || open));
        return b.end(v.dark);
    }

    // Their players, then the two other lines of the game's list.
    constexpr float left = 420, step = 72, high = 64, sx = x + left + 24, sw = w - left - 24, sheet = 388, below = y + sheet + 14;
    const int players = int(v.list.size()), lines = players + 2;
    const float fit = std::min(1.0f, h / (step * float(lines))), each = step * fit, tall = high * fit;
    const bool choosing = v.step == TransferStep::Players;
    sheet_list(b, x, y, left - (b.orange ? 4 : 0), each * float(lines) - (each - tall));
    for (int i = 0; i < lines; i++) {
        const float ry = y + each * float(i), cy = ry + tall / 2 - (b.orange ? 2 : 0), rw = left - (b.orange ? 4 : 0);
        const bool on = i == v.line && !said, hover = choosing && v.free && b.zone(x, ry, rw, tall, kTransferLine + i);
        b.row(x, ry, rw, tall, on, true, hover);
        const ImU32 ink = b.row_ink(on, true);
        if (i >= players) {
            b.say(x + 88, cy, 23, ink, i == players ? ui::L("Another search") : ui::L("Leave"), rw - 108, 0, Say::Bold);
            if (i == players) b.mark("search", x + 48, cy, 28, ink, b.row_cut(on));
            continue;
        }
        const TeamPlayer &p = v.list[size_t(i)];
        const float face = tall - 6;
        sheet_face(b, renderer, p, x + 16, ry + 3, face, b.orange ? face - 4 : face);
        b.say(x + 88, cy, 24, ink, p.name.c_str(), rw - 88 - 90, 0, Say::Bold);
        b.say(x + rw - 84, cy, 19, ink, kit_position(p.position, false), 64, 1, Say::Bold);
    }

    if (v.known) {
        sheet_transferred(b, renderer, v.sheet, sx, y, sw, sheet);
    } else {
        b.card(sx, y, sw, sheet, 10);
        const bool under = v.step == TransferStep::Again; // the menu opens over the middle
        if (v.from.emblem.picture && !under) page_emblem(b.dl, renderer, v.from.emblem, b.at(sx + sw / 2, y + sheet / 2 - 24), 190 * b.s);
        if (!under) b.say(sx + 30, y + sheet - 56, 30, b.orange ? IM_COL32_WHITE : b.look.title, v.from.name.c_str(), sw - 60, 0.5f, Say::Bold);
    }
    const bool price = v.known && !said && v.cost > 0, enough = v.friendship >= v.cost;
    std::snprintf(text, sizeof text, ui::L("%d friendship points"), v.cost);
    sheet_said(b, v, sx, below, sw, y + h - below, price ? text : "", enough);

    if (said) return b.action(C_A, ui::L("OK"), kTransferOk), b.end(v.dark);
    b.action(C_B, choosing ? ui::L("Leave") : ui::L("Back"), kTransferBack, v.free);
    b.action(C_A, choosing && v.known ? ui::L("Recruit") : ui::L("OK"), kTransferOk, v.free);
    if (v.step == TransferStep::Again) {
        const char *const choices[] = {ui::L("Same team"), ui::L("Other teams"), ui::L("Cancel")};
        b.menu(ui::L("Another search"), choices, 3, v.choice, kTransferChoice, nullptr, sx + sw / 2, y + sheet / 2);
    }
    return b.end(v.dark);
}

} // namespace
} // namespace frontend::pause_menu
