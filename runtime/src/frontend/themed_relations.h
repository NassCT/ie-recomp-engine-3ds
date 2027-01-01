// The map of who can join the club in the looks of themes.h, over the same view and with the same areas as
// relations_page.h, whose map it draws: the map, and the chosen player beside it with what it takes. Included by
// pause_menu.cpp only, after themed_index.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

RelationsInks sheet_relations(const Sheet &b) {
    if (b.orange) return {kEmberList, kEmberFace, kDsChosen, kEmberLine, rgba(140, 247, 107), kPale, rgba(255, 214, 178), kEmberSoft, rgba(168, 124, 100), rgba(96, 44, 22), rgba(255, 255, 255, 0.2f)};
    const SheetLook &l = b.look;
    return {l.border, l.tile, l.accent, l.line, l.more, l.fp, l.accent, l.soft, l.off, l.line, rgba(255, 255, 255, 0.2f)};
}

// The chosen player, and what it takes for them to join; or the gate, or the chest.
void sheet_joining(const Sheet &b, SDL_Renderer *renderer, const RelationsView &v, float x, float y, float w, float h) {
    using enum RelationsNode::State;
    using enum RelationsNode::Kind;
    b.card(x, y, w, h, 12);
    const RelationsNode &here = v.nodes[size_t(v.node)];
    const TeamView &s = v.sheet;
    const ImU32 ink = b.orange ? IM_COL32_WHITE : b.look.ink, strong = b.orange ? IM_COL32_WHITE : b.look.title, quiet = b.orange ? kEmberSoft : b.look.soft;
    const float in = x + 16, room = w - 32, bottom = y + h - (v.can ? 118 : 14);
    char text[160];
    const std::string said = on_one_line(relations_says(v));
    const ImU32 colour = !v.got.empty() || here.state == Free ? b.look.more : here.state == Waiting ? b.look.fp : quiet;
    float at = y + 18;
    if (v.known) {
        sheet_head(b, renderer, s.chosen, x, y, w, 92);
        std::snprintf(text, sizeof text, "%s %d   %s %d", ui::L("FP"), s.fp_max, ui::L("TP"), s.tp_max);
        b.say(in, y + 110, 20, ink, text, room, 0.5f, Say::Bold);

        // The seven stats under their icons, then the techniques.
        const float cell = (room + 4) / 7, top = y + 128;
        for (int i = 0; i < 7; i++) {
            const float cx = in + cell * float(i);
            sheet_band(b, cx, top, cell - 4, 52, 5);
            b.mark(kTeamStatIcons[i], cx + (cell - 4) / 2, top + 16, 19, sheet_heading(b), b.orange ? kEmberDeep : b.look.tile);
            std::snprintf(text, sizeof text, "%d", s.stats[i]);
            b.say(cx, top + 38, 20, strong, text, cell - 4, 0.5f, Say::Bold);
        }
        at = top + 62;
        const int rows = int(s.techniques.size()) + (s.unknown > 0);
        const float step = std::clamp((bottom - at - 56) / float(std::max(rows, 1)), 26.0f, 34.0f), high = step - 4; // two lines of words stay under them
        for (const TeamTechnique &t : s.techniques) {
            sheet_band(b, in, at, room, high, 5);
            const float name = sheet_marks(b, t, in + 4, at + high / 2, 22, false, false), end = sheet_cost(b, t, in + room - 8, at + high / 2, b.look.tp, b.look.tp);
            sheet_technique(b, t, 1, name, at + high / 2, end, ink, quiet);
            at += step;
        }
        if (s.unknown) {
            sheet_band(b, in, at, room, high, 5);
            std::snprintf(text, sizeof text, "%s: %d", ui::L("To learn"), s.unknown);
            b.say(in + 12, at + high / 2, 19, b.look.off, text, room - 24, 0, Say::Bold);
            at += step;
        }
        at += 6;
        const float need = b.broken(20, 25, said, room, 4, Say::Bold).count * 25.0f;
        const Sheet::Broken who = b.broken(18, 22, on_one_line(s.profile), room, 4, Say::Plain);
        if (!s.profile.empty() && at + who.step * float(who.count) + 6 + need <= bottom) at = b.text(in, at, 18, 22, quiet, on_one_line(s.profile), room, 4) + 6;
    } else {
        const char *const title = here.kind == Chest                       ? ui::L("Chest")
                                  : here.kind == Gate                      ? here.state == Free ? ui::L("The way is open") : ui::L("The way is closed")
                                  : here.who.uid && !here.who.name.empty() ? here.who.name.c_str()
                                                                           : ui::L("Unknown player");
        at = b.text(in, at, 27, 32, strong, title, room, 2, Say::Bold) + 12;
    }
    b.text(in, at, 20, 25, colour, said, room, std::max(1, int((bottom - at) / 25)), Say::Bold);
    if (!v.can) return;

    const bool chest = here.kind == Chest, enough = chest || v.friendship >= v.cost;
    const float button = y + h - (b.orange ? 62 : 66), high = 50;
    if (v.note != RelationsView::Note::None) {
        const char *const why = v.note == RelationsView::Note::Coming ? ui::L("Is already on the way.") : v.note == RelationsView::Note::Full ? ui::L("You cannot carry more of it.") : ui::L("Not enough friendship points.");
        b.say(in, button - 42, 19, b.look.less, why, room, 0.5f, Say::Bold);
    }
    if (!chest) {
        std::snprintf(text, sizeof text, ui::L("%d friendship points"), v.cost);
        b.say(in, button - 17, 20, enough ? ink : b.look.less, text, room, 0.5f, Say::Bold);
    }
    const bool hover = !v.asking && b.zone(in, button, room, high, kRelationsAsk);
    b.row(in, button, room, high, enough, enough, hover, true);
    b.say(in + 14, button + (b.orange ? 23 : 25), 25, b.row_ink(enough, enough), chest ? ui::L("Open") : ui::L("Recruit"), room - 28, 0.5f, Say::Bold);
}

