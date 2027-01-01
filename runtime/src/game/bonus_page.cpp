// The pages of the title screen's "Bonus" (bonus_page.h).
//
// What the game's screens do was read in their code and checked on them: docs/NATIVE-PAGES.md.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "bonus_page.h"

#include <algorithm>
#include <cstdio>
#include <utility>

#include "emblem.h"
#include "native_page.h"
#include "roster.h"
#include "team_rules.h"

namespace game::bonus_page {
namespace {

using namespace native;

constexpr Screen::Where kMenu = {
    .cls = 0x00F3E628u,
    .opening = kModule + 0xEA710u,
    .frame = kModule + 0xEA988u,
    .closing = kModule + 0xEB1BCu,
    .keys = kModule + 0xEA484u,
    .touch = kModule + 0xEB320u,
    .size = 0x6C,
    .ready = 5, // it waits; 6 and 7: it leaves
    .state = 0x60,
    .state_size = 1,
    .plain = ~0u,
    .live = true,
};
constexpr Screen::Where kVideos = {
    .cls = 0x00F3F13Cu,
    .opening = kModule + 0x1B18DCu,
    .frame = kModule + 0x1B1C50u,
    .closing = kModule + 0x1B2404u,
    .keys = kModule + 0x1B1648u,
    .touch = kModule + 0x1B24C0u,
    .size = 0xE4,
    .ready = 9, // it waits; 10: a video is about to start, 13 and 14: it leaves
    .others = 1u << 11 | 1u << 12, // the video
    .state = 0x0C,
    .state_size = 1,
    .plain = ~0u,
    .live = true,
};
constexpr Screen::Where kCollection = {
    .cls = 0x00F403BCu,
    .opening = kModule + 0x205394u,
    .frame = kModule + 0x205568u,
    .closing = kModule + 0x207040u,
    .keys = kModule + 0x204E5Cu,
    .touch = kModule + 0x20756Cu,
    .size = 0xE8,
    .ready = 18,
    .others = 1u << 21 | 1u << 30, // the illustrations, until they are black
    .state = 0x78,
    .state_size = 1,
    .plain = ~0u,
    .passing = 0x3FE00u, // 9 to 17: from one of its menus to the other
    .live = true,
};

// Ogre's has more: "Surprise", and the collection's own menu. The collection of the two others stays the game's.
constexpr uint32_t kIsOgre = kModule + 0x182C18u; // ()
int g_ogre = -1; // not asked yet
void ask_cartridge(const Game &game) {
    if (g_ogre < 0) g_ogre = game(kIsOgre, {}) != 0;
}

constexpr uint32_t kMoved = 8; // the sound

class BonusScreen : public PageScreen<BonusView> {
public:
    using PageScreen::PageScreen;

protected:
    uint32_t at(uint32_t field) const { return memory.u32(from_ + field); }
    uint8_t byte(uint32_t field) const { return memory.u8(from_ + field); }
    void put(uint32_t field, uint32_t value) const { write16(from_ + field, value), write16(from_ + field + 2, value >> 16); }
    void moved() { beep_ = true; }

    virtual void look(const Game &, News) {}
    void frame(const Game &game, uint32_t screen, News news, const Input &) final {
        from_ = screen;
        ask_cartridge(game);
        if (std::exchange(beep_, false) && news == News::None) sound(game, kMoved);
        if (news != News::None) want_ = -1;
        look(game, news);
    }

    // One of a short list, which the game moves itself: its lines are one under the other, the cards side by side. A click
    // opens it too, once it is there.
    uint32_t menu(const Input &in, int line, int lines) {
        if (in.area >= kBonusLine && in.area < kBonusLine + lines) want_ = in.area - kBonusLine;
        else if (in.area >= 0 || in.pressed) want_ = -1;
        if (want_ >= 0 && want_ != line) return want_ > line ? team::kDown : team::kUp;
        if (std::exchange(want_, -1) >= 0 || in.area == kBonusOk || in.pressed & team::kA) return team::kA;
        if (in.area == kBonusBack || in.pressed & team::kB) return team::kB;
        const bool next = in.area == kBonusNext || in.repeated & (team::kRight | team::kDown), previous = in.area == kBonusPrevious || in.repeated & (team::kLeft | team::kUp);
        return next == previous ? 0 : next ? team::kDown : team::kUp;
    }

