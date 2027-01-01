// The boards of friendly matches in the looks of themes.h (game/friendly_view.h): the whole board of a person, then the
// chosen match under it with what it asks and who plays it. Included by pause_menu.cpp only, after themed_lineup.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

// Where the squares are on the sheet, at the size the closest of them allow.
class FriendlySheet {
public:
    static constexpr float kName = 44; // under a square, in two lines
    FriendlySheet(const FriendlyView &v, float x, float y, float w, float h) : v_(v) {
        int right = 0, low = 0, step = 1 << 16;
        each([&](size_t, const friendly::Square &a) {
            left_ = std::min(left_, a.x), right = std::max(right, a.x), high_ = std::min(high_, a.y), low = std::max(low, a.y);
            each([&](size_t, const friendly::Square &b) {
                if (std::abs(b.y - a.y) < 20 && b.x > a.x) step = std::min(step, b.x - a.x);
            });
        });
        if (right <= left_ || low <= high_ || step == 1 << 16) return;
        across_ = float(right - left_), down_ = float(low - high_);
        side = 84;
        while (side > 36 && !fits(w - 1.5f * side, h - side - kName)) side -= 2;
        x_ = x + side * 0.75f, wide_ = w - 1.5f * side, y_ = y + side / 2, tall_ = h - side - kName;
        room = std::min(wide_ * float(step) / across_ - 10, side * 1.9f);
        ready = true;
    }
    template <class F> void each(F &&f) const {
        for (size_t i = 0; i < v_.places.size(); i++)
            if (v_.places[i].kind != friendly::Kind::None) f(i, v_.places[i]);
    }
    ImVec2 center(const friendly::Square &s) const { return ImVec2(x_ + wide_ * float(s.x - left_) / across_, y_ + tall_ * float(s.y - high_) / down_); }

    float side = 0, room = 0; // of a square; the width of its name
    bool ready = false;

private:
    bool fits(float wide, float tall) const {
        bool all = true;
        each([&](size_t i, const friendly::Square &a) {
            each([&](size_t j, const friendly::Square &b) {
                if (j >= i) return;
                const float dx = wide * float(std::abs(a.x - b.x)) / across_, dy = tall * float(std::abs(a.y - b.y)) / down_;
                all &= dx >= side * 1.3f || dy >= side + kName;
            });
        });
        return all;
    }
    const FriendlyView &v_;
    int left_ = 1 << 16, high_ = 1 << 16;
    float across_ = 1, down_ = 1, x_ = 0, y_ = 0, wide_ = 0, tall_ = 0;
};

void sheet_friendly_picture(const Sheet &b, SDL_Renderer *renderer, friendly::Kind kind, const FriendlySquare &s, float x, float y, float side, bool open) {
    const float round = b.orange ? 0 : 9, cx = x + side / 2, cy = y + side / 2;
    const ImU32 ground = b.orange ? open ? kEmberFace : kEmber : open ? b.look.card_lit : b.look.tile;
    b.box(x, y, side, side, ground, round), b.frame(x, y, side, side, 2, b.orange ? kEmberLine : b.look.line, round);
    if (kind == friendly::Kind::Chest) b.mark("trophy", cx, cy, side * 0.56f, !open ? b.look.off : s.taken ? b.look.soft : b.look.gold, ground);
    else if (s.emblem.picture) page_emblem(b.dl, renderer, s.emblem, b.at(cx, cy), side * 0.86f * b.s, open ? 1.0f : 0.3f);
    if (!open && kind != friendly::Kind::Chest) b.mark("lock", cx, cy, side * 0.36f, b.look.soft, ground);
}

// The best result there: B, A or S.
void sheet_friendly_rank(const Sheet &b, int rank, float cx, float cy, float side) {
    const char *const ranks[4] = {"", "B", "A", "S"};
    if (rank < 1 || rank > 3) return;
    b.box(cx - side / 2 - 2, cy - side / 2 - 2, side + 4, side + 4, b.orange ? kEmberDeep : b.look.border, 7);
    b.box(cx - side / 2, cy - side / 2, side, side, rank == 3 ? kSun : rgba(28, 142, 68), 5);
    b.say(cx - side / 2, cy, 19, rank == 3 ? kNight : IM_COL32_WHITE, ranks[rank], side, 0.5f, Say::Bold);
}

