// The speedrun timer and the match statistics on the running game (speedrun_game.h): the splits
// file, the log, the match's memory read each frame.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "speedrun_game.h"

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <string>

#include "kernel/kernel.h"
#include "log.h"
#include "memory.h"
#include "platform.h"
#include "session.h"
#include "ui/ui_lang.h"

namespace frontend::speedrun {

namespace {

struct Game {
    Ie3Run run;
    std::string title;
    std::string stem = "ie3";
    std::filesystem::path file;
    bool loaded = false;
    long long frame = 0;
} g;

void load_file() {
    if (g.loaded) return;
    g.loaded = true;
    if (const char *env = std::getenv("NTR_SPEEDRUN_FILE"); env && *env) g.file = env;
    else g.file = platform::data_dir() / "speedrun" / (g.stem + ".json");
    std::string error;
    if (!g.run.timer().load(g.file, error)) LOG("[speedrun] %s", error.c_str());
}

// --- the match's memory --------------------------------------------------------------------
// Read every frame of an 11v11 match, never written. Only the goals (the live score, ie3_save.h)
// until the players' records are mapped: read_sample() then fills the rest and says so.

bool readable(uint32_t addr, uint32_t size) {
    for (uint32_t page = addr & ~(mem::PAGE - 1); page < addr + size; page += mem::PAGE)
        if (!mem::is_committed(page)) return false;
    return true;
}

uint8_t rd8(uint32_t addr) { return *mem::ptr(addr); }

bool read_sample(MatchSample &s) {
    s.goals[0] = s.goals[1] = -1; // not read: the score the state gave last
    if (!readable(ie3_save::kVaHomeScore, 2)) return false;
    s.goals[0] = rd8(ie3_save::kVaHomeScore);
    s.goals[1] = rd8(ie3_save::kVaAwayScore);
    return false;
}

} // namespace

void init(const std::string &game_title, const std::string &stem) {
    g.title = game_title;
    if (!stem.empty()) g.stem = stem;
    g.run.translate = [](const char *text) { return ui::L(text); };
    g.run.on_log = [](const std::string &line) {
        LOG("%s", line.c_str());
        if (line.rfind("[speedrun] ", 0) == 0) session::event("speedrun: %s", line.c_str() + 11);
    };
    g.run.on_save = [](const Timer &t) {
        if (g.file.empty()) return;
        std::string error;
        if (!t.save(g.file, g.title, "Any%", error)) LOG("[speedrun] %s", error.c_str());
    };
}

void frame(bool timer_on, bool stats_on, const ie3_save::Ie3MemoryState &st, bool new_state, uint32_t buttons_held,
           bool counting) {
    if (timer_on && !g.run.timer_on()) load_file();
    g.run.set_enabled(timer_on, stats_on);
    g.run.clock(kernel::ticks(), counting);
    if (new_state) g.run.state(st);
    g.run.buttons(buttons_held, uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(
                                   std::chrono::steady_clock::now().time_since_epoch()).count()));
    ++g.frame;
    if (g.run.in_match() && counting) {
        MatchSample s;
        g.run.set_detailed(read_sample(s));
        g.run.match_sample(s);
        // NTR_STATS_LOG=n: a [stats] line every n reads of the match (measurements, tests).
        static const int log_every = [] {
            const char *env = std::getenv("NTR_STATS_LOG");
            return env ? std::atoi(env) : 0;
        }();
        MatchView v;
        if (log_every > 0 && g.frame % log_every == 0 && g.run.match_view(v)) {
            const TeamMatchStats &h = v.stats->team(0), &a = v.stats->team(1);
            LOG("[stats] %lld: holder %d (team %d) goals %d-%d possession %d%% shots %d-%d passes %d-%d won %d-%d "
                "techniques %d-%d",
                g.frame, s.holder, s.holder_team, h.goals, a.goals, v.stats->possession_percent(0), h.shots, a.shots,
                h.passes, a.passes, h.balls_won, a.balls_won, h.techniques, a.techniques);
        }
    }
}

void assist(const char *reason) { g.run.assist(reason ? reason : ""); }
void restart() { g.run.restart(); }
void shutdown() { g.run.shutdown(); }
const Timer &timer() { return g.run.timer(); }
const std::filesystem::path &file() { return g.file; }
bool timer_on() { return g.run.timer_on(); }
bool match_view(MatchView &view) { return g.run.match_view(view); }
bool take_card() { return g.run.take_card(); }

} // namespace frontend::speedrun