    uint32_t from_ = 0;

private:
    int want_ = -1; // the line clicked, on its way
    bool beep_ = false;
};

class MenuScreen final : public BonusScreen {
public:
    MenuScreen() : BonusScreen(kMenu) {}

private:
    static constexpr uint32_t kLine = 0x64, kOpen[] = {0, 0x6A, 0x6B}; // not 0 at the last two: that line opens
    static constexpr int kGoes[] = {2, 7, 8}; // the chosen line is the screen it opens

    int lines() const { return g_ogre ? 3 : 2; }
    bool waits() const { return byte(kMenu.state) == kMenu.ready && !moving(); }

    uint32_t gives(uint32_t, const Input &in) override {
        return waits() ? menu(in, line(), lines()) : 0;
    }
    int line() const {
        const int goes = int(at(kLine));
        return goes == kGoes[1] ? 1 : goes == kGoes[2] ? 2 : 0;
    }

    void describe(BonusView &v) override {
        const bool leaves = byte(kMenu.state) != kMenu.ready;
        v = {};
        v.ready = true, v.dark = 1 - light();
        v.place = BonusPlace::Menu;
        v.free = waits();
        v.lines = lines();
        v.line = last_ = leaves ? last_ : line(); // B leaves with another number there
        for (int i = 1; i < v.lines; i++) v.locked[i] = !byte(kOpen[i]);
    }
    int last_ = 0;
} menu_screen;

class VideosScreen final : public BonusScreen {
public:
    VideosScreen() : BonusScreen(kVideos) {}

private:
    static constexpr uint32_t kCount = 0x44, kPlaces = 0x48, kBusy = 0xD6; // the second: an even number, for its two lines
    static constexpr uint32_t kList = 0xBC, kSeen = 0xCC; // -> the videos, -> a byte for each
    static constexpr uint32_t kPlace = 0xC0, kFirst = 0xC4, kChosen = 0xC8; // in the game's 4 x 2, its first column, the two together
    static constexpr uint32_t kNumber = 0xD0, kChanged = 0xD4; // of the chosen one, for the other screen
    static constexpr uint32_t kEntry = 116, kTitle = 27; // starts with the number of its picture
    static constexpr int kMost = 100;

    int count() const { return int(std::min<uint32_t>(at(kCount), kMost)); }
    int chosen() const { return std::min(int((at(kPlace) + 2 * at(kFirst)) % std::max(at(kPlaces), 1u)), std::max(count() - 1, 0)); }
    bool waits() const { return byte(kVideos.state) == kVideos.ready && !byte(kBusy) && !moving(); }
    uint32_t entry(int i) const { return at(kList) + kEntry * uint32_t(i); }
    bool there() const { return count() > 0 && memory.readable(at(kList), kEntry * uint32_t(count())) && memory.readable(at(kSeen), uint32_t(count())); }

    void choose(int i) {
        put(kPlace, uint32_t(i) % 2), put(kFirst, uint32_t(i) / 2), put(kChosen, uint32_t(i));
        put(kNumber, uint32_t(int16_t(memory.u16(entry(i)))));
        write8(from_ + kChanged, 1);
        moved();
    }

    uint32_t gives(uint32_t, const Input &in) override {
        if (!there() || !waits()) return 0;
        const int n = count(), now = chosen();
        int to = now;
        if (in.area >= kBonusVideo && in.area < kBonusVideo + n) {
            to = in.area - kBonusVideo;
            if (to == now) return team::kA;
        } else if (in.area == kBonusOk || in.pressed & team::kA) {
            return team::kA;
        } else if (in.area == kBonusBack || in.pressed & team::kB) {
            return team::kB;
        } else if (in.area == kBonusNext || in.repeated & team::kDown) {
            to = now + kBonusColumns < n ? now + kBonusColumns : now / kBonusColumns < (n - 1) / kBonusColumns ? n - 1 : now;
        } else if (in.area == kBonusPrevious || in.repeated & team::kUp) {
            to = now >= kBonusColumns ? now - kBonusColumns : now;
        } else if (in.repeated & team::kRight) {
            to = (now + 1) % n;
        } else if (in.repeated & team::kLeft) {
            to = (now + n - 1) % n;
        }
        if (to != now) choose(to);
        return 0;
    }

    void look(const Game &, News news) override {
        if (news != News::None || int(pictures_.size()) != count()) pictures_.assign(size_t(count()), {});
    }

