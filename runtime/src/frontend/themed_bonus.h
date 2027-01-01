// "Bonus" of the title screen in the looks of themes.h (game/bonus_view.h): its menus as cards, the videos as a grid with the
// chosen one beside it, the soundtrack in three lists. The same layout as the gallery in the DS games' engine. Included by
// pause_menu.cpp only, after themed_map.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

struct BonusLine {
    const char *sign, *name;
};

void sheet_bonus_menu(const Sheet &b, const BonusView &v, const BonusLine *lines, float x, float y, float w, float h) {
    const float gap = 24, cw = (w - gap * float(v.lines - 1)) / float(v.lines);
    for (int i = 0; i < v.lines; i++) {
        const float cx = x + (cw + gap) * float(i);
        const bool on = i == v.line, can = !v.locked[i], hover = can && v.free && b.zone(cx, y, cw, h, kBonusLine + i);
        b.row(cx, y, cw, h, on, can, hover, true);
        const ImU32 ink = b.row_ink(on, can);
        b.mark(can ? lines[i].sign : "lock", cx + cw / 2, y + h * 0.42f, 116, ink, b.row_cut(on));
        b.lines(cx + 24, y + h * 0.78f, 31, 36, ink, lines[i].name, cw - 48, 2, 0.5f, Say::Bold);
    }
}

void sheet_video(const Sheet &b, SDL_Renderer *renderer, const BonusVideo &video, float x, float y, float w, float h) {
    const float round = b.orange ? 0 : 6;
    sheet_band(b, x, y, w, h);
    if (!video.seen) return b.mark("lock", x + w / 2, y + h / 2, h * 0.36f, b.orange ? kEmberLine : b.look.off, b.orange ? kEmberDeep : b.look.tile);
    const Emblem &p = video.picture;
    SDL_Texture *const t = page_picture(renderer, p.id, p.picture, p.width, p.height);
    if (t) b.dl->AddImageRounded(as_texture_ref(t), b.at(x, y), b.at(x + w, y + h), ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, b.corner(round) * b.s);
}

void sheet_videos(const Sheet &b, SDL_Renderer *renderer, const BonusView &v, float top) {
    constexpr float x = 44, gap = 10, h = 96, w = h * 5 / 3, high = (h + gap) * kBonusRows - gap;
    const int count = int(v.videos.size()), rows = (count + kBonusColumns - 1) / kBonusColumns;
    char text[64];
    for (int i = v.scroll * kBonusColumns; i < std::min(count, (v.scroll + kBonusRows) * kBonusColumns); i++) {
        const BonusVideo &video = v.videos[size_t(i)];
        const float vx = x + (w + gap) * float(i % kBonusColumns), vy = top + (h + gap) * float(i / kBonusColumns - v.scroll), round = b.orange ? 0 : 7;
        const bool on = i == v.line, hover = v.free && b.zone(vx, vy, w, h, kBonusVideo + i) && !on;
        sheet_video(b, renderer, video, vx, vy, w, h);
        std::snprintf(text, sizeof text, "%d", i + 1);
        const float wide = b.wide(18, text, Say::Bold) + 14;
        b.box(vx, vy + h - 26, wide, 26, on ? b.look.chosen : rgba(8, 14, 34, 0.8f), b.orange ? 0 : 6);
        b.say(vx, vy + h - 13, 18, video.seen || on ? IM_COL32_WHITE : rgba(255, 255, 255, 0.6f), text, wide, 0.5f, Say::Bold);
        if (on || hover) b.frame(vx - 3, vy - 3, w + 6, h + 6, on ? 4 : 2, on ? b.look.chosen_edge : b.orange ? IM_COL32_WHITE : b.look.accent, round);
    }
    const float side = x + (w + gap) * kBonusColumns;
    if (rows > kBonusRows) b.scroll(side, top, high, v.scroll, kBonusRows, rows);

    const BonusVideo &video = v.videos[size_t(v.line)];
    const float left = side + 26, wide = 1236 - left, pad = 18, room = wide - 2 * pad, tall = room * 3 / 5, y = top + pad + tall;
    b.card(left, top, wide, high, 12);
    sheet_video(b, renderer, video, left + pad, top + pad, room, tall);
    std::snprintf(text, sizeof text, ui::L("Video %d"), v.line + 1);
    b.say(left + pad, y + 30, 21, sheet_heading(b), text, room, 0, Say::Bold);
    const ImU32 ink = b.orange ? IM_COL32_WHITE : b.look.title;
    if (video.seen) b.text(left + pad, y + 50, 26, 33, ink, on_one_line(video.title), room, 5, Say::Bold);
    else b.text(left + pad, y + 50, 21, 28, b.orange ? kEmberSoft : b.look.soft, ui::L("You will see it in the story."), room, 3);
}

