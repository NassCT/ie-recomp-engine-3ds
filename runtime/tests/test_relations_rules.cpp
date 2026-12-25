// The rules of the relations' page (game/relations_rules.h): who can join, where the arrows go, the question and the
// chests, on a made-up map.
#include <cstdio>

#include "game/relations_rules.h"

using namespace game;
using namespace game::relations;

int g_failed = 0;
#define CHECK(x) ((x) ? void() : void((std::printf("line %d: %s\n", __LINE__, #x), g_failed++)))

int main() {
    // Start - joined - (free, waiting) ; a gate; a chest; one along the edge; one nothing leads to.
    Map m;
    m.friendship = 100;
    const auto add = [&](Node::What what, int x, int y, int uid, bool joined, bool member, bool met, bool reached, int cost = 65) {
        Node n;
        n.what = what, n.x = uint16_t(x), n.y = uint16_t(y), n.uid = uint16_t(uid), n.cost = uint16_t(cost);
        n.joined = joined, n.member = member, n.met = met, n.reached = reached;
        m.nodes.push_back(n);
        return int(m.nodes.size()) - 1;
    };
    const int start = add(Node::Start, 100, 60, 1, false, true, true, true), in = add(Node::Player, 100, 120, 10, true, true, false, true);
    const int free = add(Node::Player, 140, 120, 11, false, false, true, true), waiting = add(Node::Player, 100, 160, 12, false, false, false, true);
    const int left = add(Node::Player, 60, 120, 13, true, false, true, true), locked = add(Node::Player, 200, 120, 14, false, false, true, false);
    const int gate = add(Node::Gate, 160, 90, 0, false, false, false, true), chest = add(Node::Chest, 160, 160, 0, false, false, true, false);
    const int edge = add(Node::OtherEdge, 8, 120, 15, false, false, true, false), dear = add(Node::Player, 100, 200, 16, false, false, true, true, 190);

    CHECK(state_of(m, start) == State::Member && state_of(m, in) == State::Member && state_of(m, free) == State::Free);
    CHECK(state_of(m, waiting) == State::Waiting && state_of(m, left) == State::Free && state_of(m, locked) == State::Far && state_of(m, edge) == State::Far);
    CHECK(state_of(m, gate) == State::Waiting && state_of(m, chest) == State::Free);
    CHECK(can_join(m, free) && can_join(m, left) && !can_join(m, chest) && !can_join(m, gate) && can_open(m, chest));
    CHECK(free_players(m) == 2); // not the one who left
    { // the arrows go to the nearest that way
        Page p;
        p.node = in;
        CHECK(press(m, p, 0, kUp).sound == list::kSoundMove && p.node == start);
        CHECK(!press(m, p, 0, kUp).sound && p.node == start);
        p.node = in, press(m, p, 0, kRight);
        CHECK(p.node == free);
        p.node = in, press(m, p, 0, kDown);
        CHECK(p.node == waiting);
        p.node = left, press(m, p, 0, kLeft);
        CHECK(p.node == edge);
    }
    { // L and R: only those who never joined, while there are
        Page p;
        press(m, p, 0, kR);
        CHECK(p.node == free);
        press(m, p, 0, kR);
        CHECK(p.node == dear);
        press(m, p, 0, kR);
        CHECK(p.node == free);
        press(m, p, 0, kL);
        CHECK(p.node == dear);
    }
    { // the question, and what refuses it
        Page p;
        p.node = free;
        CHECK(press(m, p, kA, 0).sound == list::kSoundOk && p.asking && p.yes);
        CHECK(press(m, p, 0, kRight).sound == list::kSoundMove && !p.yes);
        Result r = press(m, p, kA, 0);
        CHECK(!r.recruit && !r.leave && !p.asking);
        press(m, p, kA, 0), r = press(m, p, kA, 0);
        CHECK(r.recruit && r.leave);
        p = {}, p.node = dear;
        CHECK(press(m, p, kA, 0).sound == list::kSoundNo && p.note == RelationsView::Note::Friendship && !p.asking);
        p.node = locked;
        CHECK(press(m, p, kA, 0).sound == list::kSoundNo && !p.asking);
        m.coming = 11, p = {}, p.node = free;
        CHECK(press(m, p, kA, 0).sound == list::kSoundNo && p.note == RelationsView::Note::Coming);
        m.coming = 0;
    }
    { // the chest opens without a question, once
        Page p;
        p.node = chest;
        CHECK(press(m, p, kA, 0).open && !p.asking);
        m.nodes[size_t(chest)].joined = true;
        CHECK(state_of(m, chest) == State::Member && !press(m, p, kA, 0).open);
    }
    { // the mouse
        Page p;
        CHECK(click(m, p, kRelationsNode + locked).sound == list::kSoundMove && p.node == locked);
        CHECK(!click(m, p, kRelationsNode + 99).sound && p.node == locked);
        CHECK(click(m, p, kRelationsZoom).sound == list::kSoundMove && p.whole && !click(m, p, kRelationsWhole).sound);
        click(m, p, kRelationsPart);
        CHECK(!p.whole);
        CHECK(click(m, p, kRelationsBack).leave);
        p.node = free, click(m, p, kRelationsAsk);
        CHECK(p.asking && !click(m, p, kRelationsNode + in).sound && !click(m, p, kRelationsNo).leave && !p.asking);
        click(m, p, kRelationsAsk);
        CHECK(click(m, p, kRelationsYes).recruit);
    }
    if (g_failed) return 1;
    std::printf("relations rules: ok\n");
    return 0;
}