    void describe(BonusView &v) override {
        v = {};
        if (!there()) return void(v.dark = 1);
        v.ready = true, v.dark = 1 - light();
        v.place = BonusPlace::Videos;
        v.free = waits();
        const int n = count(), rows = (n + kBonusColumns - 1) / kBonusColumns;
        v.line = chosen();
        const int row = v.line / kBonusColumns;
        scroll_ = std::clamp(scroll_, std::max(row - kBonusRows + 1, 0), row);
        v.scroll = scroll_ = std::clamp(scroll_, 0, std::max(rows - kBonusRows, 0));
        v.videos.resize(size_t(n));
        pictures_.resize(size_t(n));
        int read = 0; // it takes time: a few in each picture
        for (int i = 0; i < n; i++) {
            BonusVideo &video = v.videos[size_t(i)];
            video.seen = memory.u8(at(kSeen) + uint32_t(i)) != 0;
            if (!video.seen) continue;
            v.seen++;
            video.title = roster::letters(memory, entry(i) + kTitle, kEntry - kTitle);
            const int place = i / kBonusColumns - v.scroll;
            Drawn &d = pictures_[size_t(i)];
            if (!d.read && (i == v.line || (place >= 0 && place < kBonusRows && read < 3))) d = {true, picture(int16_t(memory.u16(entry(i))))}, read++;
            video.picture = d.picture;
        }
    }

    static Emblem picture(int number) {
        constexpr uint32_t kId = 0x58000000u; // apart from the faces', the help's and the emblems'
        char path[72];
        std::snprintf(path, sizeof path, "a_data_replace/menu_movview_cg_t/data/ie03o_mvup_e%02d.arc", number);
        pica::Texture t;
        if (!cartridge_texture(path, t)) return {};
        const std::vector<uint32_t> all = decoded(t);
        const int width = int(t.width), height = int(t.height);
        int left = width, right = 0, top = height, bottom = 0; // it has an empty border
        for (int i = 0; i < width * height; i++)
            if (all[size_t(i)] >> 24) left = std::min(left, i % width), right = std::max(right, i % width + 1), top = std::min(top, i / width), bottom = std::max(bottom, i / width + 1);
        if (left >= right) return {};
        std::vector<uint32_t> seen;
        for (int y = top; y < bottom; y++) seen.insert(seen.end(), all.begin() + y * width + left, all.begin() + y * width + right);
        return made_emblem(kId + uint32_t(number), std::move(seen), right - left, bottom - top);
    }

    void closed() override {
        pictures_.clear();
        // The theme was taken off: the game puts its own pictures again, as after a video.
        constexpr uint8_t kAfter = 12;
        if (!native::look() && from_ && memory.readable(from_, kVideos.size) && memory.u32(from_) == kVideos.cls && byte(kVideos.state) == kVideos.ready) write8(from_ + kVideos.state, kAfter);
    }

    struct Drawn {
        bool read = false;
        Emblem picture;
    };
    std::vector<Drawn> pictures_;
    int scroll_ = 0;
} videos_screen;

class CollectionScreen final : public BonusScreen {
public:
    CollectionScreen() : BonusScreen(kCollection) {}

private:
    enum State : uint8_t { kWhich = 18, kIllustrations = 20, kSilent = 22, kPlays = 23 }; // where it waits
    static constexpr uint32_t kLine = 0x7C, kDrawings = 0x84; // from 3 and from 8
    static constexpr uint32_t kColumn = 0x88, kRow = 0x8C, kSong = 0x84, kList = 0x90; // the song: 20 + its place in the list
    static constexpr uint32_t kTitles = 0xD8, kCount = 0xDC, kTitle = 16, kTitleSize = 144; // -> the songs
    static constexpr uint32_t kPlaying = 0xE0, kBegins = 0xE4; // 100 by list, -1: none; not 0: it does not stop yet

    bool wanted(uint32_t) const override { return g_ogre != 0; }
    bool stays(uint32_t) const override { return g_ogre != 0; }

    uint8_t state() const { return byte(kCollection.state); }
    bool waits() const { return (state() == kWhich || state() == kIllustrations || state() == kSilent || state() == kPlays) && !moving(); }
    int song() const { return int(std::min<uint32_t>(at(kList), kSongLists - 1)) * kSongsEach + int(std::min<uint32_t>(at(kRow) * 5 + at(kColumn), kSongsEach - 1)); }
    int songs() const { return std::min(int(at(kCount)), kSongLists * kSongsEach); }
    int playing() const {
        const int p = int(at(kPlaying));
        return p < 0 ? -1 : p / 100 * kSongsEach + p % 100;
    }

