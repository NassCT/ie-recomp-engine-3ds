// Standalone Release-active unit tests for Fast-Forward state/pacing and F12 PNG screenshot safety.

#include "frontend/comfort.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
            std::abort();                                                                          \
        }                                                                                          \
    } while (0)

using namespace frontend;

static void test_fast_forward_state_toggle_and_clamp() {
    FastForwardState ff;
    CHECK(ff.clamped_speed() == 4);
    CHECK(!ff.active());
    CHECK(ff.effective_kernel_speed() == 1);
    CHECK(ff.hud_badge().empty());

    // Speed clamping [2, 10]
    ff.set_speed(0);
    CHECK(ff.clamped_speed() == 2);
    ff.set_speed(1);
    CHECK(ff.clamped_speed() == 2);
    ff.set_speed(99);
    CHECK(ff.clamped_speed() == 10);
    ff.set_speed(4);
    CHECK(ff.clamped_speed() == 4);

    // Hold activates when focused and unpaused, immediately returns to 1x on release
    ff.set_held(true);
    CHECK(ff.active());
    CHECK(ff.effective_kernel_speed() == 4);
    CHECK(ff.hud_badge() == ">> \xC3\x97" "4");
    ff.set_held(false);
    CHECK(!ff.active());
    CHECK(ff.effective_kernel_speed() == 1);

    // Focus loss suppresses held fast-forward
    ff.set_held(true);
    ff.set_focused(false);
    CHECK(!ff.active() && ff.effective_kernel_speed() == 1);
    ff.set_focused(true);
    CHECK(ff.active());
    ff.set_held(false);

    // Toggle works independently of hold
    ff.toggle();
    CHECK(ff.active() && ff.effective_kernel_speed() == 4);

    // Pause and benchmark both suppress fast-forward cleanly to 1x
    ff.set_paused(true);
    CHECK(!ff.active() && ff.effective_kernel_speed() == 1);
    ff.set_paused(false);
    CHECK(ff.active());

    ff.set_benchmark_running(true);
    CHECK(!ff.active() && ff.effective_kernel_speed() == 1);
    ff.set_benchmark_running(false);
    CHECK(ff.active());

    // Present skip cadence: skips (speed - 1) of every speed frames, but never starves past 50 ms
    uint64_t counter = 0;
    CHECK(ff.should_skip_present(counter, 5'000'000ull, false));  // 1 % 4 != 0 -> skip
    CHECK(ff.should_skip_present(counter, 10'000'000ull, false)); // 2 % 4 != 0 -> skip
    CHECK(ff.should_skip_present(counter, 15'000'000ull, false)); // 3 % 4 != 0 -> skip
    CHECK(!ff.should_skip_present(counter, 20'000'000ull, false)); // 4 % 4 == 0 -> present
    CHECK(!ff.should_skip_present(counter, 60'000'000ull, false)); // >= 50 ms -> force present
    CHECK(!ff.should_skip_present(counter, 1'000'000ull, true));   // capture pending -> never skip

    ff.toggle();
    CHECK(!ff.active() && ff.effective_kernel_speed() == 1);
}

static void test_screenshot_sanitization_and_unique_paths() {
    CHECK(sanitize_screenshot_stem("ie3ogre") == "ie3ogre");
    CHECK(sanitize_screenshot_stem("IE3_Ogre-ESIT") == "ie3_ogre-esit");
    CHECK(sanitize_screenshot_stem("../../etc/passwd") == "etcpasswd");
    CHECK(sanitize_screenshot_stem("///...---___") == "ie3");
    CHECK(sanitize_screenshot_stem("") == "ie3");
    CHECK(sanitize_screenshot_stem("bad\n\r\tname") == "badname");

    CHECK(sanitize_screenshot_stamp("20261217-072500") == "20261217-072500");
    CHECK(sanitize_screenshot_stamp("../evil") == "00000000-000000");
    CHECK(sanitize_screenshot_stamp("---") == "00000000-000000");
    CHECK(sanitize_screenshot_stamp("abc") == "00000000-000000");

    CHECK(!is_safe_screenshot_dir(std::filesystem::path{}));
    CHECK(!is_safe_screenshot_dir(std::filesystem::path("/tmp/bad\ndir")));
    CHECK(is_safe_screenshot_dir(std::filesystem::path("/tmp/captures")));

    CHECK(make_screenshot_filename("ie3ogre", "20261217-072500", 0) == "ie3ogre-20261217-072500.png");
    CHECK(make_screenshot_filename("ie3ogre", "20261217-072500", 2) == "ie3ogre-20261217-072500-2.png");
    CHECK(make_screenshot_filename("ie3ogre", "20261217-072500", 2, "-bottom") ==
          "ie3ogre-20261217-072500-2-bottom.png");
    const std::string sneaky = make_screenshot_filename("../x/y", "20261217-072500", 0, "/../z");
    CHECK(sneaky.find('/') == std::string::npos);
    CHECK(sneaky.find('\\') == std::string::npos);
    CHECK(sneaky.find("..") == std::string::npos);

    // Unique collision resolution in a temp directory
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "ie3_test_comfort_shots";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);

    const std::string b1 = resolve_unique_screenshot_base(dir, "ie3ogre", "20261217-072500", {"", "-bottom"});
    CHECK(b1 == "ie3ogre-20261217-072500");
    {
        std::ofstream f(dir / (b1 + ".png"));
        f << "x";
    }
    const std::string b2 = resolve_unique_screenshot_base(dir, "ie3ogre", "20261217-072500", {"", "-bottom"});
    CHECK(b2 == "ie3ogre-20261217-072500-2");
    {
        std::ofstream f(dir / (b2 + "-bottom.png"));
        f << "x";
    }
    const std::string b3 = resolve_unique_screenshot_base(dir, "ie3ogre", "20261217-072500", {"", "-bottom"});
    CHECK(b3 == "ie3ogre-20261217-072500-3");

    std::filesystem::remove_all(dir, ec);
}

int main() {
    test_fast_forward_state_toggle_and_clamp();
    test_screenshot_sanitization_and_unique_paths();
    std::printf("test_comfort: all checks passed\n");
    return 0;
}
