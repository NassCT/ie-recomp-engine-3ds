// The lines of the menus' texts (frontend/ui/text_lines.h): what a line may end and start with.
#include "frontend/ui/text_lines.h"

#include <cstdio>
#include <cstdlib>

#define CHECK(cond)                                                                            \
    do {                                                                                       \
        if (!(cond)) std::fprintf(stderr, "%d: CHECK failed: %s\n", __LINE__, #cond), std::exit(1); \
    } while (0)

int main() {
    const auto one = [](const char *a, const char *b) { return b - a > 1 ? 2.0f : 1.0f; };  // a Japanese letter is two wide
    const auto cut = [&](const char *text, float max) { return text_lines::wrapped(text, max, one); };
    CHECK(cut("one two three", 100) == "one two three");
    CHECK(cut("one two three", 7) == "one two\nthree");
    CHECK(cut("one two  three", 8) == "one two\nthree");
    CHECK(cut("a\nb c", 1) == "a\nb\nc");
    CHECK(cut("abcdef", 4) == "abcd\nef");  // a word wider than the line
    // French: the sign goes with the word before it, a quotation mark with the one after it
    CHECK(cut("ta carte ; Auto", 8) == "ta\ncarte ;\nAuto");
    CHECK(cut("dit \xC2\xAB oui", 6) == "dit\n\xC2\xAB oui");
    // Japanese: anywhere but before a closing sign, after an opening one, or inside a katakana word
    CHECK(cut("あいうえお", 6) == "あいう\nえお");
    CHECK(cut("あいう。えお", 6) == "あい\nう。え\nお");
    CHECK(cut("あい「うえ", 6) == "あい\n「うえ");
    CHECK(cut("あスピード", 8) == "あ\nスピード");
    CHECK(cut("ああ60回", 6) == "ああ\n60回");
    CHECK(cut("", 5).empty());
    std::puts("ok");
    return 0;
}
