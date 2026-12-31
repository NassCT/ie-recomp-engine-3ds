// How the boxes, the lines and the grounds of the game's screens drawn by the port are painted, the same as in the DS games'
// engine: a chosen line, a panel, a veil. Their colours, corners and slant are in look.h.
// Sizes are in units of a 720 lines high window. Included by pause_menu.cpp only, after its drawing helpers.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

#include "look.h"

namespace frontend::pause_menu {
namespace {

using look::kTheme;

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

// The key or the button bound to a control, for the device used last; nothing when none is bound. `named`: this key of the
// keyboard in its place, where the keyboard writes.
struct ControlKey {
    int code = 0;
    std::string key; // "" for a gamepad's button
    bool pad = false, round = false;
    float width = 0, height = 0;
    explicit operator bool() const { return width > 0; }
};
ControlKey control_key(int control, int named = 0) {
    const Settings &s = settings();
    ControlKey k;
    k.pad = active_ui_family() != UiFamily::Keyboard;
    k.code = k.pad ? s.pad[control] : named ? named : s.keys[control];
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
