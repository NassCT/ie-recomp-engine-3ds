// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "match_hud.h"

#include "game/cartridge_names.h"
#include "ie3_save.h"
#include "ui/ui_lang.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cfloat>
#include <cstdio>
#include <string>

namespace frontend::match_hud {
namespace {

using game::match_view::Choice;
using game::match_view::Command;
using game::match_view::Extra;
using game::match_view::Face;
using game::match_view::Match;
using game::match_view::Next;
using game::match_view::Notice;
using game::match_view::Player;
using game::match_view::Refusal;
using game::match_view::Restart;
using game::match_view::Stage;

constexpr ImU32 rgba(int r, int g, int b, float a = 1.0f) { return IM_COL32(r, g, b, int(a * 255.0f + 0.5f)); }
struct Two { // from the top (or the outer edge) to the bottom
    ImU32 from, to;
};

// The whole look. Lengths are pixels of a 1280x720 window.
constexpr struct {
    Two panel = {rgba(12, 28, 72, 0.95f), rgba(6, 14, 40, 0.97f)};
    Two plate = {rgba(21, 44, 105), rgba(10, 24, 62)};
    ImU32 edge = rgba(120, 190, 255, 0.30f), shadow = rgba(0, 0, 0, 0.40f);
    ImU32 chosen = rgba(255, 211, 77), chosen_ink = rgba(10, 26, 66), chosen_soft = rgba(77, 58, 0);
    ImU32 off = rgba(10, 18, 48), off_ink = rgba(116, 134, 179), reason = rgba(255, 156, 146);
    ImU32 ink = rgba(234, 241, 255), soft = rgba(159, 180, 220), accent = rgba(255, 211, 77);
    Two ours = {rgba(20, 52, 140), rgba(12, 30, 92)}, theirs = {rgba(120, 32, 40), rgba(66, 16, 26)};
    ImU32 us_bar = rgba(23, 92, 230), them_bar = rgba(222, 52, 34);
    ImU32 digits = rgba(4, 10, 30);
    Two page = {rgba(10, 24, 62), rgba(5, 11, 30)};
    ImU32 missed = rgba(255, 96, 96);
    ImU32 us_soft = rgba(62, 199, 255); // what was there before, in a gauge
    ImU32 fp = rgba(255, 210, 30), tp = rgba(61, 220, 106), gauge = rgba(255, 255, 255, 0.20f);
    ImU32 element[5] = {rgba(120, 134, 176), rgba(30, 167, 236), rgba(47, 174, 75), rgba(241, 81, 44), rgba(217, 146, 42)};
    float element_dark = 0.42f; // the far end of a side's colour, a part of it
    ImU32 pitch = rgba(38, 128, 62), pitch_line = rgba(255, 255, 255, 0.75f), us_dot = rgba(255, 211, 30), them_dot = rgba(255, 84, 62);
    float round_panel = 12, round_plate = 10, round_small = 6;
    float title = 24, name = 17, body = 15, small = 14; // text heights: nothing under 14
    float slant = 14; // how far an oblique edge goes
    float score_w = 580, score_h = 62;
    float map_w = 128, map_h = 186, margin = 18;
    float card_w = 300, card_h = 92;
    Two notice = {rgba(16, 44, 128, 0.97f), rgba(6, 14, 44, 0.97f)}; // from the left
    float notice_h = 186, notice_slant = 46, notice_at = 0.68f; // how far its right end is above, its middle in the window
    float outcome_h = 104;
    float face = 138, bar_h = 34, side_w = 300, band_h = 142, row_h = 58, row_low_h = 52, gap = 6, commands_w = 624;
} kStyle;

const char *const kElementIcon[5] = {"", "wind", "wood", "fire", "earth"};
int element_of(int e) { return e >= 1 && e <= 4 ? e : 0; }
// wind beats earth, earth beats fire, fire beats wood, wood beats wind
bool beats(int a, int b) { return (a == 1 && b == 4) || (a == 4 && b == 3) || (a == 3 && b == 2) || (a == 2 && b == 1); }

ImU32 darker(ImU32 c, float k) {
    const auto part = [&](int shift) { return ImU32(float((c >> shift) & 0xFF) * k) << shift; };
    return (c & IM_COL32_A_MASK) | part(IM_COL32_R_SHIFT) | part(IM_COL32_G_SHIFT) | part(IM_COL32_B_SHIFT);
}

// The drawing of one frame: the pen and the size of a design pixel.
struct Draw {
    const Pen &pen;
    float u;
    ImDrawList *dl = pen.list;

