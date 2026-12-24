#pragma once
// The pause menu's texts in its language: English, the project's five others (fr, it, ja, es, de), or one that
// players translated (pl, pt-BR...), which shows English for what it lacks.
#include <span>
#include <string>

namespace ntr {
struct UiLanguage;
}

namespace frontend::ui {

// Every language of the menu, English first (ui_text.h).
std::span<const ntr::UiLanguage> languages();
// The language of a [ui] language value, whatever its case or country ("fr-FR", "pt" and "pt-br" for pt-BR);
// English for one the menu does not have.
void set_language_code(const std::string &code);
const char *language_code();
const char *L(const char *en);
// The same in a given language ("fr"...), whatever the menus' one: words put in the game's own sentences.
const char *L_in(const char *code, const char *en);
// A text of a data file (achievements, options of a mod) that came in English for want of the menu's language:
// a community language has it in its catalogue.
const char *L_file(const char *text);

} // namespace frontend::ui
