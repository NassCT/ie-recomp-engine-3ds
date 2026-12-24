#pragma once
// Goal replays (roadmap 7.6; the DS engine's goal replays, docs/features/PHOTO-REPLAY.md there):
// after a goal in a match (11v11, or a 4v4 battle that counts it in the same score), the last
// seconds again, then the match goes on exactly where it was. Solo only (IE3 has no online play).
//
// How: each rewind state is tagged with the game frame it was taken at (counted here, without the
// replayed frames), and the input of each game frame is logged (two minutes). A replay loads
// copies of the kept states from a few seconds before the goal (savestate.h, replay_request_*),
// gives the game the logged input, and loads the next kept state each time its frame comes (one
// every 4 frames: a drift on the real clock lasts 4 frames at most). It ends by loading back the
// state from before, so the game goes on as if nothing happened.
#include "frontend.h"

#include <string>

namespace frontend::goal_replay {

constexpr int kInputLogFrames = 7200; // two minutes of input
constexpr int kAfterGoalFrames = 150; // the replay ends 2.5 s after the goal

// Photo mode and the goal replays are off (owner, 2026-12-24: « désactive-le mais supprime pas le code »): no shortcut, no
// menu page, no notice, no input kept. The states a replay starts from are the rewind's own: none is taken for it.
// NTR_PHOTO_REPLAY=1 turns both on, for the tests.
bool switched_on();

// The vblank thread, once per game frame (frontend::game_frame): counts the frame, or moves the
// replay on (asks for the next kept state, or the end).
void on_game_frame(bool rewinding);
// the game frame now (without replayed frames)
int frame_now();

// The input the game reads (frontend::input): while replaying, `in` becomes the input logged for
// the replayed frame and true is returned (nothing else may change it then).
bool replay_input(Input &in);
// otherwise the input the game got is logged for the frame now
void log_input(const Input &in);

// A goal: the two teams' goals of the match being played, read by the window (-1, -1 outside a match).
// True when they just added up to one more (a goal now).
bool watch_goals(int home, int away);
// The goal is now: its film shows it, some seconds after the score; also for the tests (NTR_REPLAY_GOAL).
void mark_goal();
int goal_frame(); // -1 when no goal yet (or rewound to before it)

// What makes a replay impossible now, as an English key for ui::L ("" when it can start).
const char *unavailable(bool rewind_on);

// Starts the replay of the last goal from `seconds` before it. False with a reason (an English key)
// when it cannot.
bool start(int seconds, const char *&why);
// Photo mode at a higher 3D resolution: the frozen frame `frame` drawn again, from the kept state
// just before it with the input of then; the game stops on it (Held, kernel paused) for the window
// to read it back, then stop() brings the state from before back. False when no state is kept
// close enough before it.
bool start_photo(int frame);
// Ends it now (Esc, or a photo read back): the state from before is loaded back at the next safe
// point (the kernel must run for it).
void stop();

enum class Phase { Off, Starting, Running, Ending };
Phase phase();
bool active(); // from start to the state from before loaded back
// true once when the replay is over (the state from before is back) or could not start
// (`failed`); the window restores its sound and pace then
bool take_finished(bool &failed);
// the replayed frame, the goal's, and the last one (the frame the replay ends at)
int replay_frame();
int replay_end_frame();

// tests
void reset_for_test();

} // namespace frontend::goal_replay
