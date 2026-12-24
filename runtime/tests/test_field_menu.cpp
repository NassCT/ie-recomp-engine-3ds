// The field's menu: a click on a line, from the page to the game's own menu (game/field_menu_view.h).
#include "game/field_menu_view.h"

#include <cstdio>

static int failures = 0;
#define CHECK(c)                                                     \
    do {                                                             \
        if (!(c)) {                                                  \
            std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); \
            failures++;                                              \
        }                                                            \
    } while (0)

int main() {
    using namespace game;
    // every line of three lists comes back as it was, and none is a click beside them
    for (int a = 0; a < 6; a++) {
        CHECK(menu_path(menu_area({a})) == std::vector<int>{a});
        for (int b = 0; b < 8; b++) {
            CHECK((menu_path(menu_area({a, b})) == std::vector<int>{a, b}));
            for (int c = 0; c < 4; c++) CHECK((menu_path(menu_area({a, b, c})) == std::vector<int>{a, b, c}));
        }
    }
    CHECK(menu_area({}) == 0 && menu_path(0).empty());
    CHECK((menu_path(menu_area({1, 2, 3, 4})) == std::vector<int>{1, 2, 3})); // the game has no deeper list
    std::printf("test_field_menu: %s\n", failures ? "FAILED" : "OK");
    return failures ? 1 : 0;
}