int themed_relations_page(SDL_Renderer *renderer, const RelationsView &v, const PageMouse &mouse) {
    Sheet b(mouse);
    b.ground(ui::L("Connections"), "heart");
    if (!v.ready) return b.end(v.dark);

    // On the title's bar: who can join, one after the other with L and R, and what there is to spend.
    const float bar = b.orange ? 29 : 38;
    char text[256];
    std::snprintf(text, sizeof text, "%s: %d", ui::L("Friendship"), v.friendship);
    const float spend = std::min(b.wide(22, text, Say::Bold) + 1, 300.0f);
    b.say(1240 - spend, bar, 22, IM_COL32_WHITE, text, spend, 0, Say::Bold);
    std::snprintf(text, sizeof text, ui::L("Can join now: %d"), v.free);
    const float free = std::min(b.wide(22, text, Say::Bold) + 1, 340.0f), from = 1240 - spend - 60 - 36 - free, middle = from + free / 2;
    if (!v.asking && v.free) {
        const bool before = b.zone(from - 40, bar - 22, middle - from + 40, 44, kRelationsBefore), after = b.zone(middle, bar - 22, from + free + 40 - middle, 44, kRelationsAfter);
        if (before || after) b.box(before ? from - 40 : middle, bar - 20, before ? middle - from + 40 : from + free + 40 - middle, 40, rgba(255, 255, 255, 0.16f), b.orange ? 0 : 6);
        b.key(C_L, from - 34, bar), b.key(C_R, from + free + 8, bar);
    }
    b.say(from, bar, 22, v.free ? b.orange || b.glass ? b.look.gold : IM_COL32_WHITE : faded(IM_COL32_WHITE, 0.6f), text, free, 0, Say::Bold);

    constexpr float x = 44, y = 94, w = 828, h = 526;
    b.card(x, y, w, h, 12);
    relations_map(b.dl, renderer, v, b.at(x, y), b.at(x + w, y + h), sheet_relations(b));
    sheet_joining(b, renderer, v, x + w + 24, y, 1236 - x - w - 24, h);
    if (v.asking) {
        const int before = g_kit.clicked;
        std::snprintf(text, sizeof text, ui::L("Recruit %s for %d friendship points?"), v.nodes[size_t(v.node)].who.name.c_str(), v.cost);
        b.question(text, x + w / 2, v.yes, {.yes = kRelationsYes, .no = kRelationsNo});
        b.action(C_B, ui::L("Cancel"), kRelationsNo);
        b.action(C_A, ui::L("Confirm"), v.yes ? kRelationsYes : kRelationsNo);
        if (mouse.menu && before < 0 && g_kit.clicked < 0) g_kit.clicked = kRelationsNo;
        return b.end(v.dark);
    }
    b.action(C_B, ui::L("Leave"), kRelationsBack);
    b.action(C_X, v.whole ? ui::L("Closer") : ui::L("The whole map"), kRelationsZoom);
    if (v.can) b.action(C_A, v.nodes[size_t(v.node)].kind == RelationsNode::Kind::Chest ? ui::L("Open") : ui::L("Recruit"), kRelationsAsk);
    return b.end(v.dark);
}

} // namespace
} // namespace frontend::pause_menu
