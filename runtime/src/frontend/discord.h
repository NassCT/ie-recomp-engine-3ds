#pragma once
// Always-on Discord Rich Presence over the local Discord IPC pipe/socket (no external SDK).
#include <string>

namespace frontend::discord {

void start(const std::string &game_title, const std::string &edition_subtitle);
void set_paused(bool paused);
void set_place(const std::string &place);
void refresh_language();

} // namespace frontend::discord
