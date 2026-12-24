// The drawing is that of the DS games (runtime/ui/ui.cpp there): our own cards, keys and buttons, made
// here into textures at the size the renderer asks (control_raster.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "control_art.h"

#include <SDL3/SDL.h>
#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#include "control_raster.h"
#include "game/button_play_hook.h"
#include "game/control_words.h"
#include "pause_menu_kit.h"
#include "settings.h"
#include "ui/ui_lang.h"
#include "video/picture_labels.h"
#include "video/picture_lines.h"
#include "video/redraw.h"

namespace frontend::control_art {
namespace {

namespace words = game::control_words;
using ui::L;
using words::What;

pause_menu::Kit g_kit;

constexpr ImU32 rgba(int r, int g, int b, float a = 1.0f) { return IM_COL32(r, g, b, int(a * 255.0f + 0.5f)); }
constexpr ImU32 kYellow = rgba(255, 211, 77), kSoft = rgba(219, 232, 255);

// ---- The player's controls ----

constexpr int kControls[words::kButtons] = {C_A, C_B, C_X, C_Y, C_L, C_R, C_START, C_SELECT, -1};
constexpr int kStick[4] = {C_CIRCLE_LEFT, C_CIRCLE_UP, C_CIRCLE_DOWN, C_CIRCLE_RIGHT};
constexpr int kPadDirections[4] = {C_LEFT, C_UP, C_DOWN, C_RIGHT};

int face_of(int code) {
    switch (code) {
    case SDL_GAMEPAD_BUTTON_SOUTH: return 0;
    case SDL_GAMEPAD_BUTTON_EAST: return 1;
    case SDL_GAMEPAD_BUTTON_WEST: return 2;
    case SDL_GAMEPAD_BUTTON_NORTH: return 3;
    default: return -1;
    }
}
int dpad_of(int code) { // up, right, down, left
    switch (code) {
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return 0;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return 1;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return 2;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return 3;
    default: return -1;
    }
}

// A control by its button; MOVE: the four directions.
struct Glyph {
    std::vector<int> codes; // MOVE on a keyboard: left, up, down, right; empty: bound to nothing
    bool move = false, stick = false;
};

Glyph glyph(int button) {
    const Settings &s = settings();
    const std::vector<int> *lists = g_kit.pad ? s.pad_list : s.key_list;
    Glyph g;
    if (button != words::kMove) {
        const std::vector<int> &bound = lists[kControls[button]];
        if (!bound.empty()) g.codes = {bound.front()};
        return g;
    }
    g.move = true;
    // the stick when it is bound, else the D-pad; the circle pad of a gamepad is its left stick by itself
    for (const int *four : {kStick, kPadDirections}) {
        g.codes.clear();
        for (int i = 0; i < 4; i++)
            if (!lists[four[i]].empty()) g.codes.push_back(lists[four[i]].front());
        if (g.codes.size() == 4) break;
    }
    if (g_kit.pad) {
        g.stick = true;
        if (g.codes.size() != 4) g.codes.assign(4, 0);
    } else if (g.codes.size() != 4) {
        g.codes.clear();
    }
    return g;
}

// Its name in a sentence of the game.
std::string word(int button, const char *language) {
    const Glyph g = glyph(button);
    const auto in = [&](const char *en) { return std::string(ui::L_in(language, en)); };
    if (g.codes.empty()) return {};
    if (g.move) {
        if (g_kit.pad) return in("the stick");
        if (g.codes == std::vector<int>{SDL_SCANCODE_LEFT, SDL_SCANCODE_UP, SDL_SCANCODE_DOWN, SDL_SCANCODE_RIGHT}) return in("the arrow keys");
        std::string out;
        for (const int i : {1, 0, 2, 3}) out += (out.empty() ? "" : " ") + key_display_name(g.codes[size_t(i)]); // W A S D
        return out;
    }
    const int code = g.codes[0];
    if (!g_kit.pad) return in(key_display_name(code).c_str());
    if (const int face = face_of(code); face >= 0) {
        static const char *const kNames[3][4] = {{"A", "B", "X", "Y"}, {"×", "○", "□", "△"}, {"B", "A", "Y", "X"}};
        return kNames[g_kit.family][face];
    }
    static const char *const kArrows[] = {"↑", "→", "↓", "←"};
    if (const int way = dpad_of(code); way >= 0) return in("D-pad ") + kArrows[way];
    return pause_menu::kit_pad_label(code);
}

// ---- Drawing: sizes in pixels of the picture ----

float line(const ImFont *font) { return font == g_kit.bold ? 1.2f : 1.495f; }
ImVec2 text_size(ImFont *font, float css, const char *text) { return font->CalcTextSizeA(css * line(font), FLT_MAX, 0, text); }
void text_at(ImDrawList *dl, ImFont *font, float css, ImVec2 at, ImU32 ink, const char *text) {
    dl->AddText(font, css * line(font), at, ink, text);
}

// A sign for the keys whose name is long, in a square of `r` around c. False: write the name.
bool key_sign(ImDrawList *dl, ImVec2 c, float r, int key, ImU32 ink) {
    const float w = std::max(1.0f, r * 0.24f);
    switch (key) {
    case SDL_SCANCODE_RETURN:
    case SDL_SCANCODE_KP_ENTER: {
        if (!dl) return true;
        const ImVec2 p[3] = {{c.x + r * 0.7f, c.y - r * 0.6f}, {c.x + r * 0.7f, c.y + r * 0.2f}, {c.x - r * 0.3f, c.y + r * 0.2f}};
        dl->AddPolyline(p, 3, ink, 0, w);
        dl->AddTriangleFilled({c.x - r * 0.8f, c.y + r * 0.2f}, {c.x - r * 0.2f, c.y - r * 0.3f}, {c.x - r * 0.2f, c.y + r * 0.7f}, ink);
        return true;
    }
    case SDL_SCANCODE_SPACE: {
        if (!dl) return true;
        const ImVec2 p[4] = {{c.x - r * 0.75f, c.y}, {c.x - r * 0.75f, c.y + r * 0.45f}, {c.x + r * 0.75f, c.y + r * 0.45f}, {c.x + r * 0.75f, c.y}};
        dl->AddPolyline(p, 4, ink, 0, w);
        return true;
    }
    case SDL_SCANCODE_LSHIFT:
    case SDL_SCANCODE_RSHIFT: {
        if (!dl) return true;
        const ImVec2 p[7] = {{c.x, c.y - r * 0.8f}, {c.x + r * 0.8f, c.y}, {c.x + r * 0.35f, c.y}, {c.x + r * 0.35f, c.y + r * 0.7f},
                             {c.x - r * 0.35f, c.y + r * 0.7f}, {c.x - r * 0.35f, c.y}, {c.x - r * 0.8f, c.y}};
        dl->AddPolyline(p, 7, ink, ImDrawFlags_Closed, w * 0.8f);
        return true;
    }
    case SDL_SCANCODE_BACKSPACE:
        if (!dl) return true;
        dl->AddLine({c.x - r * 0.4f, c.y}, {c.x + r * 0.8f, c.y}, ink, w);
        dl->AddTriangleFilled({c.x - r * 0.85f, c.y}, {c.x - r * 0.25f, c.y - r * 0.5f}, {c.x - r * 0.25f, c.y + r * 0.5f}, ink);
        return true;
    default: return false;
    }
}

std::string label(int code) { return g_kit.pad ? pause_menu::kit_pad_label(code) : std::string(L(pause_menu::kit_key_label(code).c_str())); }

// A key, or a shoulder button, filling a box: its name made smaller until it fits.
void control_box(ImDrawList *dl, ImVec2 lo, ImVec2 hi, int code) {
    const float h = hi.y - lo.y, t = std::max(1.0f, h * 0.07f);
    dl->AddRectFilled(lo, hi, g_kit.pad ? rgba(17, 24, 46) : rgba(22, 36, 74), h * 0.22f);
    dl->AddRect(lo, hi, g_kit.pad ? rgba(255, 255, 255, 0.45f) : rgba(140, 175, 240), h * 0.22f, 0, t);
    const ImVec2 c((lo.x + hi.x) / 2, (lo.y + hi.y) / 2);
    if (!g_kit.pad && key_sign(dl, c, h * 0.36f, code, IM_COL32_WHITE)) return;
    const std::string text = label(code);
    ImFont *font = text.find("\xE2\x86") != std::string::npos ? g_kit.label : g_kit.bold;
    const ImVec2 unit = text_size(font, 10, text.c_str());
    const float css = 10 * std::min(h * 0.92f / std::max(1.0f, unit.y), (hi.x - lo.x - 4 * t) / std::max(1.0f, unit.x));
    const ImVec2 ts = text_size(font, css, text.c_str());
    text_at(dl, font, css, {c.x - ts.x / 2, c.y - ts.y / 2}, IM_COL32_WHITE, text.c_str());
}

void face_glyph(ImDrawList *dl, ImVec2 c, float r, int face) {
    const bool nintendo = g_kit.family == 2;
    dl->AddCircleFilled(c, r, nintendo ? rgba(42, 47, 61) : rgba(17, 24, 46), 32);
    dl->AddCircle(c, r * 0.96f, rgba(255, 255, 255, 0.3f), 32, std::max(1.0f, r * 0.11f));
    if (g_kit.family == 1) {
        const float w = std::max(1.2f, r * 0.19f), a = r * 0.38f;
        if (face == 0) {
            dl->AddLine({c.x - a, c.y - a}, {c.x + a, c.y + a}, rgba(143, 178, 255), w);
            dl->AddLine({c.x + a, c.y - a}, {c.x - a, c.y + a}, rgba(143, 178, 255), w);
        } else if (face == 1) {
            dl->AddCircle(c, r * 0.44f, rgba(255, 107, 107), 24, w);
        } else if (face == 2) {
            dl->AddRect({c.x - a, c.y - a}, {c.x + a, c.y + a}, rgba(242, 143, 208), 1, 0, w);
        } else {
            dl->AddTriangle({c.x, c.y - r * 0.46f}, {c.x + r * 0.48f, c.y + r * 0.36f}, {c.x - r * 0.48f, c.y + r * 0.36f}, rgba(79, 209, 165), w);
        }
        return;
    }
    static const char *const kXbox[] = {"A", "B", "X", "Y"}, *const kNintendo[] = {"B", "A", "Y", "X"};
    static constexpr ImU32 kColours[] = {rgba(95, 211, 95), rgba(255, 90, 90), rgba(79, 163, 255), rgba(255, 204, 51)};
    const char *letter = nintendo ? kNintendo[face] : kXbox[face];
    const float css = r * 1.24f;
    const ImVec2 ts = text_size(g_kit.heavy, css, letter);
    text_at(dl, g_kit.heavy, css, {c.x - ts.x / 2, c.y - ts.y / 2}, nintendo ? IM_COL32_WHITE : kColours[face], letter);
}

void dpad_glyph(ImDrawList *dl, ImVec2 c, float r, int way) {
    const float k = r / 11;
    const auto p = [&](float x, float y) { return ImVec2(c.x + x * k, c.y + y * k); };
    const ImVec2 cross[12] = {p(-3, -9.5f), p(3, -9.5f), p(3, -3), p(9.5f, -3), p(9.5f, 3), p(3, 3),
                              p(3, 9.5f), p(-3, 9.5f), p(-3, 3), p(-9.5f, 3), p(-9.5f, -3), p(-3, -3)};
    dl->AddConcavePolyFilled(cross, 12, rgba(17, 24, 46));
    dl->AddPolyline(cross, 12, rgba(255, 255, 255, 0.4f), ImDrawFlags_Closed, std::max(1.0f, k * 1.1f));
    for (int i = 0; i < 4; i++) {
        const float s = std::sin(float(i) * 1.5708f), o = std::cos(float(i) * 1.5708f);
        const auto turned = [&](float x, float y) { return p(x * o - y * s, x * s + y * o); };
        if (way < 0 || way == i) dl->AddTriangleFilled(turned(0, -7.6f), turned(2.4f, -4.4f), turned(-2.4f, -4.4f), IM_COL32_WHITE);
    }
}

void stick_glyph(ImDrawList *dl, ImVec2 c, float r) {
    dl->AddCircleFilled(c, r, rgba(17, 24, 46), 32);
    dl->AddCircle(c, r * 0.96f, rgba(255, 255, 255, 0.45f), 32, std::max(1.0f, r * 0.1f));
    const float a = r * 0.82f, b = r * 0.6f, d = r * 0.18f;
    dl->AddTriangleFilled({c.x, c.y - a}, {c.x + d, c.y - b}, {c.x - d, c.y - b}, IM_COL32_WHITE);
    dl->AddTriangleFilled({c.x, c.y + a}, {c.x - d, c.y + b}, {c.x + d, c.y + b}, IM_COL32_WHITE);
    dl->AddTriangleFilled({c.x - a, c.y}, {c.x - b, c.y - d}, {c.x - b, c.y + d}, IM_COL32_WHITE);
    dl->AddTriangleFilled({c.x + a, c.y}, {c.x + b, c.y + d}, {c.x + b, c.y - d}, IM_COL32_WHITE);
    dl->AddCircleFilled(c, r * 0.42f, rgba(70, 90, 140), 28);
    dl->AddCircle(c, r * 0.42f, rgba(255, 255, 255, 0.6f), 28, std::max(1.0f, r * 0.07f));
}

// The width of a control `h` high, and drawing it from x on the line cy.
float control_width(const Glyph &g, float h) {
    if (g.codes.empty()) return h;
    if (g.move) return g_kit.pad ? h : 4 * h + 3 * h * 0.12f;
    if (g_kit.pad && (face_of(g.codes[0]) >= 0 || dpad_of(g.codes[0]) >= 0)) return h;
    if (!g_kit.pad && key_sign(nullptr, {}, 0, g.codes[0], 0)) return h * 1.5f;
    const ImVec2 unit = text_size(g_kit.bold, 10, label(g.codes[0]).c_str());
    return std::max(h, unit.x * h * 0.75f / std::max(1.0f, unit.y) + h * 0.5f);
}

void draw_control(ImDrawList *dl, float x, float cy, float h, const Glyph &g) {
    if (g.codes.empty()) return;
    if (g.move && g_kit.pad) {
        stick_glyph(dl, {x + h / 2, cy}, h / 2);
    } else if (g.move) {
        // Left to right: up, left, down, right (W A S D), or the four arrows in the same order.
        static constexpr int kOrder[4] = {1, 0, 2, 3};
        for (int i = 0; i < 4; i++) {
            const float left = x + float(i) * h * 1.12f;
            control_box(dl, {left, cy - h / 2}, {left + h, cy + h / 2}, g.codes[size_t(kOrder[i])]);
        }
    } else if (const int face = g_kit.pad ? face_of(g.codes[0]) : -1; face >= 0) {
        face_glyph(dl, {x + h / 2, cy}, h / 2, face);
    } else if (const int way = g_kit.pad ? dpad_of(g.codes[0]) : -1; way >= 0) {
        dpad_glyph(dl, {x + h / 2, cy}, h / 2, way);
    } else {
        control_box(dl, {x, cy - h / 2}, {x + control_width(g, h), cy + h / 2}, g.codes[0]);
    }
}

int button_of(const std::string &name) {
    static constexpr const char *kNames[words::kButtons] = {"A", "B", "X", "Y", "L", "R", "START", "SELECT", "MOVE"};
    for (int i = 0; i < words::kButtons; i++)
        if (name == kNames[i]) return i;
    return words::kA;
}

// A sentence with its controls, in rows `w` wide from (x, y); measured only without `dl`. Its height.
float control_text(ImDrawList *dl, float x, float y, float w, float css, float row, const char *text, ImU32 ink, float *widest = nullptr) {
    struct Piece {
        std::string word;
        Glyph glyph;
        bool control = false, space = false; // a space before it
        float width = 0;
    };
    std::vector<Piece> pieces;
    const float glyph_h = row * 0.82f, blank = text_size(g_kit.label, css, "n").x * 0.55f;
    bool space = false;
    // Japanese has no spaces: a row may be cut before any of its characters but these.
    static constexpr const char *kNeverFirst[] = {"、", "。", "！", "ー", "ッ", "ャ", "ュ", "ョ", "っ", "ゃ", "ゅ", "ょ"};
    const auto never_first = [&](const char *at) {
        return std::any_of(std::begin(kNeverFirst), std::end(kNeverFirst), [&](const char *c) { return std::strncmp(at, c, 3) == 0; });
    };
    for (const char *p = text; *p;) {
        if (*p == ' ') {
            space = true, p++;
            continue;
        }
        Piece piece;
        piece.space = space;
        space = false;
        const char *end = *p == '{' ? std::strchr(p, '}') : nullptr;
        if (end) {
            piece.control = true;
            piece.glyph = glyph(button_of(std::string(p + 1, end)));
            piece.width = control_width(piece.glyph, glyph_h);
            p = end + 1;
        } else {
            const char *from = p;
            if (uint8_t(*p) >= 0xE3 && uint8_t(*p) <= 0xE9) {
                p += 3;
                while (never_first(p)) p += 3;
            } else {
                while (*p && *p != ' ' && *p != '{' && !(uint8_t(*p) >= 0xE3 && uint8_t(*p) <= 0xE9)) p++;
                if (p == from) p++;
            }
            piece.word.assign(from, p);
            piece.width = text_size(g_kit.label, css, piece.word.c_str()).x;
        }
        pieces.push_back(std::move(piece));
    }
    float pen = 0;
    int rows = 1;
    for (size_t i = 0; i < pieces.size(); i++) {
        const float gap = pieces[i].space && pen > 0 ? blank : 0;
        float need = pieces[i].width; // a mark glued to a control ("{A}.") goes with it
        if (i + 1 < pieces.size() && !pieces[i + 1].space && pieces[i + 1].word.size() <= 3) need += pieces[i + 1].width;
        // French puts a space before these: they stay on the row of their word
        const bool mark = pieces[i].word == "!" || pieces[i].word == "?" || pieces[i].word == ":";
        if (pen > 0 && !mark && pen + gap + need > w && (pieces[i].space || pieces[i].control || pieces[i].word.size() >= 3)) pen = 0, rows++;
        else pen += gap;
        if (dl) {
            const float cy = y + (float(rows) - 0.5f) * row;
            if (pieces[i].control) {
                draw_control(dl, x + pen, cy, glyph_h, pieces[i].glyph);
            } else {
                const ImVec2 ts = text_size(g_kit.label, css, pieces[i].word.c_str());
                text_at(dl, g_kit.label, css, {x + pen, cy - ts.y / 2}, ink, pieces[i].word.c_str());
            }
        }
        pen += pieces[i].width;
        if (widest) *widest = std::max(*widest, pen);
    }
    return float(rows) * row;
}

// ---- The cards ----

struct Card {
    const char *title;
    std::vector<int> shown;  // the controls drawn large
    const char *lines[2];    // sentences with {A}, {MOVE}..., nullptr for none
    bool burst = false;      // red, as the game's burning phase
};

// What each card says: true for the buttons (docs/BUTTON-PLAY.md).
Card card_of(What what) {
    using namespace words;
    switch (what) {
    case What::Move:
        return {L("Moving"), {kMove}, {L("Run with {MOVE}: a yellow arrow marks the player you control."),
                                       L("Hold {Y} and use {MOVE} to look around the pitch.")}};
    case What::Pass:
        return {L("Pass"), {kMove, kA}, {L("Hold {MOVE} towards a teammate and press {A}."),
                                         L("Without a direction, the ball goes to the best placed one.")}};
    case What::PassAndGo:
        return {L("Tip!"), {kMove, kA}, {L("Keep running with {MOVE} and pass with {A} to keep the ball moving."), nullptr}};
    case What::Plan:
        return {L("One step ahead"), {kMove, kA}, {L("The match waits while you choose with {MOVE} and {A}: take your time."),
                                                   L("At a time-out, hold {R} and use {MOVE} to place a teammate.")}};
    case What::Shoot: return {L("Shot"), {kB}, {L("Close to the goal, shoot with {B}!"), nullptr}};
    case What::Force:
        return {L("Dribble"), {kMove, kA}, {L("An opponent sticks to you? Turn away with {MOVE} or pass with {A}."), nullptr}};
    case What::Sprint:
        return {L("Sprint"), {kA}, {L("When a pass with {A} lands a little too far, your player runs to get it."), nullptr}};
    case What::Special:
        return {L("Special techniques"), {kX}, {L("In a duel, {X} opens the techniques: choose with {MOVE}, then {A}."), L("They use up TP.")}};
    case What::TimeOut:
        return {L("Time-out"), {kSelect}, {L("{SELECT} stops the match so you can give orders."),
                                           L("Hold {R} and use {MOVE} to move a player, {X} for the next one.")}};
    case What::RunSetting:
        return {L("Settings"), {kB}, {L("Hold {B} to run, or choose to run all the time."), L("This is set in the menu ({X}): System, then Settings.")}};
    case What::Names: return {L("Tip!"), {kStart}, {L("{START} changes what the match shows about the players."), nullptr}};
    case What::Walk: return {L("Walking"), {kMove}, {L("Walk with {MOVE}."), nullptr}};
    case What::Run: return {L("Running"), {kMove, kB}, {L("Hold {B} at the same time to run."), nullptr}};
    case What::Talk:
        return {L("Talk and examine"), {kA}, {L("Walk up to someone and press {A} to talk."),
                                              L("{A} also examines some of the things around you.")}};
    case What::LongShot:
        return {L("The T sign"), {kB}, {L("When the T shows, {B} shoots from anywhere on the pitch."), L("Techniques with the T sign are made for it.")}};
    case What::Burst:
        return {L("Burning phase"), {kL, kR}, {L("Hold {L} or {R} to start the burning phase!"), L("Only once a match!")}, true};
    default: return {"", {}, {"", nullptr}};
    }
}

// The DS's screen, 256 x 192, in a box: from o, s pixels each.
struct Place {
    ImVec2 o;
    float s;
    ImVec2 at(float x, float y) const { return {o.x + x * s, o.y + y * s}; }
};

// The menus' navy, a pitch and a ball in thin lines.
void card_ground(ImDrawList *dl, ImVec2 lo, ImVec2 hi, const Place &p, bool burst) {
    const ImU32 top = burst ? rgba(96, 16, 26) : rgba(14, 38, 98), bottom = burst ? rgba(40, 6, 14) : rgba(5, 13, 40);
    dl->AddRectFilledMultiColor(lo, hi, top, top, bottom, bottom);
    const ImU32 ink = burst ? rgba(255, 150, 110, 0.20f) : rgba(120, 190, 255, 0.20f);
    const float t = std::max(1.0f, p.s);
    dl->AddLine(p.at(-10, 192), p.at(70, 62), ink, t); // seen from behind the goal
    dl->AddLine(p.at(266, 192), p.at(186, 62), ink, t);
    dl->AddLine(p.at(70, 62), p.at(186, 62), ink, t);
    dl->AddLine(p.at(36, 118), p.at(220, 118), ink, t);
    dl->AddEllipse(p.at(128, 118), {38 * p.s, 17 * p.s}, ink, 0, 40, t);
    dl->AddLine(p.at(98, 62), p.at(92, 76), ink, t);
    dl->AddLine(p.at(158, 62), p.at(164, 76), ink, t);
    dl->AddLine(p.at(92, 76), p.at(164, 76), ink, t);
}

void card_ball(ImDrawList *dl, ImVec2 c, float r) {
    dl->AddCircleFilled(c, r, rgba(240, 246, 255), 36);
    const auto on = [&](float angle, float d) { return ImVec2(c.x + std::cos(angle) * d * r, c.y + std::sin(angle) * d * r); };
    ImVec2 five[5];
    for (int i = 0; i < 5; i++) five[i] = on(-1.5708f + float(i) * 1.2566f, 0.36f);
    dl->AddConvexPolyFilled(five, 5, rgba(18, 34, 82));
    const float t = std::max(1.0f, r * 0.09f);
    for (int i = 0; i < 5; i++) {
        const float a = -1.5708f + float(i) * 1.2566f;
        dl->AddLine(five[i], on(a, 0.72f), rgba(18, 34, 82), t);
        dl->AddTriangleFilled(on(a - 0.34f, 0.94f), on(a, 0.70f), on(a + 0.34f, 0.94f), rgba(18, 34, 82));
    }
    dl->AddCircle(c, r, rgba(18, 34, 82), 36, t);
}

void card_title(ImDrawList *dl, const Place &p, const char *title, int page, int pages, bool burst) {
    const float s = p.s;
    const ImU32 left = burst ? rgba(190, 34, 34) : rgba(24, 78, 210), right = burst ? rgba(232, 84, 40) : rgba(42, 139, 255);
    dl->AddRectFilledMultiColor(p.at(0, 0), p.at(256, 30), left, right, right, left);
    dl->AddRectFilled(p.at(0, 30), p.at(256, 32), kYellow);
    char number[16] = "";
    if (pages > 0) std::snprintf(number, sizeof number, "%d/%d", page, pages);
    const ImVec2 ns = text_size(g_kit.heavy, 12 * s, number);
    const float room = pages > 0 ? 236 * s - ns.x : 244 * s;
    const float css = 17 * s * std::min(1.0f, room / std::max(1.0f, text_size(g_kit.heavy, 17 * s, title).x));
    const ImVec2 ts = text_size(g_kit.heavy, css, title);
    const float x = pages > 0 ? std::min((256 * s - ts.x) / 2, room + 4 * s - ts.x) : (256 * s - ts.x) / 2;
    const ImVec2 at(p.o.x + std::max(6 * s, x), p.o.y + 15 * s - ts.y / 2);
    text_at(dl, g_kit.heavy, css, {at.x + s, at.y + s}, rgba(5, 13, 40, 0.7f), title);
    text_at(dl, g_kit.heavy, css, at, IM_COL32_WHITE, title);
    if (pages > 0) text_at(dl, g_kit.heavy, 12 * s, {p.o.x + 248 * s - ns.x, p.o.y + 15 * s - ns.y / 2}, kSoft, number);
}

// "Match time!": what each of the player's controls does, instead of "Get your stylus ready!".
void announce_card(ImDrawList *dl, const Place &p) {
    const float s = p.s;
    card_ball(dl, p.at(222, 60), 20 * s);
    card_title(dl, p, L("Match time!"), 0, 0, false);
    const struct {
        int button;
        const char *text;
    } rows[] = {{words::kMove, L("Run")}, {words::kA, L("Pass, go for the ball")}, {words::kB, L("Shoot")},
                {words::kX, L("Next player, techniques")}, {words::kSelect, L("Time-out")}, {words::kL, L("Hold: burning phase")}};
    const float h = 15 * s, x = p.o.x + 12 * s;
    float column = 0;
    for (const auto &r : rows) column = std::max(column, control_width(glyph(r.button), h));
    for (int i = 0; i < 6; i++) {
        const Glyph g = glyph(rows[i].button);
        const float cy = p.o.y + 47 * s + float(i) * 20.5f * s;
        draw_control(dl, x + (column - control_width(g, h)) / 2, cy, h, g);
        const float room = p.o.x + (i <= 1 ? 196 : 250) * s - x - column - 9 * s;
        const float css = 12.5f * s * std::min(1.0f, room / std::max(1.0f, text_size(g_kit.label, 12.5f * s, rows[i].text).x));
        text_at(dl, g_kit.label, css, {x + column + 9 * s, cy - text_size(g_kit.label, css, rows[i].text).y / 2}, IM_COL32_WHITE, rows[i].text);
    }
    control_text(dl, x, p.o.y + 170 * s, 160 * s, 12 * s, 17 * s, L("{A} to continue"), kYellow);
}

void lesson_card(ImDrawList *dl, const Place &p, const Card &card, int page, int pages) {
    const float s = p.s;
    card_title(dl, p, card.title, page, pages, card.burst);
    const float h = 34 * s, gap = 12 * s;
    float width = -gap;
    for (const int b : card.shown) width += control_width(glyph(b), h) + gap;
    const float k = std::min(1.0f, 232 * s / width);
    if (!card.lines[1] && width < 140 * s) card_ball(dl, p.at(224, 60), 15 * s);
    float x = p.o.x + (256 * s - width * k) / 2;
    for (const int b : card.shown) {
        const Glyph g = glyph(b);
        draw_control(dl, x, p.o.y + 60 * s, h * k, g);
        x += (control_width(g, h) + gap) * k;
    }
    // The sentences in a panel below, smaller when a language needs more rows.
    constexpr float kTop = 86, kBottom = 186;
    for (float css = 13; css >= 8; css -= 0.5f) {
        const float row = css * 1.42f * s, w = 224 * s;
        const float h1 = control_text(nullptr, 0, 0, w, css * s, row, card.lines[0], 0);
        const float h2 = card.lines[1] ? control_text(nullptr, 0, 0, w, css * s, row, card.lines[1], 0) + 5 * s : 0;
        if (h1 + h2 > (kBottom - kTop - 12) * s && css > 8) continue;
        const float top = p.o.y + (kTop + kBottom) / 2 * s - (h1 + h2) / 2;
        dl->AddRectFilled({p.o.x + 8 * s, top - 7 * s}, {p.o.x + 248 * s, top + h1 + h2 + 7 * s}, rgba(4, 12, 38, 0.72f), 5 * s);
        control_text(dl, p.o.x + 16 * s, top, w, css * s, row, card.lines[0], IM_COL32_WHITE);
        if (h2 > 0) control_text(dl, p.o.x + 16 * s, top + h1 + 5 * s, w, css * s, row, card.lines[1], kSoft);
        break;
    }
}

// A message of the game that names the console: over the pitch on a dark strip, else on its own ground.
void note(ImDrawList *dl, ImVec2 lo, ImVec2 hi, float px, What what) {
    const char *text = "";
    bool strip = false, yellow = false;
    float largest = 11.5f;
    switch (what) {
    case What::Kick: text = L("Aim with {MOVE}, {A} sends the ball"), strip = true; break;
    case What::CancelPass: text = L("{B} cancels the pass"), strip = true; break;
    case What::Loading: text = L("Loading…"), largest = 14; break;
    case What::Saving: text = L("Saving… Do not close the game."), largest = 14; break;
    case What::RunButton: text = L("With {B}:"), yellow = true; break;
    default: return;
    }
    if (strip) dl->AddRectFilled(lo, hi, rgba(8, 18, 50, 0.92f), 4 * px);
    const float room = hi.x - lo.x - 8 * px;
    for (float css = largest; css >= 6; css -= 0.5f) {
        const float row = css * 1.42f * px;
        float widest = 0;
        const float height = control_text(nullptr, 0, 0, room, css * px, row, text, 0, &widest);
        if (css > 6 && (height > hi.y - lo.y + 2 * px || widest > room || (strip && height > row * 1.5f))) continue;
        control_text(dl, (lo.x + hi.x - widest) / 2, (lo.y + hi.y - height) / 2, room, css * px, row, text, yellow ? kYellow : IM_COL32_WHITE);
        break;
    }
}

void letter(ImDrawList *dl, ImVec2 lo, ImVec2 hi, float px, What what, bool pale) {
    const Glyph g = glyph(int(what) - int(What::A) + words::kA);
    if (g.codes.empty()) return;
    const bool tab = what == What::L || what == What::R;
    const float r = (hi.x - lo.x) / 2;
    if (tab) { // over the letter, on the tab's own ground
        lo = {lo.x - 1.5f * px, lo.y - 1.5f * px}, hi = {hi.x + 1.5f * px, hi.y + 1.5f * px};
        control_box(dl, lo, hi, g.codes[0]);
    } else if (const int face = g_kit.pad ? face_of(g.codes[0]) : -1; face >= 0) {
        face_glyph(dl, {(lo.x + hi.x) / 2, (lo.y + hi.y) / 2}, r * 1.04f, face);
    } else if (const int way = g_kit.pad ? dpad_of(g.codes[0]) : -1; way >= 0) {
        dl->AddCircleFilled({(lo.x + hi.x) / 2, (lo.y + hi.y) / 2}, r * 1.04f, rgba(40, 52, 92), 32);
        dpad_glyph(dl, {(lo.x + hi.x) / 2, (lo.y + hi.y) / 2}, r, way);
    } else {
        control_box(dl, lo, hi, g.codes[0]);
    }
    if (pale) dl->AddRectFilled(lo, hi, rgba(214, 231, 247, 0.5f), tab ? 2 * px : r * 0.5f);
}

// ---- A texture with the player's controls ----

// Each pixel of the original as a square of `scale`: they stay sharp, as the game draws them; or drawn again.
words::Image enlarged(const words::Request &r) {
    words::Image out{r.w * r.scale, r.h * r.scale, r.scale, {}};
    const bool texts = (r.style == words::Style::Texts || r.style == words::Style::Smooth) && r.scale > 1;
    const picture_lines::Sheet *lines = texts ? picture_lines::find(r.hash) : nullptr;
    const auto labels = texts && !lines ? picture_labels::find(r.hash) : std::span<const picture_labels::Line>{};
    const std::vector<uint8_t> from = labels.empty() ? r.original : picture_labels::without(labels, r.original, int(r.w), int(r.h));
    const auto write_lines = [&] {
        if (lines) picture_lines::write(*lines, r.original.data(), out.rgba.data(), int(r.w), int(r.h), int(r.scale));
        else if (!labels.empty()) picture_labels::write(labels, r.original.data(), out.rgba.data(), int(r.w), int(r.h), int(r.scale));
    };
    if (r.style >= words::Style::Smooth && r.scale > 1) {
        out.rgba = redraw::enlarge(from.data(), r.w, r.h, int(r.scale));
        write_lines();
        return out;
    }
    out.rgba.resize(size_t(out.w) * out.h * 4);
    const size_t row = size_t(out.w) * 4;
    for (uint32_t y = 0; y < r.h; y++) {
        uint8_t *to = &out.rgba[size_t(y) * r.scale * row];
        for (uint32_t x = 0; x < out.w; x++) std::memcpy(to + x * 4, &from[(size_t(y) * r.w + x / r.scale) * 4], 4);
        for (uint32_t k = 1; k < r.scale; k++) std::memcpy(to + k * row, to, row);
    }
    write_lines();
    return out;
}

// The game's words gone from a message: nothing, or what is on its left ("Settings").
void erase(words::Image &im, const words::Spot &s) {
    const uint32_t k = im.scale;
    for (uint32_t y = s.y * k; y < std::min<uint32_t>(uint32_t(s.y + s.h) * k, im.h); y++) {
        uint8_t *row = &im.rgba[size_t(y) * im.w * 4];
        const uint8_t none[4] = {}, *with = s.what == What::RunButton && s.x > 0 ? row + size_t(s.x - 1) * k * 4 : none;
        for (uint32_t x = s.x * k; x < std::min<uint32_t>(uint32_t(s.x + s.w) * k, im.w); x++) std::memcpy(row + x * 4, with, 4);
    }
}

bool atlas(control_raster::Atlas &out) {
    const ImTextureData *t = ImGui::GetIO().Fonts->TexData;
    if (!t || !t->Pixels) return false;
    out = {t->Pixels, t->Width, t->Height, t->BytesPerPixel};
    return true;
}

bool compose(const words::Request &r, words::Image &im) {
    im = enlarged(r);
    const float k = float(r.scale);
    const auto spots = words::spots(r.hash);
    for (const words::Spot &s : spots)
        if (s.what >= What::Kick && !words::is_card(s.what)) erase(im, s);
    ImDrawList dl(control_raster::draw_list_data());
    // A letter drawn for the first time may give the fonts a larger texture: drawn again, on that one.
    for (int turn = 0; turn < 3; turn++) {
        const int before = ImGui::GetIO().Fonts->TexData ? ImGui::GetIO().Fonts->TexData->UniqueID : -1;
        dl._ResetForNewFrame();
        dl.Flags = ImDrawListFlags_AntiAliasedLines | ImDrawListFlags_AntiAliasedFill;
        dl.PushTexture(ImGui::GetIO().Fonts->TexRef);
        dl.PushClipRect({0, 0}, {float(im.w), float(im.h)});
        for (const words::Spot &s : spots) {
            const ImVec2 lo(float(s.x) * k, float(s.y) * k), hi(float(s.x + s.w) * k, float(s.y + s.h) * k);
            if (words::is_card(s.what)) {
                dl.PushClipRect(lo, hi, true);
                const Place p{lo, (hi.x - lo.x) / 256};
                const Card card = card_of(s.what);
                card_ground(&dl, lo, hi, p, card.burst);
                if (s.what == What::Announce) announce_card(&dl, p);
                else lesson_card(&dl, p, card, s.page, s.pages);
                dl.PopClipRect();
            } else if (s.what >= What::Kick) {
                note(&dl, lo, hi, k, s.what);
            } else {
                // the games' menus draw a button they turn off in a paler blue
                const uint8_t *ring = &r.original[(size_t(s.y) * r.w + s.x + s.w / 2u) * 4];
                letter(&dl, lo, hi, k, s.what, s.what <= What::Y && ring[0] == 90 && ring[1] == 107);
            }
        }
        dl.PopClipRect();
        dl.PopTexture();
        if (ImGui::GetIO().Fonts->TexData && ImGui::GetIO().Fonts->TexData->UniqueID == before) break;
    }
    control_raster::Atlas fonts{};
    if (!atlas(fonts)) return false;
    control_raster::draw({im.rgba.data(), int(im.w), int(im.h)}, fonts, dl);
    return true;
}

} // namespace

void update() {
    g_kit = pause_menu::kit();
    if (!g_kit.bold) return; // no menu, no fonts
    std::array<words::Words, words::kLanguages> names;
    static constexpr const char *kCodes[words::kLanguages] = {"en", "fr", "de", "es", "it"}; // words::Language
    for (size_t l = 0; l < names.size(); l++)
        for (int b = 0; b < words::kButtons; b++) names[l][size_t(b)] = word(b, kCodes[l]);
    // The pictures also change with the menus' language and the gamepad's letters.
    const std::string look = std::string(ui::language_code()) + (g_kit.pad ? char('0' + g_kit.family) : 'k');
    words::set_words(!g_kit.stylus && game::button_play::playing(), names, look);
    for (const words::Request &r : words::take_requests()) {
        words::Image im;
        if (compose(r, im)) words::finish(r, std::move(im));
    }
}

} // namespace frontend::control_art
