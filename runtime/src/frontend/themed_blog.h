// The club's blog in the looks of themes.h, over the same view and with the same areas as blog_page.h: the posts on the
// left, the one under the cursor and its comment on the right. The same layout as in the DS games' engine. Included by
// pause_menu.cpp only, after themed_save.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

void sheet_post(const Sheet &b, SDL_Renderer *renderer, const BlogLine &post, float x, float y, float w, float h, bool on, bool hover) {
    b.row(x, y, w, h, on, true, hover);
    const float side = h - (b.orange ? 16 : 12), cy = y + h / 2 - (b.orange ? 2 : 0), left = x + 22 + side + 14;
    sheet_face(b, renderer, post.who, x + 22, cy - side / 2, side, side);
    float right = x + w - 18;
    if (post.fresh) {
        const char *const text = ui::L("New");
        const float nw = b.wide(17, text, Say::Bold) + 16;
        b.box(right - nw, cy - 13, nw, 26, kSun, b.orange ? 0 : 4);
        b.say(right - nw, cy, 17, rgba(43, 26, 0), text, nw, 0.5f, Say::Bold);
        right -= nw + 10;
    }
    b.lines(left, cy, 21, 24, b.row_ink(on, true), post.title, right - left, 2, 0, Say::Bold);
}

int themed_blog_page(SDL_Renderer *renderer, const BlogView &v, const PageMouse &mouse) {
    Sheet b(mouse);
    b.ground(ui::L("Football blog"), "blog");
    if (!v.ready) return b.end(v.dark);
    if (v.fresh) {
        char text[64];
        std::snprintf(text, sizeof text, v.fresh == 1 ? ui::L("%d post not read") : ui::L("%d posts not read"), v.fresh);
        sheet_aside(b, text);
    }
    const ImU32 ink = b.orange ? IM_COL32_WHITE : b.look.ink;

    constexpr float x = 44, y = 96, w = 480, step = 75, h = 68;
    if (v.count) sheet_list(b, x, y, w, step * kBlogLines);
    for (int i = 0; i < kBlogLines && v.scroll + i < v.count; i++) {
        const float row = y + step * float(i);
        const bool on = v.scroll + i == v.line, hover = !on && b.zone(x, row, w - 18, h, kBlogLine + i);
        sheet_post(b, renderer, v.shown[i], x, row, w - 18, h, on, hover);
    }
    if (v.count > kBlogLines) b.scroll(x + w - 10, y, step * kBlogLines - 7, v.scroll, kBlogLines, v.count);
    if (!v.count) b.say(x + 8, y + 26, 22, b.orange ? IM_COL32_WHITE : b.look.soft, ui::L("Nothing has been posted yet."), 700);

    if (v.count) { // the card is as high as what it says
        constexpr float cx = 554, cw = 682, in = cx + 28, wide = cw - 56, face = 130, words = in + face + 24, room = cx + cw - 28 - words, side = 60, said = wide - side - 46;
        const Sheet::Broken text = b.broken(22, 30, v.text, room, v.comment.empty() ? 13 : 9, Say::Plain), comment = b.broken(21, 27, v.comment, said, 3, Say::Plain);
        const float head = 78, body = std::max(face, text.step * float(text.count)), low = v.comment.empty() ? 0 : std::max(side + 18, comment.step * float(comment.count) + 22);
        b.card(cx, y, cw, head + body + (low > 0 ? 58 + low : 0) + 24, 12);
        b.say(in, y + 42, 31, b.look.title, v.title.c_str(), wide, 0, Say::Bold);
        const float top = y + head;
        sheet_face(b, renderer, v.author, in, top, face, face);
        b.broken_at(words, top + (body - text.step * float(text.count - 1)) / 2, ink, text, room, 0, Say::Plain);
        if (low > 0) {
            const float at = top + body + 58;
            b.say(in, at - 26, 20, sheet_heading(b), ui::L("Comment"), wide, 0, Say::Bold);
            sheet_band(b, in, at, wide, low);
            sheet_face(b, renderer, v.reader, in + 10, at + (low - side) / 2, side, side);
            b.broken_at(in + side + 26, at + (low - comment.step * float(comment.count - 1)) / 2, ink, comment, said, 0, Say::Plain);
        }
    }
    b.action(C_B, ui::L("Leave"), kBlogBack);
    if (v.fresh) b.action(C_A, ui::L("Next one not read"), kBlogNext);
    return b.end(v.dark);
}

} // namespace
} // namespace frontend::pause_menu
