// Made by tools/ui_lang_community.py: do not edit.
// The menu's languages: English, the project's, then the ones players translated.
#pragma once

#include "ui_lang_de.h"
#include "ui_lang_es.h"
#include "ui_lang_fr.h"
#include "ui_lang_it.h"
#include "ui_lang_ja.h"
#include "ui_lang_pl.h"
#include "ui_lang_pt-BR.h"
#include "ui_text.h"

namespace ntr {

inline constexpr UiLanguage kUiLanguages[] = {
    {"en", "English", {}, ""},
    {"fr", "Français", kUiFrench, ""},
    {"it", "Italiano", kUiItalian, ""},
    {"ja", "日本語", kUiJapanese, ""},
    {"es", "Español", kUiSpanish, ""},
    {"de", "Deutsch", kUiGerman, ""},
    {"pl", "Polski", kUiPl, "KeRio435"},
    {"pt-BR", "Português (Brasil)", kUiPtBr, "Alonsojrr14"},
};

} // namespace ntr