    float px(ImFont *f, float css) const { return css * u * (f == pen.heavy || f == pen.label ? 1.495f : 1.2f); }
    float width(ImFont *f, float css, const char *t) const { return f->CalcTextSizeA(px(f, css), FLT_MAX, 0, t).x; }
    // One line, its middle at cy, smaller when the room is short. `at`: 0 from x, 0.5 in the middle of the room, 1 at its end.
    float text(ImFont *f, float css, float x, float cy, ImU32 col, const char *t, float room, float at = 0) const {
        if (!t || !*t || room <= 0) return 0;
        const float full = width(f, css, t);
        const float k = full > room ? std::max(0.6f, room / full) : 1.0f, size = px(f, css * k), w = std::min(full * k, room);
        const ImVec4 clip(x - 2 * u, cy - size, x + room + 2 * u, cy + size);
        dl->AddText(f, size, ImVec2(std::floor(x + (room - w) * at), std::floor(cy - size / 2)), col, t, nullptr, 0, &clip);
        return w;
    }
    void shade(int first, ImVec2 from, ImVec2 to, Two c) const {
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, from, to, c.from, c.to);
    }
    void box(const Box &b, Two c, float round, ImU32 edge = 0, float thick = 1) const {
        const ImVec2 lo(b.x, b.y), hi(b.x + b.w, b.y + b.h);
        const int first = dl->VtxBuffer.Size;
        dl->AddRectFilled(lo, hi, c.from, round * u);
        shade(first, lo, ImVec2(lo.x, hi.y), c);
        if (edge) dl->AddRect(lo, hi, edge, round * u, 0, thick * u);
    }
    // Four corners, clockwise from the top left; the colours go along x or y.
    void shape(ImVec2 a, ImVec2 b, ImVec2 c, ImVec2 d, Two col, bool along_x) const {
        const ImVec2 p[4] = {a, b, c, d};
        const int first = dl->VtxBuffer.Size;
        dl->AddConvexPolyFilled(p, 4, col.from);
        shade(first, a, along_x ? ImVec2(b.x, a.y) : ImVec2(a.x, d.y), col);
    }
    void icon(const char *name, float x, float y, float size, ImU32 main, ImU32 cut) const {
        if (pen.icon && name && *name) pen.icon(name, x, y, size, main, cut);
    }
    void gauge(float x, float cy, float w, const char *what, int now, int most, ImU32 col) const {
        char number[12];
        std::snprintf(number, sizeof number, "%d", now);
        const float label = 34 * u, digits = 40 * u, h = 8 * u;
        text(pen.label, kStyle.small, x, cy, kStyle.ink, what, label - 4 * u);
        const ImVec2 lo(x + label, cy - h / 2), hi(x + w - digits, cy + h / 2);
        dl->AddRectFilled(lo, hi, kStyle.gauge, h / 2);
        if (now > 0 && most > 0) {
            const float part = std::clamp(float(now) / float(most), 0.0f, 1.0f);
            dl->AddRectFilled(lo, ImVec2(std::min(hi.x, std::max(lo.x + h, lo.x + (hi.x - lo.x) * part)), hi.y), col, h / 2);
        }
        text(pen.label, kStyle.body, hi.x + 6 * u, cy, kStyle.ink, number, digits - 6 * u);
    }
    void gauges(float x, float cy, float w, const Player &p) const {
        gauge(x, cy, w, ui::L("FP"), p.fp, p.fp_max, kStyle.fp);
        gauge(x, cy + 24 * u, w, ui::L("TP"), p.tp, p.tp_max, kStyle.tp);
    }
};

std::string decoded(const std::string &bytes) {
    return ie3_save::decode_ie3_text(reinterpret_cast<const uint8_t *>(bytes.data()), bytes.size());
}
const Player *player(const Match &m, int id) { return id >= 0 && id < game::match_view::kPlayers ? &m.player[id] : nullptr; }

std::string team_name(const Match &m, int t) {
    std::string name = game::cartridge_names::team(m.team_number[t]);
    return name.empty() ? decoded(m.team[t]) : name;
}

void draw_score(const Draw &d, const Plan &p, const Match &m) {
    const auto &s = kStyle;
    const Box &b = p.score;
    const float u = d.u, digits = 46 * u, clock = 84 * u, slant = s.slant * u, y1 = b.y + b.h;
    const float half = b.w / 2, cx = b.x + half;
    d.dl->AddRectFilled(ImVec2(b.x + slant, b.y), ImVec2(b.x + b.w - slant, y1 + 5 * u), s.shadow, 8 * u);
    const float in = clock / 2 + digits;
    d.shape({b.x, b.y}, {cx - in, b.y}, {cx - in, y1}, {b.x + slant, y1}, s.ours, false);
    d.shape({cx + in, b.y}, {b.x + b.w, b.y}, {b.x + b.w - slant, y1}, {cx + in, y1}, s.theirs, false);
    d.dl->AddRectFilled({cx - in, b.y}, {cx + in, y1}, s.digits);
    d.box({cx - clock / 2, b.y, clock, b.h}, s.panel, 0);
    for (int t = 0; t < 2; t++) {
        const std::string name = team_name(m, t);
        const float room = half - in - 2 * slant - 6 * u, x = t ? cx + in + slant : cx - in - slant - room;
        d.text(d.pen.heavy, 19, x, b.y + b.h / 2, s.ink, name.c_str(), room, 0.5f);
        char score[8];
        std::snprintf(score, sizeof score, "%d", m.score[t]);
        d.text(d.pen.heavy, 32, t ? cx + clock / 2 : cx - in, b.y + b.h / 2, IM_COL32_WHITE, score, digits, 0.5f);
    }
    char time[16];
    std::snprintf(time, sizeof time, "%02d:%02d", m.seconds / 60, m.seconds % 60);
    const float half_y = m.mini ? 0 : 9 * u; // the match of four has one half
    d.text(d.pen.heavy, 20, cx - clock / 2, b.y + b.h / 2 - half_y, s.ink, time, clock, 0.5f);
    if (m.mini) return;
    const char *part = m.half == 1 ? ui::L("1st half") : m.half == 2 ? ui::L("2nd half") : m.half < 5 ? ui::L("Extra time") : ui::L("Penalties");
    d.text(d.pen.label, 13, cx - clock / 2 + 3 * u, b.y + b.h / 2 + 15 * u, s.soft, part, clock - 6 * u, 0.5f);
}

void draw_map(const Draw &d, const Plan &p, const Scene &scene) {
    const auto &s = kStyle;
    const Match &m = scene.match;
    int on = 0;
    for (const Player &one : m.player) on += one.on ? 1 : 0;
    // The lines of the two pitches, in world units (docs/IE3-MATCH.md): eleven a side, or four.
    const Box pitch = on > 10 ? Box{100, 45, 420, 675} : Box{125, 25, 275, 350};
    const Box &b = p.map;
    const float u = d.u, pad = 9 * u;
    d.box(b, s.panel, s.round_panel, s.edge);
    const float k = std::min((b.w - 2 * pad) / pitch.w, (b.h - 2 * pad) / pitch.h);
    const float w = pitch.w * k, h = pitch.h * k, x0 = b.x + (b.w - w) / 2, y0 = b.y + (b.h - h) / 2;
    const ImVec2 lo(x0, y0), hi(x0 + w, y0 + h);
    d.dl->AddRectFilled(lo, hi, s.pitch, 3 * u);
    d.dl->AddRect(lo, hi, s.pitch_line, 3 * u, 0, u);
    d.dl->AddLine({lo.x, (lo.y + hi.y) / 2}, {hi.x, (lo.y + hi.y) / 2}, s.pitch_line, u);
    d.dl->AddCircle({(lo.x + hi.x) / 2, (lo.y + hi.y) / 2}, w * 0.14f, s.pitch_line, 0, u);
    for (const float y : {lo.y, hi.y - h * 0.13f}) d.dl->AddRect({lo.x + w * 0.27f, y}, {hi.x - w * 0.27f, y + h * 0.13f}, s.pitch_line, 0, 0, u);
    const auto at = [&](float x, float z) {
        return ImVec2(std::clamp(x0 + (x - pitch.x) * k, lo.x, hi.x), std::clamp(y0 + (z - pitch.y) * k, lo.y, hi.y));
    };
    if (scene.view_w > 0) {
        constexpr float kHalf = 128, view_h = 192; // the game's own 320x240 pixels, 1.25 for one unit
        const float middle = m.view_x + kHalf;
        const ImVec2 a = at(middle - scene.view_w / 2, m.view_z), c = at(middle + scene.view_w / 2, m.view_z + view_h);
        if (c.x > a.x && c.y > a.y) d.dl->AddRect(a, c, rgba(255, 255, 255, 0.55f), 2 * u, 0, u);
    }
    for (int pass = 0; pass < 2; pass++) // ours over theirs
        for (int i = 0; i < game::match_view::kPlayers; i++) {
            const bool ours = i < game::match_view::kPlayers / 2;
            if (!m.player[i].on || ours != (pass == 1)) continue;
            const ImVec2 c = at(m.player[i].x, m.player[i].z);
            const bool big = i == scene.mover;
            d.dl->AddCircleFilled(c, (big ? 5.5f : 4) * u, big ? IM_COL32_WHITE : s.digits);
            d.dl->AddCircleFilled(c, (big ? 4 : 3) * u, ours ? s.us_dot : s.them_dot);
        }
    const ImVec2 ball = at(m.ball_x, m.ball_z);
    d.dl->AddCircleFilled(ball, 2.6f * u, s.digits);
    d.dl->AddCircleFilled(ball, 1.9f * u, IM_COL32_WHITE);
}

// The element of a player at the foot of the portrait.
void draw_element(const Draw &d, int e, float x, float y, float r) {
    const ImU32 col = kStyle.element[e];
    d.dl->AddCircleFilled({x, y}, r, col);
    d.dl->AddCircle({x, y}, r, IM_COL32_WHITE, 0, 1.5f * d.u);
    d.icon(kElementIcon[e], x, y, r * 1.35f, IM_COL32_WHITE, col);
}

void draw_card(const Draw &d, const Plan &p, const Player &who) {
    const auto &s = kStyle;
    const Box &b = p.card;
    const float u = d.u, square = 72 * u, x = b.x + 10 * u + square + 12 * u, room = b.x + b.w - 14 * u - x;
    const int e = element_of(who.element);
    d.box(b, s.panel, s.round_panel, s.edge);
    const Box at = {b.x + 10 * u, b.y + (b.h - square) / 2, square, square};
    d.box(at, {s.element[e], darker(s.element[e], s.element_dark)}, s.round_plate);
    if (d.pen.face && d.pen.face(who, at.x, at.y, square)) draw_element(d, e, at.x + square - 6 * u, at.y + square - 6 * u, 11 * u);
    else d.icon(kElementIcon[e], at.x + square / 2, at.y + square / 2, square * 0.68f, IM_COL32_WHITE, s.element[e]);
    d.text(d.pen.heavy, 20, x, b.y + 21 * u, s.ink, decoded(who.name).c_str(), room);
    d.gauges(x, b.y + 48 * u, room, who);
}

void draw_side(const Draw &d, const Box &b, const Player &who, bool rival) {
    const auto &s = kStyle;
    const float u = d.u, slant = 22 * u;
    const ImU32 col = s.element[element_of(who.element)], far = darker(col, s.element_dark);
    if (rival) d.shape({b.x, b.y}, {b.x + b.w, b.y}, {b.x + b.w, b.y + b.h}, {b.x + slant, b.y + b.h}, {far, col}, true);
    else d.shape({b.x, b.y}, {b.x + b.w, b.y}, {b.x + b.w - slant, b.y + b.h}, {b.x, b.y + b.h}, {col, far}, true);
    // The portrait stands on the lower edge of the window with the element at its foot; without it, the element alone.
    const float side = std::min(s.face * u, b.h - 4 * u), cy = b.y + b.h / 2, out = 10 * u; // the picture's own margin
    const float fx = rival ? b.x + b.w - side + out : b.x - out;
    const float taken = side - out;
    if (d.pen.face && d.pen.face(who, fx, b.y + b.h - side, side)) {
        const float r = 15 * u, ex = rival ? b.x + b.w - r - 8 * u : b.x + r + 8 * u, ey = b.y + b.h - r - 8 * u;
        draw_element(d, element_of(who.element), ex, ey, r);
    } else {
        const float disc = std::min(84 * u, b.h - 30 * u), ix = rival ? b.x + b.w - taken / 2 : b.x + taken / 2;
        d.dl->AddCircleFilled({ix, cy}, disc / 2, rgba(0, 0, 0, 0.22f));
        d.icon(kElementIcon[element_of(who.element)], ix, cy, disc * 0.66f, IM_COL32_WHITE, col);
    }
    const float x = rival ? b.x + slant + 12 * u : b.x + taken + 8 * u;
    const float room = (rival ? b.x + b.w - taken - 8 * u : b.x + b.w - slant - 8 * u) - x;
    d.text(d.pen.heavy, s.title, x, cy - 30 * u, IM_COL32_WHITE, decoded(who.name).c_str(), room);
    d.gauges(x, cy + 6 * u, room, who);
}

const char *title_of(const Choice &c) {
    switch (c.face) {
        case Face::Duel: return c.defending ? ui::L("Take the ball!") : ui::L("Get past the rival!");
        case Face::Shot: return c.defending ? ui::L("Save the shot!") : ui::L("Shoot!");
        default: return c.defending ? ui::L("Block the shot!") : ui::L("Send the shot on!");
    }
}

// The totals of the two sides when the game shows them, else what is to be done; the elements in the middle.
void draw_bar(const Draw &d, const Plan &p, const Match &m) {
    const auto &s = kStyle;
    const Choice &c = m.choice;
    const Box &b = p.bar;
    const float u = d.u, cy = b.y + b.h / 2, slant = 6 * u;
    if (c.form[0] >= 0 && c.form[1] >= 0) {
        const float all = float(std::max(1, c.form[0] + c.form[1]));
        const float cut = b.x + b.w * std::clamp(float(c.form[0]) / all, 0.2f, 0.8f);
        d.dl->AddRectFilled({b.x, b.y}, {cut, b.y + b.h}, s.us_bar);
        d.dl->AddRectFilled({cut, b.y}, {b.x + b.w, b.y + b.h}, s.them_bar);
        d.shape({cut + slant - 3 * u, b.y}, {cut + slant + 3 * u, b.y}, {cut - slant + 3 * u, b.y + b.h}, {cut - slant - 3 * u, b.y + b.h},
                {IM_COL32_WHITE, IM_COL32_WHITE}, false);
        for (int t = 0; t < 2; t++) {
            char total[8];
            std::snprintf(total, sizeof total, "%d", c.form[t]);
            const float room = 60 * u, x = t ? b.x + b.w - 40 * u - room : b.x + 40 * u;
            d.text(d.pen.heavy, 22, x, cy, IM_COL32_WHITE, total, room, t ? 1.0f : 0.0f);
            if (c.form[t] > c.form[1 - t]) {
                const float word = 110 * u;
                d.text(d.pen.label, s.body, t ? x - word + 24 * u : x + 36 * u, cy, IM_COL32_WHITE, ui::L("Advantage"), word, t ? 1.0f : 0.0f);
            }
        }
    } else {
        d.box(b, s.plate, 0);
    }
    const Player *us = player(m, c.us), *them = player(m, c.them);
    const int a = us ? element_of(us->element) : 0, e = them ? element_of(them->element) : 0;
    char words[96] = {};
    int left = 0, right = 0;
    if (a && a == e) {
        std::snprintf(words, sizeof words, "%s", ui::L("Same element")), left = right = a;
    } else if (beats(a, e) || beats(e, a)) {
        left = a, right = e;
        std::snprintf(words, sizeof words, ui::L("%s has the stronger element"), decoded(beats(a, e) ? us->name : them->name).c_str());
    }
    const char *title = title_of(c);
    const float title_w = d.width(d.pen.heavy, 18, title), words_w = words[0] ? d.width(d.pen.label, s.small, words) : 0;
    const float h = 30 * u, mark = left ? 24 * u : 0, pad = 16 * u, space = words[0] ? 18 * u : 0;
    const float w = std::min(p.bar.w * 0.62f, title_w + space + words_w + 2 * mark + 2 * pad);
    const Box pill = {b.x + (b.w - w) / 2, b.y - h / 2 - 2 * u, w, h};
    d.box(pill, {s.digits, s.digits}, 15, s.edge);
    const float py = pill.y + h / 2;
    float x = pill.x + pad;
    x += d.text(d.pen.heavy, 18, x, py, s.accent, title, w - 2 * pad) + space;
    if (!words[0]) return;
    d.icon(kElementIcon[left], x + 8 * u, py, 18 * u, s.element[left], s.digits);
    const float room = pill.x + w - pad - mark - x - mark;
    d.text(d.pen.label, s.small, x + mark, py, s.ink, words, room, 0.5f);
    d.icon(kElementIcon[right], pill.x + w - pad - 8 * u, py, 18 * u, s.element[right], s.digits);
}

// How the game writes how far a technique has evolved: L2 to L5, +1 and +2, V2 and V3.
std::string stage_mark(const Command &c) {
    if (c.stage < 2 || !c.series) return {};
    return c.series + std::to_string(c.series == '+' ? c.stage - 1 : c.stage);
}

void draw_command(const Draw &d, const Box &b, const Command &c, const Player *us, bool chosen) {
    const auto &s = kStyle;
    const float u = d.u, square = 44 * u;
    const bool can = c.refusal == Refusal::None;
    const int e = c.technique() ? element_of(c.element) : 0;
    const Two plate = chosen ? Two{s.chosen, s.chosen} : can ? s.plate : Two{s.off, s.off};
    if (chosen) d.dl->AddRectFilled({b.x - 3 * u, b.y - 3 * u}, {b.x + b.w + 3 * u, b.y + b.h + 3 * u}, IM_COL32_WHITE, (s.round_plate + 3) * u);
    d.box(b, plate, s.round_plate, chosen ? 0 : s.edge);
    const ImU32 own = can ? s.element[e] : darker(s.element[e], 0.6f);
    d.dl->AddRectFilled({b.x, b.y}, {b.x + square, b.y + b.h}, own, s.round_plate * u, ImDrawFlags_RoundCornersLeft);
    static const char *const kPlain[9] = {"", "speed", "shield", "boot", "glove", "speed", "shield", "boot", "glove"};
    const bool let_go = c.extra == Extra::LetGo, plain = c.extra != Extra::None;
    d.icon(plain ? (let_go ? "" : "swap") : e ? kElementIcon[e] : kPlain[c.kind >= 0 && c.kind <= 8 ? c.kind : 0], b.x + square / 2, b.y + b.h / 2, 26 * u, IM_COL32_WHITE, own);
    if (let_go) {
        const float cx = b.x + square / 2, cy = b.y + b.h / 2, r = 7 * u;
        d.dl->AddLine({cx - r, cy - r}, {cx + r, cy + r}, IM_COL32_WHITE, 3 * u);
        d.dl->AddLine({cx - r, cy + r}, {cx + r, cy - r}, IM_COL32_WHITE, 3 * u);
    }
    std::string name = plain ? ui::L(let_go ? "Cancel" : "Switch player") : game::cartridge_names::command(c.id);
    if (const std::string mark = stage_mark(c); !mark.empty()) name += " " + mark;
    const float x = b.x + square + 10 * u, button = chosen || let_go ? 34 * u : 0, room = b.x + b.w - 10 * u - button - x;
    const ImU32 ink = chosen ? s.chosen_ink : can ? s.ink : s.off_ink, soft = chosen ? s.chosen_soft : can ? s.soft : s.reason;
    d.text(d.pen.heavy, s.name, x, b.y + b.h * (plain ? 0.5f : 0.32f), ink, name.c_str(), room);
    if (d.pen.take_button && (chosen || let_go)) d.pen.take_button(b.x + b.w - 22 * u, b.y + b.h / 2, 24 * u, let_go);
    if (plain) return;
    char line[96];
    const int tp = us ? us->tp : 0;
    switch (c.refusal) {
        case Refusal::Energy: std::snprintf(line, sizeof line, ui::L("%d TP (%d missing)"), c.cost, std::max(1, c.cost - tp)); break;
        case Refusal::Partners: std::snprintf(line, sizeof line, "%s", ui::L("Partners not available")); break;
        case Refusal::Keeper: std::snprintf(line, sizeof line, "%s", ui::L("Keeper in the box")); break;
        case Refusal::NotNow: std::snprintf(line, sizeof line, "%s", ui::L("Not possible now")); break;
        default:
            if (c.cost > 0) std::snprintf(line, sizeof line, ui::L("%d TP"), c.cost);
            else std::snprintf(line, sizeof line, "%s", ui::L("Free"));
    }
    d.text(d.pen.text, s.body, x, b.y + b.h * 0.72f, soft, line, room);
}

// One of the game's buttons, drawn on its own touch area so a click is still the game's.
void draw_button(const Draw &d, const Box &b, const char *words, bool chosen) {
    const auto &s = kStyle;
    const float u = d.u;
    if (chosen) d.dl->AddRectFilled({b.x - 3 * u, b.y - 3 * u}, {b.x + b.w + 3 * u, b.y + b.h + 3 * u}, IM_COL32_WHITE, (s.round_plate + 3) * u);
    d.box(b, chosen ? Two{s.chosen, s.chosen} : s.plate, s.round_plate, chosen ? 0 : s.edge);
    const float key = chosen && d.pen.take_button ? 40 * u : 0, pad = 16 * u;
    d.text(d.pen.heavy, s.title, b.x + pad, b.y + b.h / 2, chosen ? s.chosen_ink : s.ink, words, b.w - 2 * pad - key, key > 0 ? 0 : 0.5f);
    if (key > 0) d.pen.take_button(b.x + b.w - pad - 12 * u, b.y + b.h / 2, 26 * u, false);
}

Box on_window(const Box &touch, const game::button_play::Area &a) {
    const float k = touch.w / 320, ky = touch.h / 240, in = 3 * k;
    return {touch.x + float(a.x0) * k + in, touch.y + float(a.y0) * ky + in, float(a.x1 + 1 - a.x0) * k - 2 * in,
            float(a.y1 + 1 - a.y0) * ky - 2 * in};
}

void draw_buttons(const Draw &d, const Scene &scene) {
    const Match &m = scene.match;
    if (scene.touch.w <= 0) return;
    for (const auto &a : m.buttons) {
        const bool go = a.id == game::match_view::kButtonGo;
        const char *words = a.id == game::match_view::kButtonRun ? ui::L("Run away") : !go ? ui::L("Menu") : m.stage == Stage::Placement ? (m.kick_off ? ui::L("Kick off") : ui::L("Continue")) : m.stage == Stage::TimeOut ? ui::L("Resume") : ui::L("Continue");
        Box b = on_window(scene.touch, a);
        if (const float tall = 64 * d.u; b.h > tall) b.y += (b.h - tall) / 2, b.h = tall;
        draw_button(d, b, words, m.stage == Stage::Stats || m.button == a.id);
    }
}

// What this match asks for to be won, in gold on its own line.
void draw_aim(const Draw &d, const Box &b, const std::string &aim) {
    const auto &s = kStyle;
    const float u = d.u, label = std::min(b.w * 0.4f, d.width(d.pen.label, s.body, ui::L("To win")) + 28 * u);
    d.box(b, {s.digits, s.digits}, s.round_plate, s.accent);
    d.text(d.pen.label, s.body, b.x + 14 * u, b.y + b.h / 2, s.accent, ui::L("To win"), label - 14 * u);
    d.text(d.pen.text, 20, b.x + label, b.y + b.h / 2, IM_COL32_WHITE, decoded(aim).c_str(), b.w - label - 14 * u, 0.5f);
}

// A title and what it means, under the score.
void draw_title(const Draw &d, const Plan &p, const std::string &aim, const char *title, const char *words) {
    const auto &s = kStyle;
    const float u = d.u, w = std::min(p.score.w * 0.94f, std::max(d.width(d.pen.heavy, 28, title), d.width(d.pen.text, 18, words)) + 48 * u);
    const Box b = {p.score.x + (p.score.w - w) / 2, p.score.y + p.score.h + 14 * u, w, 78 * u};
    d.box(b, s.panel, s.round_panel, s.edge);
    d.text(d.pen.heavy, 28, b.x + 18 * u, b.y + 27 * u, IM_COL32_WHITE, title, b.w - 36 * u, 0.5f);
    d.text(d.pen.text, 18, b.x + 18 * u, b.y + 56 * u, s.soft, words, b.w - 36 * u, 0.5f);
    if (aim.empty()) return;
    const float wide = p.score.w * 0.94f;
    draw_aim(d, {p.score.x + (p.score.w - wide) / 2, b.y + b.h + 8 * u, wide, 38 * u}, aim);
}

void draw_face(const Draw &d, const Box &at, const Player &who) {
    const auto &s = kStyle;
    const int e = element_of(who.element);
    d.box(at, {s.element[e], darker(s.element[e], s.element_dark)}, s.round_small);
    if (!d.pen.face || !d.pen.face(who, at.x, at.y, at.w))
        d.icon(kElementIcon[e], at.x + at.w / 2, at.y + at.h / 2, at.w * 0.66f, IM_COL32_WHITE, s.element[e]);
}

// The game goes on with a tap anywhere, so a click on this one too.
void draw_tap(const Draw &d, float middle, float y) {
    const float u = d.u, w = 210 * u;
    draw_button(d, {middle - w / 2, y, w, 56 * u}, ui::L("Continue"), true);
}

// Who leaves on the left, who comes in on the right, one pair a line.
void draw_changes(const Draw &d, const Match &m, float w, float h) {
    const auto &s = kStyle;
    const float u = d.u, row = 76 * u, head = 92 * u, wide = 620 * u, tall = head + row * float(m.changes.size()) + 84 * u;
    const Box b = {(w - wide) / 2, (h - tall) / 2, wide, tall};
    d.box(b, s.panel, s.round_panel, s.edge);
    d.text(d.pen.heavy, 30, b.x + 20 * u, b.y + 30 * u, s.accent, ui::L("Substitution"), wide - 40 * u, 0.5f);
    d.text(d.pen.heavy, s.name, b.x + 20 * u, b.y + 64 * u, s.ink, team_name(m, 1).c_str(), wide - 40 * u, 0.5f);
    float y = b.y + head;
    for (const auto &c : m.changes) {
        const float middle = 44 * u, side = (wide - 32 * u - middle) / 2;
        for (int i = 0; i < 2; i++) {
            const Player *who = player(m, i ? c.in : c.out);
            if (!who) continue;
            const Box at = {b.x + 16 * u + (i ? side + middle : 0), y, side, row - 10 * u};
            d.box(at, i ? s.plate : Two{s.off, s.off}, s.round_plate, s.edge);
            const float square = at.h - 10 * u;
            draw_face(d, {at.x + 5 * u, at.y + 5 * u, square, square}, *who);
            char number[8];
            std::snprintf(number, sizeof number, "%d", who->shirt);
            const float x = at.x + square + 16 * u;
            d.text(d.pen.heavy, s.title, x, at.y + at.h / 2, i ? s.accent : s.off_ink, number, 36 * u);
            d.text(d.pen.heavy, s.title, x + 42 * u, at.y + at.h / 2, i ? s.ink : s.off_ink, decoded(who->name).c_str(), at.x + at.w - x - 52 * u);
        }
        const float cx = b.x + wide / 2, cy = y + (row - 10 * u) / 2, r = 9 * u;
        d.dl->AddTriangleFilled({cx - r, cy - r}, {cx + r, cy}, {cx - r, cy + r}, s.accent);
        y += row;
    }
    if (m.tap) draw_tap(d, b.x + wide / 2, b.y + tall - 70 * u);
}

// Who comes to play a match of four: over the game's own portraits, which are left out.
void draw_challenge(const Draw &d, const Plan &p, const Match &m, float w, float h) {
    const auto &s = kStyle;
    const float u = d.u, wide = std::min(1000 * u, w - 32 * u), tall = (m.aim.empty() ? 330 : 390) * u, pad = 24 * u, gap = 14 * u;
    const Box b = {(w - wide) / 2, std::min(h - tall, std::max((h - tall) / 2, p.score.y + p.score.h + 10 * u)), wide, tall};
    d.box(b, s.page, s.round_panel, s.edge);
    d.text(d.pen.heavy, 40, b.x + pad, b.y + 42 * u, s.accent, ui::L("Challenge"), wide - 2 * pad, 0.5f);
    d.text(d.pen.heavy, 24, b.x + pad, b.y + 84 * u, IM_COL32_WHITE, team_name(m, 1).c_str(), wide - 2 * pad, 0.5f);
    const float each = (wide - 2 * pad - 3 * gap) / 4, row = float(m.rivals.size()) * (each + gap) - gap;
    for (size_t i = 0; i < m.rivals.size(); i++) {
        const Player *who = player(m, m.rivals[i].player);
        if (!who) continue;
        const Box at = {b.x + (wide - row) / 2 + float(i) * (each + gap), b.y + 114 * u, each, 192 * u};
        d.box(at, s.plate, s.round_plate, s.edge);
        const float face = std::min(136 * u, each - 16 * u);
        draw_face(d, {at.x + (each - face) / 2, at.y + 10 * u, face, face}, *who);
        d.text(d.pen.heavy, s.name, at.x + 8 * u, at.y + 168 * u, s.ink, decoded(who->name).c_str(), each - 16 * u, 0.5f);
        if (!m.rivals[i].fresh) continue;
        const float tag = std::min(each - 8 * u, d.width(d.pen.label, s.body, ui::L("New face")) + 16 * u);
        d.dl->AddRectFilled({at.x, at.y}, {at.x + tag, at.y + 26 * u}, s.accent, s.round_small * u);
        d.text(d.pen.label, s.body, at.x + 8 * u, at.y + 13 * u, s.chosen_ink, ui::L("New face"), tag - 16 * u, 0.5f);
    }
    if (!m.aim.empty()) draw_aim(d, {b.x + pad, b.y + 324 * u, wide - 2 * pad, 44 * u}, m.aim);
}

const char *placement_title(Restart r) {
    switch (r) {
        case Restart::FreeKick:
        case Restart::FreeKickFar: return ui::L("Free kick");
        case Restart::Penalty: return ui::L("Penalty kick");
        case Restart::ThrowIn: return ui::L("Throw-in");
        case Restart::GoalKick: return ui::L("Goal kick");
        case Restart::Corner: return ui::L("Corner kick");
        default: return ui::L("Place your players");
    }
}

// The word of a band and the line under it, which may be empty.
const char *notice_title(Notice n) {
    switch (n) {
        case Notice::HalfTime: return ui::L("Half-time");
        case Notice::FullTime: return ui::L("End of normal time");
        case Notice::ExtraHalfTime: return ui::L("Half-time of extra time");
        case Notice::Penalties: return ui::L("Penalties");
        case Notice::End: return ui::L("Full time");
        case Notice::ChallengeWon: return ui::L("Challenge won!");
        case Notice::ChallengeLost: return ui::L("Challenge lost");
        default: return ui::L("GOAL!");
    }
}

// A band across the window: the word, then the score between the two teams; for a goal, who scored and when.
void draw_notice(const Draw &d, const Match &m, float w, float h) {
    const auto &s = kStyle;
    const auto &goal = m.celebration;
    const float u = d.u, tall = s.notice_h * u, rise = s.notice_slant * u, mid = h * s.notice_at, edge = 5 * u;
    const float left = mid - tall / 2 + rise / 2, right = left - rise; // the top edge at both ends
    d.shape({0, left}, {w, right}, {w, right + tall}, {0, left + tall}, {s.notice.to, s.notice.to}, true);
    d.shape({0, left}, {w * 0.42f, left - rise * 0.42f}, {w * 0.42f, left - rise * 0.42f + tall}, {0, left + tall}, s.notice, true);
    for (const float y : {0.0f, tall - edge})
        d.shape({0, left + y}, {w, right + y}, {w, right + y + edge}, {0, left + y + edge}, {s.accent, s.accent}, true);
    const auto line = [&](float x, float part) { return left - rise * x / w + tall * part; }; // follows the slant

    const float pad = std::min(60 * u, w * 0.05f), chip = std::min(200 * u, w * 0.16f), digits = 66 * u, dash = 30 * u;
    const float score_w = 2 * (chip + digits) + dash, sx = w - pad - score_w, cy = line(sx + score_w / 2, 0.5f);
    for (int t = 0; t < 2; t++) {
        const Box b = {t ? sx + score_w - chip : sx, cy - 27 * u, chip, 54 * u};
        d.box(b, t ? s.theirs : s.ours, s.round_small, s.edge);
        d.text(d.pen.heavy, 18, b.x + 10 * u, b.y + b.h / 2, s.ink, team_name(m, t).c_str(), chip - 20 * u, 0.5f);
        const bool before = m.notice == Notice::Goal && !goal.counted && goal.team == t;
        char score[12];
        std::snprintf(score, sizeof score, "%d", std::max(0, m.score[t] - (before ? 1 : 0)));
        d.text(d.pen.heavy, 52, t ? sx + chip + digits + dash : sx + chip, cy, IM_COL32_WHITE, score, digits, 0.5f);
    }
    d.text(d.pen.heavy, 40, sx + chip + digits, cy, s.soft, "-", dash, 0.5f);

    float x = pad;
    std::string under;
    if (m.notice == Notice::Goal) {
        const Player *who = goal.counted ? player(m, goal.player) : nullptr;
        under = who ? decoded(who->name) : goal.team < 0 ? ui::L("Penalties") : team_name(m, goal.team);
        if (who) {
            const float side = tall - 2 * edge - 24 * u;
            draw_face(d, {x, line(x + side / 2, 0.5f) - side / 2, side, side}, *who);
            x += side + 26 * u;
        }
        if (goal.counted && goal.team >= 0 && !m.mini) {
            char time[32];
            std::snprintf(time, sizeof time, "   %02d:%02d", m.seconds / 60, m.seconds % 60);
            under += time;
        }
    } else if (m.mini) {
        under = decoded(m.aim);
    }
    const float room = sx - x - 44 * u, tilt = line(x, 0.5f);
    const char *title = notice_title(m.notice);
    const float size = 62 * std::min(1.0f, room / std::max(1.0f, d.width(d.pen.heavy, 62, title))); // whole, whatever the interface's size
    d.text(d.pen.heavy, size, x, under.empty() ? tilt : tilt - 22 * u, s.accent, title, room + 1);
    if (!under.empty()) d.text(d.pen.label, 24, x + 4 * u, tilt + 42 * u, s.ink, under.c_str(), room);
}

// The two totals of a duel over its film, in the colours of the two sides, at the foot of the window.
void draw_outcome(const Draw &d, const Match &m, float w, float h) {
    const auto &s = kStyle;
    const float u = d.u, tall = s.outcome_h * u, y0 = h - tall, cut = 14 * u, middle = w / 2, cy = y0 + tall / 2;
    d.shape({0, y0}, {middle + cut, y0}, {middle - cut, h}, {0, h}, {s.us_bar, s.ours.from}, true);
    d.shape({middle + cut, y0}, {w, y0}, {w, h}, {middle - cut, h}, {s.theirs.from, s.them_bar}, true);
    d.shape({middle + cut - 3 * u, y0}, {middle + cut + 3 * u, y0}, {middle - cut + 3 * u, h}, {middle - cut - 3 * u, h}, {IM_COL32_WHITE, IM_COL32_WHITE}, true);
    for (int t = 0; t < 2; t++) {
        const bool lost = m.outcome.winner == 1 - t, won = m.outcome.winner == t;
        const auto &side = t ? m.choice.theirs : m.choice.ours;
        const Player *who = side.empty() ? nullptr : player(m, side[0]);
        const float digits = 130 * u, dx = t ? middle + cut + 10 * u : middle - cut - 10 * u - digits;
        char total[12];
        std::snprintf(total, sizeof total, "%d", m.outcome.value[t]);
        d.text(d.pen.heavy, 56, dx, cy, lost ? rgba(255, 255, 255, 0.55f) : IM_COL32_WHITE, total, digits, 0.5f);
        float x = t ? w - 20 * u : 20 * u;
        if (who) {
            const Box at = {t ? w - tall : 0, y0, tall, tall};
            draw_face(d, at, *who);
            x = t ? at.x - 18 * u : at.x + tall + 18 * u;
        }
        const float room = t ? x - dx - digits - 10 * u : dx - 10 * u - x, tx = t ? x - room : x;
        std::string with;
        for (size_t i = 1; i < side.size(); i++)
            if (const Player *one = player(m, side[i])) with += (with.empty() ? "" : ", ") + decoded(one->name);
        char under[128] = {};
        if (lost) std::snprintf(under, sizeof under, "%s", ui::L("Duel lost"));
        else if (!with.empty()) std::snprintf(under, sizeof under, ui::L("With %s"), with.c_str());
        else if (won) std::snprintf(under, sizeof under, "%s", ui::L("Duel won"));
        d.text(d.pen.heavy, s.title, tx, under[0] ? cy - 15 * u : cy, IM_COL32_WHITE, who ? decoded(who->name).c_str() : team_name(m, t).c_str(), room, t ? 1.0f : 0.0f);
        if (under[0]) d.text(d.pen.label, 17, tx, cy + 18 * u, lost ? rgba(255, 255, 255, 0.75f) : s.accent, under, room, t ? 1.0f : 0.0f);
    }
}

// The kicks of a shoot-out, down the left side: the game writes and draws over the rest of the field.
void draw_shoot_out(const Draw &d, const Plan &p, const Match &m, float h) {
    using game::match_view::ShootOut;
    const auto &s = kStyle;
    const ShootOut &o = m.shoot_out;
    const float u = d.u, title = 34 * u, head = 48 * u, row = 34 * u, pad = 8 * u;
    const Box b = {p.map.x, (h - title - head - row * ShootOut::kKicks - pad) / 2, p.map.w, title + head + row * ShootOut::kKicks + pad};
    d.box(b, s.panel, s.round_panel, s.edge);
    d.text(d.pen.label, s.body, b.x + pad, b.y + title / 2, s.accent, ui::L("Penalties"), b.w - 2 * pad, 0.5f);
    const float each = (b.w - 3 * pad) / 2;
    for (int t = 0; t < 2; t++) {
        const float x = b.x + pad + float(t) * (each + pad), cx = x + each / 2;
        d.box({x, b.y + title, each, head - pad}, t ? s.theirs : s.ours, s.round_small);
        char goals[8];
        std::snprintf(goals, sizeof goals, "%d", o.goals[t]);
        d.text(d.pen.heavy, 28, x, b.y + title + (head - pad) / 2, IM_COL32_WHITE, goals, each, 0.5f);
        int next = 0;
        while (next < ShootOut::kKicks && o.kicks[t][next] != ShootOut::Kick::None) next++;
        for (int i = 0; i < ShootOut::kKicks; i++) {
            const ImVec2 c(cx, b.y + title + head + (float(i) + 0.5f) * row);
            const float r = 11 * u;
            d.dl->AddCircleFilled(c, r, o.kicks[t][i] == ShootOut::Kick::Goal ? s.tp : s.digits);
            d.dl->AddCircle(c, r, t == o.turn && i == next ? s.accent : s.edge, 0, (t == o.turn && i == next ? 3.0f : 1.0f) * u);
            if (o.kicks[t][i] == ShootOut::Kick::Goal) {
                const ImVec2 tick[3] = {{c.x - 5 * u, c.y}, {c.x - 1.5f * u, c.y + 4 * u}, {c.x + 5 * u, c.y - 4 * u}};
                d.dl->AddPolyline(tick, 3, s.digits, 0, 3 * u);
            } else if (o.kicks[t][i] == ShootOut::Kick::Miss) {
                const float k = 4.5f * u;
                d.dl->AddLine({c.x - k, c.y - k}, {c.x + k, c.y + k}, s.missed, 3 * u);
                d.dl->AddLine({c.x - k, c.y + k}, {c.x + k, c.y - k}, s.missed, 3 * u);
            }
        }
    }
}

// The score between the names of the two teams, as wide as the page.
void draw_result(const Draw &d, const Match &m, const Box &top) {
    const auto &s = kStyle;
    const float u = d.u;
    const float in = 190 * u, cx = top.x + top.w / 2, slant = 24 * u, y1 = top.y + top.h;
    d.shape({top.x, top.y}, {cx - in + slant, top.y}, {cx - in, y1}, {top.x, y1}, s.ours, false);
    d.shape({cx + in, top.y}, {top.x + top.w, top.y}, {top.x + top.w, y1}, {cx + in - slant, y1}, s.theirs, false);
    d.shape({cx - in + slant, top.y}, {cx + in, top.y}, {cx + in - slant, y1}, {cx - in, y1}, {s.digits, s.digits}, false);
    d.text(d.pen.heavy, 48, cx - 20 * u, top.y + top.h / 2, s.soft, "-", 40 * u, 0.5f);
    for (int t = 0; t < 2; t++) {
        char score[8];
        std::snprintf(score, sizeof score, "%d", m.score[t]);
        d.text(d.pen.heavy, 56, t ? cx + 30 * u : cx - 150 * u, top.y + top.h / 2, IM_COL32_WHITE, score, 120 * u, 0.5f);
        const float room = top.w / 2 - in - 48 * u;
        d.text(d.pen.heavy, 30, t ? cx + in + 24 * u : top.x + 24 * u, top.y + top.h / 2, IM_COL32_WHITE, team_name(m, t).c_str(), room, t ? 1.0f : 0.0f);
    }
}

// Shots, techniques and possession, `line` apart.
void draw_sums(const Draw &d, const Match &m, const Box &b, float line) {
    const auto &s = kStyle;
    const float u = d.u;
    d.text(d.pen.heavy, 20, b.x + 20 * u, b.y + 26 * u, s.accent, ui::L("The match"), b.w - 40 * u);
    const struct {
        const char *name;
        int of[2];
        bool part;
    } rows[] = {{ui::L("Shots"), {m.figures[0].shots, m.figures[1].shots}, false},
                {ui::L("Techniques"), {m.figures[0].techniques, m.figures[1].techniques}, false},
                {ui::L("Possession"), {m.figures[0].possession, m.figures[1].possession}, true}};
    float y = b.y + 66 * u;
    for (const auto &r : rows) {
        const float bx = b.x + 20 * u, bw = b.w - 40 * u;
        d.text(d.pen.text, 20, bx, y, s.ink, r.name, bw, 0.5f);
        for (int t = 0; t < 2; t++) {
            char n[12];
            std::snprintf(n, sizeof n, r.part ? "%d %%" : "%d", r.of[t]);
            d.text(d.pen.heavy, 24, t ? bx + bw - 90 * u : bx, y, IM_COL32_WHITE, n, 90 * u, t ? 1.0f : 0.0f);
        }
        const int all = r.of[0] + r.of[1];
        const float by = y + 20 * u, bh = 9 * u, cut = bx + bw * (all ? std::clamp(float(r.of[0]) / float(all), 0.0f, 1.0f) : 0.5f);
        d.dl->AddRectFilled({bx, by}, {bx + bw, by + bh}, all ? s.them_bar : s.gauge, bh / 2);
        if (all && cut > bx + bh) d.dl->AddRectFilled({bx, by}, {cut, by + bh}, s.us_bar, bh / 2);
        if (all && cut > bx + bh && cut < bx + bw - bh) d.dl->AddRectFilled({cut - 1.5f * u, by - 2 * u}, {cut + 1.5f * u, by + bh + 2 * u}, IM_COL32_WHITE);
        y += line;
    }
}

// The figures at half-time and at the end: a page of the whole window, in the 1280x720 of the design.
void draw_figures(const Draw &d, const Scene &scene, float w, float h) {
    const auto &s = kStyle;
    const Match &m = scene.match;
    const float u = d.u, cw = std::min(w - 56 * u, 1.72f * h), x0 = (w - cw) / 2, y0 = std::max(0.0f, (h - 720 * u) / 2), gap = 16 * u;
    d.box({0, 0, w, h}, s.page, 0);
    d.text(d.pen.heavy, 40, x0, y0 + 40 * u, IM_COL32_WHITE,
           m.next == Next::ExtraTime ? ui::L("Extra time") : m.next == Next::Penalties ? ui::L("Penalties") : m.over ? ui::L("Full time") : ui::L("Half-time"), cw);

    const Box top = {x0, y0 + 76 * u, cw, 96 * u};
    draw_result(d, m, top);

    const float half = (cw - gap) / 2, y2 = top.y + top.h + gap, tall = 262 * u;
    const Box left = {x0, y2, half, tall}, right = {x0 + half + gap, y2, half, tall};
    for (const Box *b : {&left, &right}) d.box(*b, s.panel, s.round_panel, s.edge);
    draw_sums(d, m, left, 66 * u);
    d.text(d.pen.heavy, 20, right.x + 20 * u, right.y + 26 * u, s.accent, ui::L("Goals"), half - 40 * u);
    for (int t = 0; t < 2; t++) {
        const auto &goals = m.figures[t].goals;
        const float gw = (half - 40 * u - gap) / 2, gx = right.x + 20 * u + (t ? gw + gap : 0), line = 50 * u;
        d.dl->AddRectFilled({gx, right.y + 48 * u}, {gx + gw, right.y + 52 * u}, t ? s.them_bar : s.us_bar, 2 * u);
        if (goals.empty()) d.text(d.pen.text, 17, gx, right.y + 78 * u, s.soft, ui::L("No goal yet"), gw);
        const size_t most = 4, from = goals.size() > most ? goals.size() - most : 0; // the last ones
        for (size_t i = from; i < goals.size(); i++) {
            const Player *who = player(m, goals[i].player);
            const float gy = right.y + 60 * u + float(i - from) * line, square = 42 * u;
            if (who) draw_face(d, {gx, gy, square, square}, *who);
            const char *when = goals[i].half == 1 ? ui::L("1st half") : goals[i].half == 2 ? ui::L("2nd half") : ui::L("Extra time");
            char time[64];
            std::snprintf(time, sizeof time, "%s \xC2\xB7 %02d:%02d", when, goals[i].seconds / 60, goals[i].seconds % 60);
            const float tx = gx + square + 10 * u, room = gw - square - 10 * u;
            d.text(d.pen.heavy, s.name, tx, gy + 13 * u, s.ink, who ? decoded(who->name).c_str() : "?", room);
            d.text(d.pen.text, s.small, tx, gy + 32 * u, s.soft, time, room);
        }
    }

    std::vector<const Player *> tired; // ours on the field, the least FP left first
    for (int i = 0; i < game::match_view::kPlayers / 2; i++)
        if (const Player &one = m.player[i]; one.place >= 1 && one.place <= 11 && one.fp < one.fp_max) tired.push_back(&one);
    std::stable_sort(tired.begin(), tired.end(), [](const Player *a, const Player *b) { return a->fp * b->fp_max < b->fp * a->fp_max; });
    const float y3 = y2 + tall + 30 * u;
    if (!tired.empty()) d.text(d.pen.heavy, 20, x0, y3, s.accent, ui::L("Most tired"), cw);
    const float each = (cw - 3 * gap) / 4;
    for (size_t i = 0; i < tired.size() && i < 4; i++) {
        const Box b = {x0 + float(i) * (each + gap), y3 + 20 * u, each, 66 * u};
        d.box(b, s.plate, s.round_plate, s.edge);
        const float square = 56 * u, tx = b.x + square + 16 * u;
        draw_face(d, {b.x + 5 * u, b.y + 5 * u, square, square}, *tired[i]);
        d.text(d.pen.heavy, s.name, tx, b.y + 21 * u, s.ink, decoded(tired[i]->name).c_str(), b.x + b.w - tx - 10 * u);
        d.gauge(tx, b.y + 46 * u, b.x + b.w - tx - 6 * u, ui::L("FP"), tired[i]->fp, tired[i]->fp_max, s.fp);
    }
    draw_buttons(d, scene);
}

const char *item_icon(int kind) {
    switch (kind) {
        case 1: return "bottle";
        case 2: return "snack";
        case 12: return "book";
        case 15: return "technique";
        case 21: return "shirt";
        case 22: return "boot";
        case 23: return "glove";
        case 24: return "bracelet";
        case 25: return "pendant";
        default: return "star";
    }
}

using game::match_view::Reward;

// One of ours: his level, how far the next one is with what this match added in green, the techniques he has learned.
void draw_member(const Draw &d, const Match &m, const Reward::Member &one, const Box &b) {
    const auto &s = kStyle;
    const Player *who = player(m, one.player);
    if (!who) return;
    const float u = d.u, pad = 5 * u, square = std::min(b.h - 2 * pad, b.w * 0.34f), x = b.x + pad + square + 12 * u, room = b.x + b.w - 14 * u - x;
    const bool up = one.level > one.before, large = b.h > 100 * u;
    d.box(b, s.plate, s.round_plate, up ? s.tp : s.edge, up ? 2.5f : 1);
    draw_face(d, {b.x + pad, b.y + (b.h - square) / 2, square, square}, *who);
    char level[32];
    if (up) std::snprintf(level, sizeof level, "%s %d > %d", ui::L("Lv."), one.before, one.level);
    else std::snprintf(level, sizeof level, "%s %d", ui::L("Lv."), one.level);
    const float level_w = d.width(d.pen.heavy, s.name, level), cy = large ? b.y + b.h * 0.24f : b.y + 17 * u;
    const ImU32 ink = up ? s.tp : IM_COL32_WHITE;
    if (large) d.text(d.pen.heavy, s.name, x, cy + 26 * u, ink, level, room);
    else d.text(d.pen.heavy, s.name, x, cy, ink, level, room, 1);
    d.text(d.pen.heavy, large ? 20 : s.name, x, cy, large ? IM_COL32_WHITE : ink, decoded(who->name).c_str(), large ? room : room - level_w - 8 * u);
    std::string learned;
    for (const int id : one.learned) learned += (learned.empty() ? "" : ", ") + game::cartridge_names::command(id);
    const float bh = 7 * u, by = large ? cy + 48 * u : learned.empty() ? b.y + b.h - 18 * u : b.y + b.h - 11 * u;
    d.dl->AddRectFilled({x, by}, {x + room, by + bh}, s.gauge, bh / 2);
    if (one.to > 0) d.dl->AddRectFilled({x, by}, {x + std::max(bh, room * one.to), by + bh}, s.tp, bh / 2);
    if (one.from > 0) d.dl->AddRectFilled({x, by}, {x + std::min(std::max(bh, room * one.from), std::max(bh, room * one.to)), by + bh}, s.us_soft, bh / 2);
    if (learned.empty()) return;
    const float ty = large ? by + 28 * u : b.y + 35 * u, mark = 18 * u;
    d.icon("technique", x + mark / 2, ty, mark, s.accent, s.digits);
    d.text(d.pen.label, s.small, x + mark + 5 * u, ty, s.accent, learned.c_str(), room - mark - 5 * u);
}

// What a match won gives, over the game's own two screens: a page of the whole window, in the 1280x720 of the design.
void draw_reward(const Draw &d, const Match &m, float w, float h) {
    const auto &s = kStyle;
    const Reward &r = m.reward;
    const float u = d.u, cw = std::min(w - 56 * u, 1.72f * h), x0 = (w - cw) / 2, y0 = std::max(0.0f, (h - 720 * u) / 2), gap = 12 * u, pad = 18 * u;
    d.box({0, 0, w, h}, s.page, 0);
    d.text(d.pen.heavy, 40, x0, y0 + 40 * u, IM_COL32_WHITE, m.mini ? ui::L("Challenge won!") : ui::L("Victory!"), cw);
    const Box top = {x0, y0 + 76 * u, cw, 82 * u};
    draw_result(d, m, top);

    const float y1 = top.y + top.h + gap, tall = 204 * u;
    const int cards = m.mini ? 2 : 3; // a match of four has no figures
    const float each = (cw - float(cards - 1) * gap) / float(cards);
    const auto card = [&](int i) { return Box{x0 + float(i) * (each + gap), y1, each, tall}; };
    for (int i = 0; i < cards; i++) d.box(card(i), s.panel, s.round_panel, s.edge);
    if (!m.mini) draw_sums(d, m, card(0), 50 * u);

    const Box goals = card(cards - 2), won = card(cards - 1);
    struct Line {
        game::match_view::Goal goal;
        int team;
    };
    std::vector<Line> lines;
    for (int t = 0; t < 2; t++)
        for (const auto &g : m.figures[t].goals) lines.push_back({g, t});
    std::stable_sort(lines.begin(), lines.end(), [](const Line &a, const Line &b) { return a.goal.half != b.goal.half ? a.goal.half < b.goal.half : a.goal.seconds < b.goal.seconds; });
    const bool aim = lines.empty() && !m.aim.empty(); // won in another way
    d.text(d.pen.heavy, 20, goals.x + pad, goals.y + 26 * u, s.accent, aim ? ui::L("To win") : ui::L("Goals"), each - 2 * pad);
    if (lines.empty()) d.text(d.pen.text, 18, goals.x + pad, goals.y + 62 * u, s.soft, aim ? decoded(m.aim).c_str() : ui::L("No goals"), each - 2 * pad);
    const size_t most = 4, first = lines.size() > most ? lines.size() - most : 0; // the last ones
    for (size_t i = first; i < lines.size(); i++) {
        const Player *who = player(m, lines[i].goal.player);
        const float gy = goals.y + 44 * u + float(i - first) * 38 * u, square = 34 * u, x = goals.x + pad, time_w = 150 * u;
        const bool known = who && !who->name.empty(); // a state loaded there: the rivals are gone
        if (known) draw_face(d, {x, gy, square, square}, *who);
        d.dl->AddRectFilled({x - 7 * u, gy}, {x - 3 * u, gy + square}, lines[i].team ? s.them_bar : s.us_bar, 2 * u);
        const int half = lines[i].goal.half;
        char time[64];
        if (m.mini) std::snprintf(time, sizeof time, "%02d:%02d", lines[i].goal.seconds / 60, lines[i].goal.seconds % 60);
        else
            std::snprintf(time, sizeof time, "%s \xC2\xB7 %02d:%02d", half == 1 ? ui::L("1st half") : half == 2 ? ui::L("2nd half") : ui::L("Extra time"),
                          lines[i].goal.seconds / 60, lines[i].goal.seconds % 60);
        d.text(d.pen.heavy, s.name, x + square + 10 * u, gy + square / 2, lines[i].team ? s.reason : s.ink, (known ? decoded(who->name) : team_name(m, lines[i].team)).c_str(), each - 2 * pad - square - 18 * u - time_w);
        d.text(d.pen.text, 16, goals.x + each - pad - time_w, gy + square / 2, s.soft, time, time_w, 1);
    }

    d.text(d.pen.heavy, 20, won.x + pad, won.y + 26 * u, s.accent, ui::L("You earn"), each - 2 * pad);
    float y = won.y + 54 * u;
    const auto gain = [&](const char *name, int n, const char *how) {
        char number[16];
        std::snprintf(number, sizeof number, "+%d", n);
        const float number_w = d.width(d.pen.heavy, 21, number);
        const float name_w = d.text(d.pen.text, 18, won.x + pad, y, s.ink, name, each * 0.45f);
        d.text(d.pen.heavy, 21, won.x + each - pad - number_w, y, IM_COL32_WHITE, number, number_w + u);
        d.text(d.pen.text, 16, won.x + pad + name_w + 8 * u, y, s.soft, how, each - 2 * pad - name_w - number_w - 18 * u, 1);
        y += 27 * u;
    };
    char how[96] = {};
    if (r.fair_play > 0) std::snprintf(how, sizeof how, ui::L("%d + fair play %d"), r.points, r.fair_play);
    gain(ui::L("Experience"), r.total, how);
    gain(ui::L("Motivation"), r.motivation, "");
    gain(ui::L("Friendship"), r.friendship, "");
    y += 2 * u;
    for (const auto &item : r.items) {
        d.icon(item_icon(item.kind), won.x + pad + 9 * u, y, 18 * u, s.accent, s.digits);
        d.text(d.pen.heavy, s.name, won.x + pad + 28 * u, y, s.ink, item.name.c_str(), each - 2 * pad - 28 * u);
        y += 23 * u;
    }

    const float y2 = y1 + tall + 22 * u, y3 = y2 + 18 * u;
    d.text(d.pen.heavy, 20, x0, y2, s.accent, ui::L("The team grows"), cw * 0.6f);
    const int rows = std::max(1, int(r.team.size() + 3) / 4);
    const float cell_w = (cw - 3 * gap) / 4, space = 8 * u, cell_h = rows == 1 ? 150 * u : 58 * u;
    for (size_t i = 0; i < r.team.size(); i++)
        draw_member(d, m, r.team[i], {x0 + float(i % 4) * (cell_w + gap), y3 + float(i / 4) * (cell_h + space), cell_w, cell_h});
    const char *go = ui::L("Continue");
    const float go_w = d.width(d.pen.heavy, 20, go) + 4 * u, key = 30 * u, gy = y0 + 40 * u;
    d.text(d.pen.heavy, 20, x0 + cw - go_w, gy, s.ink, go, go_w);
    if (d.pen.take_button) d.pen.take_button(x0 + cw - go_w - key + 6 * u, gy, 28 * u, false);
}

} // namespace

