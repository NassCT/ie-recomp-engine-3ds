// The page of the tournament's table (tournament_page.h).
//
// What the game's screen does was read in its code and checked on it: docs/NATIVE-PAGES.md.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "tournament_page.h"

#include <algorithm>
#include <utility>
#include <vector>

#include "emblem.h"
#include "list_rules.h"
#include "native_page.h"
#include "team_rules.h"

namespace game::tournament_page {
namespace {

using namespace native;
using namespace tournament;

constexpr Screen::Where kTable = {
    .cls = 0x00F3F748u,
    .opening = kModule + 0x1C93FCu,
    .frame = kModule + 0x1C9504u,
    .closing = kModule + 0x1C9738u,
    .keys = kModule + 0x1C937Cu,
    .touch = kModule + 0x1C9798u,
    .size = 0x30,
    .ready = 4,
    .state = 0x24,
    .state_size = 1,
    .plain = ~0u,
    .themed = true,
};
constexpr uint32_t kNumber = 0x1C; // of the table, which names its picture

// The number of the game's record of a team, 0 for those it has in its first picture only: there is their emblem.
struct Known {
    uint16_t record, emblem;
    int16_t x = 0, y = 0;
};
constexpr Known kKnown[kTeams] = {
    {1, 15}, {19, 19}, {0, 0, 6, 149}, {27, 27}, {21, 21}, {0, 0, 293, 67}, {0, 0, 293, 149}, {0, 0, 293, 199}, // Asia
    {54, 54}, {53, 53}, {50, 50}, {52, 52}, {55, 55}, {59, 59}, {58, 58}, {60, 60}, {57, 57},
};
constexpr int kCutWide = 20, kCutHigh = 24;

// A piece of a picture, without the flat colour around what is drawn there.
std::vector<uint32_t> cut_out(const std::vector<uint32_t> &from, int wide, int x, int y) {
    std::vector<uint32_t> out(kCutWide * kCutHigh);
    for (int row = 0; row < kCutHigh; row++)
        std::copy_n(&from[size_t(y + row) * size_t(wide) + size_t(x)], kCutWide, &out[size_t(row) * kCutWide]);
    const uint32_t around = out[0];
    std::vector<int> next;
    const auto visit = [&](int px, int py) {
        if (px < 0 || py < 0 || px >= kCutWide || py >= kCutHigh) return;
        const int at = py * kCutWide + px;
        if (out[size_t(at)] == around) out[size_t(at)] = 0, next.push_back(at);
    };
    for (int i = 0; i < kCutWide; i++) visit(i, 0), visit(i, kCutHigh - 1);
    for (int i = 0; i < kCutHigh; i++) visit(0, i), visit(kCutWide - 1, i);
    while (!next.empty()) {
        const int at = next.back(), px = at % kCutWide, py = at / kCutWide;
        next.pop_back();
        visit(px - 1, py), visit(px + 1, py), visit(px, py - 1), visit(px, py + 1);
    }
    return out;
}

class TableScreen final : public PageScreen<TournamentView> {
public:
    TableScreen() : PageScreen(kTable) {}

private:
    void frame(const Game &game, uint32_t screen, News news, const Input &in) override {
        number_ = int(memory.u32(screen + kNumber));
        if (news != News::None) leaving_ = 0, left_ = false;
        if (news == News::Opened) frames_ = 0;
        frames_ = std::min(frames_ + 1, 100);
        if (leaving_) {
            if (leaving_ > 1) leaving_--;
            else left_ = true; // black, until the game's screen closes
        } else if (frames_ >= kFadeFrames && (in.area == kTournamentBack || in.pressed & (team::kA | team::kB))) {
            game(kTable.keys, {screen, team::kB}); // its own way out, with its sound
            leaving_ = kFadeFrames;
        }
    }

    void describe(TournamentView &v) override {
        read_teams();
        v = {};
        v.ready = true;
        v.dark = left_ ? 1 : darkness(frames_, leaving_);
        v.number = number_;
        std::copy(std::begin(teams_), std::end(teams_), std::begin(v.teams));
    }
    void closed() override {
        for (TournamentTeam &t : teams_) t = {};
        read_ = false;
    }

    void read_teams();

    TournamentTeam teams_[kTeams];
    bool read_ = false;
    int number_ = 0, frames_ = 0, leaving_ = 0;
    bool left_ = false;
} screen;

void TableScreen::read_teams() {
    if (std::exchange(read_, true)) return;
    const std::vector<uint8_t> &head = translated_file("logic/team.pkh"), &records = translated_file("logic/team.pkb");
    pica::Texture first; // the table of the first day
    std::vector<uint32_t> table;
    if (cartridge_texture("a_data_replace/demobg/data/ie03o_tn00.arc", first) && first.width >= 320 && first.height >= 240) table = decoded(first);
    for (int i = 0; i < kTeams; i++) {
        const Known &known = kKnown[i];
        TournamentTeam &t = teams_[i];
        if (known.record) {
            t.name = file_text(packed_entry(head, records, known.record), 0, 32);
            t.emblem = team_emblem(known.emblem);
        } else if (!table.empty()) {
            t.emblem = made_emblem(kEmblemId + 0x1000u + uint32_t(i), cut_out(table, int(first.width), known.x, known.y), kCutWide, kCutHigh);
        }
    }
}

} // namespace

void install() { screen.install(); }
bool shown(TournamentView &out) { return screen.shown(out); }
void press(int area) { screen.press(area); }

} // namespace game::tournament_page