void sheet_songs(const Sheet &b, const BonusView &v, float top, float bottom) {
    const char *const names[kSongLists] = {ui::L("Places"), ui::L("Matches"), ui::L("Scenes")};
    constexpr float x = 40, gap = 10, w = (1200 - gap * (kSongLists - 1)) / kSongLists, between = 3;
    const float list = top + 34, h = (bottom - list + between) / kSongsEach;
    for (int i = 0; i < int(v.songs.size()); i++) {
        const float sx = x + (w + gap) * float(i / kSongsEach), sy = list + h * float(i % kSongsEach), cy = sy + (h - between) / 2;
        if (i % kSongsEach == 0) b.say(sx + 4, top + 14, 22, sheet_heading(b), names[i / kSongsEach], w - 8, 0, Say::Bold);
        const bool on = i == v.line, plays = i == v.playing, hover = v.free && b.zone(sx, sy, w, h - between, kBonusSong + i) && !on;
        b.box(sx, sy, w, h - between, on ? b.look.chosen : hover ? b.look.card_lit : b.orange ? b.look.row : faded(b.look.border, 0.65f), b.orange ? 0 : 5);
        if (on) b.frame(sx, sy, w, h - between, 2, b.look.chosen_edge, b.orange ? 0 : 5);
        const ImU32 ink = b.orange ? IM_COL32_WHITE : on ? b.look.on_ink : plays ? b.look.accent : b.look.ink;
        if (plays) b.mark("note", sx + 20, cy, 19, ink, 0);
        else b.say(sx + 4, cy, 17, b.orange ? kEmberSoft : on ? ink : b.look.soft, std::to_string(i % kSongsEach + 1).c_str(), 32, 0.5f, Say::Bold);
        b.say(sx + 38, cy, 18, ink, v.songs[size_t(i)].c_str(), w - 44);
    }
}

int themed_bonus_page(SDL_Renderer *renderer, const BonusView &v, const PageMouse &mouse) {
    Sheet b(mouse);
    const char *const titles[] = {ui::L("Extras"), ui::L("Videos"), ui::L("Collection"), ui::L("Illustrations"), ui::L("Soundtrack")};
    constexpr const char *kSigns[] = {"star", "film", "book", "eye", "note"};
    const int place = int(v.place);
    b.ground(titles[place], kSigns[place]);
    if (!v.ready) return b.end(v.dark);
    constexpr float x = 44, y = 96, w = 1200;
    bool can = true;
    const char *does = ui::L("Open");
    switch (v.place) {
        case BonusPlace::Menu: {
            const BonusLine lines[kBonusLines] = {{"film", ui::L("Videos")}, {"book", ui::L("Collection")}, {"star", ui::L("Surprise")}};
            sheet_bonus_menu(b, v, lines, x, y + 60, w, 360);
            can = !v.locked[v.line];
            break;
        }
        case BonusPlace::Collection: {
            const BonusLine lines[kBonusLines] = {{"eye", ui::L("Illustrations")}, {"note", ui::L("Soundtrack")}, {"star", ui::L("Secret illustrations")}};
            sheet_bonus_menu(b, v, lines, x, y + 60, w, 360);
            break;
        }
        case BonusPlace::Illustrations: {
            const BonusLine lines[kBonusLines] = {{"player", ui::L("Characters")}, {"map", ui::L("Maps")}, {"technique", ui::L("Techniques")}};
            sheet_bonus_menu(b, v, lines, x, y + 60, w, 360);
            break;
        }
        case BonusPlace::Videos: {
            if (size_t(v.line) >= v.videos.size()) break;
            char text[64];
            std::snprintf(text, sizeof text, ui::L("Seen: %d of %d"), v.seen, int(v.videos.size()));
            sheet_aside(b, text);
            sheet_videos(b, renderer, v, y + 4);
            can = v.videos[size_t(v.line)].seen, does = ui::L("Watch");
            break;
        }
        case BonusPlace::Music:
            sheet_songs(b, v, y - 8, 628);
            does = v.line == v.playing ? ui::L("Stop") : ui::L("Listen");
            break;
    }
    b.action(C_B, v.place == BonusPlace::Menu ? ui::L("Leave") : ui::L("Back"), kBonusBack);
    if (can) b.action(C_A, does, kBonusOk);
    return b.end(v.dark);
}

} // namespace
} // namespace frontend::pause_menu
