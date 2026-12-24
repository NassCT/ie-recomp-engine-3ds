// The friendly matches as one page (game/friendly_view.h), in the look of theme.h: the whole board of the teams, then the
// chosen match and who plays it. The same page as in the DS games' engine.
// Included by pause_menu.cpp only, after tournament_page.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

// Where the squares are, at the size the closest of them allow.
class FriendlyBoard {
public:
    FriendlyBoard(const KitFrame &f, const FriendlyView &v, float top, float bottom) : v_(v), fit_(f.fit), name(30 * f.fit) {
        int right = 0, low = 0, step = 1 << 16, rows = 1;
        std::vector<int> heights;
        each([&](size_t, const friendly::Square &a) {
            left_ = std::min(left_, a.x), right = std::max(right, a.x), high_ = std::min(high_, a.y), low = std::max(low, a.y);
            heights.push_back(a.y);
            each([&](size_t, const friendly::Square &b) {
                if (std::abs(b.y - a.y) < 20 && b.x > a.x) step = std::min(step, b.x - a.x);
            });
        });
        if (right <= left_ || low <= high_ || step == 1 << 16) return;
        std::sort(heights.begin(), heights.end());
        for (size_t i = 1; i < heights.size(); i++) rows += heights[i] - heights[i - 1] > 20;
        across_ = float(right - left_), down_ = float(low - high_);
        const float wide = f.cw - 40 * fit_, tall = bottom - top - name;
        side = 104 * fit_;
        while (side > 40 * fit_ && !fits(wide - side, tall - side)) side -= 2 * fit_;
        wide_ = wide - side, tall_ = std::min(tall - side, side * float(rows - 1) * 2.4f);
        x_ = f.x0 + 20 * fit_ + side / 2, y_ = top + (tall - side - tall_) / 2 + side / 2;
        room = std::min(wide_ * float(step) / across_ - 8 * fit_, side * 1.9f);
        ready = true;
    }
    template <class F> void each(F &&f) const {
        for (size_t i = 0; i < v_.places.size(); i++)
            if (v_.places[i].kind != friendly::Kind::None) f(i, v_.places[i]);
    }
    ImVec2 center(const friendly::Square &s) const {
        return ImVec2(x_ + wide_ * float(s.x - left_) / across_, y_ + tall_ * float(s.y - high_) / down_);
    }

private:
    bool fits(float wide, float tall) const {
        bool all = true;
        each([&](size_t i, const friendly::Square &a) {
            each([&](size_t j, const friendly::Square &b) {
                if (j >= i) return;
                const float x = wide * float(std::abs(a.x - b.x)) / across_, y = tall * float(std::abs(a.y - b.y)) / down_;
                all &= x >= side * 1.2f || y >= side + name;
            });
        });
        return all;
    }
    const FriendlyView &v_;
    const float fit_;
    int left_ = 1 << 16, high_ = 1 << 16;
    float across_ = 1, down_ = 1, wide_ = 0, tall_ = 0, x_ = 0, y_ = 0;

public:
    const float name; // the height of a name, under its square
    float side = 0, room = 0; // of a square; the width of its name
    bool ready = false;
};

void friendly_picture(ImDrawList *dl, SDL_Renderer *renderer, friendly::Kind kind, const FriendlySquare &s, ImVec2 lo, ImVec2 hi, float light) {
    const ImVec2 mid((lo.x + hi.x) / 2, (lo.y + hi.y) / 2);
    const float size = hi.x - lo.x;
    theme_plate(dl, lo, hi, light < 1 ? Plate::Off : Plate::Normal);
    if (kind == friendly::Kind::Chest) draw_icon(dl, "trophy", mid, size * 0.5f, s.taken ? kTheme.same : faded(kTheme.accent, light), kTheme.plate_bottom, 0);
    else page_emblem(dl, renderer, s.emblem, mid, size * 0.86f, light);
}

void friendly_rank(ImDrawList *dl, int rank, ImVec2 c, float half) {
    const char *const ranks[4] = {"", "B", "A", "S"};
    if (rank < 1 || rank > 3) return;
    const float out = half + U(2);
    dl->AddRectFilled(ImVec2(c.x - out, c.y - out), ImVec2(c.x + out, c.y + out), kTheme.ground, U(8));
    dl->AddRectFilled(ImVec2(c.x - half, c.y - half), ImVec2(c.x + half, c.y + half), rank == 3 ? kTheme.on : kTheme.more_ground, U(6));
    kit_text(dl, g_st.fonts.heavy, 19, c.x - half, c.y, rank == 3 ? kTheme.on_ink : IM_COL32_WHITE, ranks[rank], 2 * half, 0.5f);
}

