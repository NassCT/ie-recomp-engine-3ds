#pragma once
// IE Recomp-styled in-game pause menu rendered over SDL_Renderer using Dear ImGui.
#include <SDL3/SDL.h>

#include <functional>
#include <string>

namespace frontend::pause_menu {

enum class Action { None, Resume, Restart, Quit };

struct Callbacks {
    std::function<void()> on_display_changed;
    std::function<void()> on_audio_changed;
    std::function<void()> on_language_changed;
};

void init(SDL_Window *window, SDL_Renderer *renderer, const std::string &game_title, const Callbacks &callbacks);
void shutdown();

// Updates the active graphics backend description shown in Display > Renderer.
void set_active_renderer(const std::string &name);
// Updates the currently active scale chosen by resolution_3d = auto (0 when fixed).
void set_auto_resolution_scale(int scale);
// Tracks the last input device (keyboard/mouse vs gamepad) for button_icons = auto.
void track_input_device(const SDL_Event &e);
// Records the connected controller type so button_icons = auto picks Xbox/PlayStation/Nintendo labels.
void set_connected_gamepad_type(SDL_GamepadType type);

bool is_open();
void set_open(bool open);
bool is_capturing_binding();

// Feeds an SDL event while the pause menu is open. Returns true if the menu consumed it.
bool handle_event(const SDL_Event &e);

// Draws the pause menu overlay in full window resolution. Returns an action when the player
// chooses Resume, Restart, or Quit.
Action render(SDL_Window *window, SDL_Renderer *renderer);

} // namespace frontend::pause_menu