Plan plan(float w, float h, float scale, size_t commands) {
    const auto &s = kStyle;
    Plan p;
    p.fit = std::min(std::min(h / 720.0f, w / 960.0f) * scale, w / 1240.0f * std::max(1.0f, scale));
    p.fit = std::min(p.fit, std::min(w / 960.0f, h / 480.0f));
    p.score_fit = p.fit;
    p.score = {(w - s.score_w * p.fit) / 2, 0, s.score_w * p.fit, s.score_h * p.fit};
    if (commands) p.fit = std::min(p.fit, w / (s.commands_w + 2 * s.side_w)); // room for the two sides
    const float u = p.fit;
    p.map = {s.margin * u, s.margin * u, s.map_w * u, s.map_h * u};
    p.card = {s.margin * u, h - (s.margin + s.card_h) * u, s.card_w * u, s.card_h * u};
    if (!commands) return p;
    const int rows = int(commands + 1) / 2;
    const float row = (rows > 2 ? s.row_low_h : s.row_h) * u, gap = s.gap * u, pad = 10 * u;
    const float inner = std::max(s.band_h * u, float(rows) * row + float(rows - 1) * gap + 2 * pad);
    p.band = {0, h - inner, w, inner};
    p.bar = {0, h - inner - s.bar_h * u, w, s.bar_h * u};
    const float middle = s.commands_w * u, side = s.side_w * u;
    p.side[0] = {0, h - inner, side, inner};
    p.side[1] = {w - side, h - inner, side, inner};
    const float each = (middle - 2 * pad - gap) / 2, x0 = (w - middle) / 2 + pad;
    const float y0 = h - inner + (inner - float(rows) * row - float(rows - 1) * gap) / 2;
    for (size_t i = 0; i < commands; i++)
        p.commands.push_back({x0 + float(i % 2) * (each + gap), y0 + float(i / 2) * (row + gap), each, row});
    return p;
}

