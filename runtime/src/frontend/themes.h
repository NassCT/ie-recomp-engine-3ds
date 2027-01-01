// The looks of [video] theme for the game's own menus, the same as in the DS games' engine (its runtime/ui/themes.h):
// "arcade", the console's orange lines and letters on one large page, "victory_light", a light page with cards,
// "victory_dark", those cards in dark blue, and "inazuma", the same layout with the launcher's glass, lines and slanted
// letters. A page is laid out on a sheet of 1280 x 720 that fills the window's height or width; the ground goes on around
// it. Included by pause_menu.cpp only, after page_parts.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

// What a look gives to all the pages: the panels that open over a page, their lines, their words.
struct SheetLook {
    ImU32 veil, panel, border, edge;     // behind what opens, its ground, the line around it, the one around that
    ImU32 row, cell, line, chosen, chosen_edge;
    ImU32 ink, on_ink, title, soft, off; // words: on a row, on the chosen one, above, quieter, of what cannot be done
    ImU32 more, less, fp, tp;
    // Of the pages with cards (Victory, Inazuma), whose cards are in `border` and their shadow in `edge`:
    ImU32 card_end, card_lit, tile, track, accent, gold; // a line's right end, under the mouse; a box in a card, behind a gauge, a sign or a heading, the launcher's yellow
};
constexpr ImU32 kEmberFace = rgba(120, 52, 22), kEmberSoft = rgba(255, 214, 178), kPale = rgba(255, 206, 90);
constexpr SheetLook kArcadeSheet = {
    rgba(16, 24, 32, 0.55f), kEmberList, kDsBlack, kDsEdge,
    kDsRow, rgba(198, 66, 0), kDsRowLine, kDsChosen, IM_COL32_WHITE,
    IM_COL32_WHITE, IM_COL32_WHITE, kDsTitle, kEmberSoft, rgba(168, 124, 100),
    rgba(140, 247, 107), rgba(255, 150, 130), rgba(255, 181, 49), rgba(140, 247, 107),
    kDsChosen, kDsChosen, kEmberDeep, kEmberDeep, kDsTitle, kDsTitle};
constexpr SheetLook kLightSheet = {
    rgba(23, 35, 58, 0.45f), rgba(246, 249, 252), IM_COL32_WHITE, rgba(142, 165, 191),
    rgba(227, 233, 240), rgba(210, 219, 229), rgba(195, 207, 220), rgba(10, 95, 226), rgba(27, 224, 160),
    rgba(38, 55, 77), IM_COL32_WHITE, rgba(21, 55, 107), rgba(70, 86, 108), rgba(150, 163, 178),
    rgba(24, 140, 62), rgba(204, 48, 40), rgba(200, 98, 0), rgba(38, 138, 52),
    rgba(241, 244, 248), rgba(210, 226, 246), rgba(238, 243, 248), rgba(214, 223, 233), rgba(10, 95, 226), rgba(168, 104, 0)};
constexpr SheetLook kDarkSheet = {
    rgba(3, 8, 24, 0.6f), rgba(18, 38, 88), rgba(22, 45, 102), rgba(5, 12, 34),
    rgba(15, 31, 74), rgba(30, 58, 124), rgba(46, 78, 152), rgba(10, 95, 226), rgba(27, 224, 160),
    rgba(236, 240, 247), IM_COL32_WHITE, IM_COL32_WHITE, rgba(172, 192, 228), rgba(116, 140, 188),
    rgba(108, 226, 142), rgba(255, 138, 128), rgba(255, 176, 60), rgba(112, 222, 128),
    rgba(18, 37, 86), rgba(36, 84, 176), rgba(15, 31, 74), rgba(9, 20, 52), rgba(96, 170, 255), rgba(255, 200, 70)};
