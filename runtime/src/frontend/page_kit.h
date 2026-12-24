// The parts of the port's own pages (team_page.h and those to come), drawn over the whole window: the frame of a page,
// its lines, tags, menus and questions, and the keys of the last line. The same as in the DS games' engine.
// Included by pause_menu.cpp only, after theme.h. The window gives the mouse and gets back the area of the page that was
// clicked: numbers of the page's own.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

using namespace game; // the pages' numbers and what they show (game/team_view.h)

constexpr ImU32 kKitDark = rgba(8, 18, 46);

struct KitState {
    std::map<uint32_t, SDL_Texture *> pictures;
    PageMouse mouse;
    int clicked = -1;
} g_kit;

void forget_page_pictures() {
    for (const auto &[id, texture] : g_kit.pictures)
        if (texture) SDL_DestroyTexture(texture);
    g_kit.pictures.clear();
}

// The text at its size, smaller when it is wider than `room`, vertically centred on cy. Returns its width.
float kit_text(ImDrawList *dl, ImFont *font, float css, float x, float cy, ImU32 col, const char *text, float room, float align = 0) {
    ImVec2 ts = text_size(font, css, text);
    float px = text_px(font, css);
    if (ts.x > room && ts.x > 0) {
        px *= std::max(0.5f, room / ts.x);
        ts = font->CalcTextSizeA(px, FLT_MAX, 0, text);
    }
    dl->AddText(font, px, ImVec2(std::floor(x + (room - ts.x) * align), std::floor(cy - ts.y / 2)), col, text);
    return ts.x;
}

bool kit_hovered(ImVec2 lo, ImVec2 hi) {
    const PageMouse &m = g_kit.mouse;
    return m.inside && m.x >= lo.x && m.x < hi.x && m.y >= lo.y && m.y < hi.y;
}

// A place to click: `area` is given back to the game.
bool kit_zone(ImVec2 lo, ImVec2 hi, int area) {
    if (!kit_hovered(lo, hi)) return false;
    if (g_kit.mouse.clicked) g_kit.clicked = area;
    return true;
}

// A slanted coloured tag with a dark word, `w` wide.
void kit_tag(ImDrawList *dl, float x, float cy, float w, float css, ImU32 col, const char *text) {
    const float h = U(css * 1.5f);
    fill_slanted(dl, ImVec2(x, cy - h / 2), ImVec2(x + w, cy + h / 2), kSkew, col, col, -1, U(2));
    kit_text(dl, g_st.fonts.label, css, x + U(3), cy, kKitDark, text, w - U(6), 0.5f);
}

SDL_Texture *page_picture(SDL_Renderer *renderer, uint32_t id, const TeamPicture &picture) {
    if (!picture) return nullptr;
    SDL_Texture *&t = g_kit.pictures[id];
    if (!t) {
        t = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, kTeamPictureSize, kTeamPictureSize);
        if (!t) return nullptr;
        SDL_UpdateTexture(t, nullptr, picture->data(), kTeamPictureSize * 4);
        SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(t, SDL_SCALEMODE_LINEAR);
    }
    return t;
}
SDL_Texture *kit_picture(SDL_Renderer *renderer, const TeamPlayer &p) { return page_picture(renderer, p.picture_id, p.picture); }

// Each match shows other players: what is kept is let go before a frame, never during one. 32 are on the field at most.
void trim_page_pictures() {
    if (g_kit.pictures.size() > 64) forget_page_pictures();
}

void kit_gauge(ImDrawList *dl, float x, float y, float w, const char *label, int now, int most, ImU32 col) {
    char text[16], of[16];
    std::snprintf(text, sizeof text, "%d", now);
    std::snprintf(of, sizeof of, "/ %d", most);
    const float cy = y + U(11);
    float at = x + kit_text(dl, g_st.fonts.label, 15, x, cy, col, label, w * 0.3f) + U(6);
    at += kit_text(dl, g_st.fonts.heavy, 21, at, cy, IM_COL32_WHITE, text, w * 0.4f) + U(5);
    kit_text(dl, g_st.fonts.text, 15, at, cy + U(1), kMute, of, x + w - at);
    const ImVec2 lo(x, y + U(26));
    fill_slanted(dl, lo, ImVec2(x + w, lo.y + U(6)), kSkew, rgba(255, 255, 255, 0.10f), rgba(255, 255, 255, 0.10f));
    if (now > 0 && most > 0) fill_slanted(dl, lo, ImVec2(x + w * float(now) / float(most), lo.y + U(6)), kSkew, col, col);
}

