// "Relations" as one page (game/relations_view.h), in the look of theme.h: the map of who knows whom on the left, whole or
// nearer around the chosen one, and on the right who they are or what is asked first. The same drawing as in the DS
// games' engine. Included by pause_menu.cpp only, after train_page.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

struct RelationsCamera {
    float x = 0, y = 0, scale = 0; // the map's point in the middle, the pixels of one of its units; 0: not placed yet
} g_relations_camera;

struct RelationsInks {
    ImU32 ground, plate, chosen, edge, more, waiting, member, soft, off, closed, hover;
};
const RelationsInks &relations_inks() {
    static const RelationsInks inks = {kTheme.ground, kTheme.plate_bottom, kTheme.on, kTheme.edge, kTheme.more, kTheme.accent, kTheme.level, kTheme.soft, kTheme.off_ink, kTheme.same, kTheme.hover};
    return inks;
}

void relations_node(ImDrawList *dl, SDL_Renderer *renderer, const RelationsNode &n, ImVec2 at, float half, bool chosen, bool free, int area, const RelationsInks &inks) {
    using enum RelationsNode::State;
    using enum RelationsNode::Kind;
    const bool faces = half > U(15), done = n.state == Member || (n.kind == Gate && n.state == Free), ready = n.state == Free && n.kind != Gate;
    const float size = n.kind == Player ? half : half * 0.8f, round = size * (n.kind == Gate ? 1 : 0.35f);
    const ImVec2 lo(at.x - size, at.y - size), hi(at.x + size, at.y + size);
    const bool hover = free && kit_zone(lo, hi, area);
    const ImU32 edge = n.kind == Gate && done ? inks.soft : ready ? inks.more : n.state == Member ? inks.member : n.state == Waiting ? inks.waiting : inks.edge;
    dl->AddRectFilled(ImVec2(lo.x - U(2), lo.y - U(2)), ImVec2(hi.x + U(2), hi.y + U(2)), inks.ground, round);
    if (faces && n.who.uid) {
        page_face(dl, renderer, n.who, lo, hi, round, n.state == Waiting ? 0.45f : 1.0f, ImDrawFlags_RoundCornersAll);
    } else {
        dl->AddRectFilled(lo, hi, faces || n.state == Far ? inks.plate : faded(edge, n.state == Waiting ? 0.35f : 1.0f), round);
        if (faces && n.kind == Player && !n.edge) kit_text(dl, g_st.fonts.heavy, 20, lo.x, at.y, inks.off, "?", hi.x - lo.x, 0.5f);
        if (faces && n.kind == Chest) draw_icon(dl, "star", at, half * 1.1f, ready ? inks.more : done ? inks.soft : inks.off, inks.plate, 0);
    }
    if (ready) {
        const float beat = 0.5f + 0.5f * std::sin(float(ImGui::GetTime()) * 4);
        dl->AddRect(ImVec2(lo.x - U(3), lo.y - U(3)), ImVec2(hi.x + U(3), hi.y + U(3)), faded(inks.more, 0.3f + 0.5f * beat), round, 0, U(3));
    }
    dl->AddRect(lo, hi, edge, round, 0, n.state == Far ? 1 : std::max(half * 0.09f, 1.5f));
    if (faces && (n.kind == Gate || n.edge || n.state == Member || n.state == Waiting) && !(ready || (n.kind == Chest && !done))) { // done, or closed
        const bool alone = n.kind == Gate || (n.edge && !n.who.uid);
        const float r = half * (alone ? 0.42f : 0.36f);
        const ImVec2 mark = alone ? at : ImVec2(hi.x - r * 0.5f, hi.y - r * 0.5f);
        const ImU32 col = done ? edge : n.state == Far ? inks.off : inks.waiting;
        if (!alone || n.edge) dl->AddCircleFilled(mark, r, alone ? inks.plate : inks.ground);
        draw_icon(dl, done ? "check" : "lock", mark, r * (alone ? 2.2f : 1.5f), col, inks.ground, 0);
    }
    if (hover && !chosen) dl->AddRectFilled(lo, hi, inks.hover, round);
    if (chosen) dl->AddRect(ImVec2(lo.x - U(4), lo.y - U(4)), ImVec2(hi.x + U(4), hi.y + U(4)), inks.chosen, round + U(3), 0, U(3.5f));
}

