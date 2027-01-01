// The maps to travel by in the looks of themes.h (game/map_view.h): the cartridge's picture with a plate on each open
// place, and beside it the chosen one, the story's objective and the two other ways. Included by pause_menu.cpp only,
// after themed_menu.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

// The names are in the cartridge's pictures only: ours are those of its three languages, and ours in the others.
const char *map_name(int region) {
    using namespace game;
    switch (region) {
        case kMapJapan: return ui::L("Japan");
        case 1: return ui::L("Northern Tokyo");
        case 2: return "Nara";
        case 3: return "Hokkaido";
        case 4: return "Kyoto";
        case 5: return "Ehime";
        case 6: return "Osaka";
        case 7: return "Fukuoka";
        case 8: return "Okinawa";
        case 9: return ui::L("Southern Tokyo");
        case kMapIsland: return ui::L("Liocott Island");
        case 11: return ui::L("Japan");
        case 12: return ui::L("England");
        case 13: return ui::L("Italy");
        case 14: return ui::L("Argentina");
        case 15: return ui::L("America");
        case 16: return ui::L("Brazil");
        case 17: return ui::L("Cote-Victoire");
        case 18: return ui::L("Hydra Island");
        case 19: return ui::L("Wildcat Island");
        case 20: return ui::L("Peacock Island");
        case 21: return ui::L("Condor Island");
        case 22: return ui::L("Turtle Island");
        case 23: return ui::L("Central Liocott");
        case kMapFuji: return ui::L("Mount Fuji");
        default: return "";
    }
}

const char *map_place(int region, int place) {
    using namespace game;
    if (place == kMapAbove) return map_name(region == kMapJapan ? kMapIsland : map_above(region));
    if (place == kMapCaravan) return ui::L("Inazuma Caravan");
    if (region == kMapJapan) return map_name(place == 10 ? kMapFuji : place);
    if (region == kMapIsland) return place == 14 ? ui::L("Mount Magnitude") : map_name(place + kMapIsland);
    switch (region * 100 + place) {
        case 101: return ui::L("Raimon");
        case 102: return ui::L("Tower");
        case 103: return ui::L("Riverbank");
        case 104: return ui::L("Shopping area");
        case 105: return ui::L("Mark's street");
        case 106: return ui::L("Station");
        case 107: return ui::L("Royal Academy");
        case 108: return ui::L("Umbrella");
        case 109: return ui::L("Hospital");
        case 110: return ui::L("Hidden Hill");
        case 901: return ui::L("Hobbes's Hut");
        case 902: return ui::L("Football Frontier Stadium");
        case 903: return ui::L("Tokyo International Airport");
        case 904: return ui::L("Football Federation");
        case 1101: return ui::L("Shopping area");
        case 1102: return ui::L("Dormitory");
        case 1201: return ui::L("Fountain Street");
        case 1202: return ui::L("Empty plot");
        case 1301: return ui::L("Main street");
        case 1302: return ui::L("Park");
        case 1303: return ui::L("Football pitch");
        case 1401: return ui::L("Y-junction");
        case 1402: return ui::L("Main street");
        case 1403: return ui::L("Statue Square");
        case 1501: return ui::L("Entrance");
        case 1502: return ui::L("Station");
        case 1503: return ui::L("Scrapyard");
        case 1601: return ui::L("Main street");
        case 1602: return ui::L("Back alley");
        case 1603: return ui::L("Side street");
        case 1701: return ui::L("Entrance");
        case 1702: return ui::L("Gathering place");
        case 1801: return ui::L("Port Hydra");
        case 1803: return ui::L("Hydra Stadium");
        case 1901: return ui::L("Port Wildcat");
        case 1903: return ui::L("Wildcat Stadium");
        case 2001: return ui::L("Port Peacock");
        case 2003: return ui::L("Peacock Stadium");
        case 2101: return ui::L("Port Condor");
        case 2102: return ui::L("Condor Stadium");
        case 2201: return ui::L("Port Turtle");
        case 2203: return ui::L("Turtle Stadium");
        case 2301: return ui::L("Liocott Airport");
        case 2302: return ui::L("Port Liocott");
        case 2303: return ui::L("Central Park");
        case 2304: return ui::L("Hospital");
        case 2305: return ui::L("Titanic Stadium");
        case 1802:
        case 1902:
        case 2002:
        case 2202: return ui::L("Route to the stadium");
        default: return map_name(region); // in regions the story of this game never opens
    }
}

