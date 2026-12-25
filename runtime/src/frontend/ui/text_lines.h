// The lines of a text in a given width, for the menus (the 3DS engine has the same file). ImGui cuts at the spaces
// only: a French line could start with its ";" and a Japanese sentence, which has no space, went to the next line whole.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace text_lines {

inline bool one_of(std::u32string_view set, char32_t c) { return set.find(c) != std::u32string_view::npos; }
inline bool wide(char32_t c) { return (c >= 0x2E80 && c <= 0x9FFF) || (c >= 0xF900 && c <= 0xFAFF) || (c >= 0xFF00 && c <= 0xFFEF); }
inline bool katakana(char32_t c) { return c >= 0x30A1 && c <= 0x30FC; }

// Whether a line may end after `a` (`before` is the letter before it) and the next one start with `b`.
inline bool may_break(char32_t before, char32_t a, char32_t b) {
    if (b == U' ') return false;  // the spaces stay at the end of the line
    if (a == U' ') return !one_of(U";:!?%\u00BB", b) && before != 0x00AB;
    if (!wide(a) && !wide(b)) return false;
    // A line never starts with these, nor ends with those; a katakana word and a number with its unit stay whole.
    if (one_of(U"、。，．・：；？！）］｝」』】〉》〕…‥〜々ーぁぃぅぇぉっゃゅょゎァィゥェォッャュョヮヵヶ,.:;!?)]}%", b)) return false;
    if (one_of(U"（［｛「『【〈《〔([{", a)) return false;
    return !(katakana(a) && katakana(b)) && !(a >= U'0' && a <= U'9');
}

// The letter at `at`, which moves to the next one. A broken sequence gives one byte.
inline char32_t next_letter(std::string_view text, size_t& at) {
    const auto byte = [&](size_t i) { return i < text.size() ? uint8_t(text[i]) : uint8_t(0); };
    const uint8_t first = byte(at);
    const int more = first >= 0xF0 ? 3 : first >= 0xE0 ? 2 : first >= 0xC0 ? 1 : 0;
    char32_t c = more == 3 ? first & 7 : more == 2 ? first & 15 : more == 1 ? first & 31 : first;
    for (int i = 1; i <= more; i++) {
        if ((byte(at + size_t(i)) & 0xC0) != 0x80) return at++, char32_t(0xFFFD);
        c = c << 6 | (byte(at + size_t(i)) & 63);
    }
    at += size_t(more) + 1;
    return c;
}

// `text` with a line feed at each cut; `width(begin, end)` measures a letter. A word wider than a line is cut anywhere.
template <class Width>
std::string wrapped(std::string_view text, float max, const Width& width) {
    std::string out;
    size_t line = 0, cut = 0;     // the start of the line, and the last place where it may end (0: none)
    float used = 0, at_cut = 0;   // the widths of the line, up to here and up to the cut
    char32_t before = 0, last = 0;
    const auto end_line = [&](size_t end, size_t next) {
        size_t stop = end;
        while (stop > line && text[stop - 1] == ' ') stop--;
        out.append(text.substr(line, stop - line)) += '\n';
        line = next;
        cut = 0;
    };
    for (size_t at = 0; at < text.size();) {
        const size_t here = at;
        const char32_t c = next_letter(text, at);
        if (c == U'\n') {
            end_line(here, at);
            used = 0;
            before = last = 0;
            continue;
        }
        const float w = width(text.data() + here, text.data() + at);
        if (last && may_break(before, last, c)) cut = here, at_cut = used;
        if (used + w > max && c != U' ' && here > line) {
            const bool word = cut > line;
            end_line(word ? cut : here, word ? cut : here);
            used = word ? used - at_cut : 0;
        }
        used += w;
        before = last;
        last = c;
    }
    return out.append(text.substr(line));
}

}  // namespace text_lines