void relations_map(ImDrawList *dl, SDL_Renderer *renderer, const RelationsView &v, ImVec2 lo, ImVec2 hi, const RelationsInks &inks) {
    const float w = hi.x - lo.x, h = hi.y - lo.y, all = std::min(w / kRelationsWide, h / kRelationsHigh);
    const RelationsNode &here = v.nodes[size_t(v.node)];
    // Around the chosen one, never past the map's sides.
    const float scale = all * (v.whole ? 1 : kRelationsNear);
    auto middle = [&](int at, float room, int size) {
        const float half = room / scale / 2;
        return half * 2 >= float(size) ? float(size) / 2 : std::clamp(float(at), half, float(size) - half);
    };
    const RelationsCamera to = {middle(here.x, w, kRelationsWide), middle(here.y, h, kRelationsHigh), scale};
    RelationsCamera &c = g_relations_camera;
    if (c.scale <= 0 || v.dark > 0) c = to; // no slide as the page opens
    const float step = 1 - std::exp(-ImGui::GetIO().DeltaTime * 14);
    c.x += (to.x - c.x) * step, c.y += (to.y - c.y) * step, c.scale += (to.scale - c.scale) * step;

    dl->PushClipRect(ImVec2(lo.x + 2, lo.y + 2), ImVec2(hi.x - 2, hi.y - 2), true);
    auto place = [&](const RelationsNode &n) {
        return ImVec2(std::floor((lo.x + hi.x) / 2 + (float(n.x) - c.x) * c.scale), std::floor((lo.y + hi.y) / 2 + (float(n.y) - c.y) * c.scale));
    };
    for (const bool open : {false, true})
        for (const RelationsLink &link : v.links)
            if (link.open == open)
                dl->AddLine(place(v.nodes[size_t(link.a)]), place(v.nodes[size_t(link.b)]), open ? inks.chosen : inks.closed, c.scale * (open ? 3.0f : 2.0f));
    const float half = 11 * c.scale;
    const bool free = !v.asking && kit_hovered(lo, hi);
    for (int i = 0; i < int(v.nodes.size()); i++) {
        const ImVec2 at = place(v.nodes[size_t(i)]);
        if (at.x < lo.x - half || at.x > hi.x + half || at.y < lo.y - half || at.y > hi.y + half || i == v.node) continue;
        relations_node(dl, renderer, v.nodes[size_t(i)], at, half, false, free, kRelationsNode + i, inks);
    }
    relations_node(dl, renderer, here, place(here), half, true, false, 0, inks);
    dl->PopClipRect();
}

// What there is to say of the chosen one.
std::string relations_says(const RelationsView &v) {
    using enum RelationsNode::State;
    using enum RelationsNode::Kind;
    const RelationsNode &here = v.nodes[size_t(v.node)];
    if (!v.got.empty()) return v.got;
    if (here.kind == Chest && here.state == Member) return ui::L("Already opened");
    if (here.state == Far) return here.edge || here.kind == Chest ? "???" : ui::L("Recruit the players that lead here first.");
    return here.back && v.can ? ui::L("Has left the club, and can come back.") : v.says;
}

