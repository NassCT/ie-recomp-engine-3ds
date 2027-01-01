#pragma once
// IE Recomp-styled in-game pause menu rendered over SDL_Renderer using Dear ImGui.
#include <SDL3/SDL.h>

#include "match_hud.h"

#include <functional>
#include <string>
#include <vector>

#include "game/dialogue_view.h"
#include "game/team_pitch.h"
#include "game/pages.h"

namespace frontend::pause_menu {

enum class Action { None, Resume, Restart, Quit, SaveState, LoadState, DeleteState, PhotoMode, GoalReplay };

struct BenchmarkUiScale {
    int scale = 1;
    double mean_ms = 0.0;
    double p50_ms = 0.0;
    double p95_ms = 0.0;
    double p99_ms = 0.0;
    double within_budget_pct = 0.0;
    bool sustainable = false;
};

struct BenchmarkUi {
    bool available = false;
    bool running = false;
    bool completed = false;
    bool in_warmup = false;
    bool limited_3d = false;
    int current_scale = 1;
    int phase_index = 1; // 1-based for display
    int total_phases = 4;
    float progress = 0.0f;
    int recommended_scale = 1;
    double target_budget_ms = 33.333;
    double recommended_mean_ms = 0.0;
    double recommended_p95_ms = 0.0;
    std::vector<BenchmarkUiScale> scales;
};

// The Display page's preview: the frame the menu opened on, as the window shows its main screen, with the
// settings of the moment and with those of when the page was opened. Asked for each time the page is drawn.
struct Preview {
    bool available = false;        // a frame of the game was kept
    SDL_Texture *now = nullptr;    // null until it is drawn, a frame or two after the page opens
    SDL_Texture *before = nullptr; // null until a setting changes the picture
    int w = 0, h = 0;              // their size, in window pixels
    bool has_3d = false;           // the frame has 3D in it
};

struct Callbacks {
    std::function<Preview()> preview;
    std::function<void()> on_display_changed;
    std::function<void()> on_audio_changed;
    std::function<void()> on_controls_reset;
    std::function<void()> on_language_changed;
    std::function<BenchmarkUi()> benchmark_status;
    std::function<void()> benchmark_start;
    std::function<void()> benchmark_stop;
    std::function<void(int)> benchmark_applied;
};

void init(SDL_Window *window, SDL_Renderer *renderer, const std::string &game_title, const Callbacks &callbacks);
void shutdown();

// Updates the active graphics backend description shown in Display › Renderer.
// `card_refused`: the graphics card was to draw the 3D and could not.
void set_active_renderer(const std::string &name, bool card_refused = false);
// Where the player is (the Discord place, in the menu's language): shown after the game's title
// under "Pause", as on the DS games ("Team Ogre Attacks! · Chapter 2"). Any thread.
void set_place(const std::string &place);
// Updates the currently active scale chosen by resolution_3d = auto (0 when fixed).
void set_auto_resolution_scale(int scale);
// The PC did not keep up with the 3D resolution (perf_warning.h): the menu asks once, when it
// opens, whether to switch from ×from to ×to; `answer(true)` once switched (the setting saved and
// applied), `answer(false)` when kept. to = 0 withdraws the offer.
void set_lower_3d_offer(int from, int to, std::function<void(bool)> answer);
// The slowdown notice over the game (render_hud_overlay): shown 0 (hidden) to 1.
void set_slow_notice(int from, int to, float shown);
// What the buttons do on the screen of the match shown now (game/button_play.h): each a control
// (settings.h) and its English text, in a free place of the window (pixels). None: nothing drawn.
void set_button_hints(std::vector<std::pair<int, const char *>> hints, float x, float y, float w, float h);
// What the touch controls do now (phone_words.h): each an English word around (x, y), as large as w x h can have it (pixels).
struct TouchWord {
    const char *text;
    float x, y, w, h, alpha;
    bool contrast; // high contrast: no shadow, a white edge
    bool tag;      // on a plate of its own, which may be wider than the button
    float cover_w, cover_h; // the least size of the plate: what it takes the place of
};
void set_touch_words(std::vector<TouchWord> words);
// Our own display of the match (match_hud.h), under the notices. Not shown(): nothing drawn.
void set_match(match_hud::Scene scene);
float interface_scale(); // [accessibility] ui_scale, 1 by default
// Switches to Display and opens the Performance Benchmark result modal.
void open_benchmark_results();
bool is_modal_open();
void dismiss_modal();
// Tracks the last input device (keyboard/mouse vs gamepad) for button_icons = auto.
void track_input_device(const SDL_Event &e);
// Records the connected controller type so button_icons = auto picks Xbox/PlayStation/Nintendo labels.
void set_connected_gamepad_type(SDL_GamepadType type);
// A gamepad was plugged in or out. The game's events reach ImGui only with the menu open:
// without this, it keeps the gamepads of its first frame. All of them move the menu.
void gamepads_changed();

// Quick saves page: the slot the shortcuts use (yellow), the slot a SaveState / LoadState /
// DeleteState action is for, and a fresh read of the slots (after a save or an erase)
void set_state_slot(int slot);
int chosen_state_slot();
void refresh_state_slots();

// The Photo page: why the goal replay cannot start now ("" when it can), and the page shown next
void set_replay_unavailable(const std::string &why);
bool ie3_rows();
void set_ie3_rows(bool shown); // what only Inazuma Eleven 3 has; true at first
void open_photo_page();
void ask_quit(); // the question of Quit: at once in the open menu, else as soon as it opens
void open_game_page();

bool is_open();
// A gamepad is unplugged: true when the player was holding it (used last, no key nor click since), which the menu then says.
bool gamepad_gone(SDL_JoystickID pad);
// The gamepad in the player's hands, 0 when he last used something else.
SDL_JoystickID held_gamepad();
void set_open(bool open);
bool is_capturing_binding();

// Feeds an SDL event while the pause menu is open. Returns true if the menu consumed it.
bool handle_event(const SDL_Event &e);

// Draws the pause menu overlay in full window resolution. Returns an action when the player
// chooses Resume, Restart, or Quit.
Action render(SDL_Window *window, SDL_Renderer *renderer);

struct AchievementToast {
    std::string title;
    std::string description;
    int points = 0;
    float shown = 0.0f; // 0..1 slide/fade progress
};

// Draws non-interactive localized HUD toast (bottom-center), status badge (top-right),
// and/or sliding achievement unlock banner during unpaused gameplay using the embedded
// 6-language fonts. No-op when nothing is visible.
// The pause shortcut's pause (as on DS): the picture dimmed, "Paused" in the middle and how to
// resume (`resume_input`, the key or button bound to the shortcut) under it.
void render_paused(SDL_Window *window, SDL_Renderer *renderer, const std::string &resume_input);
// The goal replay's notice ("GOAL!" offering it, "REPLAY" while it plays), drawn by
// render_hud_overlay at the top centre: shown 0 (hidden) to 1.
void set_phone_mode(bool enabled);
void set_replay_notice(const std::string &title, const std::string &body, float shown);
bool replay_notice_hit(float x, float y); // last drawn card in window coordinates

// The story's dialogue box, over the touch screen drawn in `area` (window coordinates), with the renderer's own
// coordinates; adds where each answer is. Takes a frame of the interface: never while the menu is open.
void render_dialogue(SDL_Window *window, SDL_Renderer *renderer, const game::dialogue_view::View &view, const SDL_FRect &area,
                     std::vector<SDL_FRect> &answers);
// The same, `themed`: in the look of the pages when one is chosen (themed_dialogue.h).
void render_dialogue(SDL_Window *window, SDL_Renderer *renderer, const game::dialogue_view::View &view, const SDL_FRect &area,
                     std::vector<SDL_FRect> &answers, bool themed);

// The button that opens the field's menu, on the top right corner of the touch screen's picture in `area`. Returns where.
SDL_FRect render_menu_button(SDL_Renderer *renderer, const SDL_FRect &area, float light);

// The mouse for a page that covers the window, in its units.
struct PageMouse {
    float x = 0, y = 0;
    bool inside = false;                // it has moved over the window
    bool clicked = false, menu = false; // the left button, the right one, just pressed
    bool held = false;                  // the left one is down
    bool lost = false;                  // it was let go where the window could not see it
    bool grab = false, along = false;   // a finger starts to move: it takes what can be dragged and clicks nothing; `along`: up or down, as a list goes
};
// How the pages show on a phone: for a finger (no keys drawn, larger places to touch), in the part of the window nothing of the phone covers.
struct PageTouch {
    bool finger = false;
    float x = 0, y = 0, w = 0, h = 0; // w 0: the whole window
};
void set_page_touch(const PageTouch &touch);
bool page_dragging(); // the last picture of a page has something that follows the finger
// Whether a page can be read there: on an upright phone its words would be a few pixels high, the game's own two screens are larger.
inline bool page_fits(float w, float h) { return w >= 1280 * 0.42f && h >= 720 * 0.42f; }
// One of the port's own pages (game/pages.h) over the whole window. `scene`: the game's small screen, for a page that
// shows its 3D. Returns the area the mouse did something on, -1: none.
// The look the game's own menus have: 0: none, 1: the arcade one, 2: one with cards.
int theme_look();
bool touch_alone(); // a phone without a keyboard
int render_page(SDL_Window *window, SDL_Renderer *renderer, const game::pages::View &view, const PageMouse &mouse, SDL_Texture *scene);
void forget_page(); // it has closed: its pictures leave the graphics card

// Photo mode's panel (as on DS): the look of the frozen picture, the touch screen under it, the
// photo's size. Values in percent (brightness -50..50), tone 0 none, 1 black and white, 2 sepia,
// 3 warm, 4 cold.
struct PhotoPanel {
    bool visible = true; // H hides it
    int contrast = 100, saturation = 100, brightness = 0, vignette = 0, tone = 0;
    bool show_bottom = false;
    int size = 1;       // 1..4: times the 3D resolution
    bool sized = true;  // the scene can be drawn again larger; not a picture without 3D, whose size is not offered
    int out_w = 0, out_h = 0; // the photo's size in pixels
    std::string keys;   // the keys, under the settings
    bool camera = false; // the scene is 3D: the free camera
    float zoom = 1, roll_deg = 0;
    bool hide_flat = true; // only the 3D scene
    int row = -1;          // the setting a gamepad's D-pad changes, from the top (-1: none yet)
};
enum class PhotoAction { None, Save, Reset, Close };
// feeds an event to the panel; true when the panel takes it (the mouse over it)
bool handle_photo_event(const SDL_Event &e);
PhotoAction render_photo_panel(SDL_Window *window, SDL_Renderer *renderer, PhotoPanel &panel, const std::string &toast);

// The speedrun timer is on, or the card of the last match's statistics shows (render_hud_overlay draws
// them): called once a frame, it also takes the card when a match ends (speedrun_game.h).
bool hud_speedrun_wanted();
// The pictures shown in the last second, for the counter over the game ([video] show_fps); < 0: none.
// `page`: one of the port's own pages is shown, with its title in the corner; the counter is then in the middle.
void set_fps_counter(double fps, bool page);
void render_hud_overlay(SDL_Window *window, SDL_Renderer *renderer, const std::string &toast, const std::string &badge,
                        const AchievementToast *achievement = nullptr);

} // namespace frontend::pause_menu

