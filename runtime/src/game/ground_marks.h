// What the techniques leave on the pitch (docs/IE3-MATCH.md, "The marks on the pitch"): burnt grass, ice, torn turf.
// Strong for a few seconds, then a trace that fades. Here: which technique does what, and the marks of the match being
// played, as the DS engine's ground_marks.h. ground_marks_hook.cpp reads the match, video/pitch_marks.h draws them.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace game::ground {

enum class Kind : int { None = 0, Fire = 1, Ice = 2, Force = 3 };
struct Effect {
    Kind first = Kind::None, second = Kind::None; // `second`: the other half of a technique of fire and ice
    float size = 1;
    explicit operator bool() const { return first != Kind::None; }
};

// The number of its film (command.dat, 0x1C): 100xxx and 104xxx a shot, 101xxx a dribble, 102xxx a block, 103xxx a
// save. One on a ball already shot ends in 9. Those of the first two games keep their number.
inline bool is_technique(uint32_t film) { return film >= 100000 && film < 105000; }
inline bool is_shot(uint32_t film) { return film / 1000 == 100 || film / 1000 == 104; }
inline bool is_goal(uint32_t film) { return film / 10000 == 12; }

inline Effect effect_of(uint32_t film, int power) {
    static constexpr uint32_t kFire[] = {
        10002, 10006, 10010, 10016, 10025, 10034, 10036, 10040, 10044, 10050, 10051, 10055, 10059, 10081, 10083, 10091, 10094, // shots
        10402, 10406, 10422, 10427, 10441,
        10106, 10126, 10141, 10145,                             // dribbles
        10218, 10230, 10232, 10233, 10240, 10247, 10260, 10269, // blocks
        10302, 10320, 10325, 10328, 10345};                     // saves
    static constexpr uint32_t kIce[] = {
        10019, 10043, 10061, 10088, 10097, // shots
        10128, 10223, 10251, 10254, 10346};
    static constexpr uint32_t kBoth[] = {10075, 10089, 10098, 10099};
    static constexpr uint32_t kForce[] = {10203, 10219, 10220, 10229, 10235, 10256}; // blocks that shake or crush the ground
    const uint32_t row = film / 10;
    const auto in = [&](const auto &list) { return std::find(std::begin(list), std::end(list), row) != std::end(list); };
    const float size = 0.85f + 0.4f * std::clamp(float(power) / 110.0f, 0.0f, 1.0f);
    if (in(kBoth)) return {Kind::Fire, Kind::Ice, size};
    if (in(kFire)) return {Kind::Fire, Kind::None, size};
    if (in(kIce)) return {Kind::Ice, Kind::None, size};
    // A strong shot, whatever it is made of.
    if (in(kForce) || (is_shot(film) && power >= 70)) return {Kind::Force, Kind::None, size};
    return {};
}

// Places and lengths in units of the pitch, a pixel of the small screen (a player is some 24 high).
struct Mark {
    float x = 0, z = 0, dx = 1, dz = 0; // where it begins, and which way it goes
    float length = 0, width = 1, seed = 0;
    Kind kind = Kind::None;
    float strong = 0, left = 0, grown = 1; // the flames or the frost, the trace, how much of its width is there
};
constexpr int kMost = 8;
struct Marks {
    std::array<Mark, kMost> of{};
    int count = 0;
};

constexpr int kStrong = 90, kFades = 30, kLasts = 900; // in frames of the match, 30 a second

// A film moves the match's clock on by some 2700 at most, 30 for a second of the scoreboard: more is another moment.
constexpr int64_t kJump = 3 * 60 * 30;

// What of the match is read each frame.
struct Moment {
    uint32_t film = 0;  // the number of the film shown, a technique's or not; 0: none
    int power = 0;
    bool play = false;  // the match seen from above is shown
    float x = 0, z = 0; // the ball
    bool held = false;  // somebody has it
    int64_t clock = 0;  // the scoreboard's time, 30 a second
};

class Ground {
public:
    void clear() { *this = {}; }

    void frame(const Moment &now) {
        // The match began again, or a quick save or the rewind put another moment back.
        if (now.clock < clock_ || now.clock > clock_ + kJump) kept_.clear(), rolls_ = 0, due_ = {}, goal_ = false;
        const bool runs = now.clock != clock_;
        clock_ = now.clock;
        // A goal, then the game may show the shot again with the clock stopped: what is on the pitch is enough.
        if (is_goal(now.film)) goal_ = true, goal_clock_ = now.clock, due_ = {}, rolls_ = 0;
        if (goal_ && now.clock > goal_clock_) goal_ = false;
        if (is_technique(now.film)) {
            if (now.film != film_) {
                film_ = now.film, shown_ = 0, effect_ = effect_of(now.film, now.power);
                if (effect_ && !goal_) due_ = effect_, shot_ = is_shot(now.film); // a save shown right after does not undo it
            }
            shown_++;
            return;
        }
        film_ = 0, effect_ = {};
        if (!now.play) return;
        if (due_) land(now);
        follow(now);
        for (Kept &k : kept_) k.age += runs || k.age < kStrong; // the trace waits when the match does
        std::erase_if(kept_, [](const Kept &k) { return k.age >= kLasts; });
        last_x_ = now.x, last_z_ = now.z;
    }

