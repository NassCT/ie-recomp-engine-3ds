// The page of the maps to travel by (map_page.h).
//
// What the game's screen does was read in its code and checked on it: docs/NATIVE-PAGES.md.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "map_page.h"

#include <algorithm>
#include <cstdio>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

#include "cartridge_files.h"
#include "cartridge_texture.h"
#include "emblem.h"
#include "field_menu.h"
#include "frontend/frontend.h"
#include "native_page.h"
#include "team_rules.h"

namespace game::map_page {
namespace {

using namespace native;

constexpr uint32_t kWaits = 8; // its state while it takes the buttons; under it, it loads a map, over it, it leaves
constexpr Screen::Where kMap = {
    .cls = 0x00F3F0C4u,
    .opening = kModule + 0x1AFE88u,
    .frame = kModule + 0x1B00DCu,
    .closing = kModule + 0x1B052Cu,
    .keys = kModule + 0x1AFD80u,
    .touch = kModule + 0x1B05DCu,
    .size = 0x110,
    .ready = kWaits,
    .state = 0xC,
    .plain = ~0u,
    .passing = 0xFF, // from one map to another
    .live = true,
};

// Of the screen: the list of the places (from 1), the map, the chosen place, the one the team is at, those that are open.
constexpr uint32_t kPlaces = 0x1C, kRegion = 0x102, kCursor = 0x104, kHere = 0x105, kOpen = 0x10C;
constexpr uint32_t kTeam = 0x08B2E004u + 4 * 25; // one of the story's numbers: the map the team is on
constexpr uint32_t kPlace = 36; // its left, top, width and height, a byte each, on a screen of 256 x 192; then where each arrow goes

// The picture of a map without its names, the screen's 320 x 240 at the top left of a texture of 512 x 256. Beside it in the
// pack are the names and what lights up, in other formats or sizes.
struct Ground {
    static constexpr int kWidth = 320, kHeight = 240;
    int region = -1;
    TeamPicture picture;
};

void read_ground(int region, Ground &out) {
    out = {};
    out.region = region;
    char path[40];
    // The south of Tokyo is the third picture, before the other regions of Japan.
    if (region == kMapFuji) std::snprintf(path, sizeof path, "a_field/gmap_b_10b.arc");
    else std::snprintf(path, sizeof path, "a_field/gmap_b_%02d.arc", region == 9 ? 3 : region >= 2 && region < 9 ? region + 2 : region + 1);
    pica::Texture t;
    const bool found = cartridge_texture(path, t, [](const pica::Texture &one) {
        return one.width == 512 && one.height == 256 && (one.format == 2 || one.format == 0xD); // the names: 4, what lights up: 0
    });
    if (!found) return;
    const std::vector<uint32_t> all = decoded(t);
    std::vector<uint32_t> seen(size_t(Ground::kWidth) * Ground::kHeight);
    for (size_t y = 0; y < size_t(Ground::kHeight); y++) std::copy_n(&all[y * t.width], Ground::kWidth, &seen[y * Ground::kWidth]);
    out.picture = std::make_shared<const std::vector<uint32_t>>(std::move(seen));
}

class MapScreen final : public PageScreen<MapView> {
public:
    MapScreen() : PageScreen(kMap) {}

private:
    void opens() override { fresh_ = true; }
    void loaded() override { fresh_ = true; }

    void frame(const Game &, uint32_t screen, News news, const Input &) override {
        if (std::exchange(fresh_, false)) frames_ = 0;
        else frames_ = std::min(frames_ + 1, 100);
        lit_ = frames_ >= kFadeFrames && (lit_ || light(kFading) >= 1) && memory.u32(screen + kMap.state) == kWaits;
        if (news != News::None) now_.objective = field_menu::objective();
        if (memory.u32(screen + kMap.state) == kWaits) read(screen);
    }

