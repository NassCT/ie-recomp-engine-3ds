// The speedrun timer and the match statistics (runtime/src/frontend/speedrun.h, match_stats.h, speedrun_game.h
// Ie3Run), the DS engine's speedrun_test.cpp on the 3DS's frame rate, plus IE3's milestones read from its
// memory state. Prints one line per failed check and "ok" at the end; exits with 1 if any failed.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "frontend/frontend.h"
#include "frontend/ie3_match_memory.h"
#include "frontend/json_value.h"
#include "frontend/match_stats.h"
#include "frontend/speedrun.h"
#include "frontend/speedrun_game.h"

namespace {

int g_failures = 0;

void expect(bool ok, const char *what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++g_failures;
    }
}

void run_frames(frontend::speedrun::Timer &t, int n) {
    t.add_frames(n);
}

void test_format() {
    expect(frontend::speedrun::format(0) == "0:00.000", "format 0");
    expect(frontend::speedrun::format(60) == "0:01.003", "format one second of 3DS frames (59.831 a second)");
    expect(frontend::speedrun::format(215393) == "1:00:00.010", "format an hour with hours");
    expect(frontend::speedrun::format(-60, true) == "-0:01.003", "negative delta");
    expect(frontend::speedrun::format(60, true) == "+0:01.003", "positive delta");
}

void test_runs(const std::string &dir) {
    const std::filesystem::path file = std::filesystem::path(dir) / "splits.json";
    frontend::speedrun::Timer t;
    std::string error;
    expect(t.load(file, error), "a missing file is no error");
    t.add_frames(1);
    expect(t.frames() == 0, "nothing counted before the start");
    t.start();
    run_frames(t, 600);
    expect(t.split("Chapter 2", "chapter:2"), "first split");
    expect(!t.split("Chapter 2", "chapter:2"), "the same milestone splits once");
    run_frames(t, 900);
    expect(t.split("Win: A", "win:a"), "second split");
    expect(t.splits().size() == 2 && t.splits()[1].frames == 1500, "split times are run times");
    expect(t.colour(0) == frontend::speedrun::SplitColour::None, "no colour without a personal best");
    expect(t.finish(), "the first run becomes the personal best");
    expect(t.attempts() == 1, "one attempt");
    expect(t.save(file, "IE3", "Any%", error), "saved");
    expect(std::filesystem::exists(std::filesystem::path(dir) / "splits.lss"), "the LiveSplit file is written next to it");

    // A second run, loaded from the file: faster first segment (gold), slower second.
    frontend::speedrun::Timer u;
    expect(u.load(file, error), "load");
    expect(u.personal_best().size() == 2 && u.personal_best()[1].frames == 1500, "personal best read back");
    expect(u.best_segment("win:a") == 900, "best segment read back");
    u.start();
    run_frames(u, 500);
    int64_t live = 0;
    expect(u.live_delta(live) && live == -100, "live delta against the next split");
    expect(u.next_split_name() == "Chapter 2", "next split name");
    u.split("Chapter 2", "chapter:2");
    expect(u.colour(0) == frontend::speedrun::SplitColour::Gold, "a better segment is gold");
    run_frames(u, 1100);
    u.split("Win: A", "win:a");
    int64_t d = 0;
    expect(u.delta(1, d) && d == 100, "delta of the second split");
    expect(u.colour(1) == frontend::speedrun::SplitColour::BehindLosing, "behind and losing time");
    expect(!u.finish(), "a slower run does not replace the personal best");
    expect(u.personal_best()[1].frames == 1500, "personal best kept");
    expect(u.best_segment("chapter:2") == 500, "best segment lowered by the slower run's good segment");

    // An assisted run never becomes the personal best, however fast.
    u.start();
    run_frames(u, 100);
    u.assist("rewind");
    u.assist("rewind");
    expect(u.assist_reasons().size() == 1, "a reason is recorded once");
    u.split("Chapter 2", "chapter:2");
    run_frames(u, 100);
    u.split("Win: A", "win:a");
    u.split("Win: B", "win:b");
    expect(u.colour(0) != frontend::speedrun::SplitColour::Gold, "no gold in an assisted run");
    expect(u.best_segment("chapter:2") == 500, "an assisted run does not change best segments");
    expect(!u.finish(), "an assisted run is not recorded");
    expect(u.personal_best().size() == 2, "personal best untouched by the assisted run");

    // Further (more splits) beats faster.
    u.start();
    run_frames(u, 700);
    u.split("Chapter 2", "chapter:2");
    run_frames(u, 1000);
    u.split("Win: A", "win:a");
    run_frames(u, 10);
    u.split("Win: B", "win:b");
    expect(u.colour(1) == frontend::speedrun::SplitColour::BehindLosing, "behind");
    expect(u.finish(), "a run with more splits is the new personal best");
    expect(u.save(file, "IE3", "Any%", error), "saved again");
    std::ifstream f(file, std::ios::binary);
    std::stringstream text;
    text << f.rdbuf();
    frontend::json::JVal doc;
    expect(frontend::json::parse_json(text.str(), doc), "the splits file is JSON");
    const frontend::json::JVal *segs = doc.find("segments");
    expect(segs && segs->is_array() && segs->arr.size() == 3, "three segments in the file");
    if (segs && segs->arr.size() == 3) {
        const frontend::json::JVal *time = segs->arr[2].find("time");
        expect(time && time->as_string() == "0:28.580", "segment time text");
    }
    const frontend::json::JVal *last = doc.find("last_run");
    const frontend::json::JVal *assisted = last ? last->find("assisted") : nullptr;
    expect(assisted && assisted->as_bool(true) == false, "last run not assisted");
    std::string lss = u.to_lss("IE3 <Ogre>", "Any%");
    expect(lss.find("<GameName>IE3 &lt;Ogre&gt;</GameName>") != std::string::npos, "LSS escapes the game name");
    expect(lss.find("<Name>Win: B</Name>") != std::string::npos, "LSS has the segments");
    expect(lss.find("<GameTime>00:00:28.5800000</GameTime>") != std::string::npos, "LSS game time");

    u.start();
    run_frames(u, 10);
    u.reset();
    expect(!u.running() && u.frames() == 0 && u.splits().empty(), "reset drops the run");
}

