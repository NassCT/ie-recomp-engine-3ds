// The look of the game's screens drawn by the port, the same as in the DS games' engine: the only place for their
// colours, corners and slant, and for how a chosen line is drawn, so that a change of style is a change of this file.
// Sizes are in units of a 720 lines high window. Included by pause_menu.cpp only, after its drawing helpers.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

struct Theme {
    ImU32 ground = rgba(5, 11, 30);
    float veil[3] = {0.93f, 0.70f, 0.80f}; // the ground over the game's picture: on the left, at 60 %, on the right
    ImU32 panel_top = rgba(12, 28, 72, 0.95f), panel_bottom = rgba(6, 14, 40, 0.97f);
    ImU32 plate_top = rgba(21, 44, 105), plate_bottom = rgba(10, 24, 62), edge = rgba(120, 190, 255, 0.3f);
    ImU32 on = rgba(255, 211, 77), on_edge = IM_COL32_WHITE, on_ink = rgba(10, 26, 66), on_soft = rgba(77, 58, 0);
    ImU32 level = rgba(58, 208, 255), set = rgba(32, 92, 232); // a light blue: what is new; the choice of a setting
    ImU32 off = rgba(10, 18, 48), off_ink = rgba(116, 134, 179);
    ImU32 title = IM_COL32_WHITE, ink = rgba(234, 241, 255), soft = rgba(159, 180, 220), accent = rgba(255, 211, 77);
    ImU32 action_top = rgba(255, 174, 46), action_bottom = rgba(255, 122, 20), action_side = rgba(184, 74, 0);
    ImU32 face_top = rgba(236, 153, 30), face_bottom = rgba(168, 92, 12); // behind the face of who speaks
    ImU32 band = rgba(120, 190, 255, 0.1f), on_band = rgba(10, 26, 66), hover = rgba(120, 190, 255, 0.18f);
    ImU32 shadow = rgba(0, 0, 0, 0.4f);
    ImU32 light = rgba(20, 52, 140, 0.55f); // far back on the ground, where nothing of the game shows
    ImU32 element[5] = {rgba(60, 76, 120), rgba(30, 167, 236), rgba(47, 174, 75), rgba(241, 81, 44),
                        rgba(217, 148, 42)}; // none, wind, wood, fire, earth
    ImU32 fp = rgba(255, 210, 30), tp = rgba(61, 220, 106), gauge = rgba(255, 255, 255, 0.2f);
    ImU32 more = rgba(109, 255, 140), less = rgba(255, 156, 146), more_ground = rgba(17, 129, 60), less_ground = rgba(192, 42, 36);
    ImU32 same = rgba(70, 86, 128);
    ImU32 grass[2] = {rgba(10, 98, 50), rgba(8, 86, 44)}, chalk = rgba(255, 255, 255, 0.55f), rule = rgba(58, 208, 255, 0.55f);
    float round_player = 5;
    float round_dialogue = 14, round_panel = 12, round_line = 10, round_button = 8;
    float lean = 0; // of plates and lines
    float tab_lean = 12; // of the right side of a name's tab
};
constexpr Theme kTheme;

ImU32 mix(ImU32 a, ImU32 b, float t) {
    ImU32 out = 0;
    for (int shift = 0; shift < 32; shift += 8) {
        const float x = float(a >> shift & 0xFF), y = float(b >> shift & 0xFF);
        out |= ImU32(x + (y - x) * t + 0.5f) << shift;
    }
    return out;
}

void theme_box(ImDrawList *dl, ImVec2 lo, ImVec2 hi, float round, ImU32 top, ImU32 bottom, ImU32 edge, float width) {
    const int first = dl->VtxBuffer.Size;
    slanted_path(dl, lo, hi, kTheme.lean, -1, U(round), ImDrawFlags_RoundCornersAll);
    dl->PathFillConvex(top);
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, lo, ImVec2(lo.x, hi.y), top | IM_COL32_A_MASK,
                                                  bottom | IM_COL32_A_MASK);
    outline_slanted(dl, lo, hi, kTheme.lean, edge, U(width), -1, U(round));
}

