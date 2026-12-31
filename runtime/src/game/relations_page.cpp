// The page of the relations (relations_page.h). Its rules are relations_rules.h.
//
// What the game's screen does was read in its code and checked on it: docs/NATIVE-PAGES.md.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "relations_page.h"

#include <algorithm>
#include <optional>
#include <string>
#include <utility>

#include "native_page.h"
#include "portrait.h"
#include "relations_rules.h"
#include "roster.h"
#include "team_page.h"
#include "units.h"

namespace game::relations_page {
namespace {

using namespace native;
using namespace roster;
using relations::Node;

constexpr Screen::Where kRelations = {
    .cls = 0x00F40A80u,
    .opening = kModule + 0x227554u,
    .frame = kModule + 0x2276E0u,
    .closing = kModule + 0x227C94u,
    .keys = kModule + 0x226FF0u,
    .touch = kModule + 0x2280B8u,
    .size = 0xA30,
    .ready = 5,
    .state = 0xD4,
    .state_size = 1, // then what it does: 0 the map, else a question or a message
    .themed = true,
};

// Of the screen.
constexpr uint32_t kState = 0xD4, kLeaving = 6;
constexpr uint32_t kShown = 0x84; // -> -> the entry of the player its sheet shows
constexpr uint32_t kNodeBefore = 0x3D6, kNode = 0x3D7, kPart = 0x3D8, kMoving = 0x3DA; // the chosen one; which ninth of the map is seen
constexpr uint32_t kNodes = 0x3E0, kLinks = 0x3E2, kNodeList = 0x4F8, kLinkList = 0x950; // how many, and where they are
constexpr uint32_t kSays = 0x3F2, kSaysMost = 256, kSaysOf = 0x9B8; // its sentence, and the node it is about
constexpr uint32_t kSprites = 0x1B0, kMostChests = 10; // the pictures of the nodes
constexpr uint32_t kChests = 0x4FC, kChestSize = 0x44, kChestItem = 2, kChestReady = 0x9D0; // what each holds; whether it can be opened
constexpr uint32_t kSayAgain = 0xA29;
constexpr uint32_t kNodeSize = 28, kLinkSize = 8;

constexpr uint32_t kSave = 0x08B40A60u, kJoined = kSave + 0x76C, kOpenLinks = kSave + 0xC74, kOpenChests = kSave + 0xC93;
constexpr uint32_t kClub = 0x08B3E024u; // the players of ours
constexpr uint32_t kComing = 0x08B1E076u; // u16: who was asked to join and has not yet
constexpr uint32_t kPictures = 0x08B1E220u, kLessons = 0x08B1E2A0u, kAsked = 5, kAccepted = 6;
constexpr uint32_t kStory = 0x08B37AC0u, kFromMenu = 0x66, kWhoComes = 0x6A;

namespace code {
constexpr uint32_t kChoose = kModule + 0x120390u; // (screen): its cursor goes to the chosen one
constexpr uint32_t kDrawLinks = kModule + 0x12076Cu; // (screen)
constexpr uint32_t kSeePart = kModule + 0x11FDE0u; // (screen, a ninth beside the one seen, 0)
constexpr uint32_t kReached = kModule + 0x12027Cu, kPassed = kModule + 0x12043Cu; // (screen, node); the second: of a gate
constexpr uint32_t kHolds = kModule + 0x120A88u; // (screen, what is asked, how much, node)
constexpr uint32_t kIsOurs = kModule + 0x189C58u; // (the club, uid, 0)
constexpr uint32_t kFriendship = kModule + 0x183458u; // (the match's data)
constexpr uint32_t kSetFriendship = kModule + 0x120E24u; // (_, how much)
constexpr uint32_t kHasRoom = kModule + 0x11FBA0u, kGive = kModule + 0x16ECB4u; // (the match's data, item, how many)
constexpr uint32_t kPicture = kModule + 0x18EA98u; // (the screen's pictures, which one, its part, the drawing)
constexpr uint32_t kNotice = kModule + 0x18CC98u; // (the lessons, what the player did)
constexpr uint32_t kFadeOut = kModule + 0x18BE10u; // (frames)
constexpr uint32_t kSetFlag = kModule + 0x14D268u; // (the story, number, value)
} // namespace code

constexpr int kColumns = 3; // of the ninths

bool bit(uint32_t bits, uint32_t number) { return memory.u8(bits + number / 8) >> (number % 8) & 1; }

class RelationsScreen final : public PageScreen<RelationsView> {
public:
    RelationsScreen() : PageScreen(kRelations) {}

private:
    bool wanted(uint32_t) const override { return look() != 0; } // with the menus' themes only, for now