frontend::MatchSample sample(int holder, int team_of_holder, float bx, float by) {
    frontend::MatchSample s;
    s.open_play = true;
    for (int i = 0; i < 22; ++i) {
        s.team[i] = i < 11 ? 0 : 1;
        s.tp[i] = 50;
    }
    s.holder = holder;
    s.holder_team = team_of_holder;
    s.holder_keeper = holder == 0 || holder == 11;
    s.ball_x = bx;
    s.ball_y = by;
    s.have_keeper[0] = s.have_keeper[1] = true;
    s.keeper_x[0] = 308;
    s.keeper_y[0] = 690;  // our keeper at the bottom
    s.keeper_x[1] = 308;
    s.keeper_y[1] = 30;   // theirs at the top
    return s;
}

void test_match() {
    frontend::MatchStatsTracker m;
    // We hold the ball 300 frames, pass (player 5 -> 7), then shoot; their keeper catches it.
    for (int i = 0; i < 300; ++i) m.sample(sample(5, 0, 300, 400));
    for (int i = 0; i < 20; ++i) m.sample(sample(-1, -1, 300, 380 - i));
    for (int i = 0; i < 100; ++i) m.sample(sample(7, 0, 300, 200));
    for (int i = 0; i < 30; ++i) m.sample(sample(-1, -1, 300, 200 - i * 5.5f));  // reaches y 40: a shot
    m.sample(sample(11, 1, 308, 32));  // the keeper's catch
    for (int i = 0; i < 99; ++i) m.sample(sample(11, 1, 308, 32));
    const auto &us = m.team(0);
    const auto &them = m.team(1);
    expect(us.passes == 1, "one pass");
    expect(us.shots == 1, "one shot");
    expect(them.saves == 1, "one save");
    expect(them.balls_won == 1, "the catch wins the ball");
    expect(m.possession_percent(0) == 80, "possession 400 / 500 frames");
    // They lose it to a tackle, we score: a goal counts a shot even without a flight seen.
    m.sample(sample(3, 0, 300, 300));
    expect(us.balls_won == 1, "a tackle wins the ball");
    frontend::MatchSample goal = sample(-1, -1, 300, 20);
    goal.goals[0] = 1;
    m.sample(goal);
    expect(us.goals == 1 && us.shots == 2, "a goal is also a shot");
    // A technique: a player spends TP.
    frontend::MatchSample tech = sample(3, 0, 300, 300);
    tech.goals[0] = 1;
    tech.tp[3] = 30;
    m.sample(tech);
    tech.tp[3] = 31;  // TP coming back is not a technique
    m.sample(tech);
    expect(us.techniques == 1 && them.techniques == 0, "one technique");
    expect(us.tp_spent == 20 && them.tp_spent == 0, "actual TP cost, recovery does not erase it");
    tech.who[3] = 14;
    tech.tp[3] = 12;
    m.sample(tech);
    expect(us.techniques == 1 && us.tp_spent == 20, "a replaced actor is not a technique or TP spent");
    // Out of open play (a set piece): no possession counted.
    const int64_t before = us.possession_frames;
    frontend::MatchSample set = tech;
    set.goals[0] = 1;
    set.open_play = false;
    m.sample(set);
    expect(us.possession_frames == before, "no possession outside open play");
    m.reset();
    expect(m.team(0).goals == 0 && m.possession_percent(0) == -1 && m.possession_percent(1) == -1, "reset, no possession yet");
    m.sample(sample(3, 0, 300, 300));
    for (int i = 0; i < 7; ++i) m.sample(sample(21, 1, 300, 300));
    expect(m.possession_percent(0) == 13 && m.possession_percent(1) == 87, "shares add to 100");
    m.reset();
    auto held = sample(3, 0, 300, 300);
    held.have_keeper[1] = false;
    auto loose = sample(-1, -1, 0, 0);
    loose.have_keeper[1] = false;
    loose.keeper_x[1] = loose.keeper_y[1] = 0;
    m.sample(held);
    m.sample(loose);
    expect(m.team(0).shots == 0, "no phantom shot against an unknown keeper");
    loose.have_keeper[1] = true;
    m.sample(loose);
    expect(m.team(0).shots == 1, "a shot becomes known when its actual goal area is known");

    // IE3: a shot the game shows (shot_team) counts even with no kick seen; the cut-in that follows (not open
    // play, longer than a flight) does not end it, so the keeper's catch is a save.
    frontend::MatchStatsTracker t;
    for (int i = 0; i < 10; ++i) t.sample(sample(-1, -1, 300, 400));
    frontend::MatchSample shown = sample(-1, -1, 300, 400);
    shown.shot_team = 0;
    shown.open_play = false;
    t.sample(shown);
    t.sample(shown);  // the same shot: counted once
    frontend::MatchSample cut = sample(-1, -1, 300, 400);
    cut.open_play = false;
    for (int i = 0; i < 1000; ++i) t.sample(cut);
    t.sample(sample(11, 1, 308, 32));
    expect(t.team(0).shots == 1 && t.team(1).saves == 1, "a shown shot, then the keeper's save");
}

