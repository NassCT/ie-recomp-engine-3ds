// What the touch buttons say (frontend/phone_words.h): the town, a dialogue and a match; a word never changes under a finger
// nor for a moment's change of the game.
#include "frontend/phone_words.h"

#include <cstdio>
#include <cstdlib>

#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #condition); std::abort(); \
} } while (0)

using namespace frontend;
using namespace frontend::phone;

static bool is(const char *word, const char *wanted) { return word && wanted ? std::strcmp(word, wanted) == 0 : word == wanted; }
static const char *at(const Words &w, Control c) { return w[size_t(c)]; }

static void scenes() {
    WordScene town;
    town.field = true;
    Words w = words_of(town, {});
    CHECK(is(at(w, Control::A), "Talk") && is(at(w, Control::B), "Run") && is(at(w, Control::X), "Menu") && !at(w, Control::Y));
    town.b_walks = true;
    CHECK(is(at(words_of(town, {}), Control::B), "Walk"));

    WordScene menu;
    menu.menu = true;
    w = words_of(menu, {});
    CHECK(is(at(w, Control::A), "Choose") && is(at(w, Control::B), "Back") && !at(w, Control::X));

    Words match{};
    match[size_t(Control::A)] = "Go for the ball", match[size_t(Control::L)] = "Orders";
    w = words_of(town, match);
    CHECK(is(at(w, Control::A), "Ball") && is(at(w, Control::L), "Orders") && !at(w, Control::B));
    WordScene talk;
    talk.talking = true;
    w = words_of(talk, match);
    CHECK(is(at(w, Control::A), "Next") && !at(w, Control::L));
    talk.choosing = true;
    CHECK(is(at(words_of(talk, match), Control::A), "Choose"));
    CHECK(words_of({}, {}) == Words{});
    CHECK(control_named("SELECT") == Control::Select && control_named("?") == Control::Count);
}

static void time() {
    const Geometry g = make_layout(1080, 2400, {}, 400, 320, Arrangement::Auto, true);
    const phone::Button *a = nullptr;
    for (const auto &b : g.buttons) if (b.control == Control::A) a = &b;
    CHECK(a);
    Pad pad;
    ShownWords shown;
    Words pass{}, ball{};
    pass[size_t(Control::A)] = "Pass", ball[size_t(Control::A)] = "Ball";
    double now = 100;
    const auto run = [&](const Words &w, double seconds) {
        for (const double end = now + seconds; now < end; now += 1.0 / 60) shown.update(now, w, pad);
    };
    run(pass, 1);
    CHECK(is(shown[Control::A].text, "Pass") && shown[Control::A].alpha == 1);
    for (int i = 0; i < 10; i++) run(ball, .1), run(pass, .1); // the ball changes hands
    CHECK(is(shown[Control::A].text, "Pass") && shown[Control::A].alpha == 1);
    pad.down(g, {1, 1}, a->x, a->y);
    run(ball, 2);
    CHECK(is(shown[Control::A].text, "Pass") && shown[Control::A].alpha == 1); // under the finger
    pad.up({1, 1});
    run(ball, 1);
    CHECK(is(shown[Control::A].text, "Ball") && shown[Control::A].alpha == 1);
    run({}, 1);
    CHECK(!shown[Control::A].text && shown[Control::A].alpha == 0);
}

int main() {
    scenes();
    time();
    std::puts("ok");
}
