// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "control_words.h"

#include <algorithm>
#include <atomic>
#include <list>
#include <map>
#include <tuple>
#include <mutex>
#include <utility>

namespace game::control_words {
namespace {

#include "control_words_data.inc"
#include "control_words_pictures.inc"

// Images kept: a menu has some ten textures of the table.
constexpr size_t kKept = 16;

struct Entry {
    uint32_t words = 0; // the words it was asked for
    std::shared_ptr<const Image> image;
    uint64_t used = 0;
};

std::mutex lock;
bool words_on = false;
std::array<Words, kLanguages> words_now;
std::string look_now;
uint32_t words_count = 1; // one more at each change of the words
std::atomic<uint32_t> version_now{1};
std::map<std::tuple<uint64_t, uint32_t, Style>, Entry> entries; // by hash, scale, and what it is drawn over
std::vector<Request> requests;
uint64_t clock_now = 0;

// The letters of the game's font (tools/ie3_data.py): one byte for the European ones, two for the others.
constexpr struct {
    std::string_view utf8, game;
} kLetters[] = {
    {"¿", "\xA5"}, {"¡", "\xDF"}, {"Í", "\xA6"}, {"Ñ", "\xA9"}, {"Ò", "\xAA"}, {"Ó", "\xAB"}, {"Ì", "\xDC"},
    {"ß", "\x7B"}, {"Ù", "\xA1"}, {"Ú", "\xA2"}, {"Û", "\xA3"}, {"Ü", "\xA4"}, {"Ö", "\xAE"}, {"à", "\xB1"}, {"á", "\xB2"},
    {"â", "\xB3"}, {"ä", "\xB5"}, {"œ", "\xB6"}, {"æ", "\xB7"}, {"ç", "\xB8"}, {"è", "\xB9"}, {"é", "\xBA"}, {"ê", "\xBB"},
    {"ë", "\xBC"}, {"ì", "\xBD"}, {"í", "\xBE"}, {"î", "\xBF"}, {"ï", "\xC0"}, {"ñ", "\xC2"}, {"ò", "\xC3"}, {"ó", "\xC4"},
    {"ô", "\xC5"}, {"ö", "\xC7"}, {"ù", "\xC9"}, {"ú", "\xCA"}, {"û", "\xCB"}, {"ü", "\xCC"}, {"À", "\xD0"}, {"Á", "\xD1"},
    {"Â", "\xD2"}, {"Ä", "\xD4"}, {"Œ", "\xD5"}, {"Ç", "\xD7"}, {"È", "\xD8"}, {"É", "\xD9"}, {"Ê", "\xDA"}, {"Ë", "\xDB"},
    {"Î", "\xDD"}, {"’", "\x81\x66"}, {"×", "\x81\x7E"}, {"○", "\x81\x9B"}, {"□", "\x81\xA0"}, {"△", "\x81\xA2"},
    {"→", "\x81\xA8"}, {"←", "\x81\xA9"}, {"↑", "\x81\xAA"}, {"↓", "\x81\xAB"}, {"„", "\xC8"}, {"“", "\x81\x67"}, {"”", "\x81\x68"}};

// Two bytes: Shift-JIS, but for the European letters' range.
size_t letter_size(std::string_view s, size_t i) {
    const uint8_t c = uint8_t(s[i]);
    return ((c >= 0x81 && c <= 0x9F) || (c >= 0xE0 && c <= 0xFC)) && i + 1 < s.size() ? 2 : 1;
}

} // namespace

std::span<const Picture> pictures() { return kPictures; }

std::span<const Spot> spots(uint64_t h) {
    const Picture *end = std::end(kPictures);
    const Picture *p = std::lower_bound(std::begin(kPictures), end, h, [](const Picture &a, uint64_t b) { return a.hash < b; });
    if (p == end || p->hash != h) return {};
    return std::span(kSpots).subspan(p->first, p->count);
}

uint64_t text_fingerprint(std::string_view text) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (const char c : text) {
        if (c == ' ' || c == '\n' || c == '\f') continue;
        h = (h ^ uint8_t(c)) * 0x100000001b3ull;
    }
    return h;
}

const Sentence *sentence_for(uint64_t fingerprint) {
    for (const Sentence &s : kSentences)
        if (s.fingerprint == fingerprint) return &s;
    return nullptr;
}

