// The story's dialogue box in the looks of themes.h: the same box as dialogue_box.h (who speaks, their face, the rows, the
// answers, the badge), in the colours and letters of the pages, as in the DS games' engine. Included by pause_menu.cpp
// only, after themes.h and dialogue_box.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

// Where the box is on the sheet, whose 1280 x 720 stand on the bottom of the screen that has it.
constexpr float kTalkX = 120, kTalkY = 506, kTalkW = 1040, kTalkH = 188;

// The game's colour for a letter, as the look can show it: its white is the look's ink, the others are darker on a light ground.
ImU32 themed_talk_ink(const Sheet &b, uint32_t rgb) {
    const int r = rgb >> 16 & 255, g = rgb >> 8 & 255, blue = rgb & 255;
    if (std::min({r, g, blue}) > 200) return b.orange ? IM_COL32_WHITE : b.look.ink;
    if (b.theme != MenuTheme::VictoryLight) return IM_COL32(r, g, blue, 255);
    const int light = (r * 3 + g * 6 + blue) / 10, k = light > 110 ? 110 * 256 / light : 256;
    return IM_COL32(r * k / 256, g * k / 256, blue * k / 256, 255);
}

std::string themed_talk_text(const std::vector<Letter> &row, size_t from, size_t to) {
    std::string out;
    for (size_t i = from; i < std::min(to, row.size()); i++) out += row[i].text;
    return out;
}

// Its first `shown` letters: those that follow each other in the same colour are written together.
void themed_talk_row(const Sheet &b, const std::vector<Letter> &row, float x, float cy, float css, int shown) {
    const size_t all = std::min(row.size(), size_t(std::max(shown, 0)));
    for (size_t i = 0; i < all;) {
        size_t end = i + 1;
        while (end < all && (row[end].rgb == row[i].rgb || row[end].text == " ")) end++;
        // Where it starts: the width up to its first letter, less that letter's own.
        const float at = i ? b.wide(css, themed_talk_text(row, 0, i + 1).c_str()) - b.wide(css, row[i].text.c_str()) : 0;
        b.say(x + at, cy, css, themed_talk_ink(b, row[i].rgb), themed_talk_text(row, i, end).c_str(), 2000);
        i = end;
    }
}

// Four corners, a little rounded: `round` for each, in the order of `p`.
void themed_talk_path(const Sheet &b, const ImVec2 (&p)[4], const float (&round)[4]) {
    for (int i = 0; i < 4; i++) {
        const auto towards = [&](const ImVec2 &to) {
            const float dx = to.x - p[i].x, dy = to.y - p[i].y, part = std::min(0.5f, round[i] * b.s / std::max(1.0f, std::hypot(dx, dy)));
            return ImVec2(p[i].x + dx * part, p[i].y + dy * part);
        };
        b.dl->PathLineTo(towards(p[(i + 3) % 4]));
        if (round[i] > 0) b.dl->PathBezierQuadraticCurveTo(p[i], towards(p[(i + 1) % 4]), 6);
    }
}
void themed_talk_fill(const Sheet &b, const ImVec2 (&p)[4], const float (&round)[4], ImVec2 a, ImVec2 c, ImU32 from, ImU32 to) {
    const int first = b.dl->VtxBuffer.Size;
    themed_talk_path(b, p, round);
    b.dl->PathFillConvex(from);
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(b.dl, first, b.dl->VtxBuffer.Size, a, c, from, to);
}

// A leaning plate, as the lines of the pages with softer corners: an answer, the name.
constexpr float kTalkSoft[4] = {5, 5, 5, 5};
void themed_talk_plate(const Sheet &b, float x, float y, float w, float h, float lean, ImU32 from, ImU32 to, ImU32 line = 0) {
    const ImVec2 p[4] = {b.at(x + lean, y), b.at(x + w, y), b.at(x + w - lean, y + h), b.at(x, y + h)};
    themed_talk_fill(b, p, kTalkSoft, p[3], ImVec2(p[1].x, p[3].y), from, to);
    if (line) themed_talk_path(b, p, kTalkSoft), b.dl->PathStroke(line, ImDrawFlags_Closed, std::max(1.0f, b.s));
}

