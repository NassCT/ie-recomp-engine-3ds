// The look of everything the port draws of the game's screens: the only place for colours, corners, slant and sizes, so
// that a change of style is a change of this file. `kTheme`: the pages, the menu and the dialogue box (theme.h paints
// with it). `kStyle`: the display of a match (match_hud.cpp), whose values are those of `kTheme` unless a match needs
// its own. The four fonts are loaded in one place, pause_menu.cpp (`g_st.fonts`).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <imgui.h>

namespace frontend::look {

constexpr ImU32 rgba(int r, int g, int b, float a = 1.0f) { return IM_COL32(r, g, b, int(a * 255.0f + 0.5f)); }

// Sizes are in units of a 720 lines high window.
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
    ImU32 dark = rgba(8, 18, 46); // ink on a light colour
    ImU32 position[5] = {rgba(120, 140, 180), rgba(255, 181, 46), rgba(79, 208, 106), rgba(58, 176, 255), rgba(255, 98, 112)}; // none, GK, DF, MF, FW
    ImU32 kind[6] = {rgba(120, 140, 180), rgba(58, 176, 255), rgba(79, 208, 106), rgba(255, 98, 112), rgba(255, 181, 46), rgba(190, 150, 255)}; // of a technique
    ImU32 unknown = rgba(90, 108, 150), track = rgba(255, 255, 255, 0.1f), tp_sheet = rgba(110, 224, 130);
    ImU32 field = rgba(5, 12, 34, 0.8f), line = rgba(120, 190, 255); // where one types, its edge and the scroll bar
    ImU32 fresh = rgba(180, 230, 255, 0.75f); // over a player who has just moved
    ImU32 lift = rgba(0, 0, 0, 0.55f), outline = rgba(0, 0, 0, 0.6f), net = rgba(255, 255, 255, 0.16f), post = rgba(228, 236, 250); // around the pitch
    ImU32 shirts[4] = {rgba(255, 211, 77), rgba(42, 110, 220), rgba(220, 230, 250), rgba(200, 70, 60)};
    float round_player = 5;
    float round_dialogue = 14, round_panel = 12, round_line = 10, round_button = 8;
    float lean = 0; // of plates and lines
    float tab_lean = 12; // of the right side of a name's tab
};
inline constexpr Theme kTheme;

struct Two { // from the top (or the outer edge) to the bottom
    ImU32 from, to;
};

// Lengths are pixels of a 1280x720 window.
struct MatchStyle {
    Two panel = {kTheme.panel_top, kTheme.panel_bottom};
    Two plate = {kTheme.plate_top, kTheme.plate_bottom};
    ImU32 edge = kTheme.edge, shadow = kTheme.shadow;
    ImU32 chosen = kTheme.on, chosen_edge = kTheme.on_edge, chosen_ink = kTheme.on_ink, chosen_soft = kTheme.on_soft;
    ImU32 off = kTheme.off, off_ink = kTheme.off_ink, reason = kTheme.less;
    ImU32 title_ink = kTheme.title, ink = kTheme.ink, soft = kTheme.soft, accent = kTheme.accent;
    Two ours = {rgba(20, 52, 140), rgba(12, 30, 92)}, theirs = {rgba(120, 32, 40), rgba(66, 16, 26)};
    ImU32 us_bar = rgba(23, 92, 230), them_bar = rgba(222, 52, 34);
    ImU32 digits = rgba(4, 10, 30);
    Two page = {rgba(10, 24, 62), rgba(5, 11, 30)};
    ImU32 missed = rgba(255, 96, 96);
    ImU32 us_soft = rgba(62, 199, 255); // what was there before, in a gauge
    ImU32 fp = kTheme.fp, tp = kTheme.tp, gauge = kTheme.gauge;
    ImU32 element[5] = {rgba(120, 134, 176), kTheme.element[1], kTheme.element[2], kTheme.element[3], kTheme.element[4]};
    ImU32 lost_ink = rgba(255, 255, 255, 0.55f), lost_soft = rgba(255, 255, 255, 0.75f); // the side that lost a duel
    ImU32 view = rgba(255, 255, 255, 0.55f); // on the map, what the field shows
    ImU32 well = rgba(0, 0, 0, 0.22f);        // behind the icon of an element
    float element_dark = 0.42f; // the far end of a side's colour, a part of it
    ImU32 pitch = rgba(38, 128, 62), pitch_line = rgba(255, 255, 255, 0.75f), us_dot = rgba(255, 211, 30), them_dot = rgba(255, 84, 62);
    float round_panel = kTheme.round_panel, round_plate = kTheme.round_line, round_small = 6;
    float title = 24, name = 17, body = 15, small = 14; // text heights: nothing under 14
    float slant = 14; // how far an oblique edge goes
    float score_w = 580, score_h = 62;
    float map_w = 128, map_h = 186, margin = 18;
    float card_w = 300, card_h = 92;
    Two notice = {rgba(16, 44, 128, 0.97f), rgba(6, 14, 44, 0.97f)}; // from the left
    float notice_h = 186, notice_slant = 46, notice_at = 0.68f; // how far its right end is above, its middle in the window
    float outcome_h = 104;
    float face = 138, bar_h = 34, side_w = 300, band_h = 142, row_h = 58, row_low_h = 52, gap = 6, commands_w = 624;
};
inline constexpr MatchStyle kStyle;

} // namespace frontend::look