// A small menu of the game (the options, the sorts) or its question, in the middle of the list.
void kit_menu(ImDrawList *dl, const char *title, const char *const *items, int n, int chosen, int first_area, const bool *on, ImVec2 center) {
    const float item_h = U(40);
    float w = text_size(g_st.fonts.heavy, 19, title).x + U(20);
    for (int i = 0; i < n; i++) w = std::max(w, text_size(g_st.fonts.label, 17, items[i]).x + U(56));
    w = std::max(w, U(230));
    const float h = U(52) + item_h * float(n) + U(12);
    const ImVec2 lo(std::floor(center.x - w / 2 - U(14)), std::floor(center.y - h / 2)), hi(lo.x + w + U(28), lo.y + h);
    theme_panel(dl, lo, hi);
    kit_text(dl, g_st.fonts.heavy, 19, lo.x + U(20), lo.y + U(27), kTheme.accent, title, w);
    for (int i = 0; i < n; i++) {
        const ImVec2 a(lo.x + U(14), lo.y + U(52) + item_h * float(i)), b(hi.x - U(14), a.y + item_h - U(5));
        const bool can = !on || on[i], hover = can && kit_zone(a, b, first_area + i);
        theme_plate(dl, a, b, i == chosen ? Plate::Chosen : !can ? Plate::Off : hover ? Plate::Hover : Plate::Normal, 6);
        const ImU32 ink = i == chosen ? kTheme.on_ink : kTheme.title;
        kit_text(dl, g_st.fonts.label, 17, a.x + U(16), (a.y + b.y) / 2,
                 can           ? ink
                 : i == chosen ? faded(ink, 0.5f)
                               : kTheme.off_ink,
                 items[i], w - U(32));
    }
}

// A question (Yes and No) or something said (OK alone): the areas of the answers, -1 for one that is not there.
struct KitAnswers {
    int yes = -1, no = -1, ok = -1;
};
void kit_question(ImDrawList *dl, const std::string &text, bool yes, KitAnswers areas, ImVec2 center, float most) {
    const float w = std::min(most, U(440)), wrap = w - U(48);
    const ImVec2 ts = text_size(g_st.fonts.bold, 19, text.c_str(), wrap);
    const float h = ts.y + U(112);
    const ImVec2 lo(std::floor(center.x - w / 2), std::floor(center.y - h / 2)), hi(lo.x + w, lo.y + h);
    theme_panel(dl, lo, hi);
    text_at(dl, g_st.fonts.bold, 19, ImVec2(lo.x + (w - ts.x) / 2, lo.y + U(26)), IM_COL32_WHITE, text.c_str(), wrap);
    const float bw = U(130), by = hi.y - U(58);
    auto button = [&](float x, const char *label, bool on, int area) {
        const ImVec2 a(x, by), b(x + bw, by + U(38));
        const bool hover = kit_zone(a, b, area);
        theme_plate(dl, a, b, on ? Plate::Chosen : hover ? Plate::Hover : Plate::Normal, kTheme.round_button);
        kit_text(dl, g_st.fonts.label, 17, x + U(8), by + U(19), on ? kTheme.on_ink : kTheme.title, label, bw - U(16), 0.5f);
    };
    const float mid = (lo.x + hi.x) / 2;
    if (areas.ok < 0) {
        button(mid - bw - U(10), ui::L("Yes"), yes, areas.yes);
        button(mid + U(10), ui::L("No"), !yes, areas.no);
    } else {
        button(mid - bw / 2, ui::L("OK"), true, areas.ok);
    }
}