void test_training_targets() {
    frontend::MatchStatsTracker m;
    expect(!m.training().measured && !m.training().goals_reached(), "nothing observed yet");
    auto s = sample(3, 0, 300, 300);
    s.goals[0] = 4;  // already four goals when we join: they do not earn a target
    m.sample(s);
    expect(m.training().measured && m.training().goals == 0, "baseline is the first observed score");
    s.tp[3] = 40; m.sample(s);
    s.tp[3] = 30; m.sample(s);
    s.tp[3] = 20; s.goals[0] = 5; m.sample(s);
    const auto achieved = m.training();
    expect(achieved.techniques_reached() && achieved.budget_reached() && !achieved.goals_reached(),
           "three techniques, one goal within the budget");
    s.tp[3] = 5; s.goals[0] = 6; m.sample(s);
    expect(m.training().goals_reached() && !m.training().budget_reached(), "two goals, budget exceeded");
    m.reset();
    expect(!m.training().measured && !m.training().budget_reached(), "new match clears all local progress");
}

// A guest memory made of the pages a test writes (ie3_match_memory.h reads through it).
struct FakeMemory {
    std::map<uint32_t, std::vector<uint8_t>> pages;
    uint8_t *at(uint32_t addr) {
        auto &page = pages[addr & ~0xFFFu];
        if (page.empty()) page.assign(0x1000, 0);
        return page.data() + (addr & 0xFFFu);
    }
    void w8(uint32_t a, uint8_t v) { *at(a) = v; }
    void w16(uint32_t a, uint16_t v) { std::memcpy(at(a), &v, 2); }
    void w32(uint32_t a, uint32_t v) { std::memcpy(at(a), &v, 4); }
    bool readable(uint32_t addr, uint32_t size) const {
        for (uint64_t p = addr & ~0xFFFull; p < uint64_t(addr) + size; p += 0x1000)
            if (!pages.count(uint32_t(p))) return false;
        return true;
    }
    uint8_t u8(uint32_t a) const { return pages.at(a & ~0xFFFu)[a & 0xFFFu]; }
    uint16_t u16(uint32_t a) const { return uint16_t(u8(a) | (u8(a + 1) << 8)); }
    uint32_t u32(uint32_t a) const { return uint32_t(u16(a)) | (uint32_t(u16(a + 2)) << 16); }
};

