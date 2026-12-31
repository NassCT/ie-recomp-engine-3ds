// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "button_play.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>

namespace game::button_play {
namespace {

// Team Ogre Attacks! (Europe), ina_main3ogre at 0x00C6B000 (docs/IE3-MATCH.md, docs/BUTTON-PLAY.md)
constexpr uint32_t kLayout = 0x08B2A6D8u;     // the screens' pictures and touch areas
constexpr uint32_t kLayoutEntries = 0x24u;    // 48 entries of 0x4C bytes
constexpr uint32_t kLayoutStride = 0x4Cu;
constexpr int kLayoutCount = 48;
constexpr uint32_t kRoster = 0x08B1E390u;
constexpr uint32_t kMatch = 0x08B1E0C0u, kRestart = 0x1A8u; // a pointer to the match; which restart is waited for, 0 in play
// The two restarts for which the game refuses every kick; 4 was seen before a penalty of ours, 8 was not seen.
constexpr uint32_t kPenalty = 4, kPenaltyOther = 8;
constexpr uint32_t kBall = 0x08B442E0u;
constexpr uint32_t kCameraX = 0x08B1E3E4u;    // world units at the left and top of the touch screen
constexpr uint32_t kCameraZ = 0x08B1E3E8u;
// What makes a kick a shot for the game (0x00F090BC): its line goes between the posts, and the ball is near
// enough (0x00E00220). The two goals: left, top, right, bottom, in fixed point.
constexpr uint32_t kPitch = 0x08B44340u, kPitchRange = 0xC8u;
constexpr uint32_t kGoalTop = 0xECu, kGoalBottom = 0xFCu;
constexpr uint32_t kPlayerFlags = 0x8Eu, kShortKick = 0x40u; // 0.8 of that range
constexpr uint32_t kManagerMain = 0x2Cu, kManagerSub = 0x30u, kManagerWhich = 0x34u;
constexpr uint32_t kSceneState = 0x0Cu, kSceneStep = 0x0Du;

constexpr uint32_t kClassAction = 0x00F3DEF8u, kClassPenalty = 0x00F3CA20u, kClassPlacement = 0x00F3F250u,
                   kClassTimeout = 0x00F3EAE0u; // the placement again, during a time-out
// The teams shown before a match: the game takes A only until its Info and Next buttons are there.
constexpr uint32_t kClassTeams = 0x00F4014Cu;
constexpr int kAreaNext = 0x0A, kAreaStart = 0x01;
// After a goal: Watch again above Return to the match, which the frame starts on.
constexpr int kAreaReturn = 0x1B;
// The strength of a shot: four steps beside the command, then OK, and the arrow back to the commands.
// The frame starts on OK, so that A twice shoots.
constexpr int kAreaPower = 0x28, kAreaOk = 0x02, kAreaBack = 0x03;
// The special tactics (TS): one shown at a time between two arrows, and Cancel. The game keeps the place of the one shown
// off the screen in its list of areas, and still takes a touch where it is drawn.
constexpr uint32_t kClassTactics = 0x00F3E298u, kStateTactics = 0x1A;
constexpr int kAreaCancel = 0x03, kAreaLeft = 0x10, kAreaRight = 0x11;
constexpr Area kTactic{0x2D, 30, 200, 229, 239};
constexpr uint32_t kStatePlay = 4, kStateReplay = 0x3D;
// The placement waits for the player: only then does the game let the stylus take one of ours. +0x31: not yet.
constexpr uint32_t kStateFree = 0x0E, kSceneClosed = 0x31u;
constexpr uint32_t kStateTap = 0x0C; // it waits for a tap anywhere (docs/BUTTON-PLAY.md)

constexpr int kAreaTimeout = 0x14, kAreaShoot = 0x15, kAreaTactics = 0x16;

// The button that shows a player's techniques, or goes back to the commands (a lightning, then an
// arrow, at the same place): in a duel, and before a shot (one id a side).
constexpr int kTechniques[] = {0x04, 0x26, 0x27};
// In a duel, the two commands; with neither, the techniques are shown.
constexpr int kDuelFirst = 0x2D, kDuelSecond = 0x2E;

// Outside open play the game also waits for a place of the field: where to kick a loose ball, and
// which player takes the ball.
constexpr uint32_t kStatePlayer = 0x13, kStatePlace = 0x17;

constexpr int kPlayers = 32;
// The game's touch coordinates are the DS's 256 x 192, stretched to 320 x 240.
constexpr double kScale = 1.25;

struct Player {
    bool on = false, ours = false, keeper = false, short_kick = false;
    double x = 0, z = 0;
};

struct Field {
    Player p[kPlayers];
    double bx = 0, bz = 0;
    int holder = -1, receiver = -1;
    double cx = 0, cz = 0;
};

bool heap(const Memory &m, uint32_t p, uint32_t size) {
    return p >= 0x08000000u && p < 0x20000000u && m.readable(p, size);
}

double units(uint32_t v) { return double(int32_t(v)) / 4096.0; }
int32_t fixed(double v) { return int32_t(std::lround(v * 4096.0)); }

bool read_field(const Memory &m, Field &f) {
    if (!m.readable(kRoster, 4) || !m.readable(kBall, 0x50) || !m.readable(kCameraX, 8)) return false;
    const uint32_t roster = m.u32(kRoster);
    if (!heap(m, roster, 0x24)) return false;
    const int count = std::min<int>(m.u16(roster + 0x18), kPlayers);
    const uint32_t list = m.u32(roster + 0x08);
    if (count <= 0 || !heap(m, list, uint32_t(count) * 4)) return false;
    for (int i = 0; i < count; i++) {
        const uint32_t e = m.u32(list + 4 * uint32_t(i));
        if (!heap(m, e, 0x98)) continue;
        const uint32_t record = m.u32(e + 0x68), place = m.u32(e + 0x84);
        if (!heap(m, record, 0x6C) || !heap(m, place, 0x20) || !heap(m, m.u32(e + 0x88), 0x90)) continue;
        Player &p = f.p[i];
        p.x = units(m.u32(place));
        p.z = units(m.u32(place + 4));
        p.ours = i < kPlayers / 2;
        p.short_kick = (m.u16(e + kPlayerFlags) & kShortKick) != 0;
        p.keeper = m.u8(record + 0x57) == 1;
        p.on = p.x != 0 || p.z != 0;
    }
    f.bx = units(m.u32(kBall));
    f.bz = units(m.u32(kBall + 4));
    const auto id = [&](uint32_t at) {
        const int i = int(int32_t(m.u32(at)));
        return i >= 0 && i < kPlayers && f.p[i].on ? i : -1;
    };
    f.holder = id(kBall + 0x48);
    f.receiver = f.holder < 0 ? id(kBall + 0x4C) : -1;
    f.cx = int32_t(m.u32(kCameraX));
    f.cz = int32_t(m.u32(kCameraZ));
    return true;
}

bool ours(const Field &f, int i) { return i >= 0 && f.p[i].on && f.p[i].ours; }

int nearest_ours(const Field &f, double x, double z, int skip) {
    int best = -1;
    double d = 1e9;
    for (int i = 0; i < kPlayers; i++) {
        if (i == skip || !ours(f, i) || f.p[i].keeper) continue;
        const double e = std::hypot(f.p[i].x - x, f.p[i].z - z);
        if (e < d) d = e, best = i;
    }
    return best;
}

// Where a shot goes: between the posts of the goal we attack. Aiming behind their keeper is not enough:
// once he comes out, the kick from a side passes beside the goal, and is a pass to nobody.
struct Goal {
    double x = 0, z = 0, line = 0, left = 0, right = 0;
    double range = 0; // of a shot, from the line; 0 when the goals are not known
};

// The goal we attack: behind their keeper, or their player farthest from our keeper.
bool behind_keeper(const Field &f, double &gx, double &gz) {
    int mine = -1, far = -1;
    double best = -1;
    for (int i = 0; i < kPlayers; i++)
        if (ours(f, i) && f.p[i].keeper) mine = i;
    if (mine < 0) return false;
    for (int i = 0; i < kPlayers; i++) {
        if (!f.p[i].on || f.p[i].ours) continue;
        const double d = std::fabs(f.p[i].z - f.p[mine].z) + (f.p[i].keeper ? 1000 : 0);
        if (d > best) best = d, far = i;
    }
    if (far < 0) return false;
    gx = f.p[far].x;
    gz = f.p[far].z + (f.p[far].z < f.p[mine].z ? -14 : 14);
    return true;
}

bool goal(const Memory &m, const Field &f, Goal &g) {
    if (!behind_keeper(f, g.x, g.z)) return false;
    if (!m.readable(kPitch, 0x10C)) return true;
    double mine = 0;
    for (int i = 0; i < kPlayers; i++)
        if (ours(f, i) && f.p[i].keeper) mine = f.p[i].z;
    const bool top = g.z < mine;
    const uint32_t zone = kPitch + (top ? kGoalTop : kGoalBottom);
    const double x0 = units(m.u32(zone)), z0 = units(m.u32(zone + 4)), x1 = units(m.u32(zone + 8)), z1 = units(m.u32(zone + 12));
    if (x1 - x0 < 8 || z1 - z0 < 2) return true;
    g.left = x0, g.right = x1, g.line = top ? z1 : z0;
    g.x = (x0 + x1) / 2, g.z = g.line + (top ? -8 : 8);
    g.range = m.u16(kPitch + kPitchRange) ? m.u16(kPitch + kPitchRange) : 192;
    return true;
}

// Near enough for a shot: from the line, or from the nearest post.
bool in_range(const Goal &g, const Field &f, int kicker) {
    const double range = g.range * (kicker >= 0 && f.p[kicker].short_kick ? 0.8 : 1);
    return g.range <= 0 || std::hypot(f.bx - std::clamp(f.bx, g.left, g.right), f.bz - g.line) <= range;
}

// The direction asked: the circle pad when pushed, else the directional buttons (eight ways).
bool direction(const Pad &pad, double &dx, double &dz) {
    const double n = std::hypot(double(pad.x), double(pad.y));
    if (n > 0.2) {
        dx = pad.x / n;
        dz = pad.y / n;
        return true;
    }
    dx = (pad.held & kRight ? 1 : 0) - (pad.held & kLeft ? 1 : 0);
    dz = (pad.held & kDown ? 1 : 0) - (pad.held & kUp ? 1 : 0);
    if (dx != 0 && dz != 0) dx *= 0.70710678, dz *= 0.70710678;
    return dx != 0 || dz != 0;
}

void kick(Result &out, double x, double z) {
    out.action = {};
    out.action.kind = Action::Kick;
    out.action.world_x = fixed(x);
    out.action.world_z = fixed(z);
}

void run(Result &out, int player, double x, double z) {
    out.action = {};
    out.action.kind = Action::Run;
    out.action.player = player;
    out.action.world_x = fixed(x);
    out.action.world_z = fixed(z);
}

void press(Result &out, const Area &a) {
    out.action = {};
    out.action.kind = Action::Press;
    out.action.x = std::clamp(a.cx(), 0, 319);
    out.action.y = std::clamp(a.cy(), 0, 239);
}

// The team-mate a pass goes to: the one in the direction held, else the one nearest to their goal.
int pass_target(const Field &f, int from, bool aimed, double dx, double dz, int before = -1) {
    double gx = 0, gz = 0, best = -1e9;
    const bool has_goal = behind_keeper(f, gx, gz);
    int to = -1;
    for (int i = 0; i < kPlayers; i++) {
        if (i == from || !ours(f, i)) continue;
        const double vx = f.p[i].x - f.p[from].x, vz = f.p[i].z - f.p[from].z, d = std::hypot(vx, vz);
        if (d < 16) continue;
        double score = -d;
        if (aimed) {
            const double cosine = (vx * dx + vz * dz) / d;
            if (cosine < 0.5) continue;
            score = cosine * 400 - d;
        } else if (has_goal) {
            score = (std::hypot(f.p[from].x - gx, f.p[from].z - gz) - std::hypot(f.p[i].x - gx, f.p[i].z - gz)) * 2 - d;
        }
        if (i == before) score += 24; // the one shown stays when another is hardly better
        if (score > best) best = score, to = i;
    }
    return to;
}

const Area *find(const std::vector<Area> &list, int id) {
    for (const Area &a : list)
        if (a.id == id) return &a;
    return nullptr;
}

template <class... Args>
std::string text(const char *format, Args... args) {
    char buffer[96];
    std::snprintf(buffer, sizeof buffer, format, args...);
    return buffer;
}

} // namespace

std::vector<Area> read_areas(const Memory &m) {
    std::vector<Area> out;
    if (!m.readable(kLayout, kLayoutEntries + kLayoutStride * kLayoutCount)) return out;
    for (int i = 0; i < kLayoutCount; i++) {
        const uint32_t e = kLayout + kLayoutEntries + kLayoutStride * uint32_t(i);
        const int id = m.u8(e + 1);
        const auto word = [&](uint32_t at) { return int(int32_t(m.u32(e + at))); };
        // screen 0, a layer the game's hit test looks at, a size, not hidden
        if (!id || m.u8(e) != 0 || m.u8(e + 3) >= 3 || word(0x2C) <= 0 || word(0x34) > 0) continue;
        // Technique or plain shot, in a penalty shoot-out; at a penalty the game leaves it there, not drawn and dead.
        if ((id == kTechniques[1] || id == kTechniques[2]) && !m.u8(e + 5)) continue;
        const int px = word(0x0C) * 10, py = word(0x10) * 10; // tiles of 8 DS pixels
        const Area a{id, px + word(0x24), py + word(0x28), px + word(0x2C), py + word(0x30)};
        if (a.x1 - a.x0 < 8 || a.y1 - a.y0 < 8 || a.cx() < 0 || a.cx() > 319 || a.cy() < 0 || a.cy() > 239) continue;
        const auto same = std::find_if(out.begin(), out.end(), [&](const Area &o) { return o.id == id; });
        if (same == out.end()) out.push_back(a);
        else if ((a.x1 - a.x0) * (a.y1 - a.y0) > (same->x1 - same->x0) * (same->y1 - same->y0)) *same = a;
    }
    return out;
}

// The direction moves a choice over the areas, A presses the one chosen, B the one that goes back.
bool Logic::choose(const std::vector<Area> &areas, uint32_t key, const Pad &pad, Result &out, bool in_action, int first) {
    if (areas.empty()) return false;
    for (const Area &a : areas) key = key * 31 + uint32_t(a.id);
    // The small button of the corner (the menu) and the one of the techniques are never the first choice.
    const auto corner = [](const Area &a) { return a.x1 - a.x0 <= 40 && a.y1 - a.y0 <= 40 && a.x0 >= 280 && a.y0 < 40; };
    const Area *techniques = nullptr;
    for (const int id : kTechniques)
        if (const Area *a = in_action ? find(areas, id) : nullptr) techniques = a;
    const bool shown = techniques && techniques->id == kTechniques[0] && !find(areas, kDuelFirst) && !find(areas, kDuelSecond);
    const Area *back = shown ? techniques : in_action && find(areas, kAreaPower) ? find(areas, kAreaBack) : nullptr;
    const Area *chosen = key == choices_ ? find(areas, choice_) : nullptr;
    if (!chosen) {
        double best = 1e9;
        for (const Area &a : areas) {
            const double d = a.cx() + 4.0 * a.cy() + (corner(a) || &a == techniques ? 4000 : a.id == first ? -4000 : 0);
            if (d < best) best = d, chosen = &a;
        }
    }
    choices_ = key;
    double dx = 0, dz = 0;
    const bool aimed = direction(pad, dx, dz);
    if (aimed && !steered_) {
        const Area *next = nullptr;
        double best = 1e9;
        for (const Area &a : areas) {
            const double vx = a.cx() - chosen->cx(), vz = a.cy() - chosen->cy();
            const double along = vx * dx + vz * dz, across = std::fabs(vx * dz - vz * dx);
            if (a.id == chosen->id || along < 4 || across > along * 2.5) continue;
            if (along + 2 * across < best) best = along + 2 * across, next = &a;
        }
        if (next) chosen = next;
    }
    steered_ = aimed;
    choice_ = chosen->id;
    out.view.screen = Screen::Choice;
    out.view.choice = true;
    out.view.area = *chosen;
    out.view.hints.push_back({"A", "Choose"});
    if (back) out.view.hints.push_back({"B", "Back"});
    if (techniques && !shown) out.view.hints.push_back({"X", "Techniques"});
    const Area *take = pad.down & kA                ? chosen
                       : pad.down & kX              ? techniques
                       : pad.down & kB              ? back
                                                    : nullptr;
    if (take) {
        press(out, *take);
        out.log = text("command %02x", unsigned(take->id));
    }
    return true;
}

// The placement, as in the DS games. R held: the direction moves one of our players, X picks another one, the view
// follows him. X: our player nearest to the ball goes next to it ("Place a player near the ball"); Y: he goes 56 away
// from it. The game's own routine for a player the stylus holds does each step, so he stops where the stylus would
// have stopped him: the halfway line, the ball, another player.
bool Logic::place(const Memory &m, const Pad &pad, bool look, Result &out) {
    Field f;
    if (!read_field(m, f)) return false;
    const auto move = [&](int player, double x, double z) { // the game puts his feet 12 under the stylus
        out.action = {};
        out.action.kind = Action::Move;
        out.action.player = player;
        out.action.x = int(std::lround(x));
        out.action.y = int(std::lround(z)) - 12;
    };
    if (pad.held & kR) {
        going_ = {};
        out.taken = kA | kB | kX | kY | kR | kDirections;
        if (!ours(f, placed_)) placed_ = nearest_ours(f, f.bx, f.bz, -1);
        if (pad.down & kX) { // the next one from left to right, then down the field
            const auto after = [&](int a, int b) {
                const int za = int(f.p[a].z) / 16, zb = int(f.p[b].z) / 16;
                return za != zb ? za > zb : f.p[a].x != f.p[b].x ? f.p[a].x > f.p[b].x : a > b;
            };
            int next = -1, first = -1;
            for (int i = 0; i < kPlayers; i++) {
                if (!ours(f, i) || f.p[i].keeper) continue;
                if (first < 0 || after(first, i)) first = i;
                if (placed_ >= 0 && i != placed_ && after(i, placed_) && (next < 0 || after(next, i))) next = i;
            }
            placed_ = next >= 0 ? next : first;
            out.log = text("placement: player %d", placed_);
        }
        out.view.screen = Screen::Choice;
        out.view.hints.push_back({"X", "Switch player"});
        if (placed_ < 0) return true;
        const Player &p = f.p[placed_];
        const double x = p.x - f.cx, z = p.z - f.cz;
        out.view.marker = true;
        out.view.player = placed_;
        out.view.marker_x = int(x * kScale);
        out.view.marker_y = int(z * kScale);
        double dx = 0, dz = 0;
        if (direction(pad, dx, dz)) move(placed_, p.x + dx * 2, p.z + dz * 2);
        // the game moves the view with the directions
        out.given = (x < 48 ? kLeft : x > 208 ? kRight : 0u) | (z < 48 ? kUp : z > 144 ? kDown : 0u);
        return true;
    }
    if (!look && (pad.down & (kX | kY))) {
        const int me = nearest_ours(f, f.bx, f.bz, -1);
        if (me >= 0) {
            const Player &p = f.p[me];
            const double d = std::max(1.0, std::hypot(p.x - f.bx, p.z - f.bz));
            going_ = {me, 15, f.bx, f.bz + 4}; // the game wants him nearer than 12, else it refuses to go on
            if (pad.down & kY) going_.x = p.x + (p.x - f.bx) / d * 56, going_.z = p.z + (p.z - f.bz) / d * 56;
            out.log = text(pad.down & kY ? "placement: %d away from the ball" : "placement: %d next to the ball", me);
        }
    }
    if (going_.left > 0) {
        if (!ours(f, going_.player)) {
            going_ = {};
        } else {
            const Player &p = f.p[going_.player];
            move(going_.player, p.x + (going_.x - p.x) / going_.left, p.z + (going_.z - p.z) / going_.left);
            going_.left--;
        }
    }
    return false;
}

// The game waits for a place of the field, or a player: A gives a team-mate (the one in the direction
// held), B their goal.
void Logic::field_choice(const Memory &m, const Pad &pad, Result &out) {
    Field f;
    if (!read_field(m, f)) return;
    int from = ours(f, f.holder) ? f.holder : nearest_ours(f, f.bx, f.bz, -1);
    if (from < 0) return;
    out.view.screen = Screen::Choice;
    out.view.hints.push_back({"A", "Pass"});
    out.view.hints.push_back({"B", "Shoot"});
    if (!(pad.down & (kA | kB))) return;
    double dx = 0, dz = 0, x = 0, z = 0;
    const bool aimed = direction(pad, dx, dz);
    if (pad.down & kA) {
        const int to = pass_target(f, from, aimed, dx, dz);
        if (to < 0) return;
        x = f.p[to].x, z = f.p[to].z;
    } else {
        Goal g;
        if (!goal(m, f, g)) return;
        x = g.x, z = g.z;
    }
    // the point must be on the screen: towards a place out of it, the last point of the picture
    x = std::clamp((x - f.cx) * kScale, 4.0, 315.0);
    z = std::clamp((z - f.cz) * kScale, 4.0, 235.0);
    press(out, {0, int(x), int(z), int(x), int(z)});
    out.log = text("place %d,%d", int(x), int(z));
}

// --- The second way to play a match -------------------------------------------------------------------

struct Logic::Moment {
    const Field &f;
    const std::vector<Area> &areas;
    const Goal &goal;
    int kicker;
    bool holding, has_goal, near_goal, look, waits, can_stop, aimed; // `waits`: a restart or a penalty, nobody runs; `can_stop`: not a shoot-out
    double dx, dz;
};

namespace {

// Our player in the direction pushed, seen from `from`.
int player_towards(const Field &f, int from, double dx, double dz) {
    int next = -1;
    double best = 1e9;
    for (int i = 0; i < kPlayers; i++) {
        if (i == from || !ours(f, i) || f.p[i].keeper) continue;
        const double vx = f.p[i].x - f.p[from].x, vz = f.p[i].z - f.p[from].z;
        const double along = vx * dx + vz * dz, across = std::fabs(vx * dz - vz * dx);
        if (along < 4 || across > along * 1.5) continue;
        if (along + 1.5 * across < best) best = along + 1.5 * across, next = i;
    }
    return next;
}

} // namespace

// Without the ball: the one a pass flies to, else the best placed between the ball and our goal. The one we have stays
// unless another is clearly nearer, much nearer while the direction moves him, and for a while after X.
void Logic::pick_defender(const Moment &now, bool aimed) {
    const Field &f = now.f;
    if (ours(f, f.receiver)) {
        selected_ = f.receiver, hand_ = 0;
        return;
    }
    if (hand_ > 0) hand_--;
    else tried_ = 0;
    double x = f.bx, z = f.bz;
    if (f.holder >= 0 && now.has_goal) z += now.goal.z > z ? -20 : 20;
    const int best = nearest_ours(f, x, z, -1), me = selected_;
    if (best < 0 || best == me) return;
    if (ours(f, me) && !f.p[me].keeper) {
        const double gain = std::hypot(f.p[me].x - x, f.p[me].z - z) - std::hypot(f.p[best].x - x, f.p[best].z - z);
        if (hand_ > 0 || gain < (aimed ? 110 : 24)) return;
    }
    selected_ = best;
}

// The match waits. The direction goes from one of our players to another; A held with it draws his run, as the stylus
// does (the game shows it); B forgets it.
void Logic::give_orders(const Moment &now, const Pad &pad, Result &out) {
    const Field &f = now.f;
    int &me = selected_;
    if (!ours(f, me) || f.p[me].keeper) me = nearest_ours(f, f.bx, f.bz, -1);
    if (me < 0) return;
    const auto place = [&](double x, double z, bool first) {
        out.action = {};
        out.action.kind = Action::Path;
        out.action.player = me;
        out.action.first = first;
        out.action.world_x = fixed(x), out.action.world_z = fixed(z);
        point_x_ = x, point_z_ = z;
    };
    if ((pad.down & kA) && !drawing_) {
        if (now.waits) return; // the kicker of a restart keeps his order
        drawing_ = true;
        drawn_ |= 1u << me;
        pen_x_ = f.p[me].x, pen_z_ = f.p[me].z;
        place(pen_x_, pen_z_, true);
    } else if (drawing_) {
        const double step = std::hypot(pen_x_ - point_x_, pen_z_ - point_z_);
        if (!(pad.held & kA)) {
            if (step >= 6) place(pen_x_, pen_z_, false);
            drawing_ = false;
            out.log = text("run of %d drawn", me);
        } else if (now.aimed) {
            pen_x_ += now.dx * 3, pen_z_ += now.dz * 3;
            if (step >= 22) place(pen_x_, pen_z_, false);
        }
    } else if (pad.down & kB) {
        place(f.p[me].x, f.p[me].z, true);
    } else if (now.aimed) { // one player a push, then one every 12 frames
        steer_frames_ = steered_ ? steer_frames_ + 1 : 0;
        if (steer_frames_ == 0 || (steer_frames_ >= 24 && steer_frames_ % 12 == 0))
            if (const int next = player_towards(f, me, now.dx, now.dz); next >= 0) me = next;
    }
    const double x = (drawing_ ? pen_x_ : f.p[me].x) - f.cx, z = (drawing_ ? pen_z_ : f.p[me].z) - f.cz;
    out.given = (x < 40 ? kLeft : x > 216 ? kRight : 0u) | (z < 48 ? kUp : z > 152 ? kDown : 0u); // the view follows
    out.view.player = me;
    out.view.marker_x = int((f.p[me].x - f.cx) * kScale);
    out.view.marker_y = int((f.p[me].z - f.cz) * kScale);
}

void Logic::open_play(const Moment &now, const Pad &pad, Result &out) {
    const Field &f = now.f;
    // L: held as long as the orders last, or a tap to begin and a tap to end.
    const bool l = pad.held & kL, was = orders_;
    if (now.can_stop) out.taken |= kL;
    if (!now.can_stop) orders_ = false;
    else if (l && !l_down_) orders_ = !orders_, l_frames_ = 0;
    else if (l) l_frames_++;
    else if (l_down_ && orders_ && l_frames_ > 15) orders_ = false;
    l_down_ = l;
    if (orders_ != was) {
        const bool unfinished = !orders_ && drawing_ && ours(f, selected_) && std::hypot(pen_x_ - point_x_, pen_z_ - point_z_) >= 6;
        drawing_ = false, ran_ = -1, hand_ = 0;
        out.log = orders_ ? "orders, the match waits" : "the match goes on";
        if (orders_) drawn_ = 0;
        else keep_runs_ = drawn_ != 0;
        if (unfinished) { // L let go before A: the end of the run
            out.action = {};
            out.action.kind = Action::Path;
            out.action.player = selected_;
            out.action.world_x = fixed(pen_x_), out.action.world_z = fixed(pen_z_);
            return;
        }
    }
    if (orders_) {
        out.taken |= kDirections;
        out.view.hints = {{"A", "Path"}, {"B", "Erase"}, {"L", "Play"}};
        give_orders(now, pad, out);
        return;
    }

    if (now.holding) selected_ = f.holder;
    else pick_defender(now, now.aimed);
    const int me = selected_, kicker = now.kicker;
    const bool set_piece = still_ >= 4;
    if (me >= 0) {
        out.view.marker = me != f.holder; // the game has its own arrow over the player with the ball
        out.view.player = me;
        out.view.marker_x = int((f.p[me].x - f.cx) * kScale);
        out.view.marker_y = int((f.p[me].z - f.cz) * kScale);
    }
    target_ = kicker < 0 ? -1 : pass_target(f, kicker, now.aimed, now.dx, now.dz, target_);
    if (kicker >= 0 && target_ < 0 && set_piece) target_ = pass_target(f, kicker, false, 0, 0);
    if (target_ >= 0) {
        out.view.target = true;
        out.view.target_x = int((f.p[target_].x - f.cx) * kScale);
        out.view.target_y = int((f.p[target_].z - f.cz) * kScale);
    }
    const Area *shot = find(now.areas, kAreaShoot), *timeout = find(now.areas, kAreaTimeout);
    if (kicker >= 0) {
        out.view.hints.push_back({"A", "Pass"});
        if (now.near_goal || shot) out.view.hints.push_back({"B", "Shoot"});
    } else {
        out.view.hints.push_back({"A", "Go for the ball"});
        out.view.hints.push_back({"X", "Switch player"});
    }
    if (now.can_stop) out.view.hints.push_back({"L", "Orders"});
    if (timeout) out.view.hints.push_back({"SELECT", "Time-out"});

    if (kicker >= 0 && (pad.down & (kA | kB))) {
        ran_ = -1;
        if (pad.down & kA) {
            if (target_ < 0) return;
            kick(out, f.p[target_].x, f.p[target_].z);
            out.log = text("pass %d to %d", kicker, target_);
        } else if (shot) {
            press(out, *shot);
            out.log = "shot (the game's button)";
        } else if (now.has_goal) {
            kick(out, now.goal.x, now.goal.z);
            out.log = text("%s by %d", now.near_goal ? "shot" : "long ball", kicker);
        }
        return;
    }
    if (timeout && (pad.down & kSelect)) {
        press(out, *timeout);
        out.log = "time-out";
        return;
    }
    if (const Area *tactics = now.holding && (pad.down & kX) ? find(now.areas, kAreaTactics) : nullptr) {
        press(out, *tactics);
        out.log = "tactics";
        return;
    }
    if (kicker < 0 && (pad.down & kX) && me >= 0) {
        int next = now.aimed ? player_towards(f, me, now.dx, now.dz) : -1;
        if (next < 0) { // the next one nearest to the ball, four of them in turn
            tried_ |= 1u << me;
            if (std::popcount(tried_) >= 4) tried_ = 1u << me;
            double best = 1e9;
            for (int i = 0; i < kPlayers; i++) {
                if (!ours(f, i) || f.p[i].keeper || (tried_ >> i & 1)) continue;
                const double d = std::hypot(f.p[i].x - f.bx, f.p[i].z - f.bz);
                if (d < best) best = d, next = i;
            }
        }
        if (next >= 0) selected_ = next;
        hand_ = 150, ran_ = -1;
        out.log = text("player %d", selected_);
        return;
    }
    // What was held to draw a run does not replace it as the match goes on: let go first.
    if (!now.aimed && !(pad.held & kA)) keep_runs_ = false;
    if (me < 0 || set_piece || now.look || now.waits || (keep_runs_ && (drawn_ >> me & 1))) return;
    if (!now.holding && me == f.receiver) return; // he goes for the pass by himself
    if (now.aimed) {
        run(out, me, f.p[me].x + now.dx * 48, f.p[me].z + now.dz * 48);
        ran_ = me;
    } else if (!now.holding && (pad.held & kA)) { // as long as A is held
        run(out, me, f.bx, f.bz);
        ran_ = me;
    } else if (ran_ == me) {
        run(out, me, f.p[me].x, f.p[me].z); // he stops with the direction
        ran_ = -1;
    }
}

// The direction goes through the tactics, A takes the one shown, B leaves.
void Logic::tactics(const std::vector<Area> &areas, const Pad &pad, Result &out) {
    double dx = 0, dz = 0;
    const bool aimed = direction(pad, dx, dz);
    const Area *take = pad.down & kA                                   ? &kTactic
                       : pad.down & kB                                 ? find(areas, kAreaCancel)
                       : aimed && !steered_ && std::fabs(dx) > std::fabs(dz) ? find(areas, dx < 0 ? kAreaLeft : kAreaRight)
                                                                       : nullptr;
    steered_ = aimed;
    choices_ = 0;
    out.taken = kA | kB | kX | kY | kDirections;
    out.view.screen = Screen::Choice;
    out.view.choice = true;
    out.view.area = kTactic;
    out.view.hints.push_back({"A", "Choose"});
    out.view.hints.push_back({"B", "Back"});
    if (take) {
        press(out, *take);
        out.log = text("tactics: %02x", unsigned(take->id));
    }
}

Result Logic::frame(const Memory &m, uint32_t manager, const Pad &pad) {
    Result out;
    if (!heap(m, manager, 0x38)) return reset(), out;
    const bool second = m.u8(manager + kManagerWhich) != 0;
    const uint32_t scene = m.u32(manager + (second ? kManagerSub : kManagerMain));
    if (!heap(m, scene, 0x50)) return reset(), out;
    const uint32_t type = m.u32(scene);
    const uint32_t state = m.u8(scene + kSceneState);
    const bool action = type == kClassAction || type == kClassPenalty;
    if (type == kClassTeams) {
        if (state == 4 && m.u8(scene + kSceneStep) != 0 && choose(read_areas(m), 0x20000, pad, out, false, kAreaNext))
            out.taken = kA | kDirections;
        return out;
    }
    if (!action && type != kClassPlacement && type != kClassTimeout) return reset(), out;

    const bool look = (pad.held & (action ? kY : kL)) != 0; // the directions move the view, as on the console
    const uint32_t directions = look ? 0 : uint32_t(kDirections);
    std::vector<Area> areas = read_areas(m);

    if (type == kClassAction && state == kStateTactics) {
        const uint32_t sub = m.u32(manager + kManagerSub);
        if (heap(m, sub, 4) && m.u32(sub) == kClassTactics) {
            placed_ = -1, going_ = {}, chase_ = 0;
            tactics(areas, pad, out);
            return out;
        }
    }

    const bool placing = type == kClassPlacement && state == kStateFree && !m.u8(scene + kSceneClosed) && !areas.empty();
    if (!placing) placed_ = -1, going_ = {};

    if (!action || state != kStatePlay) {
        chase_ = 0;
        orders_ = drawing_ = false, ran_ = target_ = -1;
        l_down_ = pad.held & kL; // held since before the play: not a tap
        if (placing && place(m, pad, look, out)) {
            choices_ = 0;
            steered_ = true;
            return out;
        }
        const Action moved = out.action;
        if (action)
            std::erase_if(areas, [](const Area &a) { return a.id >= kAreaTimeout && a.id <= kAreaTactics; });
        const int first = !action ? kAreaStart : state == kStateReplay ? kAreaReturn : find(areas, kAreaPower) ? kAreaOk : -1;
        Pad p = pad;
        if (look) p.held &= ~uint32_t(kDirections), p.x = p.y = 0;
        if (choose(areas, state * 256 + m.u8(scene + kSceneStep) + (action ? 0 : 0x10000), p, out, action, first)) {
            out.taken = kA | kB | directions | (action ? kX | kY : kL);
        } else if (choices_ = 0; type == kClassPlacement && (shows_change(state) || state == kStateTap)) {
            out.taken = kA;
            out.view.screen = Screen::Choice;
            out.view.tap = true;
            out.view.hints.push_back({"A", "Continue"});
            if (pad.down & kA) press(out, {0, 160, 120, 160, 120}), out.log = "tap";
        } else if (action && (state == kStatePlace || state == kStatePlayer)) {
            field_choice(m, p, out);
            out.taken = kA | kB | kX | kY | directions;
        }
        if (placing) {
            out.taken |= kX | kY; // the game's own: they move the view, as the directions
            out.view.screen = Screen::Choice;
            out.view.hints.push_back({"X", "Next to the ball"});
            out.view.hints.push_back({"Y", "Away from the ball"});
            out.view.hints.push_back({"R", "Move a player"});
            if (out.action.kind == Action::None) out.action = moved;
        }
        return out;
    }

    choices_ = 0;
    Field f;
    if (!read_field(m, f)) return out;
    out.taken = kA | kB | kX | kY | directions;
    out.view.screen = Screen::Play;
    uint64_t places = uint64_t(fixed(f.bx)) * 31 + uint64_t(fixed(f.bz));
    for (const Player &p : f.p)
        if (p.on) places = places * 1000003u + uint64_t(fixed(p.x)) * 31 + uint64_t(fixed(p.z));
    still_ = places == places_ ? std::min(still_ + 1, 1000) : 0;
    places_ = places;

    const bool holding = ours(f, f.holder);
    // Our player with the ball, or about to get it: the game takes his next kick before the ball is there.
    const int kicker = holding ? f.holder : ours(f, f.receiver) ? f.receiver : -1;
    if (holding && !orders_) selected_ = f.holder;
    if (!ours(f, selected_) || (f.p[selected_].keeper && !holding && selected_ != f.receiver)) selected_ = nearest_ours(f, f.bx, f.bz, -1);
    const int me = selected_;
    if (me >= 0) {
        out.view.marker = me != f.holder; // the game has its own arrow over the player with the ball
        out.view.player = me;
        out.view.marker_x = int((f.p[me].x - f.cx) * kScale);
        out.view.marker_y = int((f.p[me].z - f.cz) * kScale);
    }
    const Area *timeout = find(areas, kAreaTimeout);
    if (timeout) out.taken |= kSelect;
    double dx = 0, dz = 0;
    const bool aimed = !look && direction(pad, dx, dz);
    if (!second_way) steered_ = aimed, orders_ = drawing_ = false; // changed in the menu while the match waited
    Goal there;
    const bool has_goal = goal(m, f, there), near_goal = has_goal && in_range(there, f, kicker);
    if (second_way) {
        // As the first way below: nobody runs while a restart waits for its kicker, nor in a penalty.
        const uint32_t match = m.readable(kMatch, 4) ? m.u32(kMatch) : 0;
        const uint32_t restart = match && m.readable(match + kRestart, 1) ? m.u8(match + kRestart) : 0;
        const bool waits = restart && (f.holder < 0 || restart == kPenalty || restart == kPenaltyOther);
        open_play({f, areas, there, kicker, holding, has_goal, near_goal, look, waits, type == kClassAction, aimed, dx, dz}, pad, out);
        steered_ = aimed;
        return out;
    }
    if (kicker >= 0) {
        out.view.hints.push_back({"A", "Pass"});
        if (near_goal || find(areas, kAreaShoot)) out.view.hints.push_back({"B", "Shoot"});
    } else {
        out.view.hints.push_back({"A", "Go for the ball"});
        out.view.hints.push_back({"X", "Switch player"});
    }
    if (timeout) out.view.hints.push_back({"SELECT", "Time-out"});

    if (kicker >= 0 && (pad.down & kA)) {
        const int to = pass_target(f, kicker, aimed, dx, dz);
        if (to >= 0) {
            kick(out, f.p[to].x, f.p[to].z);
            out.log = text("pass %d to %d", kicker, to);
        }
        chase_ = 0;
        return out;
    }
    if (kicker >= 0 && (pad.down & kB)) {
        if (const Area *t = find(areas, kAreaShoot)) { // the game's own button
            press(out, *t);
            out.log = "shot (the game's button)";
        } else if (has_goal) {
            kick(out, there.x, there.z);
            out.log = text("%s by %d", near_goal ? "shot" : "long ball", kicker);
        }
        return out;
    }
    if (timeout && (pad.down & kSelect)) {
        press(out, *timeout);
        out.log = "time-out";
        return out;
    }
    const Area *tactics = holding && (pad.down & kX) ? find(areas, kAreaTactics) : nullptr;
    if (tactics) { // the matches of 11; the game ignores it while the team has no tactic to use
        press(out, *tactics);
        out.log = "tactics";
        return out;
    }
    if (!holding && (pad.down & kX)) {
        selected_ = nearest_ours(f, f.bx, f.bz, me);
        chase_ = 0;
        out.log = text("player %d", selected_);
        return out;
    }
    // A restart, and its kicker is not at the ball yet: a run asked now would take him away, and a penalty waits for
    // ever. In a penalty that holds once he is on the ball too, until the game asks where to shoot.
    const uint32_t match = m.readable(kMatch, 4) ? m.u32(kMatch) : 0;
    const uint32_t restart = match && m.readable(match + kRestart, 1) ? m.u8(match + kRestart) : 0;
    if (restart && (f.holder < 0 || restart == kPenalty || restart == kPenaltyOther)) {
        chase_ = 0;
        return out;
    }
    if (kicker < 0 && (pad.down & kA) && me >= 0) {
        chase_ = 45;
        out.log = text("%d goes for the ball", me);
    }
    // The run, on every frame the direction is held; while a set piece waits for its kick, the
    // direction only aims.
    if (me < 0 || still_ >= 4) return out;
    if (aimed) {
        run(out, me, f.p[me].x + dx * 48, f.p[me].z + dz * 48);
        chase_ = 0;
    } else if (chase_ > 0) {
        run(out, me, f.bx, f.bz);
        chase_--;
    }
    return out;
}

} // namespace game::button_play
