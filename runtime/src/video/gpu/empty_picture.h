#pragma once
// A picture that never comes: the game draws and is heard, the driver reports no error, and all is black (seen once, on
// a player's AMD Radeon). The window's thread looks at the game's own picture, once a second, until something is seen
// in it; when nothing comes, the program starts again and draws on the CPU (sdl.cpp).
//
// Header-only and SDL-independent, for the unit test.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include <string>
#include <string_view>

namespace pica::gpu {

class EmptyPicture {
public:
    static constexpr int kLooks = 20; // seconds at least: on a card that works, something is seen at the third or fourth look
    // Still worth a look? Once a picture was seen, the card is known to work.
    bool watching() const { return !over_; }
    // `drawn`: the game went on since the last look and draws more than black; `lit`: a pixel of its two screens is not black.
    // True once, when the card is to be left alone.
    bool look(bool drawn, bool lit) {
        if (over_) return false;
        if (lit) over_ = seen_ = true;
        else if (drawn && ++empty_ >= kLooks) return over_ = true;
        return false;
    }
    int empty() const { return empty_; }
    bool seen() const { return seen_; }

private:
    int empty_ = 0;
    bool over_ = false, seen_ = false;
};

// Kept for the next starts, in a small file: which card, driver, interface and engine showed nothing. With any of them
// changed, the card is tried again.
inline std::string empty_picture_text(std::string_view card, std::string_view api, std::string_view engine) {
    std::string text = std::string(card) + " | " + std::string(api) + " | " + std::string(engine);
    for (char &c : text)
        if (c == '\n' || c == '\r') c = ' ';
    return text;
}

} // namespace pica::gpu