// IE3's match memory (ie3_match_memory.h): a 4v4 as the game lays it out, read into a sample.
void test_ie3_match_memory() {
    namespace im = frontend::ie3_match;
    FakeMemory m;
    const uint32_t roster = 0x1528E564, array = 0x14CAED00;
    m.w32(im::kVaRosterPtr, roster);
    m.w32(roster + im::kRosterArray, array);
    m.w16(roster + im::kRosterCount, 32);
    for (int k = 0; k < 32; ++k) m.w32(array + 4 * k, 0);
    // ids 0-3 ours, 16-19 theirs; place 1 the keeper; positions in 20.12
    const int ids[8] = {0, 1, 2, 3, 16, 17, 18, 19};
    for (int k = 0; k < 8; ++k) {
        const uint32_t p = 0x14CAD980 + 0x98 * k, rec = 0x14CAEE00 + 0x6C * k, pos = 0x08B5C60C + 0x20 * k;
        m.w32(array + 4 * ids[k], p);
        m.w32(p + im::kPlayerMatch, rec);
        m.w32(p + im::kPlayerPosition, pos);
        m.w16(rec + im::kMatchTp, uint16_t(50 + k));
        m.w8(rec + im::kMatchTeam, k < 4 ? 0 : 1);
        m.w8(rec + im::kMatchPlace, uint8_t(k % 4 + 1));
        m.w32(pos + im::kPositionX, uint32_t((256 + k) << 12));
        m.w32(pos + im::kPositionZ, uint32_t(k < 4 ? 333 << 12 : 43 << 12));
    }
    m.w32(im::kVaBall + im::kBallX, 255u << 12);
    m.w32(im::kVaBall + im::kBallZ, 224u << 12);
    m.w32(im::kVaBall + im::kBallHolder, 17);
    // the scene: action + 4v4 play
    const uint32_t play = 0x15000000, main = 0x15000100, sub = 0x15000200;
    m.w32(im::kVaPlayScene, play);
    m.w32(play + im::kPlaySceneMain, main);
    m.w32(play + im::kPlaySceneSub, sub);
    m.w32(main, im::kVtMainPlayAction);
    m.w32(sub, im::kVtSubPlayActionMini);
    frontend::MatchSample s;
    expect(im::read_sample(m, s), "the match memory is read");
    expect(s.holder == 17 && s.holder_team == 1 && !s.holder_keeper, "their player 17 holds the ball");
    expect(s.team[0] == 0 && s.team[3] == 0 && s.team[16] == 1 && s.team[19] == 1 && s.team[4] == -1,
           "teams by id, -1 off the field");
    expect(s.tp[16] == 54 && s.tp[0] == 50, "TP by id");
    expect(s.have_keeper[0] && s.have_keeper[1] && s.keeper_x[0] == 256 && s.keeper_y[0] == 333 && s.keeper_x[1] == 260 &&
               s.keeper_y[1] == 43,
           "the keepers are the players of place 1");
    expect(s.ball_x == 255 && s.ball_y == 224 && s.open_play, "the ball, in open play");
    expect(s.who[0] != 0 && s.who[0] != s.who[16], "actual roster actors have different identities");
    // The same roster memory can be reused for a different player: a lower TP is not a spend.
    const uint32_t first = m.u32(array), first_rec = m.u32(first + im::kPlayerMatch);
    frontend::MatchStatsTracker tracker;
    tracker.sample(s);
    m.w16(first_rec + im::kMatchTp, 20);
    frontend::MatchSample used;
    expect(im::read_sample(m, used) && used.who[0] == s.who[0], "same actor after TP decrease");
    tracker.sample(used);
    m.w32(first + im::kPlayerName, 0x41414141u);
    m.w16(first_rec + im::kMatchTp, 10);
    frontend::MatchSample replacement;
    expect(im::read_sample(m, replacement) && replacement.who[0] != used.who[0], "name detects reused roster actor");
    tracker.sample(replacement);
    expect(tracker.team(0).tp_spent == 30, "only the real TP decrease of the original actor counted");
    m.w32(array + 16 * 4, 0);
    frontend::MatchSample one_keeper;
    expect(im::read_sample(m, one_keeper) && one_keeper.have_keeper[0] && !one_keeper.have_keeper[1], "each keeper is independent");
    m.w32(sub, 0x00F3E21C);  // a duel (SubPlayEncount)
    m.w32(im::kVaBall + im::kBallHolder, 0xFFFFFFFFu);
    frontend::MatchSample duel;
    expect(im::read_sample(m, duel) && !duel.open_play && duel.holder == -1 && duel.holder_team == -1,
           "a duel: not open play, nobody holds the ball");
    m.w32(sub, im::kVtSubPlayShootGK);  // their 17 shot: our keeper's menu
    m.w32(im::kVaBall + im::kBallLastTouch, 17);
    frontend::MatchSample gk;
    expect(im::read_sample(m, gk) && gk.shot_team == 1 && !gk.open_play, "the keeper's menu: their shot");
    m.w32(sub, im::kVtSubPlayAction11v11);
    m.w32(main, im::kVtMainPlayShot);  // our 3 shot from the kick-off spot
    m.w32(im::kVaBall + im::kBallLastTouch, 3);
    frontend::MatchSample shot;
    expect(im::read_sample(m, shot) && shot.shot_team == 0, "the shot scene: our shot");
    m.w32(im::kVaRosterPtr, 0);
    frontend::MatchSample none;
    expect(!im::read_sample(m, none), "no roster: nothing read");
}


// IE3's state as ie3_save::parse_memory_window reads it.
frontend::ie3_save::Ie3MemoryState scene(uint8_t id, int chapter = 3, int step = 30500) {
    frontend::ie3_save::Ie3MemoryState st;
    st.valid = true;
    st.scene_id = id;
    st.live_chapter = uint8_t(chapter);
    st.story_step = step;
    return st;
}

constexpr uint64_t kSecond = frontend::speedrun::kTicksPerSecond;

