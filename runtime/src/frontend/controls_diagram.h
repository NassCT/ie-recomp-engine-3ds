#pragma once
// Pure geometry layout for the interactive Nintendo 3DS console diagram in Pause Menu > Controls.
// Header-only and SDL/ImGui-free so it can be unit-tested standalone (CLOCKWORK_TESTS_ONLY=ON).

#include "settings.h"

#include <algorithm>
#include <cmath>

namespace frontend::pause_menu {

constexpr float kDiagramMinWidthCss = 500.0f;
constexpr float kDiagramMaxWidthCss = 640.0f;
constexpr float kDiagramCanvasW = 1000.0f;
constexpr float kDiagramCanvasH = 640.0f;

struct DiagramPoint {
    float x = 0.0f;
    float y = 0.0f;
};

struct DiagramRect {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;

    float right() const { return x + w; }
    float bottom() const { return y + h; }
    float cx() const { return x + w * 0.5f; }
    float cy() const { return y + h * 0.5f; }

    bool contains(float px, float py) const {
        return px >= x && px <= right() && py >= y && py <= bottom();
    }
};

inline bool diagram_rects_overlap(const DiagramRect &a, const DiagramRect &b, float eps = 1e-4f) {
    return a.x < b.right() - eps && a.right() > b.x + eps &&
           a.y < b.bottom() - eps && a.bottom() > b.y + eps;
}

enum class DiagramSide : int { Left = 0, Right = 1 };

enum class HotspotKind : int {
    Shoulder = 0,
    CircleDir = 1,
    DpadDir = 2,
    Face = 3,
    SystemPill = 4,
};

struct DiagramCallout {
    int control = 0; // frontend::Control index (0..CONTROL_COUNT-1)
    DiagramSide side = DiagramSide::Left;
    HotspotKind kind = HotspotKind::Face;
    int sub_dir = -1; // 0=Up, 1=Down, 2=Left, 3=Right for CircleDir / DpadDir
    DiagramRect hotspot;
    float hotspot_radius = 0.0f;
    DiagramRect badge;
    DiagramPoint line[6];
    int line_count = 0;
};

struct DiagramLayout {
    bool visible = false;
    float scale = 1.0f;

    DiagramRect stage;
    DiagramRect lid;
    DiagramRect top_bezel;
    DiagramRect top_screen;
    DiagramRect hinge;
    DiagramRect base;
    DiagramRect bottom_bezel;
    DiagramRect bottom_screen;

    DiagramPoint circle_pad_center;
    float circle_pad_well_r = 0.0f;
    float circle_pad_cap_r = 0.0f;

    DiagramPoint dpad_center;
    float dpad_well_r = 0.0f;
    float dpad_arm_len = 0.0f;
    float dpad_arm_half_w = 0.0f;

    DiagramPoint face_center;
    float face_well_r = 0.0f;

    DiagramCallout callouts[CONTROL_COUNT];