// The chosen player, and what it takes for them to join; or the gate, or the chest.
void relations_sheet(ImDrawList *dl, SDL_Renderer *renderer, const RelationsView &v, ImVec2 lo, ImVec2 hi, float fit) {
    using enum RelationsNode::State;
    using enum RelationsNode::Kind;
    theme_panel(dl, lo, hi);
    const RelationsNode &here = v.nodes[size_t(v.node)];
    const TeamView &s = v.sheet;
    const float pad = 16 * fit, x = lo.x + pad, w = hi.x - lo.x - 2 * pad;
    char text[160];
    float y = lo.y + 40 * fit;
    const ImU32 col = here.state == Free ? kTheme.more : here.state == Waiting ? kTheme.accent : kTheme.soft;
    const std::string said = relations_says(v);
    if (v.known) {
        const TeamPlayer &p = s.chosen;
        const float head = 104 * fit, side = head;
        page_portrait(dl, renderer, p, ImVec2(lo.x + 1, lo.y + 1), ImVec2(lo.x + side, lo.y + head), 18 * fit, U(kTheme.round_panel));
        const float nx = lo.x + side + 10 * fit, nw = hi.x - pad - nx;
        kit_text(dl, g_st.fonts.heavy, 22, nx, lo.y + 26 * fit, kTheme.title, s.full_name.empty() ? p.name.c_str() : s.full_name.c_str(), nw);
        team_element_icon(dl, p.element, ImVec2(nx + U(10), lo.y + 53 * fit), U(20), kTheme.element[std::clamp(p.element, 0, 4)], kTheme.panel_top);
        kit_text(dl, g_st.fonts.label, 16, nx + U(28), lo.y + 53 * fit, kTheme.position[std::clamp(p.position, 0, 4)], kit_position(p.position, true), nw - U(28));
        std::snprintf(text, sizeof text, "%s %d   %s %d   %s %d", ui::L("Lv."), p.level, ui::L("FP"), s.fp_max, ui::L("TP"), s.tp_max);
        kit_text(dl, g_st.fonts.label, 16, nx, lo.y + 80 * fit, kTheme.ink, text, nw);
        y = lo.y + head + 14 * fit;

        // The seven stats under their icons, then the techniques.
        const float cell = w / 7, tall = 50 * fit;
        for (int i = 0; i < 7; i++) {
            const float cx = x + cell * float(i);
            dl->AddRectFilled(ImVec2(cx + 1, y), ImVec2(cx + cell - 1, y + tall), faded(kTheme.ground, 0.55f), U(4));
            draw_icon(dl, kTeamStatIcons[i], ImVec2(cx + cell / 2, y + tall * 0.29f), U(17), kTheme.accent, kTheme.plate_bottom, 0);
            std::snprintf(text, sizeof text, "%d", s.stats[i]);
            kit_text(dl, g_st.fonts.heavy, 18, cx, y + tall * 0.73f, kTheme.title, text, cell, 0.5f);
        }
        y += tall + 22 * fit;
        const float line = 27 * fit;
        for (const TeamTechnique &technique : s.techniques) {
            team_technique(dl, technique, x, y, w, 16);
            y += line;
        }
        if (s.unknown) {
            std::snprintf(text, sizeof text, "%s: %d", ui::L("To learn"), s.unknown);
            kit_text(dl, g_st.fonts.bold, 16, x + U(24), y, kTheme.off_ink, text, w - U(24));
            y += line;
        }
        y -= 4 * fit;
        const float tall_profile = text_size(g_st.fonts.text, 16, s.profile.c_str(), w).y, tall_said = text_size(g_st.fonts.bold, 19, said.c_str(), w).y;
        const float end = hi.y - (v.can ? 126 : 16) * fit;
        if (!s.profile.empty() && y + tall_profile + 16 * fit + tall_said <= end) { // a narrow window has no room for it
            text_at(dl, g_st.fonts.text, 16, ImVec2(x, y), kTheme.soft, s.profile.c_str(), w);
            y += tall_profile;
        }
        y += 26 * fit;
    } else {
        const char *const title = here.kind == Chest                          ? ui::L("Chest")
                                  : here.kind == Gate                         ? here.state == Free ? ui::L("The way is open") : ui::L("The way is closed")
                                  : here.who.uid && !here.who.name.empty()    ? here.who.name.c_str()
                                                                              : ui::L("Unknown player");
        kit_text(dl, g_st.fonts.heavy, 24, x, y, kTheme.title, title, w);
        y += 44 * fit;
    }

    text_at(dl, g_st.fonts.bold, 19, ImVec2(x, y - U(10)), v.got.empty() ? col : kTheme.more, said.c_str(), w);
    if (!v.can) return;

    const bool chest = here.kind == Chest, enough = chest || v.friendship >= v.cost;
    const ImVec2 a(x, hi.y - 66 * fit), b(hi.x - pad, hi.y - pad);
    const bool hover = !v.asking && kit_zone(a, b, kRelationsAsk);
    if (!chest) {
        std::snprintf(text, sizeof text, ui::L("%d friendship points"), v.cost);
        kit_text(dl, g_st.fonts.label, 18, x, a.y - 22 * fit, enough ? kTheme.ink : kTheme.less, text, w, 0.5f);
    }
    if (v.note != RelationsView::Note::None)
        kit_text(dl, g_st.fonts.bold, 17, x, a.y - 48 * fit, kTheme.less,
                 v.note == RelationsView::Note::Coming ? ui::L("Is already on the way.")
                 : v.note == RelationsView::Note::Full ? ui::L("You cannot carry more of it.")
                                                       : ui::L("Not enough friendship points."),
                 w, 0.5f);
    theme_plate(dl, a, b, !enough ? Plate::Off : hover ? Plate::Hover : Plate::Chosen, kTheme.round_button);
    kit_text(dl, g_st.fonts.heavy, 22, a.x + U(10), (a.y + b.y) / 2, !enough ? kTheme.off_ink : hover ? kTheme.title : kTheme.on_ink,
             chest ? ui::L("Open") : ui::L("Recruit"), b.x - a.x - U(20), 0.5f);
}