// The ground of a frame, and that of a line, a card or an answer in its state.
void theme_panel(ImDrawList *dl, ImVec2 lo, ImVec2 hi, float round = kTheme.round_panel) {
    glow(dl, lo, hi, kTheme.lean, kTheme.shadow, U(14), U(4), U(round));
    theme_box(dl, lo, hi, round, kTheme.panel_top, kTheme.panel_bottom, kTheme.edge, 1);
}
enum class Plate { Normal, Hover, Off, Chosen };
void theme_plate(ImDrawList *dl, ImVec2 lo, ImVec2 hi, Plate state, float round = kTheme.round_line) {
    if (state == Plate::Chosen) {
        const float out = U(1.5f);
        theme_box(dl, ImVec2(lo.x - out, lo.y - out), ImVec2(hi.x + out, hi.y + out), round + 1.5f, kTheme.on, kTheme.on, kTheme.on_edge, 3);
    } else {
        const bool off = state == Plate::Off;
        theme_box(dl, lo, hi, round, off ? kTheme.off : kTheme.plate_top, off ? kTheme.off : kTheme.plate_bottom, kTheme.edge, 1);
        if (state == Plate::Hover) fill_slanted(dl, lo, hi, kTheme.lean, kTheme.hover, kTheme.hover, -1, U(round));
    }
}

// Behind a page with nothing of the game under it.
void theme_ground(ImDrawList *dl, ImVec2 size) {
    dl->AddRectFilled(ImVec2(0, 0), size, kTheme.ground);
    dl->AddRectFilledMultiColor(ImVec2(size.x * 0.3f, 0), ImVec2(size.x, size.y * 0.7f), faded(kTheme.light, 0.1f), kTheme.light,
                                faded(kTheme.light, 0), faded(kTheme.light, 0));
}

// Over the game's picture, which is still seen on the right; darker below.
void theme_veil(ImDrawList *dl, ImVec2 size) {
    const float middle = std::floor(size.x * 0.6f);
    const ImU32 a = faded(kTheme.ground, kTheme.veil[0]), b = faded(kTheme.ground, kTheme.veil[1]), c = faded(kTheme.ground, kTheme.veil[2]);
    dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(middle, size.y), a, b, b, a);
    dl->AddRectFilledMultiColor(ImVec2(middle, 0), size, b, c, c, b);
}

// The key or the button bound to a control, for the device used last; nothing when none is bound.
struct ControlKey {
    int code = 0;
    std::string key; // "" for a gamepad's button
    bool pad = false, round = false;
    float width = 0, height = 0;
    explicit operator bool() const { return width > 0; }
};
ControlKey control_key(int control) {
    const Settings &s = settings();
    ControlKey k;
    k.pad = active_ui_family() != UiFamily::Keyboard;
    k.code = k.pad ? s.pad[control] : s.keys[control];
    if (k.code == (k.pad ? int(PAD_NONE) : 0)) return k;
    k.height = U(30);
    if (!k.pad) {
        k.key = short_key_label(k.code);
        ImFont *font = has_arrow_utf8(k.key.c_str()) ? g_st.fonts.label : g_st.fonts.bold;
        k.width = std::max(k.height * 1.05f, font->CalcTextSizeA(diagram_font_px(font, 14.5f, U(1.3f)), FLT_MAX, 0.0f, k.key.c_str()).x + U(24));
        return k;
    }
    k.round = k.code == SDL_GAMEPAD_BUTTON_SOUTH || k.code == SDL_GAMEPAD_BUTTON_EAST || k.code == SDL_GAMEPAD_BUTTON_WEST ||
              k.code == SDL_GAMEPAD_BUTTON_NORTH;
    k.width = k.round ? k.height : pill_width(pad_label_for_family(k.code, active_pad_family()).c_str());
    return k;
}
void draw_control_key(ImDrawList *dl, float x, float cy, const ControlKey &k) {
    if (!k.pad) draw_keycap_scaled(dl, x, cy, k.width, k.height, U(1.3f), k.key, false);
    else if (k.round) draw_pad_glyph_scaled(dl, x, cy, k.width, k.height, U(1), k.code, active_pad_family(), false);
    else draw_pill(dl, x, cy, pad_label_for_family(k.code, active_pad_family()).c_str());
}

} // namespace
} // namespace frontend::pause_menu
