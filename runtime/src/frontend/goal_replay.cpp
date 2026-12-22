// Goal replays: see goal_replay.h.
#include "goal_replay.h"

#include "kernel/kernel.h"
#include "log.h"
#include "savestate.h"

#include <algorithm>
#include <array>
#include <mutex>
#include <vector>

namespace frontend::goal_replay {
namespace {

struct Logged {
    int frame = -1;
    Input in;
};

struct State {
    int frame = 0;          // the game frame now, without replayed ones
    int goal = -1;          // the game frame of the last goal
    int goals = -1;         // the two teams' goals at the last look (-1 outside a match)
    std::array<Logged, kInputLogFrames> log{};
    int oldest_logged = -1; // the oldest frame still in the log
    Phase phase = Phase::Off;
    int start = -1, end = -1, replayed = -1;
    int step_asked = -1;    // the tag of the next state, once asked for
    uint32_t loads_seen = 0;
    bool finished = false, failed = false;
    bool stop_wanted = false; // Esc before the first state was loaded
    bool hold = false;        // a photo's frame drawn again: stop on the last frame (Held)
};
std::mutex g_lock;
State g;

void log_at(int frame, const Input &in) {
    Logged &l = g.log[size_t(frame) % g.log.size()];
    l.frame = frame;
    l.in = in;
    if (g.oldest_logged < 0 || g.oldest_logged > frame || frame - g.oldest_logged >= kInputLogFrames)
        g.oldest_logged = std::max(0, frame - kInputLogFrames + 1);
}

// the input logged for `frame`, or the last one logged before it
Input logged_input(int frame) {
    for (int f = frame; f >= 0 && f > frame - 8; f--) {
        const Logged &l = g.log[size_t(f) % g.log.size()];
        if (l.frame == f) return l.in;
    }
    return {};
}

} // namespace

void on_game_frame(bool rewinding) {
    std::lock_guard lk(g_lock);
    if (g.phase == Phase::Off) {
        if (rewinding) { // the state of the last step back
            const int tag = savestate::rewind_newest_tag();
            if (tag >= 0) g.frame = tag;
            if (g.goal > g.frame) g.goal = -1;
            g.goals = -1;
        } else {
            g.frame++;
        }
        savestate::rewind_tag_now(g.frame);
        return;
    }
    const uint32_t loads = savestate::replay_loads();
    if (loads != g.loads_seen) { // a state was loaded since the last frame
        g.loads_seen = loads;
        const int tag = savestate::replay_loaded_tag();
        if (tag == -2 || (g.phase == Phase::Ending && !savestate::replay_running())) {
            g.failed = tag == -2;
            g.finished = true;
            g.phase = Phase::Off;
            g.frame++; // this swap is the game's next frame (after the state from before, or nothing loaded)
            if (!g.failed) LOG("[replay] back to the match at game frame %d", g.frame);
            savestate::rewind_tag_now(g.frame);
            return;
        }
        if (tag >= 0) {
            g.replayed = tag;
            if (g.phase == Phase::Starting) g.phase = Phase::Running;
        }
    }
    if (g.phase == Phase::Running && g.stop_wanted) {
        g.stop_wanted = false;
        g.phase = Phase::Ending;
        savestate::replay_request_end();
        return;
    }
    if (g.phase == Phase::Starting) { // the first copy is not loaded yet: the game's own frames go on
        g.frame++;
        savestate::rewind_tag_now(g.frame);
        return;
    }
    if (g.phase != Phase::Running) return;
    g.replayed++;
    if (g.replayed >= g.end) {
        if (g.hold) { // the photo's frame: presented right after this, then the game stops on it
            g.phase = Phase::Held;
            kernel::set_paused(true);
            return;
        }
        g.phase = Phase::Ending;
        savestate::replay_request_end();
        return;
    }
    const int next = savestate::replay_next_tag();
    if (next >= 0 && g.replayed >= next && g.step_asked != next) {
        g.step_asked = next;
        savestate::replay_request_step();
    }
}

int frame_now() {
    std::lock_guard lk(g_lock);
    return g.frame;
}

bool replay_input(Input &in) {
    std::lock_guard lk(g_lock);
    if (g.phase == Phase::Off || g.phase == Phase::Starting) return false; // the game's own input still
    in = g.phase == Phase::Running ? logged_input(g.replayed) : Input{};
    return true;
}

void log_input(const Input &in) {
    std::lock_guard lk(g_lock);
    if (g.phase == Phase::Off || g.phase == Phase::Starting) log_at(g.frame, in);
}

bool watch_goals(int home, int away) {
    std::lock_guard lk(g_lock);
    if (g.phase != Phase::Off) return false;
    if (home < 0 || away < 0) {
        g.goals = -1;
        return false;
    }
    const int goals = home + away;
    const bool goal = g.goals >= 0 && goals == g.goals + 1;
    if (goal) {
        g.goal = g.frame;
        LOG("[replay] goal at game frame %d (%d - %d)", g.goal, home, away);
    }
    g.goals = goals;
    return goal;
}

void mark_goal() {
    std::lock_guard lk(g_lock);
    g.goal = g.frame;
    LOG("[replay] test goal at game frame %d", g.goal);
}

int goal_frame() {
    std::lock_guard lk(g_lock);
    return g.goal;
}

const char *unavailable(bool rewind_on) {
    std::lock_guard lk(g_lock);
    if (!rewind_on) return "Needs rewind (General page)";
    if (g.goal < 0) return "No goal yet in this match";
    return "";
}

bool start(int seconds, const char *&why) {
    std::lock_guard lk(g_lock);
    why = "";
    if (g.phase != Phase::Off) return false;
    if (g.goal < 0) {
        why = "No goal yet in this match";
        return false;
    }
    int lowest = std::max(0, g.goal - seconds * 60);
    if (g.oldest_logged >= 0) lowest = std::max(lowest, g.oldest_logged);
    int from = -1;
    for (int tag : savestate::rewind_tags())
        if (tag >= lowest && tag < g.goal) {
            from = tag;
            break;
        }
    if (from < 0) {
        LOG("[replay] not started: no rewind state before the goal");
        why = "This goal is too far back to watch again";
        return false;
    }
    g.phase = Phase::Starting;
    g.hold = false;
    g.start = from;
    g.end = std::min(g.frame, g.goal + kAfterGoalFrames);
    g.replayed = from;
    g.step_asked = -1;
    g.loads_seen = savestate::replay_loads();
    g.finished = g.failed = g.stop_wanted = false;
    savestate::replay_request_begin(from);
    LOG("[replay] goal replay from game frame %d to %d (goal at %d)", from, g.end, g.goal);
    return true;
}

bool start_photo(int frame) {
    std::lock_guard lk(g_lock);
    if (g.phase != Phase::Off) return false;
    int from = -1;
    for (int tag : savestate::rewind_tags()) // the newest before the frame, within the input log
        if (tag < frame && tag >= frame - 30 && (g.oldest_logged < 0 || tag >= g.oldest_logged)) from = tag;
    if (from < 0) return false;
    g.phase = Phase::Starting;
    g.hold = true;
    g.start = from;
    g.end = frame;
    g.replayed = from;
    g.step_asked = -1;
    g.loads_seen = savestate::replay_loads();
    g.finished = g.failed = g.stop_wanted = false;
    savestate::replay_request_begin(from);
    LOG("[photo] drawing game frame %d again, from game frame %d", frame, from);
    return true;
}

void stop() {
    std::lock_guard lk(g_lock);
    if (g.phase == Phase::Running || g.phase == Phase::Held) {
        g.phase = Phase::Ending;
        savestate::replay_request_end();
    } else if (g.phase == Phase::Starting) {
        g.stop_wanted = true;
    }
}

Phase phase() {
    std::lock_guard lk(g_lock);
    return g.phase;
}

bool active() { return phase() != Phase::Off; }

bool take_finished(bool &failed) {
    std::lock_guard lk(g_lock);
    if (!g.finished) return false;
    g.finished = false;
    failed = g.failed;
    return true;
}

int replay_frame() {
    std::lock_guard lk(g_lock);
    return g.replayed;
}

int replay_end_frame() {
    std::lock_guard lk(g_lock);
    return g.end;
}

void reset_for_test() {
    std::lock_guard lk(g_lock);
    g = State{};
}

} // namespace frontend::goal_replay
