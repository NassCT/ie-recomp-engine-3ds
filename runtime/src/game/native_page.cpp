// The port's own pages over the game's screens (native_page.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "native_page.h"

#include <algorithm>
#include <atomic>
#include <vector>

#include "cartridge_files.h"
#include "frontend/frontend.h"
#include "savestate.h"

namespace game::native {
namespace {

constexpr uint32_t kSelect = 4, kStart = 8;
constexpr uint32_t kSounds = 0x08B269CCu, kPlaySound = kModule + 0x17D404u;
constexpr uint32_t kText = 0x0017AF84u; // (number)

std::atomic<bool> on{false};
std::atomic<int> theme_look{0};
std::atomic<const void *> last_shown{nullptr}; // the page that was last given to the window
constexpr int kShownFrames = 8, kBlackFrames = 3; // how long a page stays without news of it, and once closed

std::vector<Screen *> &screens() {
    static std::vector<Screen *> all;
    return all;
}

} // namespace

void sound(const Game &game, uint32_t number) {
    if (number) game(kPlaySound, {kSounds, number});
}

std::string text(const Game &game, uint16_t number, int line) {
    uint32_t at = game(kText, {number});
    std::vector<uint8_t> letters;
    for (; at && memory.readable(at, 1) && letters.size() < 160; at++) {
        const uint8_t c = memory.u8(at);
        if (c && !line) letters.push_back(c);
        if (!c && !line--) break;
    }
    return file_text(letters, 0, letters.size());
}

float darkness(int frames, int leaving) {
    if (leaving) return 1 - float(leaving) / float(kFadeFrames);
    return frames >= kFadeFrames ? 0.0f : 1 - float(frames) / float(kFadeFrames);
}

void set_on(bool value, int look) { on.store(value, std::memory_order_relaxed), theme_look.store(look, std::memory_order_relaxed); }
int look() { return theme_look.load(std::memory_order_relaxed); }
bool is_on() { return on.load(std::memory_order_relaxed); }

void Screen::install() {
    screens().push_back(this);
    kernel::add_call_hook({where_.opening, where_.frame, where_.closing, where_.keys, where_.touch}, on_call);
}

bool Screen::on_call(Ctx *ctx, uint32_t address, RecompFn) {
    const uint32_t screen = ctx->r[0];
    for (Screen *const page : screens()) {
        const Where &where = page->where_;
        if (address == where.opening || address == where.frame) {
            return page->run(ctx, screen, address == where.opening);
        }
        const bool ours = page->screen_ && page->screen_ == screen;
        if (address == where.closing) {
            if (ours) {
                page->leave();
                page->closed();
            }
            page->screen_ = 0;
            return false;
        }
        if (address != where.keys && address != where.touch) continue;
        if (!ours || page->state(screen) == where.aside) return false;
        if (where.live) { // its menu goes on in both
            if (address == where.keys) {
                const uint16_t pressed = uint16_t(ctx->r[1]);
                ctx->r[1] = ctx->r[2] = page->open_ ? page->gives(screen, {pressed, memory.u16(kRepeated), page->next_area()}) : 0;
            }
            return false;
        }
        if (address == where.keys) page->pressed_ |= ctx->r[1] & kStart ? ctx->r[1] | kSelect : ctx->r[1];
        return true;
    }
    return false;
}

uint32_t Screen::state(uint32_t screen, uint32_t which) const { // 1: within its state
    const uint32_t at = screen + where_.state + which * where_.state_size;
    return where_.state_size == 1 ? memory.u8(at) : memory.u32(at);
}

bool Screen::offered() const { return where_.live ? look() != 0 : is_on() || (where_.themed && look()); }

bool Screen::asks(uint32_t screen) const {
    return offered() && screen && memory.readable(screen, where_.size) && memory.u32(screen) == where_.cls && wanted(screen);
}

// Once a frame of the game, before its screen's: the page's own. True: the screen skips this one. It enters its other
// state at the end of a frame, and would leave it here before the game has begun what it shows.
bool Screen::run(Ctx *ctx, uint32_t screen, bool opening) {
    if (opening || screen_ != screen) { // on, or not, for as long as it is open; or a savestate or a rewind has brought it
        screen_ = asks(screen) ? screen : 0;
        open_ = begun_ = aside_ = false;
        pressed_ = 0;
        back_ = opening && screen_ && memory.u8(kFromFriends); // the Friends screen sets its own as it opens, after this
        std::lock_guard lk(lock_);
        areas_.clear();
    }
    if (screen_ && !(offered() && stays(screen))) { // the game's own were asked for meanwhile: its screen is behind, and goes on from there
        hide();
        closed();
        screen_ = 0;
    }
    if (opening && screen_) opens();
    const uint32_t now = savestate::loads();
    const bool reload = std::exchange(loads_, now) != now;
    if (reload) {
        loaded();
        std::lock_guard lk(lock_);
        areas_.clear();
    }
    if (!screen_) return false;
    const uint32_t now_in = state(screen);
    aside_ = now_in == where_.aside;
    if (aside_) {
        std::lock_guard lk(lock_);
        areas_.clear();
        if (shown_) now_shown();
        return false;
    }
    const bool plain = (where_.plain == ~0u || state(screen, 1) == where_.plain) && in_plain(screen);
    if ((is_ready(now_in) && !plain) || (now_in < 32 && where_.others >> now_in & 1)) { // in one of the game's own menus: it ends there first
        screen_ = 0;
        hide();
        return false;
    }
    if (!is_ready(now_in)) {
        open_ = false;
        if (where_.live) { // a click between two of its states is not for the next one
            std::lock_guard lk(lock_);
            areas_.clear();
        }
    }
    if (is_ready(now_in)) {
        const uint16_t pressed = uint16_t(std::exchange(pressed_, 0));
        frame({ctx}, screen, !open_ ? News::Opened : reload ? News::Loaded : News::None, {pressed, memory.u16(kRepeated), where_.live ? -1 : next_area()});
        open_ = begun_ = true;
    }
    const uint32_t then = state(screen);
    const bool passing = begun_ && then < 32 && where_.passing >> then & 1;
    show(!is_ready(then) && then != where_.aside && !passing); // opening, or closed: black, as before and after
    return is_ready(now_in) && then == where_.aside;
}

// The page stays black for a moment: another may open at once, and the frame of the game's small screen would flash between.
void Screen::leave() {
    if (!shown_ || aside_) return hide();
    show(true);
    std::lock_guard lk(lock_);
    areas_.clear();
    shown_at_ -= kShownFrames - kBlackFrames;
}

void Screen::hide() {
    std::lock_guard lk(lock_);
    shown_ = false;
    areas_.clear();
}

int Screen::next_area() {
    std::lock_guard lk(lock_);
    if (areas_.empty()) return -1;
    const int area = areas_.front();
    areas_.pop_front();
    return area;
}

void Screen::press(int area) {
    std::lock_guard lk(lock_);
    if (areas_.size() < 64) areas_.push_back(area);
}

bool Screen::behind() {
    std::lock_guard lk(lock_);
    return behind_;
}

void Screen::now_shown() {
    behind_ = aside_;
    shown_ = true;
    shown_at_ = frontend::game_frame_count();
    last_shown.store(this, std::memory_order_relaxed);
}

bool Screen::still_shown() const {
    return shown_ && last_shown.load(std::memory_order_relaxed) == this && frontend::game_frame_count() - shown_at_ <= kShownFrames;
}

} // namespace game::native