    const DiagramCallout *find_callout(int control) const {
        for (int i = 0; i < CONTROL_COUNT; ++i) {
            if (callouts[i].control == control) return &callouts[i];
        }
        return nullptr;
    }
};

// Computes the scaled 3DS console diagram geometry anchored at (origin_x, origin_y).
// Hides cleanly (visible = false) whenever avail_w < kDiagramMinWidthCss * ui_scale.
inline DiagramLayout calc_3ds_diagram_layout(float origin_x, float origin_y, float avail_w, float ui_scale) {
    DiagramLayout out;
    const float u = std::max(0.5f, ui_scale);
    if (avail_w < kDiagramMinWidthCss * u) {
        return out;
    }

    // At most 640 px wide (about 410 px tall) so the console never towers over the binding rows.
    const float stage_w = std::min(avail_w, kDiagramMaxWidthCss * u);
    const float s = stage_w / kDiagramCanvasW;
    const float stage_h = kDiagramCanvasH * s;
    const float ox = origin_x + (avail_w - stage_w) * 0.5f;
    const float oy = origin_y;

    auto pt = [&](float cx, float cy) -> DiagramPoint { return {ox + cx * s, oy + cy * s}; };
    auto rc = [&](float cx, float cy, float cw, float ch) -> DiagramRect {
        return {ox + cx * s, oy + cy * s, cw * s, ch * s};
    };

    out.visible = true;
    out.scale = s;
    out.stage = {ox, oy, stage_w, stage_h};

    // Clamshell lid (5:3 top screen: 310 x 186)
    out.lid = rc(262.0f, 10.0f, 476.0f, 248.0f);
    out.top_bezel = rc(312.0f, 30.0f, 376.0f, 210.0f);
    out.top_screen = rc(345.0f, 42.0f, 310.0f, 186.0f);

    // Hinge bar centered between inner shoulders ZL and ZR so all four shoulders stay unobstructed
    out.hinge = rc(382.0f, 254.0f, 236.0f, 32.0f);

    // Lower half (4:3 bottom touchscreen: 240 x 180), about as deep as the lid like the console
    // itself (the DS games' diagram has two equal halves too)
    out.base = rc(262.0f, 282.0f, 476.0f, 328.0f);
    out.bottom_bezel = rc(366.0f, 316.0f, 268.0f, 238.0f);
    out.bottom_screen = rc(380.0f, 345.0f, 240.0f, 180.0f);

    // Control cluster landmarks
    out.circle_pad_center = pt(314.0f, 366.0f);
    out.circle_pad_well_r = 38.0f * s;
    out.circle_pad_cap_r = 25.0f * s;

    out.dpad_center = pt(314.0f, 524.0f);
    out.dpad_well_r = 42.0f * s;
    out.dpad_arm_len = 38.0f * s;
    out.dpad_arm_half_w = 12.0f * s;

    out.face_center = pt(686.0f, 404.0f);
    out.face_well_r = 48.0f * s;

    struct RawCallout {
        int control;
        DiagramSide side;
        HotspotKind kind;
        int sub_dir;
        float hx, hy, hw, hh, hr;
        float by; // badge top y (badge x=10 left or 782 right, w=208, h=42)
        int line_count;
        float pts[6][2];
    };

    static constexpr float kBadgeW = 208.0f;
    static constexpr float kBadgeH = 42.0f;
    static constexpr float kLeftX = 10.0f;
    static constexpr float kRightX = 782.0f;

    // Ordered left column top-to-bottom (0..9), then right column top-to-bottom (10..17).
    static constexpr RawCallout kDefs[CONTROL_COUNT] = {
        // Left shoulders (peeking above lower half, clear of centered hinge)
        {C_ZL, DiagramSide::Left, HotspotKind::Shoulder, -1,
         326.0f, 264.0f, 48.0f, 20.0f, 7.0f, 165.0f,
         5, {{218.0f, 186.0f}, {252.0f, 186.0f}, {252.0f, 260.0f}, {350.0f, 260.0f}, {350.0f, 264.0f}}},
        {C_L, DiagramSide::Left, HotspotKind::Shoulder, -1,
         268.0f, 264.0f, 52.0f, 20.0f, 8.0f, 215.0f,
         4, {{218.0f, 236.0f}, {242.0f, 236.0f}, {242.0f, 274.0f}, {268.0f, 274.0f}}},

        // Left Circle Pad directions
        {C_CIRCLE_UP, DiagramSide::Left, HotspotKind::CircleDir, 0,
         298.0f, 330.0f, 32.0f, 22.0f, 7.0f, 261.0f,
         3, {{218.0f, 282.0f}, {314.0f, 282.0f}, {314.0f, 330.0f}}},
        {C_CIRCLE_LEFT, DiagramSide::Left, HotspotKind::CircleDir, 2,
         276.0f, 354.0f, 22.0f, 24.0f, 7.0f, 307.0f,
         4, {{218.0f, 328.0f}, {248.0f, 328.0f}, {248.0f, 366.0f}, {276.0f, 366.0f}}},
        {C_CIRCLE_DOWN, DiagramSide::Left, HotspotKind::CircleDir, 1,
         298.0f, 380.0f, 32.0f, 22.0f, 7.0f, 353.0f,
         5, {{218.0f, 374.0f}, {248.0f, 374.0f}, {248.0f, 412.0f}, {314.0f, 412.0f}, {314.0f, 402.0f}}},
        {C_CIRCLE_RIGHT, DiagramSide::Left, HotspotKind::CircleDir, 3,
         330.0f, 354.0f, 22.0f, 24.0f, 7.0f, 399.0f,
         3, {{218.0f, 420.0f}, {341.0f, 420.0f}, {341.0f, 378.0f}}},

        // Left D-Pad directions
        {C_UP, DiagramSide::Left, HotspotKind::DpadDir, 0,
         302.0f, 486.0f, 24.0f, 24.0f, 4.0f, 445.0f,
         4, {{218.0f, 466.0f}, {290.0f, 466.0f}, {290.0f, 498.0f}, {302.0f, 498.0f}}},
        {C_LEFT, DiagramSide::Left, HotspotKind::DpadDir, 2,
         276.0f, 512.0f, 24.0f, 24.0f, 4.0f, 491.0f,
         4, {{218.0f, 512.0f}, {250.0f, 512.0f}, {250.0f, 524.0f}, {276.0f, 524.0f}}},
        {C_DOWN, DiagramSide::Left, HotspotKind::DpadDir, 1,
         302.0f, 538.0f, 24.0f, 24.0f, 4.0f, 537.0f,
         2, {{218.0f, 558.0f}, {302.0f, 558.0f}}},
        {C_RIGHT, DiagramSide::Left, HotspotKind::DpadDir, 3,
         328.0f, 512.0f, 24.0f, 24.0f, 4.0f, 583.0f,
         3, {{218.0f, 604.0f}, {340.0f, 604.0f}, {340.0f, 536.0f}}},

        // Right shoulders (peeking above lower half, clear of centered hinge)
        {C_ZR, DiagramSide::Right, HotspotKind::Shoulder, -1,
         626.0f, 264.0f, 48.0f, 20.0f, 7.0f, 165.0f,
         5, {{782.0f, 186.0f}, {748.0f, 186.0f}, {748.0f, 260.0f}, {650.0f, 260.0f}, {650.0f, 264.0f}}},
        {C_R, DiagramSide::Right, HotspotKind::Shoulder, -1,
         680.0f, 264.0f, 52.0f, 20.0f, 8.0f, 215.0f,
         4, {{782.0f, 236.0f}, {758.0f, 236.0f}, {758.0f, 274.0f}, {732.0f, 274.0f}}},

        // Right face buttons (X, A, B, Y)
        {C_X, DiagramSide::Right, HotspotKind::Face, -1,
         672.0f, 359.0f, 28.0f, 28.0f, 14.0f, 289.0f,
         3, {{782.0f, 310.0f}, {686.0f, 310.0f}, {686.0f, 359.0f}}},
        {C_A, DiagramSide::Right, HotspotKind::Face, -1,
         703.0f, 390.0f, 28.0f, 28.0f, 14.0f, 353.0f,
         4, {{782.0f, 374.0f}, {752.0f, 374.0f}, {752.0f, 404.0f}, {731.0f, 404.0f}}},
        {C_B, DiagramSide::Right, HotspotKind::Face, -1,
         672.0f, 421.0f, 28.0f, 28.0f, 14.0f, 417.0f,
         5, {{782.0f, 438.0f}, {752.0f, 438.0f}, {752.0f, 460.0f}, {686.0f, 460.0f}, {686.0f, 449.0f}}},
        {C_Y, DiagramSide::Right, HotspotKind::Face, -1,
         641.0f, 390.0f, 28.0f, 28.0f, 14.0f, 471.0f,
         3, {{782.0f, 492.0f}, {655.0f, 492.0f}, {655.0f, 418.0f}}},

        // Right system pills (Start, Select) — shifted right for clean etched label clearance from bezel
        {C_START, DiagramSide::Right, HotspotKind::SystemPill, -1,
         686.0f, 514.0f, 34.0f, 18.0f, 9.0f, 533.0f,
         4, {{782.0f, 554.0f}, {752.0f, 554.0f}, {752.0f, 523.0f}, {720.0f, 523.0f}}},
        {C_SELECT, DiagramSide::Right, HotspotKind::SystemPill, -1,
         686.0f, 550.0f, 34.0f, 18.0f, 9.0f, 591.0f,
         4, {{782.0f, 612.0f}, {752.0f, 612.0f}, {752.0f, 559.0f}, {720.0f, 559.0f}}},
    };

    for (int i = 0; i < CONTROL_COUNT; ++i) {
        const RawCallout &def = kDefs[i];
        DiagramCallout &c = out.callouts[i];
        c.control = def.control;
        c.side = def.side;
        c.kind = def.kind;
        c.sub_dir = def.sub_dir;
        c.hotspot = rc(def.hx, def.hy, def.hw, def.hh);
        c.hotspot_radius = def.hr * s;
        c.badge = rc(def.side == DiagramSide::Left ? kLeftX : kRightX, def.by, kBadgeW, kBadgeH);
        c.line_count = def.line_count;
        for (int p = 0; p < def.line_count; ++p) {
            c.line[p] = pt(def.pts[p][0], def.pts[p][1]);
        }
    }

    return out;
}

} // namespace frontend::pause_menu
