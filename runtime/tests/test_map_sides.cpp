// What is beside the map to travel by (frontend/map_sides.h), on maps made here: no data of the game.
#include "../src/frontend/map_sides.h"

#include <cstdio>

using namespace frontend;

static int failures = 0;
static void check(bool ok, const char* what) {
    if (!ok) std::printf("FAILED: %s\n", what), failures++;
}

static uint32_t colour(int r, int g, int b) { const auto whole = [](int v) { return uint32_t(v * 255 / 31); };
    return whole(r) | whole(g) << 8 | whole(b) << 16 | 0xFF000000u; }
static int part(uint32_t c, int shift) { return int(c >> shift & 255); }
static int apart(uint32_t a, uint32_t b) {
    return std::max({std::abs(part(a, 0) - part(b, 0)), std::abs(part(a, 8) - part(b, 8)), std::abs(part(a, 16) - part(b, 16))});
}

int main() {
    constexpr int W = MapCanvas::kW, H = MapCanvas::kH;
    constexpr int kOver = MapCanvas::kOver;
    // A sea in two blues, with a small land near its left edge; a town in small squares.
    std::vector<uint32_t> sea(size_t(W * H)), town(size_t(W * H));
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            uint32_t c = y < 100 ? colour(12, 20, 27) : colour(4, 14, 23);
            if (x > 10 && x < 40 && y > 140 && y < 180) c = colour(20, 12, 4);
            sea[size_t(y * W + x)] = c;
            town[size_t(y * W + x)] = ((x / 4 + y / 4) & 1) ? colour(28, 28, 28) : colour(4, 10, 4);
        }
    const auto at = [](const MapCanvas& m, int x, int y) { return m.pixels[size_t((y + m.above) * m.width() + x + m.side)]; };

    for (const bool water : {true, false}) {
        const std::vector<uint32_t>& map = water ? sea : town;
        for (const int above : {0, 7}) {
            const MapCanvas m = map_canvas(map, water, 96, above);
            check(m.width() == W + 192 && m.height() == H + 2 * above && m.pixels.size() == size_t(m.width() * m.height()), "size");
            bool same = true;
            const int first = above ? kOver : 0;
            for (int y = first; y < H - first; y++)
                for (int x = kOver; x < W - kOver; x++) same = same && at(m, x, y) == map[size_t(y * W + x)];
            check(same, "the map does not change, but for its last columns");
        }
    }
    const MapCanvas m = map_canvas(sea, true, 96, 0);
    bool water = true;
    for (int x = -96; x < 0; x++)
        for (int y = 0; y < H; y++) water = water && part(at(m, x, y), 0) < 115;  // the land is red
    check(water, "no second land beside the map of Japan");

    // Out of focus little by little, from inside the map: the squares are less and less unlike.
    const MapCanvas t = map_canvas(town, false, 43, 0);
    const auto contrast = [&](int x) {
        int most = 0;
        for (int y = 20; y < H - 20; y++) most = std::max(most, apart(at(t, x, y), at(t, x, y - 4)));
        return most;
    };
    check(contrast(kOver) > 180 && contrast(kOver - 2) > 150, "sharp inside");
    check(contrast(0) < 60 && contrast(W - 1) < 60 && contrast(-20) < 12, "out of focus at the edge and beside it");
    bool less = true;
    for (int x = kOver; x > -43; x--) less = less && contrast(x - 1) <= contrast(x) + 20;
    check(less, "no line where it begins nor where the map ends");
    const MapCanvas tall = map_canvas(town, false, 0, 40);
    const auto across = [&](int y) { return apart(at(tall, W / 2, y), at(tall, W / 2 + 4, y)); };
    check(across(0) > 180 && across(-1) > 120 && across(-4) < across(-1) && across(-30) < 12, "no line over the map in a tall window");
    check(map_canvas({}, true, 43, 0).pixels.empty(), "no picture");

    // How the game shows it.
    std::vector<uint32_t> edges, screen;
    for (int y = 0; y < H; y++)
        for (int i = 0; i < kMapEdges; i++) edges.push_back(town[size_t(y * W + (i < kOver ? i : W - kMapEdges + i))]);
    const auto lit = [&](float k, float c) {
        screen = edges;
        for (size_t i = 0; i < edges.size(); i++) {
            screen[i] = 0;
            for (int s = 0; s < 24; s += 8) screen[i] |= uint32_t(float(part(edges[i], s)) * k + c) << s;
        }
        return map_shown(edges, screen);
    };
    const auto none = [](const MapShown& s) { return std::count(s.over.begin(), s.over.end(), 0) == long(s.over.size()); };
    MapShown shown = lit(1, 0);
    check(shown.there && shown.light > 0.98f && shown.white < 0.02f && none(shown), "as it is");
    shown = lit(0.5f, 0);
    check(shown.there && std::abs(shown.light - 0.5f) < 0.03f && shown.white < 0.02f && none(shown), "a fade to black");
    shown = lit(0.25f, 191);
    check(shown.there && std::abs(shown.light - 0.25f) < 0.03f && std::abs(shown.white - 0.75f) < 0.03f && none(shown), "a fade to white");
    shown = lit(0, 0);
    check(shown.there && shown.light < 0.01f && shown.white < 0.01f, "black");

    // A button on the last columns, not at the very edge: left as it is, and the pixels around it.
    lit(1, 0);
    for (int y = 150; y < 170; y++)
        for (int i = kOver; i < kMapEdges - 2; i++) screen[size_t(y * kMapEdges + i)] = y % 4 ? 0x202040 : 0x506030;
    shown = map_shown(edges, screen, 150);
    check(shown.there && shown.light > 0.95f, "a button at the edge");
    const std::vector<uint32_t> over = map_lit(t, shown);
    const auto alpha = [&](int x, int y) { return int(over[size_t(y * t.width() + x + t.side)] >> 24); };
    check(alpha(W - 5, 160) == 0 && alpha(W - 3, 149) == 127 && alpha(W - 1, 160) == 255, "the button is not covered");
    check(alpha(W - 5, 140) == 255 && alpha(3, 160) == 255 && alpha(-1, 160) == 255 && alpha(W, 160) == 255, "all around it is");
    check(alpha(kOver, 160) == 0 && alpha(W / 2, 20) == 0 && alpha(kOver - 1, 20) < 128, "nothing over the rest of the map");

    // A name near the left edge, half as lit: its letters and their outline are left alone, the map around them is not.
    lit(0.5f, 0);
    for (int y = 60; y < 70; y++)
        for (int i = 4; i < kOver; i++) screen[size_t(y * kMapEdges + i)] = (i + y) % 3 ? 0x7F7F7F : 0x7F4000;
    shown = map_shown(edges, screen);
    const std::vector<uint32_t> named = map_lit(t, shown);
    const auto clear = [&](int x, int y) { return int(named[size_t(y * t.width() + x + t.side)] >> 24) == 0; };
    int covered = 0;
    for (int y = 60; y < 70; y++)
        for (int x = 4; x < kOver; x++) covered += !clear(x, y);
    check(shown.there && covered == 0, "a name is not covered");
    check(!clear(1, 50) && !clear(1, 80) && !clear(W - 3, 65), "all around it is");

    lit(1, 0);
    for (size_t i = 0; i < 40 * kMapEdges; i++) screen[i] = edges[i] + 0x202020 * (i & 1) * (part(edges[i], 0) < 200);
    shown = map_shown(edges, screen);
    check(shown.there && none(shown), "a part of the map drawn again, a little unlike");

    for (size_t i = 0; i < edges.size(); i++) screen[i] = (i / 7) & 1 ? 0xE0E0E0 : 0x205020;
    check(!map_shown(edges, screen).there, "another picture");
    check(!map_shown(edges, {}).there, "no screen");

    if (!failures) std::printf("ok\n");
    return failures != 0;
}