void test_training_timeline() {
    namespace ie3 = frontend::ie3_save;
    frontend::speedrun::Ie3Run r;
    r.set_enabled(false, true);  // training does not require the timer
    r.clock(kSecond);
    r.state(scene(ie3::kScenePlay));
    r.set_detailed(true);
    r.match_sample(sample(3, 0, 300, 300));
    frontend::speedrun::MatchView v;
    expect(r.match_view(v) && !v.training_interrupted && v.stats->training().measured, "fresh match targets");
    r.assist("fast_forward");
    expect(r.match_view(v) && !v.training_interrupted, "accelerating does not replay frames");
    r.assist("rewind");
    expect(r.match_view(v) && v.training_interrupted, "rewind interrupts targets even with the timer disabled");
    r.game_restarted();
    r.state(scene(ie3::kScenePlay));
    expect(r.match_view(v) && !v.training_interrupted && !v.stats->training().measured, "next match starts fresh");
}

// A rewind or a state loaded in a match: its statistics go back with the game, and are not counted twice.
void test_stats_back_in_time() {
    namespace ie3 = frontend::ie3_save;
    frontend::speedrun::Ie3Run r;
    r.set_enabled(false, true);
    constexpr uint64_t kFrame = frontend::speedrun::kTicksPerFrame;
    ie3::Ie3MemoryState play = scene(ie3::kScenePlay), town = scene(ie3::kSceneAdventure);
    int goals = 0, tp = 90;
    uint64_t ticks = 100 * kSecond;
    const auto frames = [&](int n) {
        for (int i = 0; i < n; ++i) {
            r.clock(ticks += kFrame);
            frontend::MatchSample s;
            s.open_play = true;
            s.goals[0] = goals;
            s.holder = 3;
            s.holder_team = s.team[3] = 0;
            s.tp[3] = tp;
            r.match_sample(s);
        }
    };
    const auto stats = [&] {
        frontend::speedrun::MatchView v;
        return r.match_view(v) ? v.stats->team(0) : frontend::TeamMatchStats{};
    };
    r.clock(ticks);
    r.state(play);
    frames(600);
    const uint64_t saved = ticks; // a state saved here: no goal, no technique
    const int64_t held = stats().possession_frames;
    for (int again = 0; again < 3; ++again) {
        tp = 60;
        frames(60);
        goals = 1;
        frames(300);
        expect(stats().goals == 1 && stats().shots == 1 && stats().techniques == 1, "a goal and a technique");
        expect(std::llabs(stats().possession_frames - held - 360) <= 60, "the time with the ball is not counted twice");
        ticks = saved;
        goals = 0;
        tp = 90;
        frames(1);
        expect(stats().goals == 0 && stats().shots == 0 && stats().techniques == 0, "a state loaded: as they were then");
    }
    // From the pause menu, the game may load before the clock is read again: a state of this match, then one of
    // the street, which gives no card.
    const auto pause = [&] {
        for (int i = 0; i < 30; ++i) r.clock(ticks, false);
    };
    goals = 1;
    frames(300);
    pause();
    ticks = saved;
    goals = 0;
    frames(1);
    expect(stats().goals == 0 && stats().shots == 0, "a state loaded from the pause menu: as they were then");
    frames(700);
    pause();
    ticks = 50 * kSecond;
    r.clock(ticks);
    r.state(town);
    expect(!r.in_match() && !r.take_card(), "a match left from the pause menu gives no card");
    ticks = saved;
    r.clock(ticks);
    r.state(play);
    // Time spent in the pause menu is no jump: nothing changes.
    frames(60);
    const int64_t before_pause = stats().possession_frames;
    pause();
    frames(1);
    expect(stats().possession_frames == before_pause + 1, "the pause menu leaves the statistics");
    // Rewind, a few frames at a time, then play on.
    tp = 60;
    frames(300);
    for (int i = 0; i < 40; ++i) {
        ticks -= 11 * kFrame;
        if (i == 20) tp = 90;
        frames(1);
    }
    expect(stats().techniques == 0, "rewind takes the technique back");
    // A state of the street loaded in the match: the match is left, with no card; and back in it.
    ticks = 50 * kSecond;
    r.clock(ticks);
    r.state(town);
    expect(!r.in_match() && !r.take_card(), "a match left by a state gives no card");
    ticks = saved;
    r.clock(ticks);
    r.state(play);
    frames(1);
    expect(r.in_match() && std::llabs(stats().possession_frames - held) <= 60, "back in the match: its statistics again");
    // A goal replay shows an earlier moment, then the match goes on: nothing changes, and its end is its end.
    const int64_t before_replay = stats().possession_frames;
    r.clock(saved - 3 * kSecond, false, true);
    frames(1);
    expect(stats().possession_frames == before_replay + 1, "a goal replay leaves the statistics");
    // A state never seen: counted from there.
    ticks = 5000 * kSecond;
    frames(1);
    expect(stats().possession_frames == 1, "a moment never seen starts at zero");
    // The end of the match still gives its card.
    frames(700);
    r.state(town);
    expect(r.take_card(), "the card at the end of the match");
}