constexpr SheetLook kInazumaSheet = {
    rgba(2, 6, 18, 0.6f), rgba(10, 24, 62), rgba(17, 36, 88), rgba(3, 8, 24),
    rgba(24, 46, 100), rgba(30, 54, 114), rgba(52, 88, 160), rgba(31, 95, 232), rgba(255, 211, 77),
    rgba(234, 241, 255), IM_COL32_WHITE, IM_COL32_WHITE, rgba(159, 180, 220), rgba(104, 122, 166),
    rgba(110, 230, 160), rgba(255, 140, 130), rgba(255, 174, 46), rgba(110, 230, 140),
    rgba(11, 25, 64), rgba(30, 72, 160), rgba(11, 25, 66), rgba(6, 14, 40), rgba(88, 184, 255), rgba(255, 211, 77)};

constexpr ImU32 kCard[5][2] = {{rgba(157, 177, 199), rgba(130, 151, 176)}, {rgba(79, 178, 245), rgba(28, 108, 196)}, {rgba(111, 203, 82), rgba(44, 138, 53)},
                               {rgba(255, 106, 80), rgba(196, 43, 34)}, {rgba(243, 169, 60), rgba(199, 115, 18)}}; // none, wind, wood, fire, earth

enum class Say { Plain, Bold };

// The high contrast has one look for all: the dark cards on black.
MenuTheme sheet_theme() {
    if (g_high_contrast) return MenuTheme::VictoryDark;
    const std::string &name = settings().theme;
    return name == "arcade" ? MenuTheme::Arcade : name == "victory_light" ? MenuTheme::VictoryLight : name == "victory_dark" ? MenuTheme::VictoryDark : MenuTheme::Inazuma;
}
const ThemeLook *sheet_dress(MenuTheme theme) { // what the keys and the letters follow
    for (const ThemeLook &look : kLooks)
        if (look.theme == theme) return &look;
    return nullptr;
}

struct Sheet {
    ImDrawList *const dl = ImGui::GetBackgroundDrawList();
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    const MenuTheme theme = sheet_theme();
    const bool orange = theme == MenuTheme::Arcade, glass = theme == MenuTheme::Inazuma;
    const SheetLook &look = orange ? kArcadeSheet : glass ? kInazumaSheet : theme == MenuTheme::VictoryDark ? kDarkSheet : kLightSheet;
    const Dressed dressed{sheet_dress(theme)};
    const bool finger = g_kit.touch.finger, part = g_kit.touch.w > 0 && g_kit.touch.h > 0; // `part`: a phone covers some of the window
    const ImVec2 room = part ? ImVec2(g_kit.touch.w, g_kit.touch.h) : size;
    const float s = std::min(room.x / 1280, room.y / 720), ox = std::floor((part ? g_kit.touch.x : 0) + (room.x - 1280 * s) / 2), oy = std::floor((part ? g_kit.touch.y : 0) + (room.y - 720 * s) / 2);
    const float saved_u = g_u;
    float right = 1246; // where the next key of the last line ends

    explicit Sheet(const PageMouse &mouse) {
        g_kit.mouse = mouse;
        g_kit.clicked = -1;
        if (g_kit.pictures.size() > 160) forget_page_pictures(); // before drawing, never between that and the frame
        g_u = s;
        g_small_text = std::min(1.0f, s);
    }
    int end(float dark) const { // the area clicked
        if (dark > 0) dl->AddRectFilled(ImVec2(0, 0), size, rgba(0, 0, 0, dark));
        g_u = saved_u;
        g_small_text = 1;
        return g_kit.clicked;
    }

