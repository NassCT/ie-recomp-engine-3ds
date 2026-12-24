#include "ui_lang.h"

#include "ui_languages.h"

#include <atomic>
#include <cstring>

namespace frontend::ui {

namespace {

using ntr::kUiLanguages;
using ntr::UiLanguage;

std::atomic<const UiLanguage *> g_language{&kUiLanguages[0]};

const char *lookup(const UiLanguage &language, const char *en) {
    const ntr::UiText *lo = language.texts.data();
    size_t count = language.texts.size();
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

// "pt_BR.UTF-8" -> "pt-br"
std::string plain(const std::string &code) {
    std::string out;
    for (const char c : code) {
        if (c == '.' || c == '@') break;
        out += c == '_' ? '-' : c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c;
    }
    return out;
}

const UiLanguage &from_code(const std::string &code) {
    // the same code first, then the same language of another country
    const std::string wanted = plain(code), base = wanted.substr(0, wanted.find('-'));
    for (const bool exact : {true, false})
        for (const UiLanguage &l : kUiLanguages) {
            const std::string known = plain(l.code);
            if (exact ? known == wanted : known.substr(0, known.find('-')) == base) return l;
        }
    return kUiLanguages[0];
}

const char *translated(const UiLanguage &language, const char *en) {
    if (!en) return "";
    const char *tr = lookup(language, en);
    return tr ? tr : en;
}

const UiLanguage &current() { return *g_language.load(std::memory_order_relaxed); }

} // namespace

std::span<const UiLanguage> languages() { return kUiLanguages; }

void set_language_code(const std::string &code) { g_language.store(&from_code(code), std::memory_order_relaxed); }
const char *language_code() { return current().code; }

const char *L(const char *en) { return translated(current(), en); }
const char *L_in(const char *code, const char *en) { return translated(from_code(code), en); }
const char *L_file(const char *text) { return *current().authors ? L(text) : text ? text : ""; }

} // namespace frontend::ui