// A story scene between the halves (Unicorn, step 71200): the Play scene ends and a second one plays the rest.
void test_half_time_scene() {
    namespace ie3 = frontend::ie3_save;
    frontend::speedrun::Ie3Run r;
    std::vector<std::string> logs;
    r.on_log = [&](const std::string &line) { logs.push_back(line); };
    uint64_t ticks = 100 * kSecond;
    ie3::Ie3MemoryState play = scene(ie3::kScenePlay, 7, 71200), town = scene(ie3::kSceneAdventure, 7, 71200);
    play.opponent_team_name = "Unicorn";
    const auto frames = [&](int n, int home, int away) {
        for (int i = 0; i < n; ++i) {
            r.clock(ticks += frontend::speedrun::kTicksPerFrame);
            frontend::MatchSample s;
            s.goals[0] = home;
            s.goals[1] = away;
            r.match_sample(s);
        }
        play.home_score = uint8_t(home);
        play.away_score = uint8_t(away);
        play.match_clock += uint32_t(n);
        r.state(play);
    };
    const auto first_half = [&](int home, int away) {
        play.second_half_scene = false;
        play.match_clock = 0;
        frames(1, 0, 0);
        frames(700, home, away);
        r.state(town);
    };
    const auto count = [&](const char *what) {
        return std::count_if(logs.begin(), logs.end(),
                             [&](const std::string &l) { return l.find(what) != std::string::npos; });
    };
    r.clock(ticks);
    r.set_enabled(true, true);
    r.restart();
    first_half(2, 1);
    expect(!r.in_match() && !r.take_card(), "a scene at half-time: no card yet");
    expect(r.timer().splits().empty(), "and leading at half-time is no win");
    r.state(town);
    play.second_half_scene = true;
    play.match_clock = 0;
    frames(5, 0, 0); // the game clears the score, then puts it back
    frontend::speedrun::MatchView v;
    expect(r.match_view(v) && v.live && v.stats->team(0).goals == 2 && v.stats->team(1).goals == 1,
           "the same match goes on, with its score");
    frames(5, 2, 1);
    frames(700, 2, 3);
    r.state(town);
    expect(r.take_card() && count("match over 2-3") == 1 && count("match over") == 1, "one match, over once");
    expect(r.timer().splits().empty(), "a match lost in the second half is no split");

    // The same match won: one split.
    first_half(0, 2);
    play.second_half_scene = true;
    play.match_clock = 0;
    frames(5, 0, 0);
    frames(5, 0, 2);
    frames(700, 3, 2);
    r.state(town);
    expect(r.timer().splits().size() == 1 && count("match over 3-2") == 1, "a match won is one split");
    r.take_card();

    // A match the story ends in its first half (The Empire): over once the story goes on.
    first_half(1, 1);
    expect(!r.take_card(), "not known yet");
    town.story_step = 71300;
    r.state(town);
    expect(r.take_card() && count("match over 1-1") == 1, "the next step of the story says it was the end");

    // An ordinary half-time stays in the Play scene, the clock starts again from 0: over with its scene.
    play.second_half_scene = false;
    play.match_clock = 0;
    frames(1, 0, 0);
    frames(700, 1, 0);
    play.match_clock = 0;
    frames(700, 1, 0);
    r.state(town);
    expect(r.take_card() && count("match over 1-0") == 1, "a match with both halves ends at once");

    // Left at half-time for another match, or for a state loaded.
    first_half(0, 3);
    first_half(0, 1);
    expect(count("match over 0-3") == 1, "another match: the one before is over");
    r.take_card();
    r.clock(ticks -= 5000 * frontend::speedrun::kTicksPerFrame);
    r.state(town);
    r.clock(ticks += 3 * kSecond);
    town.story_step = 71400;
    r.state(town);
    expect(!r.take_card() && count("match over 0-1") == 0, "a state loaded leaves the match, with no card");

    // That jump is over: the next match still waits at half-time. A goal replay there says nothing of its half.
    play.story_step = 71400;
    play.second_half_scene = false;
    play.match_clock = 0;
    frames(1, 0, 0);
    frames(700, 1, 0);
    r.clock(ticks, false, true);
    ie3::Ie3MemoryState before = play;
    before.match_clock -= 200;
    before.home_score = 0;
    r.state(before);
    frames(60, 1, 0);
    r.state(town);
    expect(!r.take_card() && r.match_view(v) && v.live, "a goal replay does not end the match at half-time");
    r.clock(ticks, false, true); // offered just before half-time, watched in the scene
    r.state(before);
    r.clock(ticks);
    expect(!r.take_card() && count("match over 1-0") == 1, "nor in the scene");

    // A rewind in the scene, and from the second half back into it: still one match.
    r.clock(ticks -= 100 * frontend::speedrun::kTicksPerFrame);
    r.state(town);
    const auto second_half = [&](int n, int home, int away) {
        play.second_half_scene = true;
        play.match_clock = 0;
        play.home_score = play.away_score = 0;
        r.clock(ticks += frontend::speedrun::kTicksPerFrame);
        r.state(play); // cleared
        frames(n, home, away);
    };
    second_half(200, 1, 1);
    r.clock(ticks -= 400 * frontend::speedrun::kTicksPerFrame);
    r.state(town);
    expect(!r.in_match() && !r.take_card(), "back in the scene");
    expect(r.match_view(v) && v.stats->team(0).goals == 1 && v.stats->team(1).goals == 0, "as at half-time");
    r.clock(ticks += 3 * kSecond);
    second_half(700, 1, 4);
    r.state(town);
    expect(r.take_card() && count("match over 1-4") == 1, "the second half ends it, once");
}