    // On the match seen from above.
    Marks field() const {
        Marks out;
        for (const Kept &k : kept_) {
            if (out.count == kMost) break;
            const float age = float(k.age);
            Mark m;
            m.x = k.x, m.z = k.z, m.dx = k.dx, m.dz = k.dz, m.length = k.length, m.width = k.width;
            m.kind = k.kind, m.seed = k.seed;
            m.strong = std::clamp((float(kStrong) - age) / float(kFades), 0.0f, 1.0f);
            m.left = std::clamp((float(kLasts) - age) / float(kLasts - kStrong), 0.0f, 1.0f);
            m.left = std::sqrt(m.left); // seen for most of its time, then gone
            m.grown = 0.35f + 0.65f * std::min(1.0f, age / 7.0f);
            out.of[size_t(out.count++)] = m;
        }
        return out;
    }
    // In the technique's own film, whose players are around the middle.
    Marks film() const {
        Marks out;
        const float at = std::clamp((float(shown_) - 35) / 40, 0.0f, 1.0f);
        if (!effect_ || at <= 0) return out;
        for (const Kind kind : {effect_.first, effect_.second}) {
            if (kind == Kind::None) continue;
            Mark m;
            m.x = effect_.second == Kind::None ? 0.0f : out.count ? 16.0f : -16.0f;
            m.width = 30 * effect_.size, m.kind = kind, m.seed = float(film_ % 97) + float(out.count) * 31;
            m.strong = m.left = std::min(1.0f, at * 3), m.grown = 0.3f + 0.7f * at;
            out.of[size_t(out.count++)] = m;
        }
        return out;
    }

private:
    static constexpr float kSpot = 16.6f, kTrail = 6.0f; // half their width

    struct Kept {
        float x, z, dx, dz, length, width, seed;
        Kind kind;
        int age;
    };
    std::vector<Kept> kept_;
    Effect effect_, due_;
    uint32_t film_ = 0;
    int shown_ = 0, rolls_ = 0, serial_ = 0;
    bool shot_ = false, goal_ = false;
    int64_t clock_ = 0, goal_clock_ = 0;
    float last_x_ = 0, last_z_ = 0, from_x_ = 0, from_z_ = 0;

    void add(const Kept &k) {
        if (kept_.size() == size_t(kMost))
            kept_.erase(std::max_element(kept_.begin(), kept_.end(), [](const Kept &a, const Kept &b) { return a.age < b.age; }));
        kept_.push_back(k);
    }
    // Back on the pitch: where the ball is.
    void land(const Moment &now) {
        for (const Kind kind : {due_.first, due_.second}) {
            if (kind == Kind::None) continue;
            const float side = due_.second == Kind::None ? 0.0f : kind == due_.first ? -9.0f : 9.0f;
            add({now.x + side, now.z, 1, 0, 0, kSpot * due_.size, float(++serial_ * 37 % 101), kind, 0});
        }
        rolling_ = shot_ ? due_ : Effect{};
        rolls_ = shot_ ? 1 : 0;
        from_x_ = last_x_ = now.x, from_z_ = last_z_ = now.z;
        due_ = {};
    }
    // Behind a shot, a trail as far as it goes in a straight line with nobody on it.
    Effect rolling_;
    void follow(const Moment &now) {
        if (!rolls_) return;
        const float dx = now.x - from_x_, dz = now.z - from_z_, gone = std::hypot(dx, dz);
        const float step = std::hypot(now.x - last_x_, now.z - last_z_);
        if (now.held || rolls_ > 120 || step > 60) {
            rolls_ = gone < 12 && now.held && rolls_ < 20 ? rolls_ + 1 : 0; // the shooter still has it for a moment
            return;
        }
        rolls_++;
        if (gone < 12) return;
        Kept *trail = trail_ == serial_ && !kept_.empty() ? &kept_.back() : nullptr;
        if (!trail) {
            const Kind kind = rolling_.second != Kind::None ? rolling_.second : rolling_.first;
            add({from_x_, from_z_, dx / gone, dz / gone, 0, kTrail * rolling_.size, float(++serial_ * 37 % 101), kind, 0});
            trail_ = serial_, trail = &kept_.back();
        }
        const float along = dx * trail->dx + dz * trail->dz, off = std::fabs(dx * trail->dz - dz * trail->dx);
        if (along < trail->length - 2 || off > 6 + gone * 0.05f) return void(rolls_ = 0); // stopped, or turned away
        trail->dx = dx / gone, trail->dz = dz / gone, trail->length = gone;
    }
    int trail_ = -1;
};

} // namespace game::ground