int draw_relations_page(SDL_Renderer *renderer, const RelationsView &v, const PageMouse &mouse, float width, float height) {
    KitFrame f(width, height, mouse);
    ImDrawList *dl = f.dl;
    const float fit = f.fit, x0 = f.x0, x1 = f.x1, head = 46 * fit;
    const float title = page_title(f, ui::L("Connections"));
    if (!v.ready) return f.end(v.dark);
    const float top = 84 * fit, bottom = f.H - 62 * fit, split = x1 - std::clamp(f.cw * 0.26f, 300 * fit, 340 * fit); // the map is what matters

    // On the title's line: what there is to spend, and who can join, one after the other with L and R.
    char text[96];
    std::snprintf(text, sizeof text, "%s: %d", ui::L("Friendship"), v.friendship);
    kit_text(dl, g_st.fonts.heavy, 19, split, head, kTheme.title, text, x1 - split, 1);
    std::snprintf(text, sizeof text, ui::L("Can join now: %d"), v.free);
    const float room = split - 24 * fit - title, w = std::min(text_size(g_st.fonts.heavy, 19, text).x, room - U(80)), keys = U(34);
    const float left = split - 14 * fit - w - 2 * keys;
    const ImVec2 lo(left, head - U(20)), mid(left + keys + w / 2, 0), hi(left + w + 2 * keys, head + U(20));
    if (!v.asking && v.free) {
        kit_zone(lo, ImVec2(mid.x, hi.y), kRelationsBefore);
        kit_zone(ImVec2(mid.x, lo.y), hi, kRelationsAfter);
        f.key(C_L, lo.x, head), f.key(C_R, hi.x - keys + U(8), head);
    }
    kit_text(dl, g_st.fonts.heavy, 19, left + keys, head, v.free ? kTheme.more : kTheme.soft, text, w, 0.5f);

    theme_panel(dl, ImVec2(x0, top), ImVec2(split - 14 * fit, bottom));
    relations_map(dl, renderer, v, ImVec2(x0, top), ImVec2(split - 14 * fit, bottom), relations_inks());
    relations_sheet(dl, renderer, v, ImVec2(split, top), ImVec2(x1, bottom), fit);
    if (v.asking) {
        dl->AddRectFilled(ImVec2(0, 0), ImVec2(f.W, f.H), kTheme.shadow);
        char question[256];
        std::snprintf(question, sizeof question, ui::L("Recruit %s for %d friendship points?"), v.nodes[size_t(v.node)].who.name.c_str(), v.cost);
        const int before = g_kit.clicked;
        kit_question(dl, question, v.yes, {.yes = kRelationsYes, .no = kRelationsNo}, ImVec2(f.W / 2, f.H / 2), f.cw);
        f.action(C_A, ui::L("Confirm"), v.yes ? kRelationsYes : kRelationsNo, true);
        f.action(C_B, ui::L("Cancel"), kRelationsNo, true);
        if (mouse.menu && before < 0 && g_kit.clicked < 0) g_kit.clicked = kRelationsNo;
        return f.end(v.dark);
    }
    f.action(C_B, ui::L("Leave"), kRelationsBack, true);
    f.action(C_X, v.whole ? ui::L("Closer") : ui::L("The whole map"), kRelationsZoom, true);
    if (v.can) f.action(C_A, v.nodes[size_t(v.node)].kind == RelationsNode::Kind::Chest ? ui::L("Open") : ui::L("Recruit"), kRelationsAsk, true);
    return f.end(v.dark);
}

} // namespace
} // namespace frontend::pause_menu