void sheet_friendly_board(const Sheet &b, SDL_Renderer *renderer, const FriendlyView &v, float x, float y, float w, float h, bool free) {
    using friendly::Kind;
    const FriendlySheet board(v, x, y, w, h);
    if (!board.ready) return;
    const ImU32 idle = b.orange ? kEmberLine : faded(b.look.soft, 0.45f), title = b.orange ? IM_COL32_WHITE : b.look.title, page = b.orange ? kEmberDeep : b.look.border;
    for (const bool lit : {false, true}) // the open ways over the others
        board.each([&](size_t i, const friendly::Square &s) {
            for (const int to : s.links) {
                if (to <= int(i) || (v.squares[i].open && v.squares[size_t(to)].open) != lit) continue;
                const ImVec2 from = board.center(s), there = board.center(v.places[size_t(to)]);
                b.dl->AddLine(b.at(from.x, from.y), b.at(there.x, there.y), lit ? sheet_heading(b) : idle, (lit ? 6.0f : 4.0f) * b.s);
            }
        });
    board.each([&](size_t i, const friendly::Square &place) {
        const FriendlySquare &s = v.squares[i];
        const bool here = int(i) == v.square, start = place.kind == Kind::Start;
        const ImVec2 c = board.center(place);
        const float sw = start ? board.side * 1.3f : board.side, sh = start ? board.side * 0.5f : board.side, lx = c.x - sw / 2, ly = c.y - sh / 2, round = b.orange ? 0 : 9;
        const bool hover = free && !start && b.zone(lx, ly, sw, sh, kFriendlySquare + int(i));
        if (start) {
            b.box(lx, ly, sw, sh, b.orange ? kEmberFace : b.look.accent, round);
            b.say(lx + 6, c.y, 20, b.orange ? IM_COL32_WHITE : b.look.on_ink, ui::L("Kick-off"), sw - 12, 0.5f, Say::Bold);
        } else {
            sheet_friendly_picture(b, renderer, place.kind, s, lx, ly, board.side, s.open);
            const std::string word = place.kind == Kind::Chest ? ui::L("Reward") : s.known ? s.name : "?";
            const Sheet::Broken name = b.broken(17, 18, word, board.room, 2, Say::Bold);
            const float middle = ly + sh + FriendlySheet::kName / 2 + 1, tall = float(name.count) * name.step;
            const float wide = std::min(board.room, b.wide(name.css, name.text.c_str(), Say::Bold)) + 8;
            b.box(c.x - wide / 2, middle - tall / 2 - 1, wide, tall + 2, page, 4); // a way goes down behind it
            b.broken_at(c.x - board.room / 2, middle - (float(name.count) - 1) * name.step / 2, here ? sheet_heading(b) : s.open ? title : b.look.off, name, board.room, 0.5f, Say::Bold);
        }
        if (here || hover) b.frame(lx - 4, ly - 4, sw + 8, sh + 8, 4, here ? b.look.chosen_edge : faded(b.look.chosen_edge, 0.5f), round + 3);
        sheet_friendly_rank(b, s.rank, lx + sw - 4, ly + 4, std::min(28.0f, board.side * 0.4f));
    });
}

// Ours and the two consoles, over the three teams for playing with others.
void sheet_friendly_ways(const Sheet &b, const FriendlyView &v, float x, float y, float w, float h, bool free) {
    using namespace friendly;
    constexpr float gap = 8;
    const float high = (h - gap) / 2;
    for (int i = 0; i < kWays; i++) {
        const bool upper = i == 0 || i == kTogether, chosen = i == v.way || (v.with && i == kTogether), on = !(v.with && i == 0);
        const float each = upper ? (w - gap) / 2 : (w - gap * (kMultiTeams - 1)) / kMultiTeams;
        const float bx = x + (each + gap) * float(i == kTogether ? 1 : i ? i - 1 : 0), by = y + (upper ? 0 : high + gap), cy = by + high / 2 - (b.orange ? 2 : 0);
        const bool hover = on && free && b.zone(bx, by, each, high, kFriendlyWay + i);
        b.row(bx, by, each, high, chosen, on, hover, true);
        const ImU32 ink = b.row_ink(chosen, on);
        char team[64];
        std::snprintf(team, sizeof team, ui::L("Multiplayer team %d"), i);
        const char *const words = i == 0 ? ui::L("Play with my team") : i == kTogether ? ui::L("Together") : team;
        const float up = i == kTogether ? 11 : 0;
        if (!upper && b.wide(19, words, Say::Bold) * 0.75f > each - 28) b.lines(bx + 14, cy, 17, 19, ink, words, each - 28, 2, 0.5f, Say::Bold); // Polish
        else b.say(bx + 14, cy - up, upper ? 21.0f : 19.0f, ink, words, each - 28, 0.5f, Say::Bold);
        if (up > 0) b.say(bx + 14, cy + 13, 18, ink, ui::L("Two consoles"), each - 28, 0.5f);
    }
}