void friendly_squares(const KitFrame &f, SDL_Renderer *renderer, const FriendlyView &v, float top, float bottom, bool free) {
    using friendly::Kind;
    ImDrawList *const dl = f.dl;
    const FriendlyBoard board(f, v, top, bottom);
    if (!board.ready) return;
    for (const bool lit : {false, true}) { // the open ways over the others
        board.each([&](size_t i, const friendly::Square &s) {
            for (const int to : s.links)
                if (to > int(i) && (v.squares[i].open && v.squares[size_t(to)].open) == lit)
                    dl->AddLine(board.center(s), board.center(v.places[size_t(to)]), lit ? kTheme.level : kTheme.same, 7 * f.fit);
        });
    }
    board.each([&](size_t i, const friendly::Square &place) {
        const FriendlySquare &s = v.squares[i];
        const bool here = int(i) == v.square, start = place.kind == Kind::Start;
        const ImVec2 c = board.center(place);
        const float half = board.side / 2, w = start ? half * 1.15f : half, h = start ? half * 0.55f : half, round = U(kTheme.round_line);
        const ImVec2 lo(std::floor(c.x - w), std::floor(c.y - h)), hi(lo.x + 2 * w, lo.y + 2 * h);
        const bool hover = free && !start && kit_zone(lo, hi, kFriendlySquare + int(i));
        if (start) {
            theme_plate(dl, lo, hi, Plate::Normal);
            kit_text(dl, g_st.fonts.heavy, 20, lo.x + U(6), c.y, here ? kTheme.accent : kTheme.title, ui::L("Kick-off"), 2 * w - U(12), 0.5f);
        } else {
            friendly_picture(dl, renderer, place.kind, s, lo, hi, s.open ? 1.0f : 0.3f);
            if (!s.open && place.kind != Kind::Chest) draw_icon(dl, "lock", c, board.side * 0.3f, kTheme.soft, kTheme.plate_bottom, 0);
            const char *const word = place.kind == Kind::Chest ? ui::L("Reward") : s.known ? s.name.c_str() : "";
            const float natural = text_size(g_st.fonts.heavy, 17, word).x, cy = hi.y + board.name * 0.55f, under = std::min(natural, board.room) / 2 + U(5);
            // A way goes down through some names.
            if (*word) dl->AddRectFilled(ImVec2(c.x - under, cy - U(11)), ImVec2(c.x + under, cy + U(11)), kTheme.ground, U(6));
            kit_text(dl, g_st.fonts.heavy, natural > 2 * board.room ? 34 * board.room / natural : 17, c.x - board.room / 2, cy,
                     here ? kTheme.accent : s.open ? kTheme.title : kTheme.off_ink, word, board.room, 0.5f);
        }
        if (here || hover)
            outline_slanted(dl, ImVec2(lo.x - 2, lo.y - 2), ImVec2(hi.x + 2, hi.y + 2), kTheme.lean, here ? kTheme.on : kTheme.edge, U(3), -1, round);
        friendly_rank(dl, s.rank, ImVec2(hi.x - U(5), hi.y - U(5)), std::min(U(15), board.side * 0.2f));
    });
}

// Ours and the two consoles, over the three teams of the multiplayer.
void friendly_ways(const KitFrame &f, const FriendlyView &v, ImVec2 lo, ImVec2 hi, bool free) {
    using namespace friendly;
    const float gap = 8 * f.fit, high = (hi.y - lo.y - gap) / 2, all = hi.x - lo.x;
    for (int i = 0; i < kWays; i++) {
        const bool upper = i == 0 || i == kTogether, chosen = i == v.way || (v.with && i == kTogether), off = v.with && i == 0;
        const float w = upper ? (all - gap) / 2 : (all - gap * (kMultiTeams - 1)) / kMultiTeams;
        const ImVec2 a(lo.x + (w + gap) * float(i == kTogether ? 1 : i ? i - 1 : 0), lo.y + (upper ? 0 : high + gap)), b(a.x + w, a.y + high);
        const bool hover = !off && free && kit_zone(a, b, kFriendlyWay + i);
        theme_plate(f.dl, a, b, chosen ? Plate::Chosen : off ? Plate::Off : hover ? Plate::Hover : Plate::Normal);
        const char *const note = i == kTogether ? ui::L("Two consoles") : "";
        const float cy = (a.y + b.y) / 2, aside = *note ? std::min(text_size(g_st.fonts.label, 15, note).x, w * 0.4f) : 0;
        if (*note) kit_text(f.dl, g_st.fonts.label, 15, b.x - U(14) - aside, cy, chosen ? kTheme.on_ink : kTheme.off_ink, note, aside);
        char team[64];
        std::snprintf(team, sizeof team, ui::L("Multiplayer team %d"), i);
        kit_text(f.dl, g_st.fonts.heavy, upper ? 21.0f : 18.0f, a.x + U(16), cy, chosen ? kTheme.on_ink : off ? kTheme.off_ink : kTheme.title,
                 i == 0 ? ui::L("Play with my team") : i == kTogether ? ui::L("Together") : team, w - U(32) - (aside > 0 ? aside + U(10) : 0));
    }
}

