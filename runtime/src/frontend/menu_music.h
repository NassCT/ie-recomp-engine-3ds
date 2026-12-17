#pragma once
// Music for the built-in launcher: plays menu-music.wav in the data folder if present; silent otherwise.

namespace frontend::menu_music {

// loads it on its own thread and plays it, looping, once loaded
void start();
bool started();
// 0-1, applied as it plays
void set_volume(float volume);
// applied live in the audio feed callback
void set_mono(bool mono);
// stops it and waits for the loading to end
void stop();

} // namespace frontend::menu_music