std::string fill(std::string_view s, const Words &words) {
    static constexpr std::string_view kNames[kButtons] = {"A", "B", "X", "Y", "L", "R", "START", "SELECT", "MOVE"};
    std::string out;
    for (size_t i = 0; i < s.size();) {
        const size_t end = s[i] == '{' ? s.find('}', i) : std::string_view::npos;
        if (end == std::string_view::npos) {
            out += s[i++];
            continue;
        }
        const auto name = std::find(std::begin(kNames), std::end(kNames), s.substr(i + 1, end - i - 1));
        if (name == std::end(kNames) || words[size_t(name - std::begin(kNames))].empty()) return {};
        out += words[size_t(name - std::begin(kNames))];
        i = end + 1;
    }
    return out;
}

std::string game_bytes(std::string_view utf8) {
    std::string out;
    for (size_t i = 0; i < utf8.size();) {
        if (uint8_t(utf8[i]) < 0x80) {
            if (utf8[i] == '{') return {}; // the game's font has another letter there
            out += utf8[i++];
            continue;
        }
        const auto *found = std::find_if(std::begin(kLetters), std::end(kLetters),
                                         [&](const auto &l) { return utf8.substr(i).starts_with(l.utf8); });
        if (found == std::end(kLetters)) return {};
        out += found->game;
        i += found->utf8.size();
    }
    return out;
}

std::string cut_rows(std::string_view text, int row, int rows, const std::function<int(const char *)> &width) {
    std::string out, word;
    int pen = 0, word_w = 0, n = 0;
    const auto new_row = [&] {
        while (!out.empty() && out.back() == ' ') out.pop_back();
        const bool page = ++n >= rows;
        out += page ? '\f' : '\n';
        if (page) n = 0;
        pen = 0;
    };
    const auto flush = [&] {
        if (pen && !word.empty() && pen + word_w >= row) new_row();
        out += word, pen += word_w;
        word.clear(), word_w = 0;
    };
    for (size_t i = 0; i < text.size();) {
        if (text[i] == '\f') { // a page of ours
            flush();
            n = rows, new_row();
            i++;
            continue;
        }
        const size_t size = letter_size(text, i);
        char letter[3] = {text[i], size == 2 ? text[i + 1] : '\0', '\0'};
        const int w = width(letter);
        if (text[i] == ' ') {
            flush();
            if (pen) out += ' ', pen += w;
        } else {
            word.append(text, i, size), word_w += w;
        }
        i += size;
    }
    flush();
    return out;
}

void set_words(bool on, const std::array<Words, kLanguages> &words, const std::string &look) {
    std::lock_guard lk(lock);
    if (on == words_on && words == words_now && look == look_now) return;
    words_on = on;
    words_now = words;
    look_now = look;
    words_count++;
    requests.clear();
    version_now.fetch_add(1, std::memory_order_release);
}

bool words(Language language, Words &out) {
    std::lock_guard lk(lock);
    if (words_on) out = words_now[size_t(language)];
    return words_on;
}

uint32_t version() { return version_now.load(std::memory_order_acquire); }

std::shared_ptr<const Image> drawn(uint64_t hash, uint32_t w, uint32_t h, uint32_t scale, Style style,
                                   const std::function<void(uint8_t *)> &decode) {
    if (spots(hash).empty()) return nullptr;
    std::lock_guard lk(lock);
    if (!words_on) return nullptr;
    Entry &e = entries[{hash, scale, style}];
    e.used = ++clock_now;
    if (e.words != words_count) {
        e.words = words_count;
        Request r{hash, w, h, scale, words_count, style, std::vector<uint8_t>(size_t(w) * h * 4)};
        decode(r.original.data());
        requests.push_back(std::move(r));
    }
    std::shared_ptr<const Image> image = e.image; // the one of the words before, until the new one is there
    if (!image) // or the other drawing of it, just after a change of interface
        for (const Style s : {Style::Squares, Style::Texts, Style::Smooth, Style::SmoothPixelWords})
            if (const auto other = entries.find({hash, scale, s}); !image && other != entries.end()) image = other->second.image;
    while (entries.size() > kKept) {
        auto oldest = std::min_element(entries.begin(), entries.end(),
                                       [](const auto &a, const auto &b) { return a.second.used < b.second.used; });
        entries.erase(oldest);
    }
    return image;
}

std::vector<Request> take_requests() {
    std::lock_guard lk(lock);
    return std::exchange(requests, {});
}

void finish(const Request &r, Image image) {
    std::lock_guard lk(lock);
    const auto it = entries.find({r.hash, r.scale, r.style});
    if (it == entries.end() || r.words != words_count) return; // the words changed meanwhile
    it->second.image = std::make_shared<const Image>(std::move(image));
    version_now.fetch_add(1, std::memory_order_release);
}

void reset() {
    std::lock_guard lk(lock);
    entries.clear();
    requests.clear();
    words_on = false;
    words_now = {};
    look_now.clear();
    words_count++;
    version_now.fetch_add(1, std::memory_order_release);
}

} // namespace game::control_words