    void read(uint32_t screen) {
        const int region = memory.u8(screen + kRegion);
        const uint32_t list = memory.u32(screen + kPlaces), open = memory.u32(screen + kOpen);
        now_.ready = region < kMaps && list && memory.readable(list, (kMapPlaces - 1) * kPlace);
        if (!now_.ready) return;
        now_.region = region;
        for (int i = 1; i < kMapPlaces; i++) {
            const uint32_t at = list + uint32_t(i - 1) * kPlace;
            MapView::Place &p = now_.places[i];
            p.x = float(memory.u8(at)) / 256, p.y = float(memory.u8(at + 1)) / 192;
            p.w = float(memory.u8(at + 2)) / 256, p.h = float(memory.u8(at + 3)) / 192;
            p.open = (open >> i & 1) && p.w > 0;
        }
        const auto place = [&](uint32_t at) { return int(std::min<uint32_t>(memory.u8(screen + at), kMapPlaces - 1)); };
        now_.cursor = place(kCursor), now_.here = place(kHere);
        // From another map the game shows the team on the way to the larger one, though they may be on neither.
        const uint32_t team = memory.u32(kTeam);
        const bool in_japan = team < uint32_t(kMapIsland) || team == uint32_t(kMapFuji);
        if (now_.here == kMapAbove && !large_map(region) && (map_above(region) == kMapJapan) != in_japan) now_.here = 0;
        if (ground_.region != region) read_ground(region, ground_);
        now_.picture_id = kGroundId + uint32_t(region), now_.picture = ground_.picture;
        now_.width = Ground::kWidth, now_.height = Ground::kHeight;
    }

    // The arrows are the game's, as what each place opens; a click goes to its place at once.
    uint32_t gives(uint32_t screen, const Input &in) override {
        if (!now_.ready || memory.u32(screen + kMap.state) != kWaits || moving()) return 0;
        const auto go = [&](int place) -> uint32_t {
            if (place < 1 || place >= kMapPlaces || !now_.places[place].open) return 0;
            write8(screen + kCursor, uint32_t(place));
            return team::kA;
        };
        if (in.area == kMapGo || in.pressed & team::kA) return go(memory.u8(screen + kCursor));
        if (in.area >= kMapPlace) return go(in.area - kMapPlace);
        // The larger map; on a large one, back to the caravan for who came from it, which the game only does by choosing it.
        if (in.area == kMapBack || in.pressed & team::kB) return !large_map(now_.region) ? go(kMapAbove) : now_.here == kMapCaravan ? go(kMapCaravan) : 0;
        for (const uint32_t one : {uint32_t(team::kUp), uint32_t(team::kDown), uint32_t(team::kLeft), uint32_t(team::kRight)})
            if ((in.pressed | in.repeated) & one) return one;
        return 0;
    }

    void describe(MapView &v) override {
        v = now_;
        // Its two screens are swapped, and the other one is black. It goes black between two maps: the page does not.
        v.dark = !now_.ready ? 1.0f : lit_ ? 0.0f : std::max(1 - light(kFading), darkness(frames_, 0));
    }
    void closed() override { now_ = {}, ground_ = {}; }

    static constexpr uint32_t kGroundId = 0x48000000u; // apart from the faces' and the help's
    MapView now_;
    Ground ground_;
    int frames_ = 0;
    bool fresh_ = true, lit_ = false;
} screen;

// The game's own map, whatever its page is: its picture, for what goes on beside it.
std::mutex own_lock;
OwnMap own_now;
Ground own_ground;
int own_at = -1;
constexpr int kOwnFrames = 3; // its last picture is still on the screen once it is closed

bool on_own(Ctx *ctx, uint32_t, RecompFn) {
    const uint32_t at = ctx->r[0];
    if (!memory.readable(at, kMap.size) || memory.u32(at) != kMap.cls || memory.u8(at + kRegion) >= kMaps) return false;
    if (own_ground.region != memory.u8(at + kRegion)) read_ground(memory.u8(at + kRegion), own_ground);
    std::lock_guard lk(own_lock);
    own_at = frontend::game_frame_count(), own_now = {own_ground.region, own_ground.picture};
    return false;
}

} // namespace

void install() {
    kernel::add_call_hook({kMap.frame}, on_own); // before the page's, which may keep the call
    screen.install();
}
OwnMap own() {
    std::lock_guard lk(own_lock);
    return own_at >= 0 && frontend::game_frame_count() - own_at <= kOwnFrames ? own_now : OwnMap{};
}
bool shown(MapView &out) { return screen.shown(out); }
void press(int area) { screen.press(area); }

} // namespace game::map_page
