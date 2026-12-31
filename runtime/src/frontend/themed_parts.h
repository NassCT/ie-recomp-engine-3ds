// What the pages in the looks of themes.h share: the team on a line, the card of a player, the words on what is chosen, a
// list. Included by pause_menu.cpp only, after themes.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

// The team on one line, a click on `area` + place.
void sheet_team(const Sheet &b, SDL_Renderer *renderer, const TeamPlayer *players, int count, int chosen, bool alone, bool free, int area, int before, int after) {
    constexpr float y = 90, side = 60, step = 68, first = 94;
    if (!alone && count > 1) {
        const float end = first + step * float(count) - 4;
        if (free) b.zone(40, y, 50, side, before), b.zone(end, y, 50, side, after);
        b.key(C_L, 54, y + side / 2), b.key(C_R, end, y + side / 2);
    }
    for (int i = 0; i < count; i++) {
        const float x = first + step * float(i);
        const TeamPlayer &p = players[i];
        const bool on = i == chosen, hover = free && !on && b.zone(x, y, side, side, area + i);
        const float light = on || hover ? 1 : 0.62f;
        if (b.orange) b.box(x, y, side, side, kEmberLine), b.box(x + 3, y + 3, side - 6, side - 6, on || hover ? rgba(198, 66, 0) : kEmberFace);
        else b.element_ground(x, y, side, side, p.element, 6);
        b.picture(renderer, p, x + 2, y + 2, side - 4, side - 4);
        if (light < 1) b.box(x, y, side, side, faded(b.theme == MenuTheme::VictoryLight ? rgba(226, 234, 242) : b.orange ? kEmber : rgba(8, 17, 46), 1 - light), b.orange ? 0 : 6);
        if (on) b.frame(x - 4, y - 4, side + 8, side + 8, 4, b.look.chosen_edge, 9);
    }
}

const char *sheet_element(int element) {
    const char *const names[5] = {nullptr, "wind", "wood", "fire", "earth"};
    return names[element >= 1 && element <= 4 ? element : 0];
}

// The top of a player's card, on their element's colour: the face, the name, the element and the place, the level. Where
// the second line is free from.
float sheet_head(const Sheet &b, SDL_Renderer *renderer, const TeamPlayer &p, float x, float y, float w, float h) {
    char level[32];
    std::snprintf(level, sizeof level, "%s %d", ui::L("Lv."), p.level);
    const float lw = b.wide(24, level, Say::Bold), left = x + h + 14, room = x + w - 18 - lw - 12 - left, name_y = y + h * 0.37f, low_y = y + h * 0.72f;
    const char *const sign = sheet_element(p.element), *const place = kit_position(p.position, false);
    if (b.orange) b.box(x, y, h, h, kEmberLine), b.box(x, y, h - 4, h - 4, kEmberFace);
    else b.element_ground(x, y, w, h, p.element, 10, ImDrawFlags_RoundCornersTop);
    b.picture(renderer, p, x + 4, y + 3, h - 8, b.orange ? h - 7 : h - 3);
    const ImU32 deep = kCard[std::clamp(p.element, 0, 4)][1];
    b.say(left, name_y, b.orange ? 32 : 30, IM_COL32_WHITE, p.name.c_str(), room, 0, Say::Bold);
    b.say(x + w - 18 - lw, name_y, 24, IM_COL32_WHITE, level, lw + 2, 0, Say::Bold);
    float at = left;
    if (sign && b.orange) b.box(at, low_y - 13, 26, 26, deep), b.frame(at, low_y - 13, 26, 26, 2, IM_COL32_WHITE), b.mark(sign, at + 13, low_y, 18, IM_COL32_WHITE, deep), at += 34;
    else if (sign) b.mark(sign, at + 11, low_y, 24, IM_COL32_WHITE, deep), at += 32;
    if (!*place) return at;
    if (!b.orange) return at + b.say(at, low_y, 20, IM_COL32_WHITE, place, 80, 0, Say::Bold);
    const float pw = b.wide(18, place, Say::Bold) + 14;
    b.box(at, low_y - 13, pw, 26, kPale), b.box(at + 3, low_y - 10, pw - 6, 20, kDsRowLine);
    b.say(at, low_y, 18, kPale, place, pw, 0.5f, Say::Bold);
    return at + pw;
}

// The card of a player on a page that is not about who they are: the face, and room for the words from x + h + 12.
void sheet_person(const Sheet &b, SDL_Renderer *renderer, const TeamPlayer &p, float x, float y, float w, float h, bool off, bool hover) {
    const float round = b.orange ? 0 : 8;
    if (b.orange) {
        b.box(x, y, w, h, off ? rgba(140, 62, 20) : hover ? b.look.chosen : b.look.row), b.box(x, y + h - 4, w, 4, b.look.line);
        b.box(x, y, h, h - 4, rgba(150, 48, 6));
    } else {
        b.card(x, y, w, h, 8);
        if (hover) b.box(x, y, w, h, b.look.card_lit, round);
        b.element_ground(x, y, h, h, p.element, 8, ImDrawFlags_RoundCornersLeft);
    }
    b.picture(renderer, p, x + 1, y + 1, h - 2, h - (b.orange ? 5 : 2));
    if (off) b.box(x, y, h, h - (b.orange ? 4 : 0), faded(b.orange ? rgba(140, 62, 20) : b.look.border, 0.5f), round);
}

// The words on what is chosen.
void sheet_words(const Sheet &b, float x, float y, float w, float h, const std::string &words) {
    if (words.empty()) return;
    b.card(x, y, w, h, 9);
    std::string flat = words; // the cartridge breaks its lines for the console's screen; "Speed +6" gets its own
    std::replace(flat.begin(), flat.end(), '\n', ' ');
    const size_t plus = flat.find('+'), cut = plus == std::string::npos ? plus : flat.find_first_not_of("0123456789", plus + 1);
    if (cut != std::string::npos && cut > plus + 1 && flat[cut] == ' ') {
        std::string two = flat;
        two[cut] = '\n';
        if (b.wide(20, two.c_str()) <= w - 32) flat = two;
    }
    b.lines(x + 16, y + h / 2, 20, 24, b.orange ? IM_COL32_WHITE : b.look.ink, flat, w - 32, 2);
}

// The box of a list of lines, of the arcade look alone: the others have their lines on the ground.
void sheet_list(const Sheet &b, float x, float y, float w, float h) {
    if (b.orange) b.box(x - 8, y - 16, w + 12, h + 16, kEmberDeep), b.box(x - 4, y - 12, w + 4, h + 8, kEmberList);
}

// The ground of a line inside a card. `here`: chosen, `cursor`: where the arrows are too.
void sheet_line(const Sheet &b, float x, float y, float w, float h, bool here, bool cursor, bool hover, float fresh) {
    if (b.orange || cursor) {
        b.row(x, y, w, h, cursor, true, here || hover);
    } else {
        b.box(x, y, w, h, hover ? b.look.card_lit : b.look.tile, 5);
        if (here) b.frame(x, y, w, h, 3, b.look.accent, 5);
    }
    if (here && fresh > 0) b.box(x, y, w, h, faded(IM_COL32_WHITE, 0.6f * fresh), b.orange ? 0 : 5);
}

} // namespace
} // namespace frontend::pause_menu
