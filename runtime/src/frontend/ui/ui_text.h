// The interface's catalogues: ui_lang_<code>.h (tools/ui_lang_add.py for the project's languages,
// tools/ui_lang_community.py for the ones players translated) and their list, ui_languages.h.
#pragma once

#include <span>

namespace ntr {

// One text: the English, as the code writes it in L("..."), and its translation.
struct UiText {
    const char* en;
    const char* tr;
};

struct UiLanguage {
    const char* code;               // the [ui] language value
    const char* name;               // in its own words
    std::span<const UiText> texts;  // sorted by the English text; empty for English
    const char* authors;            // who translated a community language; "" for the project's own
};

}  // namespace ntr