    // The map, and what the save says of it: the game opened the gates and the links as its screen did, and nothing changes
    // while it is open but the chests.
    void read(const Game &game, uint32_t screen) {
        map_ = {};
        map_.friendship = int(game(code::kFriendship, {kMatch}));
        map_.coming = memory.u16(kComing);
        const uint32_t nodes = memory.u32(screen + kNodeList), links = memory.u32(screen + kLinkList);
        const uint32_t count = memory.u16(screen + kNodes), joins = memory.u16(screen + kLinks);
        if (!nodes || !links || !count || count > uint32_t(relations::kMostNodes) || joins > uint32_t(relations::kMostLinks) ||
            !memory.readable(nodes, count * kNodeSize) || !memory.readable(links, joins * kLinkSize))
            return;
        for (uint32_t i = 0; i < joins; i++) {
            const relations::Link link = {memory.u16(links + i * kLinkSize), memory.u16(links + i * kLinkSize + 2), bit(kOpenLinks, i)};
            if (link.a < count && link.b < count) map_.links.push_back(link);
        }
        chest_.assign(count, 0);
        part_.assign(count, 0);
        for (uint32_t i = 0; i < count; i++) {
            const uint32_t at = nodes + i * kNodeSize;
            Node n;
            part_[i] = memory.u8(at);
            n.cost = memory.u16(at + 4), n.x = memory.u16(at + 6), n.y = memory.u16(at + 8), n.uid = memory.u16(at + 0xA);
            const uint32_t number = memory.u16(at + 0xE);
            n.what = Node::What(std::min<uint32_t>(memory.u16(at + 0xC), Node::OtherEdge));
            n.reached = i == 0 || game(code::kReached, {screen, i}) != 0;
            if (n.what == Node::Chest) {
                if (number >= kMostChests) {
                    n.what = Node::Gate; // none of the game's
                    map_.nodes.push_back(n);
                    continue;
                }
                chest_[i] = uint8_t(number);
                n.met = memory.u8(screen + kChestReady + number) != 0, n.joined = memory.u8(kOpenChests + number) != 0;
            } else if (n.what == Node::Gate) {
                n.joined = game(code::kPassed, {screen, i}) != 0;
            } else if (relations::is_player(n)) {
                n.member = game(code::kIsOurs, {kClub, n.uid, 0}) != 0;
                n.joined = bit(kJoined, unit_line(n.uid));
                n.met = game(code::kHolds, {screen, memory.u8(at + 1), memory.u16(at + 0x14), i}) != 0;
            }
            map_.nodes.push_back(n);
        }
    }

    // The game's screen follows, but never to one no link leads to, as its own cursor: it is what the save keeps, and it
    // finds the words and the sheet of whoever is chosen.
    void follow(const Game &game, uint32_t screen) {
        if (relations::state_of(map_, page_.node) != relations::State::Far) known_ = page_.node;
        const uint32_t node = uint32_t(known_), seen = memory.u8(screen + kPart), to = part_[node];
        if (memory.u8(screen + kNode) != node) {
            write8(screen + kNode, node), write8(screen + kNodeBefore, node);
            game(code::kDrawLinks, {screen});
            game(code::kChoose, {screen});
        }
        if (seen == to || memory.u8(screen + kMoving)) return;
        const int across = int(to % kColumns) - int(seen % kColumns);
        const int step = across ? (across > 0 ? 1 : -1) : to > seen ? kColumns : -kColumns;
        game(code::kSeePart, {screen, uint32_t(int(seen) + step), 0});
    }

    void frame(const Game &game, uint32_t screen, News news, const Input &in) override {
        if (news != News::None) {
            page_ = {};
            leaving_ = 0, recruit_ = false, got_.clear();
            if (news == News::Opened) frames_ = 0;
            read(game, screen);
            known_ = page_.node = std::clamp<int>(memory.u8(screen + kNode), 0, std::max(int(map_.nodes.size()) - 1, 0));
        }
        from_ = screen;
        if (map_.nodes.empty()) { // not a map we know: only the way out
            if (in.pressed & team::kB && memory.u8(screen + kState) != kLeaving) leave(game, screen);
            return;
        }
        frames_ = std::min(frames_ + 1, 100);
        if (leaving_) {
            if (leaving_ == 1) return; // black until the screen is gone
            if (--leaving_ > 1) return;
            if (recruit_) recruit(game, screen);
            else leave(game, screen);
            return;
        }
        if (frames_ >= kFadeFrames) {
            const int before = page_.node;
            const relations::Result r = in.area >= 0 ? relations::click(map_, page_, in.area) : relations::press(map_, page_, in.pressed, in.repeated);
            sound(game, uint32_t(r.sound));
            if (page_.node != before) got_.clear();
            if (page_.asking && r.sound == list::kSoundOk) game(code::kNotice, {memory.u32(kLessons), kAsked});
            if (r.open) open_chest(game, screen);
            if (r.leave) leaving_ = kFadeFrames, recruit_ = r.recruit;
        }
        follow(game, screen);
    }

