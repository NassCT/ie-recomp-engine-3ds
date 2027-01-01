// After a quick save is loaded, the window keeps the picture it had until the game has drawn one from its beginning.
//
// A state is often taken in the middle of a picture. What was drawn of it is brought back at the console's size only, and
// without its depth, so the rest of it landed on black, for one picture. The one the screen showed comes back at that
// size as well, without the sides of a wide window.
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

namespace hle {

class PictureHold {
public:
    static constexpr int kLongest = 15; // VBlanks: a screen whose picture stands still, a movie

    void start() {
        left_ = {kLongest, kLongest};
        cleared_.clear(), passed_.clear(), whole_.clear();
    }
    bool on() const { return left_[0] || left_[1]; }
    bool on(int screen) const { return left_[size_t(screen)] != 0; }

    // The game clears memory from `start` on: a picture begins there.
    void clears(uint32_t start) {
        if (on() && start) add(cleared_, start);
    }
    // A picture is done and goes from where it is drawn to where a screen may read it. The second one from the same place
    // is whole as well: not every picture begins with a clear.
    void transfers(uint32_t from, uint32_t to) {
        if (!on()) return;
        if (has(cleared_, from) || has(passed_, from)) add(whole_, to);
        add(passed_, from);
    }
    // At each VBlank: whether the picture at `address` is for this screen to show.
    bool shows(int screen, uint32_t address) {
        int &left = left_[size_t(screen)];
        if (left && (has(whole_, address) || --left == 0)) left = 0;
        return left == 0;
    }

private:
    static bool has(const std::vector<uint32_t> &list, uint32_t a) { return std::find(list.begin(), list.end(), a) != list.end(); }
    static void add(std::vector<uint32_t> &list, uint32_t a) {
        if (!has(list, a)) list.push_back(a);
    }
    std::array<int, 2> left_{};
    std::vector<uint32_t> cleared_, passed_, whole_;
};

} // namespace hle
