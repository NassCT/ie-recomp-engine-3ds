// The sides of the map to travel by (game/map_page.h) in a wide window. Its picture is 4:3: carried on column by column it
// is only streaks, and nothing beside it is black bands. It is put here in the middle of a larger one, made from the
// player's own cartridge: what is beside it is its own edge out of focus, which begins a little inside the map, so that no
// line shows where it ends. Nothing the game draws over the map is covered. Colours only, so that it is tested without a
// window.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace frontend {

struct MapCanvas {
    static constexpr int kW = 320, kH = 240; // the map's picture
    static constexpr int kOver = 15;          // of its columns on each side, those that are more and more out of focus

    int side = 0, above = 0; // around it, in its own pixels
    std::vector<uint32_t> pixels; // RGBA bytes

    int width() const { return kW + 2 * side; }
    int height() const { return kH + 2 * above; }
};

namespace map_sides {

struct Colour {
    float r = 0, g = 0, b = 0;
    Colour operator+(Colour o) const { return {r + o.r, g + o.g, b + o.b}; }
    Colour operator-(Colour o) const { return {r - o.r, g - o.g, b - o.b}; }
    Colour operator*(float k) const { return {r * k, g * k, b * k}; }
};

struct Plane {
    int w = 0, h = 0;
    std::vector<Colour> at;
    Plane(int width, int height) : w(width), h(height), at(size_t(width) * size_t(height)) {}
    Colour &operator()(int x, int y) { return at[size_t(y) * size_t(w) + size_t(x)]; }
    const Colour &operator()(int x, int y) const { return at[size_t(y) * size_t(w) + size_t(x)]; }
    Plane turned() const {
        Plane out(h, w);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) out(y, x) = (*this)(x, y);
        return out;
    }
};

// A place past an end comes back from it: 0 1 2 | 2 1 0 | 0 1 ...
inline int mirrored(int i, int n) {
    i = i < 0 ? -1 - i : i;
    i %= 2 * n;
    return i < n ? i : 2 * n - 1 - i;
}

// Three passes of a plain mean, next to a Gaussian of that width.
inline Plane blurred(const Plane &in, float sigma) {
    const int r = std::max(1, int(std::lround((std::sqrt(4 * sigma * sigma + 1) - 1) / 2)));
    Plane now = in;
    for (int way = 0; way < 2; way++) {
        for (int pass = 0; pass < 3; pass++) {
            Plane next(now.w, now.h);
            for (int y = 0; y < now.h; y++) {
                Colour sum;
                for (int i = -r; i <= r; i++) sum = sum + now(mirrored(i, now.w), y);
                for (int x = 0; x < now.w; x++) {
                    next(x, y) = sum * (1.0f / float(2 * r + 1));
                    sum = sum + now(mirrored(x + r + 1, now.w), y) - now(mirrored(x - r, now.w), y);
                }
            }
            now = std::move(next);
        }
        now = now.turned();
    }
    return now;
}

inline uint32_t packed(Colour c) {
    const auto part = [](float v) { return uint32_t(std::clamp(v + 0.5f, 0.0f, 255.0f)); };
    return part(c.r) | part(c.g) << 8 | part(c.b) << 16 | 0xFF000000u;
}

// How much out of focus, `away` pixels out of the map (less than 0: inside it).
inline float softness(float away) {
    constexpr float kAtEdge = 6, kMore = 0.2f;
    if (away >= 0) return kAtEdge + kMore * away;
    const float t = std::max(0.0f, 1 + away / MapCanvas::kOver);
    return kAtEdge * t * t;
}

} // namespace map_sides

// `picture`: kW x kH, RGBA bytes. `sea`: an island, or Japan, whose edges are water: an edge is carried on there, where
// another map is seen back from it, or its islands would be twice.
inline MapCanvas map_canvas(const std::vector<uint32_t> &picture, bool sea, int side, int above) {
    using namespace map_sides;
    constexpr int W = MapCanvas::kW, H = MapCanvas::kH;
    MapCanvas out;
    if (picture.size() != size_t(W * H)) return out;
    out.side = std::max(0, side), out.above = std::max(0, above);
    Plane all(out.width(), out.height());
    const auto inside = [&](int i, int n) { return sea ? std::clamp(i, 0, n - 1) : mirrored(i, n); };
    for (int y = 0; y < all.h; y++)
        for (int x = 0; x < all.w; x++) {
            const uint32_t c = picture[size_t(inside(y - out.above, H) * W + inside(x - out.side, W))];
            const auto part = [&](int shift) { return float(c >> shift & 255); };
            all(x, y) = {part(0), part(8), part(16)};
        }
    constexpr std::array<float, 6> kSoft = {0, 1.2f, 3, 6, 11, 17};
    std::vector<Plane> level = {all};
    for (size_t i = 1; i < kSoft.size(); i++) level.push_back(blurred(all, kSoft[i]));
    out.pixels.resize(all.at.size());
    for (int y = 0; y < all.h; y++)
        for (int x = 0; x < all.w; x++) {
            int away = -W; // from the last column of the map, on a side that has something beside it
            if (out.side) away = std::max(out.side - 1 - x, x - out.side - W);
            // Over or under the map: from sharp, as the map itself does not change there.
            const int apart = out.above ? std::max(out.above - y, y - out.above - H + 1) : 0;
            const float around = apart > 0 ? std::min(0.5f * float(apart), softness(float(apart))) : 0;
            const float soft = std::min(std::max(softness(float(away + 1)), around), kSoft.back() - 0.001f);
            size_t i = 0;
            while (soft >= kSoft[i + 1]) i++;
            const float t = (soft - kSoft[i]) / (kSoft[i + 1] - kSoft[i]);
            out.pixels[size_t(y) * size_t(all.w) + size_t(x)] = packed(level[i](x, y) * (1 - t) + level[i + 1](x, y) * t);
        }
    return out;
}