    ImVec2 at(float x, float y) const { return ImVec2(std::floor(ox + x * s + 0.5f), std::floor(oy + y * s + 0.5f)); }
    float corner(float round) const { return glass ? std::min(round, 3.0f) : round; }
    void box(float x, float y, float w, float h, ImU32 col, float round = 0) const { dl->AddRectFilled(at(x, y), at(x + w, y + h), col, corner(round) * s); }
    void shade(float x, float y, float w, float h, ImU32 from, ImU32 to, bool across = false) const {
        dl->AddRectFilledMultiColor(at(x, y), at(x + w, y + h), from, across ? to : from, to, across ? from : to);
    }
    void frame(float x, float y, float w, float h, float thick, ImU32 col, float round = 0) const { // inside x, y, w, h
        const ImVec2 a = at(x, y), b = at(x + w, y + h);
        const float t = std::max(1.0f, std::floor(thick * s + 0.5f));
        if (round <= 0) return square_frame(dl, a, b, t, col);
        dl->AddRect(ImVec2(a.x + t / 2, a.y + t / 2), ImVec2(b.x - t / 2, b.y - t / 2), col, std::max(0.0f, corner(round) - thick / 2) * s, 0, t);
    }
    // A card on the ground, `round` its corners: with a shadow, the launcher's glass, or the console's double line.
    void card(float x, float y, float w, float h, float round) const {
        if (orange) {
            box(x - 8, y - 8, w + 16, h + 16, kEmberDeep), box(x - 4, y - 4, w + 8, h + 8, kEmberLine), box(x, y, w, h, kEmber);
        } else if (glass) {
            shade(x, y, w, h, rgba(14, 32, 82), rgba(7, 16, 46));
            frame(x, y, w, h, 1, rgba(120, 190, 255, 0.34f));
            if (h > 100) shade(x, y, w * 0.55f, 2.5f, rgba(58, 208, 255), rgba(42, 107, 255), true);
        } else {
            box(x, y + (round > 9 ? 4.0f : 3.0f), w, h, look.edge, round), box(x, y, w, h, look.border, round);
        }
    }
    // On the colour of an element.
    void element_ground(float x, float y, float w, float h, int element, float round, ImDrawFlags corners = ImDrawFlags_RoundCornersAll) const {
        const ImU32 *const colour = kCard[std::clamp(element, 0, 4)];
        const int first = dl->VtxBuffer.Size;
        dl->AddRectFilled(at(x, y), at(x + w, y + h), IM_COL32_WHITE, corner(round) * s, corners);
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, at(x, y), at(x + w * 0.4f, y + h), colour[0], colour[1]);
    }
    // A parallelogram that leans by `lean` over its height, shaded from left to right.
    void leaning(float x, float y, float w, float h, float lean, ImU32 left, ImU32 to) const {
        const ImVec2 a = at(x + lean, y), b = at(x + w, y), c = at(x + w - lean, y + h), d = at(x, y + h);
        const ImVec2 quad[4] = {a, b, c, d};
        const int first = dl->VtxBuffer.Size;
        dl->AddConvexPolyFilled(quad, 4, left);
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, ImVec2(d.x, a.y), ImVec2(b.x, a.y), left, to);
    }
    bool zone(float x, float y, float w, float h, int area) const { return kit_zone(at(x, y), at(x + w, y + h), area); }
    bool over(float x, float y, float w, float h) const { return kit_hovered(at(x, y), at(x + w, y + h)); }
    void mark(const char *name, float cx, float cy, float side, ImU32 col, ImU32 cut) const { draw_icon(dl, name, at(cx, cy), side * s, col, cut, 0); }
    void picture(SDL_Renderer *renderer, const TeamPlayer &p, float x, float y, float w, float h, float light = 1) const { // from the top of the head
        SDL_Texture *const t = kit_picture(renderer, p);
        if (!t) return;
        const float high = std::min(1.0f, h / w), wide = high * w / h, u = (1 - wide) / 2, v = std::min(0.02f, 1 - high);
        dl->AddImage(as_texture_ref(t), at(x, y), at(x + w, y + h), ImVec2(u, v), ImVec2(u + wide, v + high), faded(IM_COL32_WHITE, light));
    }

    // --- Words --- The launcher's slanted letters for Inazuma's names and titles, the game's for Arcade (`hand`).
    ImFont *letters(Say face, float css) const {
        if (orange) return g_st.fonts.label;
        return face == Say::Plain ? g_st.fonts.text : !glass ? g_st.fonts.bold : css >= 30 ? g_st.fonts.heavy : g_st.fonts.label;
    }
    float fit(Say face) const { return glass && face != Say::Plain ? 0.84f : 1.0f; } // they are wider
    float wide(float css, const char *text, Say face = Say::Plain) const { return text_size(letters(face, css), css * fit(face), text).x / s; } // of the sheet
    // Centred on cy, smaller when it has no `room`. Its width.
    float say(float x, float cy, float css, ImU32 col, const char *text, float room, float align = 0, Say face = Say::Plain) const {
        if (room <= 0 || !*text) return 0;
        return std::min(room, kit_text(dl, letters(face, css), css * fit(face), ox + x * s, oy + cy * s, col, text, room * s, align) / s);
    }
    // Words broken into at most `most` lines, smaller when they need more, never cut.
    struct Broken {
        std::string text;
        int count;
        float css, step;
    };
    Broken broken(float css, float step, const std::string &text, float room, int most, Say face) const {
        std::string flat = text;
        std::replace(flat.begin(), flat.end(), '\n', ' ');
        float widest = 1; // of a word, which is not cut either; Japanese has no spaces
        std::string longest;
        for (size_t i = 0; i < flat.size() && std::none_of(flat.begin(), flat.end(), [](char c) { return uint8_t(c) >= 0xE3; });) {
            const size_t next = std::min(flat.find(' ', i), flat.size());
            const std::string word = flat.substr(i, next - i);
            if (const float w = wide(css, word.c_str(), face); w > widest) widest = w, longest = word;
            i = next + 1;
        }
        for (float small = std::clamp((room - 1) / widest, 0.7f, 1.0f);; small -= 0.06f) {
            ImFont *const font = hand(letters(face, css), css, flat.c_str());
            std::string cut = in_lines(font, text_px(font, css * small * fit(face)), text.c_str(), room * s);
            const int n = 1 + int(std::count(cut.begin(), cut.end(), '\n'));
            const bool whole = longest.empty() || wide(css * small, longest.c_str(), face) < room; // small letters are not exactly in proportion
            if ((n <= most && whole) || small < 0.6f) return {std::move(cut), n, css * small, step * small};
        }
    }
    void broken_at(float x, float cy, ImU32 col, const Broken &words, float room, float align, Say face) const { // cy: of the first line
        for (size_t i = 0; i <= words.text.size(); cy += words.step) {
            const size_t next = std::min(words.text.find('\n', i), words.text.size());
            say(x, cy, words.css, col, words.text.substr(i, next - i).c_str(), room, align, face);
            i = next + 1;
        }
    }
    // On at most `most` lines around cy, each `step` below the last. How many.
    int lines(float x, float cy, float css, float step, ImU32 col, const std::string &text, float room, int most, float align = 0, Say face = Say::Plain) const {
        const Broken words = broken(css, step, text, room, most, face);
        broken_at(x, cy - words.step * float(words.count - 1) / 2, col, words, room, align, face);
        return words.count;
    }
    // The same from y down; where they end.
    float text(float x, float y, float css, float step, ImU32 col, const std::string &text, float room, int most, Say face = Say::Plain) const {
        if (text.empty()) return y;
        const Broken words = broken(css, step, text, room, most, face);
        broken_at(x, y + words.step / 2, col, words, room, 0, face);
        return y + words.step * float(words.count);
    }

    // --- Parts ---
    // A key of the keyboard, not blue in the two looks that have no blue ground.
    void cap(float x, float cy, const ControlKey &k) const {
        const bool dark = theme == MenuTheme::VictoryDark;
        const float w = k.width / s, h = k.height / s, y = cy - h / 2;
        box(x, y, w, h, orange ? rgba(18, 7, 6) : dark ? rgba(8, 17, 46) : rgba(8, 15, 36), 4);
        box(x, y, w, h - 2, orange ? rgba(168, 84, 40) : dark ? rgba(82, 116, 190) : rgba(62, 88, 150), 4);
        box(x + 1, y + 1, w - 2, h - 4, orange ? rgba(40, 16, 12) : dark ? rgba(32, 60, 128) : rgba(22, 36, 74), 3);
        ImFont *const font = has_arrow_utf8(k.key.c_str()) ? g_st.fonts.label : g_st.fonts.bold;
        const float px = 16.5f * s;
        const ImVec2 ts = font->CalcTextSizeA(px, FLT_MAX, 0, k.key.c_str()), mid = at(x + w / 2, cy - 1);
        dl->AddText(font, px, ImVec2(mid.x - ts.x / 2, mid.y - ts.y / 2), IM_COL32_WHITE, k.key.c_str());
    }
    // The player's own key for a control; its width. A finger has none.
    float key(int control, float x, float cy, bool draw = true, int named = 0) const {
        if (finger) return 0;
        g_u = s * 0.8f;
        const ControlKey k = control_key(control, named);
        if (k && draw && k.pad) draw_control_key(dl, ox + x * s, oy + cy * s, k);
        else if (k && draw) cap(x, cy, k);
        g_u = s;
        return k.width / s;
    }
    // What a key does now, clickable: from the right of the last line. `named`: of control_key().
    void action(int control, const char *label, int area, bool on = true, int named = 0) {
        const float css = 22, kw = key(control, 0, 0, false, named), lw = wide(css, label, Say::Bold), w = (finger ? 22 : 14) + (kw ? kw + 8 : 0) + lw + (finger ? 24 : 16), h = finger ? 62 : 50, y = orange ? 641 : finger ? 645 : 650;
        const float x = right - w;
        // For a finger, down to the edge of the sheet and as wide as the next one lets it.
        const bool hover = on && (finger ? zone(x - (orange ? 8 : 5), y - 8, w + (orange ? 16 : 10), 728 - y, area) : zone(x, y, w, h, area));
        if (orange) {
            box(x - 4, y - 4, w + 8, h + 8, kDsBlack, 17);
            box(x, y, w, h, hover ? rgba(88, 88, 88) : rgba(57, 57, 57), 14);
            frame(x, y, w, h, 4, on ? kDsEdge : rgba(120, 120, 120), 14);
        } else if (finger) { // no key says it is one: a button
            box(x, y, w, h, hover ? look.card_lit : look.border, 8);
            frame(x, y, w, h, 2, on ? look.accent : look.line, 8);
        } else if (hover) {
            box(x, y + 3, w, h - 6, look.border, 8);
        }
        key(control, x + 14, y + h / 2, true, named);
        say(x + (finger ? 22 : 14) + (kw ? kw + 8 : 0), y + h / 2, css, orange ? on ? IM_COL32_WHITE : rgba(130, 130, 130) : on ? look.ink : look.off, label, lw + 1, 0, Say::Bold);
        right = x - (orange ? 16 : finger ? 10 : 6);
    }

    // The ground and the title's bar. `sign`: the icon beside the title.
    void ground(const char *title, const char *sign) const {
        theme_page(dl, size, theme, s, ox, oy);
        if (g_high_contrast) dl->AddRectFilled(ImVec2(0, at(0, 79).y), size, IM_COL32_BLACK);
        if (orange) {
            say(30, 29, 34, look.title, title, 700);
            return;
        }
        if (glass) { // the launcher's chosen tab, then the name
            leaning(28, 14, 74, 48, 13, rgba(31, 95, 232), rgba(42, 139, 255)), leaning(28, 14, 19, 48, 13, look.gold, look.gold);
            mark(sign, 69, 38, 32, IM_COL32_WHITE, rgba(36, 117, 243));
            say(122, 38, 38, IM_COL32_WHITE, title, 600, 0, Say::Bold);
            return;
        }
        mark(sign, 50, 38, 46, IM_COL32_WHITE, kSun);
        say(160, 38, 34, IM_COL32_WHITE, title, 600, 0, Say::Bold);
    }

    // What opens over the page.
    void panel(float x, float y, float w, float h) const {
        if (orange) {
            box(x - 8, y - 8, w + 16, h + 16, look.border), box(x - 4, y - 4, w + 8, h + 8, look.edge);
            box(x, y, w, h, look.panel);
        } else {
            if (!glass) box(x, y + 5, w, h, look.edge, 12);
            box(x, y, w, h, look.panel, 12), frame(x, y, w, h, 2, look.line, 12);
        }
    }
    // A line that can be chosen. `inside`: a panel, as light as the cards.
    void row(float x, float y, float w, float h, bool chosen, bool on, bool hover, bool inside = false) const {
        if (orange) {
            box(x, y, w, h, !on ? rgba(140, 62, 20) : chosen || hover ? look.chosen : look.row);
            box(x, y + h - 4, w, 4, look.line);
            if (chosen) frame(x, y - 4, w, h + 4, 4, look.chosen_edge);
        } else if (glass) { // the launcher's lines: slanted glass, the chosen one blue with its yellow edge
            leaning(x, y, w, h, 11, chosen ? rgba(31, 95, 232) : hover ? look.card_lit : rgba(10, 24, 62), chosen ? rgba(42, 139, 255) : on ? rgba(8, 19, 52) : rgba(6, 14, 40));
            const ImVec2 edge[4] = {at(x + 11, y), at(x + w, y), at(x + w - 11, y + h), at(x, y + h)};
            dl->AddPolyline(edge, 4, chosen ? rgba(110, 173, 251) : rgba(120, 190, 255, on ? 0.3f : 0.14f), ImDrawFlags_Closed, std::max(1.0f, s));
            if (chosen) leaning(x, y, 16, h, 11, look.gold, look.gold);
        } else if (chosen) {
            leaning(x, y, w, h, 9, rgba(10, 108, 240), rgba(10, 79, 214));
        } else {
            leaning(x, y, w, h, 9, on ? inside ? look.row : look.border : look.tile, !on ? look.tile : hover ? look.card_lit : inside ? look.row : look.card_end);
        }
    }
    ImU32 row_ink(bool chosen, bool on) const { return !on ? look.off : chosen ? look.on_ink : look.ink; }
    ImU32 row_cut(bool chosen) const { return orange ? chosen ? look.chosen : look.row : chosen ? look.chosen : look.border; } // under an icon

    // Where the lines shown are in a longer list.
    void scroll(float x, float y, float h, int first, int shown, int all) const {
        const float part = h * float(shown) / float(all), from = (h - part) * float(first) / float(all - shown);
        box(x, y, 8, h, orange ? kDsBlack : look.line, orange ? 0 : 4);
        box(x, y + from, 8, part, orange ? kDsEdge : look.accent, orange ? 0 : 4);
    }

    // A small menu and a question, as kit_menu and kit_question.
    void menu(const char *title, const char *const *items, int n, int chosen, int first_area, const bool *can, float cx, float cy) const {
        const float w = 320, h = 58 + 56 * float(n), x = cx - w / 2, y = cy - h / 2;
        panel(x, y, w, h);
        say(x + 20, y + 28, 24, look.title, title, w - 40, 0, Say::Bold);
        for (int i = 0; i < n; i++) {
            const float ry = y + 50 + 56 * float(i);
            const bool on = !can || can[i], hover = on && zone(x + 10, ry, w - 20, 50, first_area + i);
            row(x + 10, ry, w - 20, 50, i == chosen && on, on, hover, true);
            if (i == chosen && !on) frame(x + 10, ry, w - 20, 50, 3, orange ? look.chosen_edge : look.accent, 4); // here, but it cannot be done
            say(x + 34, ry + (orange ? 23 : 25), 25, row_ink(i == chosen, on), items[i], w - 60, 0, glass ? Say::Bold : Say::Plain);
        }
    }
    void answers(float cx, float y, bool yes, KitAnswers areas) const {
        const auto button = [&](float x, const char *label, bool on, int area) {
            const bool hover = zone(x, y, 170, 50, area);
            row(x, y, 170, 50, on, true, hover, true);
            say(x, y + (orange ? 23 : 25), 25, row_ink(on, true), label, 170, 0.5f, Say::Bold);
        };
        if (areas.ok >= 0) return button(cx - 85, ui::L("OK"), true, areas.ok);
        button(cx - 190, ui::L("Yes"), yes, areas.yes), button(cx + 20, ui::L("No"), !yes, areas.no);
    }
    // On the side where a second click on an answer does nothing: no line that buys or gives under them.
    void question(const std::string &text, float cx, bool yes, KitAnswers areas) const {
        veil();
        panel(cx - 288, 260, 576, 190);
        lines(cx - 264, 318, 24, 32, look.ink, text, 528, 2, 0.5f, Say::Bold);
        answers(cx, 380, yes, areas);
    }
    void veil() const { dl->AddRectFilled(ImVec2(0, 0), size, look.veil); }
};

} // namespace
} // namespace frontend::pause_menu