void test_ie3_run(const std::string &dir) {
    namespace ie3 = frontend::ie3_save;
    using frontend::speedrun::Ie3Run;
    Ie3Run r;
    std::vector<std::string> logs;
    int saves = 0;
    r.on_log = [&](const std::string &line) { logs.push_back(line); };
    r.on_save = [&](const frontend::speedrun::Timer &) { ++saves; };
    uint64_t ticks = 1000;
    r.clock(ticks);

    // Off: nothing runs, but a match still gives its statistics.
    r.state(scene(ie3::kSceneTitle));
    r.state(scene(ie3::kSceneAdventure));
    expect(!r.timer().running(), "the timer is off by default");

    r.set_enabled(true, true);
    r.state(scene(ie3::kSceneTitle));
    ticks += 5 * kSecond;
    r.clock(ticks);
    expect(r.timer().frames() == 0, "no time before the run");
    // Continue from the title screen: the run starts (no run going), the chapter is the baseline.
    r.state(scene(ie3::kSceneAdventure, 3, 30500));
    expect(r.timer().running(), "leaving the title screen starts the run");
    ticks += 10 * kSecond;
    r.clock(ticks);
    expect(r.timer().frames() >= 598 && r.timer().frames() <= 599, "ten seconds of the game's clock are 598 3DS frames");
    // A clock that jumps (a state loaded with its own clock) adds nothing.
    const int64_t before_jump = r.timer().frames();
    ticks += 600 * kSecond;
    r.clock(ticks);
    expect(r.timer().frames() == before_jump, "a jump of the clock is not time played");
    // Not counting (a goal replay): the time goes by without being counted.
    ticks += 3 * kSecond;
    r.clock(ticks, false, true);
    r.clock(ticks);
    expect(r.timer().frames() == before_jump, "a goal replay's time is not counted");

    // An 11v11 match won 2-1 against a named rival: a split; a 4v4 battle is none.
    ie3::Ie3MemoryState play = scene(ie3::kScenePlay);
    play.is_4v4 = true;
    play.home_score = 1;
    r.state(play);
    expect(!r.in_match(), "a 4v4 battle is not a match of the statistics");
    r.state(scene(ie3::kSceneAdventure));
    play.is_4v4 = false;
    play.home_score = 0;
    play.opponent_team_name = "Little Gigantes";
    r.state(play);
    expect(r.in_match(), "the match begins with the Play scene");
    for (int i = 0; i < 700; ++i) {
        frontend::MatchSample s;
        s.goals[0] = i < 300 ? 0 : i < 500 ? 1 : 2;
        s.goals[1] = i < 400 ? 0 : 1;
        r.match_sample(s);
    }
    play.home_score = 2;
    play.away_score = 1;
    r.state(play);
    frontend::speedrun::MatchView v;
    expect(r.match_view(v) && v.live && v.stats->team(0).goals == 2 && v.stats->team(1).goals == 1, "the live score");
    expect(v.away == "Little Gigantes", "the rival's name");
    r.state(scene(ie3::kSceneAdventure));
    expect(!r.in_match(), "the match ends with its scene");
    expect(r.take_card() && !r.take_card(), "the card comes once after the match");
    expect(r.timer().splits().size() == 1 && r.timer().splits()[0].key == "win:little gigantes" &&
               r.timer().splits()[0].name == "Win: Little Gigantes",
           "a match won is a split");
    // A match lost: no split.
    play.home_score = 0;
    play.away_score = 1;
    play.opponent_team_name = "Ogre";
    r.state(play);
    r.state(scene(ie3::kSceneAdventure));
    expect(r.timer().splits().size() == 1, "a match lost is no split");

    // A story match lost: the game starts again, and the title screen's module lies where the score was read.
    r.state(play);
    for (int i = 0; i < 700; ++i) {
        frontend::MatchSample s;
        s.goals[0] = i < 650 ? 0 : 2; // no longer the score
        s.goals[1] = 1;
        if (i == 650) r.state(play); // the last time its memory is there
        r.match_sample(s);
    }
    logs.clear();
    r.game_restarted();
    expect(r.match_view(v) && v.stats->team(0).goals == 0 && v.stats->team(1).goals == 1, "the card's goals too");
    expect(!r.in_match() && r.take_card(), "a restart of the game ends the match, with its card");
    expect(!logs.empty() && logs.back().find("match over 0-1") != std::string::npos, "at the score of the match");
    expect(r.timer().splits().size() == 1, "and it is no win");
    r.game_restarted();
    expect(!r.take_card(), "a restart outside a match ends nothing");

    // The next chapter: a split; the same chapter again, none.
    r.state(scene(ie3::kSceneAdventure, 4, 40100));
    r.state(scene(ie3::kSceneAdventure, 4, 40200));
    expect(r.timer().splits().size() == 2 && r.timer().splits()[1].key == "chapter:4" &&
               r.timer().splits()[1].name == "Chapter 4",
           "a new chapter is a split");
    // A scene change in progress (pending scene) is not read.
    ie3::Ie3MemoryState pending = scene(ie3::kSceneAdventure, 5, 50100);
    pending.pending_scene_id = ie3::kScenePlay;
    r.state(pending);
    expect(r.timer().splits().size() == 2, "nothing read during a scene change");

    // Continue from the title screen while the run goes (after a lost match): the run goes on.
    r.state(scene(ie3::kSceneTitle));
    r.state(scene(ie3::kSceneAdventure, 4, 40200));
    expect(r.timer().running() && r.timer().splits().size() == 2, "Continue goes on with the run");

    // Rewind makes the run assisted for good.
    r.assist("rewind");
    expect(r.timer().assisted() && r.timer().assist_reasons()[0] == "rewind", "assisted");

    // The credits: the end of the story, the run is finished and written.
    const int saves_before = saves;
    r.state(scene(ie3::kSceneEndroll, 10, 100000));
    expect(!r.timer().running() && r.timer().splits().back().key == "end", "the credits end the run");
    expect(saves > saves_before, "the run is written at the end");
    expect(r.timer().personal_best().empty(), "an assisted run is never the personal best");

    // A new game from the title screen: a new run; a savestate used on the title screen makes it assisted.
    r.state(scene(ie3::kSceneTitle));
    r.assist("save_state");
    r.state(scene(ie3::kSceneAdventure, 0, 100));
    expect(r.timer().running() && r.timer().assisted(), "a state loaded from the title screen: the run is assisted");
    // L + R + Select held one second: a fresh run, not assisted.
    const uint32_t combo = frontend::BTN_L | frontend::BTN_R | frontend::BTN_SELECT;
    r.buttons(combo, 5000);
    r.buttons(combo, 5900);
    expect(r.timer().assisted(), "not before one second");
    r.buttons(combo, 6000);
    expect(r.timer().running() && !r.timer().assisted() && r.timer().splits().empty(), "L + R + Select: a new run");
    const int attempts = r.timer().attempts();
    r.buttons(combo, 8000);
    expect(r.timer().attempts() == attempts, "held on, it starts no more runs");
    // A run that reaches the end unassisted becomes the personal best.
    r.state(scene(ie3::kSceneAdventure, 1, 10200));
    ticks += 2 * kSecond;
    r.clock(ticks);
    r.state(scene(ie3::kSceneAdventure, 2, 20100));
    r.state(scene(ie3::kSceneAdventure, 11, 110000));
    expect(!r.timer().running() && r.timer().personal_best().size() == 2, "a chapter past 10 ends the story");
    expect(r.timer().personal_best()[0].key == "chapter:2" && r.timer().personal_best()[0].frames > 100,
           "the personal best's first split");

    // Off while a run goes: it is finished and dropped.
    r.restart();
    expect(r.timer().running(), "New run from the menu");
    r.set_enabled(false, true);
    expect(!r.timer().running() && !r.timer().started(), "the timer switched off ends the run");
    (void)dir;
    expect(frontend::speedrun::ascii_key("Équipe Ogre  ") == "equipe ogre", "ASCII keys without accents");
    expect(frontend::speedrun::ascii_key("\xE3\x82\xAA\xE3\x83\xBC\xE3\x82\xAC") == "", "no ASCII in a Japanese name");
}

} // namespace

int main(int argc, char **argv) {
    const std::string dir = argc > 1 ? argv[1] : std::filesystem::temp_directory_path().string();
    const std::filesystem::path work = std::filesystem::path(dir) / "ie3-speedrun-test";
    std::filesystem::remove_all(work);
    std::filesystem::create_directories(work);
    test_format();
    test_runs(work.string());
    test_match();
    test_training_targets();
    test_ie3_match_memory();
    test_ie3_run(work.string());
    test_stats_back_in_time();
    test_training_timeline();
    test_half_time_scene();
    std::filesystem::remove_all(work);
    if (g_failures) return 1;
    std::printf("ok\n");
    return 0;
}
