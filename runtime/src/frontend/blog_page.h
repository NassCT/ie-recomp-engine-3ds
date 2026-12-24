// The club's blog as one page (game/blog_view.h), in the look of theme.h: the posts on the left, the one under the cursor on
// the right with its comment. The same drawing as in the DS games' engine. Included by pause_menu.cpp only, after
// page_parts.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

int draw_blog_page(SDL_Renderer* renderer, const BlogView& v, const PageMouse& mouse, float width, float height) {
    KitFrame f(width, height, mouse);
    ImDrawList* dl = f.dl;
    const float fit = f.fit, x0 = f.x0, x1 = f.x1;
    const float x = page_title(f, ui::L("Football blog"));
    if (!v.ready) return f.end(v.dark);

    char text[64];
    if (v.fresh) {
        std::snprintf(text, sizeof text, v.fresh == 1 ? ui::L("%d post not read") : ui::L("%d posts not read"), v.fresh);
        kit_text(dl, g_st.fonts.label, 19, x, 50 * fit, kTheme.soft, text, x1 - x);
    }

    const float top = 92 * fit, bottom = f.H - 62 * fit, gap = 9 * fit, h = std::min((bottom - top + gap) / kBlogLines, 90 * fit);
    const float side = f.cw * 0.4f, slim = v.count > kBlogLines ? 14 * fit : 0;
    for (int i = 0; i < kBlogLines && v.scroll + i < v.count; i++) {
        const BlogLine& line = v.shown[i];
        const ImVec2 lo(x0, top + h * float(i)), hi(x0 + side - slim, lo.y + h - gap);
        const bool on = v.scroll + i == v.line, hover = !on && kit_zone(lo, hi, kBlogLine + i);
        theme_plate(dl, lo, hi, on ? Plate::Chosen : hover ? Plate::Hover : Plate::Normal);
        const float pad = 8 * fit, face = hi.y - lo.y - 2 * pad, at = lo.x + pad + face + U(14), cy = (lo.y + hi.y) / 2;
        page_face(dl, renderer, line.who, ImVec2(lo.x + pad, lo.y + pad), ImVec2(lo.x + pad + face, hi.y - pad), U(6), 1, ImDrawFlags_RoundCornersAll);
        float room = hi.x - at - U(12);
        const float title = text_size(g_st.fonts.heavy, 19, line.title.c_str()).x;
        if (line.fresh) {
            const float w = text_size(g_st.fonts.heavy, 13, ui::L("New")).x + U(16);
            if (title * 0.75f <= room - w - U(10)) {
                dl->AddRectFilled(ImVec2(hi.x - U(12) - w, cy - U(11)), ImVec2(hi.x - U(12), cy + U(11)), kTheme.level, U(5));
                kit_text(dl, g_st.fonts.heavy, 13, hi.x - U(4) - w, cy, kTheme.on_ink, ui::L("New"), w - U(16), 0.5f);
                room -= w + U(10);
            } else {  // a narrow window: a dot
                dl->AddCircleFilled(ImVec2(hi.x - U(11), lo.y + U(11)), U(5), kTheme.level);
            }
        }
        const ImU32 ink = on ? kTheme.on_ink : kTheme.title;
        if (title * 0.75f <= room) {
            kit_text(dl, g_st.fonts.heavy, 19, at, cy, ink, line.title.c_str(), room);
        } else {  // on two lines
            float size = 16;
            while (size > 8 && text_size(g_st.fonts.heavy, size, line.title.c_str(), room).y > hi.y - lo.y - 4 * fit) size -= 1;
            text_at(dl, g_st.fonts.heavy, size, ImVec2(at, cy - text_size(g_st.fonts.heavy, size, line.title.c_str(), room).y / 2), ink, line.title.c_str(), room);
        }
    }
    if (slim > 0) page_scroll(dl, x0 + side - U(4), top, top + h * kBlogLines - gap, v.scroll, kBlogLines, v.count);

    const float left = x0 + side + 26 * fit, pad = 30 * fit, face = 130 * fit, inner = left + pad, wide = x1 - pad - inner;
    if (!v.count) {
        kit_text(dl, g_st.fonts.text, 20, x0, top + U(30), kTheme.soft, ui::L("Nothing has been posted yet."), f.cw);
    } else {
        // The panel is as high as what it says, at most the page.
        const float words = wide - face - 24 * fit;
        const float text_h = text_size(g_st.fonts.text, 21, v.text.c_str(), words).y;
        const float said_w = wide - U(96), said_h = v.comment.empty() ? 0 : std::max(text_size(g_st.fonts.text, 19, v.comment.c_str(), said_w).y + U(28), U(74));
        const float head = 74 * fit, body = std::max(face, text_h), more = v.comment.empty() ? 0 : U(62) + said_h;
        theme_panel(dl, ImVec2(left, top), ImVec2(x1, std::min(top + head + body + more + pad, bottom)));
        kit_text(dl, g_st.fonts.heavy, 28, inner, top + 42 * fit, kTheme.title, v.title.c_str(), wide);
        const float y = top + head;
        page_face(dl, renderer, v.author, ImVec2(inner, y), ImVec2(inner + face, y + face), U(8), 1, ImDrawFlags_RoundCornersAll);
        text_at(dl, g_st.fonts.text, 21, ImVec2(inner + face + 24 * fit, y), kTheme.ink, v.text.c_str(), words);
        if (!v.comment.empty()) {
            const float cy = y + body + U(34), lo = cy + U(20);
            kit_text(dl, g_st.fonts.heavy, 18, inner, cy, kTheme.accent, ui::L("Comment"), wide);
            dl->AddRectFilled(ImVec2(inner, lo), ImVec2(inner + wide, lo + said_h), kTheme.band, U(kTheme.round_line));
            page_face(dl, renderer, v.reader, ImVec2(inner + U(10), lo + U(9)), ImVec2(inner + U(66), lo + U(65)), U(6), 1, ImDrawFlags_RoundCornersAll);
            const float th = text_size(g_st.fonts.text, 19, v.comment.c_str(), said_w).y;
            text_at(dl, g_st.fonts.text, 19, ImVec2(inner + U(82), lo + (said_h - th) / 2), kTheme.ink, v.comment.c_str(), said_w);
        }
    }

    f.action(C_B, ui::L("Leave"), kBlogBack, true);
    if (v.fresh) f.action(C_A, ui::L("Next one not read"), kBlogNext, true);
    return f.end(v.dark);
}

}  // namespace
}  // namespace frontend::pause_menu