// How the screen shows the map's picture now: times `light`, plus `white`, as a fade does. Found on its first and last
// columns. `there`: what is on the screen is that picture, and not another region's or another scene.
struct MapShown {
    bool there = false;
    float light = 0, white = 0; // of 1
    std::vector<char> over;      // where the game draws something over the map (a name, a button): 2, left as it is; 1, next to it

    bool operator==(const MapShown &) const = default;
};

constexpr int kMapEdges = 2 * MapCanvas::kOver; // the first columns and the last ones, in one row

// The map's picture and the screen, both kMapEdges x kH. `button`: the first line of the button the game has in the
// lower right corner, if it has one.
inline MapShown map_shown(const std::vector<uint32_t> &map, const std::vector<uint32_t> &screen, int button = MapCanvas::kH) {
    MapShown out;
    if (map.size() != size_t(kMapEdges * MapCanvas::kH) || map.size() != screen.size()) return out;
    std::vector<char> left_out(map.size(), 0);
    float k = 0, c = 0;
    const auto apart = [&](size_t i) {
        float most = 0;
        for (int s = 0; s < 24; s += 8) most = std::max(most, std::abs(float(map[i] >> s & 255) * k + c - float(screen[i] >> s & 255)));
        return most;
    };
    for (int pass = 0; pass < 2; pass++) { // the second without what fits least
        double n = 0, sx = 0, sy = 0, xx = 0, xy = 0;
        for (size_t i = 0; i < map.size(); i++) {
            if (left_out[i]) continue;
            for (int s = 0; s < 24; s += 8) {
                const double x = map[i] >> s & 255, y = screen[i] >> s & 255;
                n++, sx += x, sy += y, xx += x * x, xy += x * y;
            }
        }
        if (n < double(map.size())) return out;
        const double spread = n * xx - sx * sx;
        k = spread > 0 ? float((n * xy - sx * sy) / spread) : 0;
        c = float((sy - double(k) * sx) / n);
        double off = 0;
        size_t counted = 0;
        for (size_t i = 0; i < map.size(); i++) {
            const float most = apart(i);
            left_out[i] = most > 16;
            if (!left_out[i]) off += most, counted++;
        }
        if (pass) out.there = counted * 4 >= map.size() * 3 && off < 8.0 * double(counted);
    }
    out.there = out.there && k > -0.05f && k < 1.1f && c > -16;
    out.light = std::clamp(k, 0.0f, 1.0f), out.white = std::clamp(c / 255, 0.0f, 1.0f);
    // The game draws some places again over the map, a little unlike it: that is still the map. A name is very unlike it in
    // places, with the rest of it around them. The button of the corner may be dark on a dark map: nothing but it is there.
    const float unlike = 4 + 8 * out.light;
    out.over.assign(map.size(), 0);
    for (int y = 0; y < MapCanvas::kH; y++)
        for (int x = 0; x < kMapEdges; x++) {
            const bool corner = y >= button && x >= MapCanvas::kOver;
            if (apart(size_t(y * kMapEdges + x)) <= (corner ? unlike : 4 + 106 * out.light)) continue;
            const int around = corner ? 1 : 4;
            const int first = x < MapCanvas::kOver ? 0 : MapCanvas::kOver, last = first + MapCanvas::kOver - 1;
            for (int j = std::max(0, y - around); j <= std::min(MapCanvas::kH - 1, y + around); j++)
                for (int i = std::max(first, x - around); i <= std::min(last, x + around); i++) {
                    char &over = out.over[size_t(j * kMapEdges + i)];
                    if (apart(size_t(j * kMapEdges + i)) > unlike) over = 2;
                    else if (std::abs(i - x) <= 1 && std::abs(j - y) <= 1) over = std::max(over, char(1));
                }
        }
    return out;
}

// The canvas as the window draws it over the screen: as lit as the map, clear where the map is not to change. RGBA bytes.
inline std::vector<uint32_t> map_lit(const MapCanvas &c, const MapShown &shown) {
    constexpr int kFirst = 4; // columns from clear to whole: the window may enlarge the map in another way
    std::vector<uint32_t> out(c.pixels.size());
    for (int y = 0; y < c.height(); y++)
        for (int x = 0; x < c.width(); x++) {
            const int mx = x - c.side, my = y - c.above, inside = std::min(mx, MapCanvas::kW - 1 - mx);
            uint32_t alpha = 255;
            if (inside >= 0 && my >= 0 && my < MapCanvas::kH) {
                const int column = mx < MapCanvas::kW / 2 ? mx : mx - MapCanvas::kW + kMapEdges;
                const int over = inside < MapCanvas::kOver ? shown.over[size_t(my * kMapEdges + column)] : 2;
                alpha = over == 2 ? 0 : uint32_t(255 * std::min(kFirst, MapCanvas::kOver - inside) / kFirst) >> over;
            }
            const size_t i = size_t(y) * size_t(c.width()) + size_t(x);
            uint32_t lit = alpha << 24;
            for (int s = 0; s < 24; s += 8) lit |= uint32_t(std::clamp(float(c.pixels[i] >> s & 255) * shown.light + 255 * shown.white + 0.5f, 0.0f, 255.0f)) << s;
            out[i] = lit;
        }
    return out;
}

} // namespace frontend
