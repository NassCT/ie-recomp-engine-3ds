// The rules of the relations' page (relations_page.cpp): where the chosen one goes, what the buttons and the mouse do, who
// can join. No memory of the game here, so that they are tested alone (test_relations_rules). The same as in the DS games'
// engine, but for the chests and the players along the edges.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <utility>
#include <vector>

#include "list_rules.h"
#include "relations_view.h"

namespace game::relations {

using enum team::Key;

constexpr int kMostNodes = 256, kMostLinks = 1024;

struct Node {
    enum What : uint8_t { Start, Player, Chest, Gate, Edge = 4, OtherEdge = 5 } what = Player; // as the cartridge counts them
    uint16_t cost = 0, x = 0, y = 0, uid = 0; // uid: a player's
    // As the page opens; `joined`: once (a gate: gone through; a chest: opened), `met`: what it waits for is there (a
    // chest: all of its players joined), `reached`: a link leads there.
    bool joined = false, member = false, met = false, reached = false;
};
struct Link {
    uint16_t a = 0, b = 0;
    bool open = false;
};
struct Map {
    std::vector<Node> nodes;
    std::vector<Link> links;
    int friendship = 0;
    uint16_t coming = 0; // the player already asked to join, 0: none
};

constexpr bool is_player(const Node &n) { return n.what == Node::Player || n.what == Node::Edge || n.what == Node::OtherEdge; }

struct Page {
    int node = 0;
    bool whole = false, asking = false, yes = false;
    RelationsView::Note note = RelationsView::Note::None;
};

using State = RelationsNode::State;

inline State state_of(const Map &m, int node) {
    const Node &n = m.nodes[size_t(node)];
    switch (n.what) {
        case Node::Start: return State::Member;
        case Node::Chest: return n.joined ? State::Member : n.met ? State::Free : n.reached ? State::Waiting : State::Far;
        case Node::Gate: return n.joined ? State::Free : n.reached ? State::Waiting : State::Far;
        default: break;
    }
    if (n.member) return State::Member;
    if (!n.reached) return State::Far;
    return n.joined || n.met ? State::Free : State::Waiting; // whoever left can come back
}

inline bool can_join(const Map &m, int node) { return is_player(m.nodes[size_t(node)]) && state_of(m, node) == State::Free; }
inline bool can_open(const Map &m, int node) { return m.nodes[size_t(node)].what == Node::Chest && state_of(m, node) == State::Free; }

// How many who never joined can now.
inline int free_players(const Map &m) {
    int count = 0;
    for (int i = 0; i < int(m.nodes.size()); i++) count += !m.nodes[size_t(i)].joined && can_join(m, i);
    return count;
}

struct Result {
    int sound = 0; // the game's number
    bool leave = false, recruit = false, open = false; // open: the chest
};

inline Result choose(Page &p, int node) {
    p.note = RelationsView::Note::None;
    if (node < 0 || node == p.node) return {};
    p.node = node;
    return {list::kSoundMove};
}

// Whether the near view around `chosen` can show a node, from 4:3 to 21:9: at most half of what it shows is 234 x 183 of
// the map, and it stops at the map's sides.
inline bool near_view(const Node &chosen, const Node &n) {
    const int x = std::clamp<int>(chosen.x, 234, kRelationsWide - 234), y = std::clamp<int>(chosen.y, 183, kRelationsHigh - 183);
    return std::abs(n.x - x) < 250 && std::abs(n.y - y) < 200;
}

// The nearest node that way: straight ahead first.
inline int toward(const Map &m, int from, int dx, int dy) {
    int best = -1, least = 0;
    for (int i = 0; i < int(m.nodes.size()); i++) {
        const int x = m.nodes[size_t(i)].x - m.nodes[size_t(from)].x, y = m.nodes[size_t(i)].y - m.nodes[size_t(from)].y;
        const int ahead = x * dx + y * dy, aside = std::abs(dx ? y : x);
        if (ahead <= 0 || aside > 2 * ahead) continue;
        const int length = ahead + 2 * aside;
        if (best < 0 || length < least) best = i, least = length;
    }
    return best;
}

// The next one who can join, in the map's order and around; those who never did come first.
inline Result jump(const Map &m, Page &p, int way) {
    const int count = int(m.nodes.size());
    const bool fresh = free_players(m) > 0;
    for (int i = 1; i <= count; i++) {
        const int node = ((p.node + way * i) % count + count) % count;
        if (can_join(m, node) && !(fresh && m.nodes[size_t(node)].joined)) return choose(p, node);
    }
    return {list::kSoundNo};
}

inline Result ask(const Map &m, Page &p) {
    using Note = RelationsView::Note;
    const Node &n = m.nodes[size_t(p.node)];
    p.note = Note::None;
    if (can_open(m, p.node)) return {.open = true};
    if (!can_join(m, p.node)) return {list::kSoundNo};
    if (m.coming && m.coming == (n.uid & 0xFFF)) p.note = Note::Coming;
    else if (m.friendship < n.cost) p.note = Note::Friendship;
    if (p.note != Note::None) return {list::kSoundNo};
    p.asking = p.yes = true;
    return {list::kSoundOk};
}

// The sound of a "yes" is the game's own, with what it does then.
inline Result answer(Page &p, bool yes) {
    p.asking = false;
    if (!yes) return {list::kSoundBack};
    return {.leave = true, .recruit = true};
}

inline Result zoom(Page &p, bool whole) {
    if (p.whole == whole) return {};
    p.whole = whole;
    return {list::kSoundMove};
}

inline Result press(const Map &m, Page &p, uint16_t pressed, uint16_t repeated) {
    if (p.asking) {
        if (pressed & kB) return answer(p, false);
        if (pressed & kA) return answer(p, p.yes);
        if (!(repeated & (kLeft | kRight))) return {};
        const bool yes = (repeated & kLeft) != 0;
        return {std::exchange(p.yes, yes) == yes ? 0 : int(list::kSoundMove)};
    }
    if (pressed & kB) return {list::kSoundBack, true};
    if (pressed & kA) return ask(m, p);
    if (pressed & kX) return zoom(p, !p.whole);
    if (repeated & (kL | kR)) return jump(m, p, repeated & kR ? 1 : -1);
    if (repeated & (kLeft | kRight)) return choose(p, toward(m, p.node, repeated & kRight ? 1 : -1, 0));
    if (repeated & (kUp | kDown)) return choose(p, toward(m, p.node, 0, repeated & kDown ? 1 : -1));
    return {};
}

inline Result click(const Map &m, Page &p, int area) {
    if (p.asking) {
        if (area == kRelationsYes) return answer(p, true);
        return area == kRelationsNo || area == kRelationsBack ? answer(p, false) : Result{};
    }
    switch (area) {
        case kRelationsBack: return {list::kSoundBack, true};
        case kRelationsAsk: return ask(m, p);
        case kRelationsZoom: return zoom(p, !p.whole);
        case kRelationsBefore: return jump(m, p, -1);
        case kRelationsAfter: return jump(m, p, 1);
        case kRelationsWhole: return zoom(p, true);
        case kRelationsPart: return zoom(p, false);
        default: break;
    }
    const int node = area - kRelationsNode;
    return node >= 0 && node < int(m.nodes.size()) ? choose(p, node) : Result{};
}

} // namespace game::relations