// The bolt of the game's ball: dim while the letters come, lit and blinking in the game's own time once a button goes on.
void themed_talk_badge(const Sheet &b, float cx, float cy, float side, bool lit, float beat) {
    constexpr float kBolt[][2] = {{10.4f, 1.5f}, {17.4f, 1.5f}, {13.6f, 9.4f}, {19.6f, 9.4f}, {7.6f, 22.5f}, {10.6f, 13.4f}, {5, 13.4f}};
    const float x = cx - side / 2, y = cy - side / 2, light = lit ? 0.35f + 0.65f * beat : 0;
    const ImU32 off = b.orange ? b.look.cell : b.look.tile, on = b.orange ? b.look.chosen : b.glass ? b.look.gold : kSun;
    if (b.glass) themed_talk_plate(b, x - 4, y, side + 8, side, 9, mix(off, on, light), mix(off, on, light));
    else b.box(x, y, side, side, mix(off, on, light), b.orange ? 0.0f : 10.0f);
    if (b.orange) b.frame(x, y, side, side, 4, lit ? b.look.chosen_edge : b.look.line);
    ImVec2 bolt[IM_ARRAYSIZE(kBolt)];
    for (int i = 0; i < IM_ARRAYSIZE(kBolt); i++) bolt[i] = b.at(cx + (kBolt[i][0] - 12) * side * 0.66f / 24, cy + (kBolt[i][1] - 12) * side * 0.66f / 24);
    b.dl->AddConcavePolyFilled(bolt, IM_ARRAYSIZE(kBolt), !lit ? b.look.off : b.orange ? IM_COL32_WHITE : rgba(23, 35, 58));
}

// Where the character ends in the picture of their face, from 0 to 1: the games leave empty rows under some of them.
float themed_talk_bust(const game::dialogue_view::Picture &p) {
    for (int y = p.h - 1; y > p.h * 3 / 4; y--) {
        int drawn = 0;
        for (int x = 0; x < p.w; x++) drawn += p.rgba[(size_t(y) * size_t(p.w) + size_t(x)) * 4 + 3] > 127;
        if (drawn > p.w / 4) return float(y + 1) / float(p.h);
    }
    return 1;
}

void themed_talk_line(const Sheet &b, float x, float y, float w, float h, bool chosen) {
    if (b.orange) return b.row(x, y, w, h, chosen, true, false);
    if (b.glass) {
        if (chosen) themed_talk_plate(b, x, y, w, h, 11, rgba(255, 211, 77), rgba(255, 211, 77)), themed_talk_plate(b, x + 5, y, w - 5, h, 11, rgba(31, 95, 232), rgba(42, 139, 255), rgba(110, 173, 251));
        else themed_talk_plate(b, x, y, w, h, 11, rgba(10, 24, 62), rgba(8, 19, 52), rgba(120, 190, 255, 0.3f));
    } else if (chosen) {
        themed_talk_plate(b, x, y, w, h, 9, rgba(10, 108, 240), rgba(10, 79, 214));
    } else {
        themed_talk_plate(b, x, y, w, h, 9, b.look.panel, b.look.panel);
    }
}