// Where the team is. `chosen`: on a chosen line, where the darker yellow of the light cards and the console's are lost.
void sheet_pin(const Sheet &b, float cx, float cy, float side, bool chosen = false) {
    const bool white = chosen && !b.glass && b.theme != MenuTheme::VictoryDark;
    b.mark("place", cx, cy, side, white ? IM_COL32_WHITE : b.look.gold, white ? b.look.chosen : kNight);
}

// The plates of the places over the picture, none over another when there is room, and the clicks: on a plate first, else
// on the place itself.
void sheet_map_places(const Sheet &b, const MapView &v, float x, float y, float w, float h) {
    struct Plate {
        int place;
        float x, y, w, h;
        Sheet::Broken name;
    };
    constexpr float css = 18, step = 20, pad = 9;
    std::vector<Plate> plates;
    for (int i = 1; i < kMapAbove; i++) {
        const MapView::Place &p = v.places[i];
        if (!p.open) continue;
        Plate one{i, 0, 0, 0, 0, b.broken(css, step, map_place(v.region, i), 138, 2, Say::Bold)};
        for (size_t from = 0; from <= one.name.text.size();) {
            const size_t to = std::min(one.name.text.find('\n', from), one.name.text.size());
            one.w = std::max(one.w, b.wide(one.name.css, one.name.text.substr(from, to - from).c_str(), Say::Bold));
            from = to + 1;
        }
        one.w += 2 * pad + (i == v.here ? 22 : 0), one.h = float(one.name.count) * one.name.step + 10;
        one.x = std::clamp(x + (p.x + p.w / 2) * w - one.w / 2, x + 6, x + w - 6 - one.w);
        one.y = std::clamp(y + (p.y + p.h / 2) * h - one.h / 2, y + 6, y + h - 6 - one.h);
        plates.push_back(std::move(one));
    }
    for (int pass = 0; pass < 40; pass++) // those that touch are moved apart, by the shorter way
        for (size_t i = 0; i < plates.size(); i++)
            for (size_t j = 0; j < i; j++) {
                Plate &a = plates[i], &c = plates[j];
                const float dx = (a.x + a.w / 2) - (c.x + c.w / 2), dy = (a.y + a.h / 2) - (c.y + c.h / 2);
                const float across = (a.w + c.w) / 2 + 5 - std::abs(dx), down = (a.h + c.h) / 2 + 5 - std::abs(dy);
                if (across <= 0 || down <= 0) continue;
                const float mx = across < down ? (dx < 0 ? -across : across) / 2 : 0, my = across < down ? 0 : (dy < 0 ? -down : down) / 2;
                a.x = std::clamp(a.x + mx, x + 6, x + w - 6 - a.w), a.y = std::clamp(a.y + my, y + 6, y + h - 6 - a.h);
                c.x = std::clamp(c.x - mx, x + 6, x + w - 6 - c.w), c.y = std::clamp(c.y - my, y + 6, y + h - 6 - c.h);
            }

    int under = 0;
    for (const Plate &one : plates)
        if (b.over(one.x, one.y, one.w, one.h)) under = one.place;
    float least = 2;
    for (int i = 1; i < kMapAbove && !under; i++) { // the smallest: some are on a part of a larger one
        const MapView::Place &p = v.places[i];
        if (p.open && p.w * p.h < least && b.over(x + p.x * w, y + p.y * h, p.w * w, p.h * h)) least = p.w * p.h;
    }
    for (int i = 1; i < kMapAbove && !under; i++)
        if (v.places[i].open && v.places[i].w * v.places[i].h == least && b.over(x + v.places[i].x * w, y + v.places[i].y * h, v.places[i].w * w, v.places[i].h * h)) under = i;
    if (under) b.zone(x, y, w, h, kMapPlace + under);

    for (const bool last : {false, true}) // the chosen one over the others
        for (const Plate &one : plates) {
            const bool chosen = one.place == v.cursor, here = one.place == v.here;
            if (chosen != last) continue;
            const float round = b.orange ? 0 : 6;
            b.box(one.x - 2, one.y - 2, one.w + 4, one.h + 4, b.orange ? kDsBlack : rgba(4, 10, 28, 0.55f), round + 1);
            b.box(one.x, one.y, one.w, one.h, chosen ? b.look.chosen : one.place == under ? b.look.card_lit : b.orange ? b.look.row : b.look.border, round);
            if (chosen) b.frame(one.x - 2, one.y - 2, one.w + 4, one.h + 4, 3, b.look.chosen_edge, round + 1);
            const float in = one.x + pad + (here ? 22 : 0), room = one.w - 2 * pad - (here ? 22 : 0);
            if (here) sheet_pin(b, one.x + pad + 7, one.y + one.h / 2, 22, chosen);
            b.broken_at(in, one.y + 5 + one.name.step / 2, b.row_ink(chosen, true), one.name, room + 1, 0.5f, Say::Bold);
        }
}