void friendly_chosen(const KitFrame &f, SDL_Renderer *renderer, const FriendlyView &v, ImVec2 lo, ImVec2 hi, bool free) {
    using friendly::Kind;
    ImDrawList *const dl = f.dl;
    const float fit = f.fit, pad = 18 * fit;
    const Kind kind = v.places[size_t(v.square)].kind;
    const FriendlySquare &s = v.squares[size_t(v.square)];
    theme_panel(dl, lo, hi);
    if (kind == Kind::Start || kind == Kind::None)
        return void(kit_text(dl, g_st.fonts.heavy, 26, lo.x + pad, (lo.y + hi.y) / 2, kTheme.title, ui::L("Choose a team"), hi.x - lo.x - 2 * pad, 0.5f));
    const bool chest = kind == Kind::Chest, ways = kind == Kind::Match || v.alone;
    const float box = hi.y - lo.y - 2 * pad, x = lo.x + pad + box + 22 * fit, split = lo.x + f.cw * 0.46f, w = (ways ? split - 22 * fit : hi.x - pad) - x;
    friendly_picture(dl, renderer, kind, s, ImVec2(lo.x + pad, lo.y + pad), ImVec2(lo.x + pad + box, lo.y + pad + box), 1);
    kit_text(dl, g_st.fonts.heavy, 30, x, lo.y + 32 * fit, kTheme.title, chest ? ui::L("Reward") : s.known ? s.name.c_str() : "?????", w);
    if (chest) {
        kit_text(dl, g_st.fonts.heavy, 18, x, lo.y + 72 * fit, kTheme.accent, s.ranks ? ui::L("An S everywhere") : ui::L("Every match won"), w);
        kit_text(dl, g_st.fonts.text, 22, x, lo.y + 106 * fit, kTheme.ink, s.taken ? s.prize.c_str() : "?????", w);
        return;
    }
    const float cy = lo.y + 66 * fit, after = x + kit_text(dl, g_st.fonts.text, 19, x, cy, kTheme.soft, ui::L("Wins"), w * 0.6f) + U(10);
    kit_text(dl, g_st.fonts.heavy, 20, after, cy, kTheme.title, std::to_string(s.wins).c_str(), x + w - after);
    kit_text(dl, g_st.fonts.heavy, 17, x, lo.y + 98 * fit, kTheme.accent, ui::L("To win"), w);
    float css = 18;
    while (css > 12 && text_size(g_st.fonts.text, css, v.condition.c_str(), w).y > 52 * fit) css -= 1;
    text_at(dl, g_st.fonts.text, css, ImVec2(x, lo.y + 109 * fit), kTheme.ink, v.condition.c_str(), w);
    if (ways) friendly_ways(f, v, ImVec2(split, lo.y + pad), ImVec2(hi.x - pad, hi.y - pad), free && (s.open || v.alone));
}

int draw_friendly_page(SDL_Renderer *renderer, const FriendlyView &v, const PageMouse &mouse, float width, float height) {
    using friendly::Kind;
    KitFrame f(width, height, mouse);
    const float fit = f.fit, x = page_title(f, ui::L("Friendly matches"));
    if (!v.ready || size_t(v.square) >= v.squares.size()) return f.end(v.dark);
    const Kind kind = v.places[size_t(v.square)].kind;
    const char *const says = kind == Kind::Away && !v.alone ? ui::L("These matches are played in town: here are their results") : ui::L("Win a match to open the next one");
    kit_text(f.dl, g_st.fonts.label, 20, x, 50 * fit, kTheme.soft, says, f.x1 - x);

    const bool free = v.word == FriendlyWord::None; // else the page waits behind what is said over it
    const float low = f.H - 66 * fit, high = low - 168 * fit, top = 92 * fit, bottom = high - 14 * fit;
    friendly_squares(f, renderer, v, top, bottom, free && !v.alone && !v.with);
    friendly_chosen(f, renderer, v, ImVec2(f.x0, high), ImVec2(f.x1, low), free);

    if (free) {
        f.action(C_B, v.way < 0 || v.alone ? ui::L("Leave") : ui::L("Back"), kFriendlyBack, true);
        const FriendlySquare &s = v.squares[size_t(v.square)];
        if (v.way >= 0) f.action(C_A, ui::L("Play"), kFriendlyWay + v.way, true);
        else if (s.open && kind == Kind::Match) f.action(C_A, ui::L("Choose"), kFriendlySquare + v.square, true);
        else if (s.open && kind == Kind::Chest && !s.taken) f.action(C_A, ui::L("Open"), kFriendlySquare + v.square, true);
        return f.end(v.dark);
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
    if (v.word != FriendlyWord::Save) answers = {.ok = kFriendlyOk, .ready = !v.wait};
    f.dl->AddRectFilled(ImVec2(0, 0), ImVec2(f.W, f.H), faded(kTheme.ground, 0.5f));
    kit_question(f.dl, text, v.yes, answers, ImVec2(f.W / 2, (top + bottom) / 2), f.cw * 0.6f);
    return f.end(v.dark);
}

} // namespace
} // namespace frontend::pause_menu