void themed_dialogue(SDL_Renderer *renderer, const game::dialogue_view::View &view, const SDL_FRect &area, std::vector<SDL_FRect> &answers) {
    const PageMouse mouse = g_kit.mouse;
    const PageTouch touch = g_kit.touch;
    const int clicked = g_kit.clicked;
    const float scale = std::min(area.h / 720 * std::clamp(g_ui_scale, 0.85f, 1.25f), area.w / (kTalkW + 48));
    g_kit.touch = {false, area.x + area.w / 2 - 640 * scale, area.y + area.h - 720 * scale, 1280 * scale, 720 * scale};
    const Sheet b({});
    b.dl->PushClipRect(ImVec2(area.x, area.y), ImVec2(area.x + area.w, area.y + area.h));

    constexpr float x = kTalkX, y = kTalkY, w = kTalkW, h = kTalkH;
    if (b.orange) b.box(x - 8, y - 8, w + 16, h + 16, b.look.border), b.box(x - 4, y - 4, w + 8, h + 8, b.look.edge), b.box(x, y, w, h, b.look.panel);
    else if (b.glass) {
        const ImVec2 p[4] = {b.at(x, y), b.at(x + w, y), b.at(x + w, y + h), b.at(x, y + h)};
        constexpr float round[4] = {8, 8, 8, 8};
        themed_talk_fill(b, p, round, p[0], p[3], rgba(14, 32, 82), rgba(7, 16, 46));
        themed_talk_path(b, p, round), b.dl->PathStroke(rgba(120, 190, 255, 0.34f), ImDrawFlags_Closed, std::max(1.0f, b.s));
        b.shade(x + 8, y - 0.5f, w * 0.55f, 2.5f, rgba(58, 208, 255), rgba(42, 107, 255), true);
    } else {
        b.card(x, y, w, h, 14);
    }

    float left = x + 34;
    if (SDL_Texture *const face = dialogue_face(renderer, view.face)) { // taller than the box, cut by its lower edge
        const float bust = themed_talk_bust(view.face), high = 232, wide = high * float(view.face.w) / (float(view.face.h) * bust), fx = x + 14, fy = y + h - high, end = fx + wide + 22 - x;
        if (b.orange) {
            b.box(x, y, end - 8, h, kEmberFace), b.box(x + end - 12, y, 4, h, b.look.line);
        } else {
            const ImU32 from = b.glass ? rgba(31, 95, 232) : kBar[0], to = b.glass ? rgba(18, 52, 140) : kBar[1];
            const ImVec2 quad[4] = {b.at(x + 1, y + 1), b.at(x + end + 14, y + 1), b.at(x + end - 14, y + h - 1), b.at(x + 1, y + h - 1)};
            const int start = b.dl->VtxBuffer.Size;
            if (b.glass) {
                constexpr float round[4] = {8, 0, 0, 8};
                themed_talk_path(b, quad, round), b.dl->PathFillConvex(from);
            } else {
                b.dl->PathArcTo(b.at(x + 14, y + 14), 13 * b.s, IM_PI, 1.5f * IM_PI, 8), b.dl->PathLineTo(quad[1]), b.dl->PathLineTo(quad[2]);
                b.dl->PathArcTo(b.at(x + 14, y + h - 14), 13 * b.s, 0.5f * IM_PI, IM_PI, 8), b.dl->PathFillConvex(from);
            }
            ImGui::ShadeVertsLinearColorGradientKeepAlpha(b.dl, start, b.dl->VtxBuffer.Size, quad[0], ImVec2(quad[0].x, quad[3].y), from, to);
        }
        const float slid = (1 - view.face_in) * (fx + wide - x);
        b.dl->PushClipRect(ImVec2(b.at(x + 1, 0).x, area.y), ImVec2(area.x + area.w, area.y + area.h), true);
        b.dl->AddImage(as_texture_ref(face), b.at(fx - slid, fy), b.at(fx + wide - slid, fy + high), ImVec2(0, 0), ImVec2(1, bust));
        b.dl->PopClipRect();
        left = x + end + 20;
    }

    float named = 0; // where the name ends
    if (!view.name.empty()) {
        const float tx = left - 10, ty = y - 21, tw = std::min(b.wide(24, view.name.c_str(), Say::Bold) + 44, w * 0.5f), th = 40;
        named = tx + tw + 18;
        if (b.orange) b.box(tx, ty, tw, th, b.look.border), b.box(tx + 4, ty + 4, tw - 8, th - 8, b.look.chosen), b.frame(tx, ty, tw, th, 4, b.look.edge);
        else if (b.glass) themed_talk_line(b, tx, ty, tw + 10, th, true);
        else themed_talk_plate(b, tx, ty, tw, th, 9, kSun, kSun), themed_talk_plate(b, tx + 7, ty, tw - 7, th, 9, kBar[0], kBar[1]);
        b.say(tx + 24, ty + th / 2, 24, IM_COL32_WHITE, view.name.c_str(), tw - 40, 0, Say::Bold);
    }

    // The rows of the game, as large as they fit beside the badge, whatever shows of them so far.
    const float room = x + w - 92 - left, n = float(std::max<size_t>(view.rows.size(), 3)), step = std::min(46.0f, (h - 42) / n);
    float css = std::min(b.orange ? 36.0f : 34.0f, step * 0.9f);
    for (const auto &row : view.rows)
        while (css > 12 && b.wide(css, themed_talk_text(row, 0, row.size()).c_str()) > room) css -= 1;
    int before = 0;
    float cy = y + 27 + step / 2;
    for (const auto &row : view.rows) {
        themed_talk_row(b, row, left, cy, css, view.shown - before);
        before += int(row.size()), cy += step;
    }

    const bool lit = view.waiting && view.answers.empty();
    themed_talk_badge(b, x + w - 46, y + h - 44, 48, lit, view.beat);
    if (lit) b.key(C_A, x + w - 46 - b.key(C_A, 0, 0, false) / 2, y + h - 100);

    if (!view.answers.empty()) {
        const float item = 50, gap = b.orange ? 8 : 4, count = float(view.answers.size()), high = (item + gap) * count - gap;
        float wide = 280;
        for (const auto &a : view.answers) wide = std::max(wide, b.wide(28, a.text.c_str(), Say::Bold) + 110);
        wide = std::min(wide, 560.0f);
        const float ax = x + w - wide, ay = y - high - (ax < named ? 28 : b.orange ? 18 : 10);
        for (int i = 0; i < int(view.answers.size()); i++) {
            const bool chosen = i == view.chosen;
            const float ry = ay + (item + gap) * float(i);
            themed_talk_line(b, ax, ry, wide, item, chosen);
            const float key = chosen ? b.key(C_A, ax + 26, ry + item / 2) : 0, from = key > 0 ? 26 + key + 14 : 34;
            b.say(ax + from, ry + item / 2 - (b.orange ? 2 : 0), b.orange ? 36.0f : 28.0f, b.row_ink(chosen, true), view.answers[size_t(i)].text.c_str(), wide - from - 16, 0,
                  b.orange ? Say::Plain : Say::Bold);
            const ImVec2 lo = b.at(ax, ry), hi = b.at(ax + wide, ry + item);
            answers.push_back({lo.x, lo.y, hi.x - lo.x, hi.y - lo.y});
        }
    }
    b.dl->PopClipRect();
    b.end(0);
    g_kit.mouse = mouse, g_kit.touch = touch, g_kit.clicked = clicked;
}

} // namespace

// In matches, whose display stays the game's, and on a phone: the box without a look.
void render_dialogue(SDL_Window *window, SDL_Renderer *renderer, const game::dialogue_view::View &view, const SDL_FRect &area, std::vector<SDL_FRect> &answers, bool themed) {
    if (!themed || !themed_menus()) return render_dialogue(window, renderer, view, area, answers);
    if (!g_st.initialized || area.w <= 0 || area.h <= 0) return;
    sync_accessibility();
    load_game_letters(sheet_theme() == MenuTheme::Arcade);
    ImGui_ImplSDLRenderer3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    themed_dialogue(renderer, view, area, answers);
    ImGui::Render();
    render_ui(renderer);
}

} // namespace frontend::pause_menu
