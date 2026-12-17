#include "ui_lang.h"

#include "ui_lang_de.h"
#include "ui_lang_es.h"
#include "ui_lang_fr.h"
#include "ui_lang_it.h"
#include "ui_lang_ja.h"

#include <atomic>
#include <cstring>
#include <span>

namespace frontend::ui {

namespace {

enum class Lang { En, Fr, It, Ja, Es, De };

std::atomic<Lang> g_lang{Lang::En};

std::span<const ntr::UiText> catalogue(Lang l) {
    switch (l) {
    case Lang::Fr: return ntr::kUiFrench;
    case Lang::It: return ntr::kUiItalian;
    case Lang::Ja: return ntr::kUiJapanese;
    case Lang::Es: return ntr::kUiSpanish;
    case Lang::De: return ntr::kUiGerman;
    default: return {};
    }
}

const char *lookup_catalogue(Lang l, const char *en) {
    const std::span<const ntr::UiText> table = catalogue(l);
    const ntr::UiText *lo = table.data();
    size_t count = table.size();
    while (count > 0) {
        size_t half = count / 2;
        int c = std::strcmp(lo[half].en, en);
        if (c == 0) return lo[half].tr;
        if (c < 0) {
            lo += half + 1;
            count -= half + 1;
        } else {
            count = half;
        }
    }
    return nullptr;
}

} // namespace

void set_language_code(const std::string &code) {
    if (code.rfind("fr", 0) == 0) g_lang.store(Lang::Fr, std::memory_order_relaxed);
    else if (code.rfind("it", 0) == 0) g_lang.store(Lang::It, std::memory_order_relaxed);
    else if (code.rfind("ja", 0) == 0) g_lang.store(Lang::Ja, std::memory_order_relaxed);
    else if (code.rfind("es", 0) == 0) g_lang.store(Lang::Es, std::memory_order_relaxed);
    else if (code.rfind("de", 0) == 0) g_lang.store(Lang::De, std::memory_order_relaxed);
    else g_lang.store(Lang::En, std::memory_order_relaxed);
}

const char *language_code() {
    switch (g_lang.load(std::memory_order_relaxed)) {
    case Lang::Fr: return "fr";
    case Lang::It: return "it";
    case Lang::Ja: return "ja";
    case Lang::Es: return "es";
    case Lang::De: return "de";
    default: return "en";
    }
}

const char *L(const char *en) {
    if (!en) return "";
    const Lang l = g_lang.load(std::memory_order_relaxed);
    if (l == Lang::En) return en;
    if (const char *tr = lookup_catalogue(l, en)) return tr;
    return en;
}

} // namespace frontend::ui