void sheet_friendly_chosen(const Sheet &b, SDL_Renderer *renderer, const FriendlyView &v, float x, float y, float w, float h, bool free) {
    using friendly::Kind;
    constexpr float pad = 14;
    const Kind kind = v.places[size_t(v.square)].kind;
    const FriendlySquare &s = v.squares[size_t(v.square)];
    const ImU32 title = b.orange ? IM_COL32_WHITE : b.look.title, quiet = b.orange ? kEmberSoft : b.look.soft, ink = b.orange ? IM_COL32_WHITE : b.look.ink;
    b.card(x, y, w, h, 10);
    if (kind == Kind::Start || kind == Kind::None) return void(b.say(x + pad, y + h / 2, 26, title, ui::L("Choose a team"), w - 2 * pad, 0.5f, Say::Bold));
    const bool chest = kind == Kind::Chest, ways = (kind == Kind::Match && s.open) || v.alone;
    const float side = h - 2 * pad, tx = x + pad + side + 22, split = x + w * 0.54f, room = (ways ? split - 20 : x + w - pad) - tx;
    sheet_friendly_picture(b, renderer, kind, s, x + pad, y + pad, side, chest || s.open || v.alone);
    b.say(tx, y + 30, 28, title, chest ? ui::L("Reward") : s.known ? s.name.c_str() : "?????", room, 0, Say::Bold);
    if (chest) {
        b.say(tx, y + 66, 20, sheet_heading(b), s.ranks ? ui::L("An S everywhere") : ui::L("Every match won"), room, 0, Say::Bold);
        b.say(tx, y + 102, 24, ink, s.taken ? s.prize.c_str() : "?????", room, 0, Say::Bold);
        return;
    }
    char text[96];
    std::snprintf(text, sizeof text, "%s: %d", ui::L("Wins"), s.wins);
    b.say(tx, y + 62, 20, quiet, text, room, 0, Say::Bold);
    b.say(tx, y + 92, 19, sheet_heading(b), ui::L("To win"), room, 0, Say::Bold);
    b.lines(tx, y + 128, 20, 23, ink, v.condition, room, 2);
    if (ways) sheet_friendly_ways(b, v, split, y + pad, x + w - pad - split, h - 2 * pad, free);
}

int themed_friendly_page(SDL_Renderer *renderer, const FriendlyView &v, const PageMouse &mouse) {
    using friendly::Kind;
    Sheet b(mouse);
    b.ground(v.title.empty() ? ui::L("Friendly matches") : v.title.c_str(), "trophy");
    if (!v.ready || size_t(v.square) >= v.squares.size()) return b.end(v.dark);
    const Kind kind = v.places[size_t(v.square)].kind;
    sheet_aside(b, kind == Kind::Away && !v.alone ? ui::L("These matches are played in town: here are their results") : ui::L("Win a match to open the next one"), 560);

    constexpr float x = 44, y = 100, w = 1200, under = 474, low = 158;
    const bool free = v.word == FriendlyWord::None; // else the page waits behind what is said over it
    sheet_friendly_board(b, renderer, v, x, y, w, under - 14 - y, free && !v.alone && !v.with);
    sheet_friendly_chosen(b, renderer, v, x, under, w, low, free);

    if (free) {
        const FriendlySquare &s = v.squares[size_t(v.square)];
        b.action(C_B, v.way < 0 || (v.alone && !v.with) ? ui::L("Leave") : ui::L("Back"), kFriendlyBack);
        if (v.way >= 0) b.action(C_A, ui::L("Play"), kFriendlyWay + v.way);
        else if (s.open && kind == Kind::Match) b.action(C_A, ui::L("Choose"), kFriendlySquare + v.square);
        else if (s.open && kind == Kind::Chest && !s.taken) b.action(C_A, ui::L("Open"), kFriendlySquare + v.square);
        return b.end(v.dark);
    }
    std::string text;
    if (v.word == FriendlyWord::Prize) {
        text = std::string(ui::L("You win:")) + " " + v.squares[size_t(v.square)].prize;
    } else if (v.word == FriendlyWord::Save) {
        text = ui::L("The game will be saved. Go on?");
    } else {
        const char *const why[4] = {ui::L("Your team does not meet the condition of this match."), ui::L("There is nobody in the multiplayer team."),
                                    ui::L("The multiplayer team has no emblem yet."), ui::L("You need eleven players.")};
        text = why[int(v.why)];
    }
    KitAnswers answers{.yes = kFriendlyYes, .no = kFriendlyNo};
    if (v.word != FriendlyWord::Save) answers = {.ok = kFriendlyOk};
    b.question(text, 640, v.yes, answers);
    return b.end(v.dark);
}

} // namespace
} // namespace frontend::pause_menu