int command_at(const Plan &p, float x, float y) {
    for (size_t i = 0; i < p.commands.size(); i++) {
        const Box &b = p.commands[i];
        if (x >= b.x && y >= b.y && x < b.x + b.w && y < b.y + b.h) return int(i);
    }
    return -1;
}

void draw(const Pen &pen, const Scene &scene, float w, float h, float scale) {
    const Match &m = scene.match;
    if (!pen.list || !scene.shown()) return;
    const Choice &c = m.choice;
    const Plan p = plan(w, h, scale, c.waiting ? c.commands.size() : 0);
    const Draw d{pen, p.fit};
    if (m.stage == Stage::Stats) return draw_figures({pen, std::min(p.fit, h / 720)}, scene, w, h); // all of the page is on the window
    if (m.stage == Stage::Reward) return draw_reward({pen, std::min(p.fit, h / 720)}, m, w, h);
    if (m.stage == Stage::Penalties) return draw_shoot_out(d, p, m, h);
    if (m.notice != Notice::None || m.outcome.on) {
        const int first = pen.list->VtxBuffer.Size;
        if (m.outcome.on) draw_outcome({pen, p.score_fit}, m, w, h);
        else draw_notice({pen, p.score_fit}, m, w, h);
        for (int i = first; i < pen.list->VtxBuffer.Size && m.light < 1; i++) { // goes with the film
            ImU32 &col = pen.list->VtxBuffer[i].col;
            col = (col & ~IM_COL32_A_MASK) | ImU32(float(col >> IM_COL32_A_SHIFT) * std::max(m.light, 0.0f)) << IM_COL32_A_SHIFT;
        }
        return;
    }
    draw_score({pen, p.score_fit}, p, m);
    if (m.stage != Stage::Other) {
        if (m.stage == Stage::Change) return draw_changes(d, m, w, h);
        if (m.stage == Stage::Challenge) return draw_challenge(d, p, m, w, h);
        draw_map(d, p, scene);
        if (m.tap) return draw_tap(d, w / 2, h - 84 * d.u);
        if (m.buttons.empty()) return; // the game is not waiting yet
        if (m.stage == Stage::TimeOut) draw_title(d, p, m.aim, ui::L("Time-out"), ui::L("The match is waiting. Give your orders."));
        else draw_title(d, p, m.aim, placement_title(m.restart), ui::L("You can move your players before the ball is in play."));
        return draw_buttons(d, scene);
    }
    if (p.commands.empty()) {
        if (!m.play) return;
        draw_map(d, p, scene);
        if (const Player *who = player(m, scene.mover); who && who->on) draw_card(d, p, *who);
        return;
    }
    d.box(p.band, kStyle.panel, 0);
    const Player *us = player(m, c.us), *them = player(m, c.them);
    if (us) draw_side(d, p.side[0], *us, false);
    if (them) draw_side(d, p.side[1], *them, true);
    draw_bar(d, p, m);
    for (size_t i = 0; i < p.commands.size(); i++) draw_command(d, p.commands[i], c.commands[i], us, int(i) == scene.line);
}

} // namespace frontend::match_hud
