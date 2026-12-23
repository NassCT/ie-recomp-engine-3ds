// The yellow frame of the pause menu (frontend/nav_ring.h): only for who moves it.
#include "frontend/nav_ring.h"

#include <cstdio>
#include <cstdlib>

using namespace frontend::pause_menu;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);                              \
            std::exit(1);                                                                                              \
        }                                                                                                              \
    } while (0)

int main() {
    // the key that opens the menu, or any shortcut, neither shows nor hides it
    CHECK(!nav_ring_after(false, NavInput::OtherKey));
    CHECK(nav_ring_after(true, NavInput::OtherKey));
    // who moves the focus sees it
    CHECK(nav_ring_after(false, NavInput::Arrow));
    CHECK(nav_ring_after(false, NavInput::Gamepad));
    // the mouse takes it away, a desk that shakes does not
    CHECK(nav_ring_after(true, NavInput::MouseMove, 1.5f));
    CHECK(!nav_ring_after(true, NavInput::MouseMove, 3.0f));
    CHECK(!nav_ring_after(false, NavInput::MouseMove, 0.5f));
    CHECK(!nav_ring_after(true, NavInput::MouseButton));
    std::puts("test_nav_ring: ok");
    return 0;
}
