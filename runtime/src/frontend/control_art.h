// Draws the player's controls for game/control_words.h, on the window's thread: the names it puts in the
// dialogues, and the parts of the game's pictures that show the console's controls. Same look and same
// words as the DS games (docs/CONTROL-WORDS.md).
#pragma once

namespace frontend::control_art {

// Once a frame: the device used last and its mapping, then the pictures the renderer waits for.
void update();

} // namespace frontend::control_art