// What every page has: the ground, the proportions, the keys of the player and the actions of the last line.
struct KitFrame {
    ImDrawList *dl = ImGui::GetBackgroundDrawList();
    const float W, H, saved_u = g_u;
    // The page keeps its proportions from 4:3 to 21:9, and the menu size of the settings makes its texts larger or
    // smaller; what no longer fits its place is drawn smaller.
    const float fit = std::min(H / 720, W / 960);
    const float cw = std::min(W - 2 * 28 * fit, H * 1.85f), x0 = std::floor((W - cw) / 2), x1 = x0 + cw;
    const bool gamepad = active_ui_family() != UiFamily::Keyboard;
    float right = x1, action_y = H - 30 * fit; // where the next action ends, and the middle of their line

    // `ground`: of its own, else the page is over the game's picture.
    KitFrame(float width, float height, const PageMouse &mouse, bool ground = true) : W(width), H(height) {
        g_kit.mouse = mouse;
        g_kit.clicked = -1;
        // Many players seen: their pictures are made again when shown. Before drawing, never between that and the frame.
        if (g_kit.pictures.size() > 160) forget_page_pictures();
        g_u = fit * std::clamp(g_ui_scale, 0.85f, 1.25f);
        if (ground) dl->AddRectFilled(ImVec2(0, 0), ImVec2(W, H), g_high_contrast ? IM_COL32_BLACK : kTheme.ground);
    }

    // The player's own key for a control; its width.
    float key(int control, float x, float cy) const {
        const float before = g_u;
        g_u *= kKeySize;
        const ControlKey k = control_key(control);
        if (k) draw_control_key(dl, x, cy, k);
        g_u = before;
        return k.width;
    }

    // What a key does now, clickable: from the right of the line.
    void action(int control, const char *label, int area, bool on) {
        const float fy = action_y, lw = text_size(g_st.fonts.label, 16, label).x, before = g_u;
        g_u *= kKeySize;
        const ControlKey k = control_key(control);
        g_u = before;
        const float kw = k ? k.width + U(8) : 0, ax = right - lw - kw;
        const ImVec2 lo(ax - U(10), fy - U(18)), hi(right + U(10), fy + U(18));
        if (on && kit_zone(lo, hi, area)) dl->AddRectFilled(lo, hi, kTheme.hover, U(kTheme.round_player));
        if (k) key(control, ax, fy);
        kit_text(dl, g_st.fonts.label, 16, ax + kw, fy, on ? IM_COL32_WHITE : faded(kMute, 0.6f), label, lw);
        right = ax - U(30);
    }

    int end(float dark) const { // the area clicked
        if (dark > 0) dl->AddRectFilled(ImVec2(0, 0), ImVec2(W, H), rgba(0, 0, 0, dark));
        g_u = saved_u;
        return g_kit.clicked;
    }

private:
    static constexpr float kKeySize = 0.85f; // of the dialogue box's
};

// The names every screen gives to the same things.
constexpr ImU32 kKitPosition[5] = {rgba(120, 140, 180), rgba(255, 181, 46), rgba(79, 208, 106), rgba(58, 176, 255), rgba(255, 98, 112)};
constexpr ImU32 kKitKind[6] = {rgba(120, 140, 180), rgba(58, 176, 255), rgba(79, 208, 106),
                               rgba(255, 98, 112),  rgba(255, 181, 46), rgba(190, 150, 255)};

// The game's letter after a technique's name (TeamTechnique::sign), and the room it takes.
float kit_sign(ImDrawList *dl, char sign, float x, float cy, float css) {
    if (!sign) return 0;
    const char text[2] = {sign, 0};
    kit_text(dl, g_st.fonts.heavy, css, x + U(4), cy - U(6), kKitKind[sign == 'C' ? 1 : sign == 'L' ? 2 : 3], text, U(14));
    return U(16);
}
const char *kit_position(int position, bool whole) {
    switch (position) {
        case 1: return whole ? ui::L("Goalkeeper") : ui::L("GK");
        case 2: return whole ? ui::L("Defender") : ui::L("DF");
        case 3: return whole ? ui::L("Midfielder") : ui::L("MF");
        case 4: return whole ? ui::L("Forward") : ui::L("FW");
        default: return "";
    }
}

const char *kit_stat(int i) {
    const char *const names[7] = {ui::L("Kick"), ui::L("Body"), ui::L("Control"), ui::L("Guard"), ui::L("Speed"), ui::L("Stamina"), ui::L("Guts")};
    return names[i];
}

} // namespace
} // namespace frontend::pause_menu
