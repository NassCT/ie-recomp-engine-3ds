#pragma once
// Interface translation lookup for the 3DS in-game pause menu (en, fr, it, ja, es, de).
#include <string>

namespace frontend::ui {

void set_language_code(const std::string &code);
const char *language_code();
const char *L(const char *en);
// The same in a given language ("fr"...), whatever the menus' one: words put in the game's own sentences.
const char *L_in(const char *code, const char *en);

} // namespace frontend::ui