int themed_map_page(SDL_Renderer *renderer, const MapView &v, const PageMouse &mouse) {
    Sheet b(mouse);
    b.ground(ui::L("Map"), "map");
    if (!v.ready) return b.end(v.dark);
    sheet_aside(b, map_name(v.region), 560);

    constexpr float x = 44, y = 96, w = 698, h = w * 3 / 4, side = x + w + 26, wide = 1236 - side, pad = 18;
    const ImU32 title = b.orange ? IM_COL32_WHITE : b.look.title, quiet = b.orange ? kEmberSoft : b.look.soft, ink = b.orange ? IM_COL32_WHITE : b.look.ink;
    b.card(x - 4, y - 4, w + 8, h + 8, 8);
    if (SDL_Texture *const t = page_picture(renderer, v.picture_id, v.picture, v.width, v.height)) b.dl->AddImage(as_texture_ref(t), b.at(x, y), b.at(x + w, y + h));
    sheet_map_places(b, v, x, y, w, h);

    // The chosen place.
    constexpr float where = 150, task = 168, gap = 18;
    const bool stays = v.cursor == v.here && (v.cursor == kMapCaravan || (!large_map(v.region) && v.cursor != kMapAbove));
    b.card(side, y - 4, wide, where, 10);
    b.say(side + pad, y + 22, 20, sheet_heading(b), ui::L("Destination"), wide - 2 * pad, 0, Say::Bold);
    b.lines(side + pad, y + 68, 30, 34, title, map_place(v.region, v.cursor), wide - 2 * pad, 2, 0, Say::Bold);
    if (v.cursor == v.here) {
        sheet_pin(b, side + pad + 10, y + 120, 24);
        b.say(side + pad + 30, y + 120, 20, quiet, ui::L("You are here"), wide - 2 * pad - 30, 0, Say::Bold);
    }
    // What the story asks for.
    float at = y - 4 + where + gap;
    b.card(side, at, wide, task, 10);
    b.say(side + pad, at + 26, 20, sheet_heading(b), ui::L("Objective"), wide - 2 * pad, 0, Say::Bold);
    b.text(side + pad, at + 46, 22, 27, ink, on_one_line(v.objective), wide - 2 * pad, 4);
    // The other map, and the caravan.
    at += task + gap;
    const float tall = y + h + 4 - at;
    b.card(side, at, wide, tall, 10);
    for (const int i : {kMapAbove, kMapCaravan}) {
        const float high = (tall - 3 * 12) / 2, ry = at + 12 + (high + 12) * float(i - kMapAbove), cy = ry + high / 2 - (b.orange ? 2 : 0);
        const bool on = v.places[i].open, chosen = on && i == v.cursor, hover = on && b.zone(side + 12, ry, wide - 24, high, kMapPlace + i);
        b.row(side + 12, ry, wide - 24, high, chosen, on, hover, true);
        b.mark(i == kMapAbove ? "map" : "bus", side + 52, cy, 32, chosen ? b.look.on_ink : on ? sheet_heading(b) : b.look.off, b.row_cut(chosen));
        b.say(side + 84, cy, 25, b.row_ink(chosen, on), map_place(v.region, i), wide - 24 - 72 - 54, 0, Say::Bold);
        if (i == v.here) sheet_pin(b, side + wide - 46, cy, 28, chosen);
    }

    const bool back = !large_map(v.region) ? v.places[kMapAbove].open : v.here == kMapCaravan && v.places[kMapCaravan].open;
    if (back) b.action(C_B, large_map(v.region) ? ui::L("Stay here") : map_place(v.region, kMapAbove), kMapBack);
    b.action(C_A, stays ? ui::L("Stay here") : ui::L("Go there"), kMapGo);
    return b.end(v.dark);
}

} // namespace
} // namespace frontend::pause_menu
