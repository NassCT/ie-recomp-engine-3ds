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

Lang from_code(const char *code) {
    static constexpr struct {
        const char *code;
        Lang lang;
    } kCodes[] = {{"fr", Lang::Fr}, {"it", Lang::It}, {"ja", Lang::Ja}, {"es", Lang::Es}, {"de", Lang::De}};
    for (const auto &c : kCodes)
        if (std::strncmp(code, c.code, 2) == 0) return c.lang;
    return Lang::En;
}

} // namespace

void set_language_code(const std::string &code) { g_lang.store(from_code(code.c_str()), std::memory_order_relaxed); }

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

namespace {
const char *translated(Lang l, const char *en) {
    if (!en) return "";
    const char *tr = l == Lang::En ? nullptr : lookup_catalogue(l, en);
    return tr ? tr : en;
}
} // namespace

const char *L(const char *en) { return translated(g_lang.load(std::memory_order_relaxed), en); }
const char *L_in(const char *code, const char *en) { return translated(from_code(code), en); }

} // namespace frontend::ui