    uint32_t gives(uint32_t, const Input &in) override {
        if (!waits()) return 0;
        if (state() == kSilent || state() == kPlays) return music(in);
        leave_ = stop_ = false;
        return menu(in, state() == kWhich ? line_of(kLine, 3) : line_of(kDrawings, 8), kBonusLines);
    }
    int line_of(uint32_t field, uint32_t first) const { return int(std::clamp(at(field), first, first + kBonusLines - 1) - first); }

    uint32_t music(const Input &in) {
        const int n = songs(), now = song();
        if (!n) return in.area == kBonusBack || in.pressed & team::kB ? team::kB : 0;
        // B stops the music, and leaves once there is none.
        if (in.area == kBonusBack || in.pressed & team::kB) leave_ = true;
        int to = now;
        bool listen = false;
        if (in.area >= kBonusSong && in.area < kBonusSong + n) to = in.area - kBonusSong, listen = true;
        else if (in.area == kBonusOk || in.pressed & team::kA) listen = true;
        else if (in.area == kBonusNext || in.repeated & team::kDown) to = now / kSongsEach * kSongsEach + (now + 1) % kSongsEach;
        else if (in.area == kBonusPrevious || in.repeated & team::kUp) to = now / kSongsEach * kSongsEach + (now + kSongsEach - 1) % kSongsEach;
        else if (in.repeated & team::kRight || in.pressed & team::kR) to = (now + kSongsEach) % (kSongLists * kSongsEach);
        else if (in.repeated & team::kLeft || in.pressed & team::kL) to = (now + (kSongLists - 1) * kSongsEach) % (kSongLists * kSongsEach);
        if (to >= n) to = to % kSongsEach < n ? to % kSongsEach : 0; // a shorter list
        if (to != now) {
            const uint32_t place = uint32_t(to % kSongsEach);
            put(kList, uint32_t(to / kSongsEach)), put(kColumn, place % 5), put(kRow, place / 5), put(kSong, 20 + place);
            if (!listen) moved();
        }
        if (listen) {
            stop_ = state() == kPlays && to == playing();
            if (!stop_) return leave_ = false, uint32_t(team::kA);
        }
        if (state() == kSilent) return stop_ = false, std::exchange(leave_, false) ? uint32_t(team::kB) : 0;
        if ((leave_ || stop_) && int(at(kBegins)) <= 0) return stop_ = false, uint32_t(team::kB);
        return 0;
    }

    void look(const Game &, News news) override {
        if (news == News::None && int(titles_.size()) == songs()) return;
        titles_.clear();
        const uint32_t from = at(kTitles);
        if (songs() > 0 && memory.readable(from, kTitleSize * uint32_t(songs())))
            for (int i = 0; i < songs(); i++) titles_.push_back(roster::letters(memory, from + kTitleSize * uint32_t(i) + kTitle, kTitleSize - kTitle));
    }

    void describe(BonusView &v) override {
        const uint8_t now = state();
        if (now != kWhich && now != kIllustrations && now != kSilent && now != kPlays && last_.ready) { // on its way: what was there stays
            v = last_;
            v.free = false, v.dark = 1 - light();
            return;
        }
        v = {};
        v.ready = true, v.dark = 1 - light();
        v.free = waits();
        if (now == kSilent || now == kPlays) {
            v.place = BonusPlace::Music;
            v.songs = titles_;
            v.line = song(), v.playing = now == kPlays ? playing() : -1;
        } else {
            v.place = now == kIllustrations ? BonusPlace::Illustrations : BonusPlace::Collection;
            v.lines = kBonusLines;
            v.line = now == kIllustrations ? line_of(kDrawings, 8) : line_of(kLine, 3);
        }
        last_ = v;
    }

    void loaded() override { last_ = {}, leave_ = stop_ = false; }
    void closed() override { loaded(), titles_.clear(); }

    std::vector<std::string> titles_;
    bool leave_ = false, stop_ = false; // once the game lets the music stop
    BonusView last_;
} collection_screen;

BonusScreen *g_shown = nullptr; // the window's

} // namespace

void install() { menu_screen.install(), videos_screen.install(), collection_screen.install(); }
bool shown(BonusView &out) {
    for (BonusScreen *const screen : {static_cast<BonusScreen *>(&menu_screen), static_cast<BonusScreen *>(&videos_screen), static_cast<BonusScreen *>(&collection_screen)})
        if (screen->shown(out)) return g_shown = screen, true;
    return false;
}
void press(int area) {
    if (BonusScreen *const screen = g_shown) screen->press(area);
}

} // namespace game::bonus_page