    // What the screen's own "yes" does (at kModule + 0x22228C, which can only be jumped to): it pays, says who comes to the
    // story, whose event of that player starts once the screen is left.
    void recruit(const Game &game, uint32_t screen) {
        constexpr uint32_t kPaid = 6;
        const Node &n = map_.nodes[size_t(page_.node)];
        const uint32_t friendship = game(code::kFriendship, {kMatch}), uid = n.uid & 0xFFFu;
        if (friendship < uint32_t(n.cost)) return;
        game(code::kSetFriendship, {0, friendship - uint32_t(n.cost)});
        sound(game, kPaid);
        game(code::kNotice, {memory.u32(kLessons), kAccepted});
        write8(screen + kNodeBefore, uint32_t(page_.node));
        game(code::kSetFlag, {kStory, kWhoComes, uid});
        write16(kComing, uid);
        write8(screen + kState, kLeaving);
        game(code::kFadeOut, {kFadeFrames});
    }
    void leave(const Game &game, uint32_t screen) { // as a "yes" to its question
        write8(screen + kState, kLeaving);
        game(code::kFadeOut, {kFadeFrames});
        game(code::kSetFlag, {kStory, kFromMenu, 0});
    }
    void open_chest(const Game &game, uint32_t screen) {
        constexpr uint32_t kOpened = 6, kOpenChest = 10; // a sound, a drawing
        const uint32_t chest = screen + kChests + chest_[size_t(page_.node)] * kChestSize, item = memory.u16(chest + kChestItem);
        if (!game(code::kHasRoom, {kMatch, item, 1})) {
            page_.note = RelationsView::Note::Full;
            sound(game, list::kSoundNo);
            return;
        }
        sound(game, kOpened);
        game(code::kGive, {kMatch, item, 1});
        write8(kOpenChests + chest_[size_t(page_.node)], 1);
        game(code::kPicture, {memory.u32(kPictures), memory.u32(screen + kSprites), uint32_t(page_.node) + 1, kOpenChest, 0});
        write8(screen + kSayAgain, 1);
        map_.nodes[size_t(page_.node)].joined = true;
        got_ = item_name(item);
    }

    void describe(RelationsView &v) override {
        v = {};
        v.dark = darkness(frames_, leaving_);
        if (map_.nodes.empty()) return;
        v.ready = true;
        v.whole = page_.whole;
        v.node = page_.node, v.free = relations::free_players(map_);
        v.friendship = map_.friendship;
        v.note = page_.note, v.asking = page_.asking, v.yes = page_.yes;
        v.got = got_;
        for (const relations::Link &link : map_.links) v.links.push_back({link.a, link.b, link.open});

        const Shirt worn = shirt(memory);
        const Node &chosen = map_.nodes[size_t(page_.node)];
        int drawn = 0; // faces made for the first time: a few in each picture
        for (int i = 0; i < int(map_.nodes.size()); i++) {
            const Node &n = map_.nodes[size_t(i)];
            RelationsNode &out = v.nodes.emplace_back();
            out.state = relations::state_of(map_, i);
            out.kind = n.what == Node::Gate ? RelationsNode::Kind::Gate : n.what == Node::Chest ? RelationsNode::Kind::Chest : RelationsNode::Kind::Player;
            out.edge = n.what == Node::Edge || n.what == Node::OtherEdge;
            out.x = n.x, out.y = n.y;
            out.back = relations::is_player(n) && n.joined && !n.member;
            const bool player = n.what == Node::Start || relations::is_player(n);
            if (!player || out.state == relations::State::Far || !(i == page_.node || (!v.whole && relations::near_view(chosen, n)))) continue;
            drawn += show_unit(memory, unit_at(unit_line(n.uid)), worn, drawn < 3 || i == page_.node, out.who);
        }
        v.can = relations::can_join(map_, page_.node) || relations::can_open(map_, page_.node);
        v.cost = chosen.cost;
        if (known_ != page_.node || memory.u32(from_ + kSaysOf) != uint32_t(page_.node)) return; // the game has not looked yet
        v.says = letters(memory, from_ + kSays, kSaysMost);
        const uint32_t list = memory.u32(from_ + kShown), entry = list && memory.readable(list, 4) ? memory.u32(list) : 0;
        const std::optional<Person> who = person(memory, entry);
        if (!who || who->uid != chosen.uid || !(chosen.what == Node::Start || relations::is_player(chosen))) return;
        constexpr uint32_t kStats = 0x74;
        team_page::read_sheet(entry, v.sheet);
        for (uint32_t i = 0; i < 7; i++) v.sheet.stats[i] = memory.u8(entry + kStats + i);
        v.sheet.chosen = v.nodes[size_t(page_.node)].who, v.sheet.chosen.level = who->level;
        v.known = true;
    }
    void closed() override { forget_portraits(); }

    relations::Map map_;
    relations::Page page_;
    std::vector<uint8_t> chest_, part_; // of each node: which chest, which ninth of the map
    int known_ = 0; // the last chosen one that a link leads to
    uint32_t from_ = 0;
    int frames_ = 0, leaving_ = 0;
    bool recruit_ = false;
    std::string got_;
} screen;

} // namespace

void install() { screen.install(); }
bool shown(RelationsView &out) { return screen.shown(out); }
void press(int area) { screen.press(area); }

} // namespace game::relations_page
