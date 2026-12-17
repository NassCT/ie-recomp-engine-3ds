#pragma once
// Interface translation lookup for the 3DS in-game pause menu (en, fr, it, ja, es, de).
#include <string>

namespace frontend::ui {

void set_language_code(const std::string &code);
const char *language_code();
const char *L(const char *en);

} // namespace frontend::ui
