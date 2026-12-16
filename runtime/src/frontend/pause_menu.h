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

bool is_open();
void set_open(bool open);
bool is_capturing_binding();

// Feeds an SDL event while the pause menu is open. Returns true if the menu consumed it.
bool handle_event(const SDL_Event &e);

// Draws the pause menu overlay in full window resolution. Returns an action when the player
// chooses Resume, Restart, or Quit.
Action render(SDL_Window *window, SDL_Renderer *renderer);

} // namespace frontend::pause_menu
