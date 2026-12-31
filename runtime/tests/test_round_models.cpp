// Rounder models (video/round_models.h) and cleaner textures (video/clean_texture.h), without the game.
#include "video/clean_texture.h"
#include "video/round_models.h"

#include <algorithm>
#include <cstdio>
#include <map>

using namespace pica::round_models;

static int failures = 0;
#define CHECK(x) \
    do { \
        if (!(x)) std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x), failures++; \
    } while (0)

// As the game's: turned by a quarter, w is minus the depth.
static const Rows kRows = {{{0, 1.8f, 0, 0}, {-1.1f, 0, 0, 0}, {0, 0, 0.01f, 0.5f}, {0, 0, -1, 0}}};

static std::array<float, 4> clip(const Vec &p) {
    std::array<float, 4> c;
    for (size_t r = 0; r < 4; r++) c[r] = float(p.x * kRows[r][0] + p.y * kRows[r][1] + p.z * kRows[r][2] + kRows[r][3]);
    return c;
}

struct Shape {
    std::vector<std::array<Vec, 3>> triangles;
};

// Each triangle a draw of its own, as the game's short strips.
static void give(Models &m, const Shape &s) {
    m.begin();
    uint32_t index = 0;
    for (const auto &t : s.triangles) {
        m.draw(index, kRows, 1, index);
        for (const Vec &p : t) m.corner(clip(p).data());
        m.triangle(0, 1, 2);
        index++;
    }
    m.finish(480, 800);
}

static Vec back(const double c[4]) { // from clip space, the depth being w
    return {-c[1] / 1.1, c[0] / 1.8, -c[3]};
}

static Shape ball(const Vec &middle, double radius) {
    constexpr int kAround = 8, kUp = 6;
    const auto at = [&](int i, int j) {
        const double a = 2 * 3.14159265358979 * (i % kAround) / kAround, b = 3.14159265358979 * j / kUp;
        return middle + Vec{std::cos(a) * std::sin(b), std::cos(b), std::sin(a) * std::sin(b)} * radius;
    };
    Shape s;
    for (int j = 0; j < kUp; j++)
        for (int i = 0; i < kAround; i++) {
            if (j) s.triangles.push_back({at(i, j), at(i + 1, j), at(i, j + 1)});
            if (j < kUp - 1) s.triangles.push_back({at(i + 1, j), at(i + 1, j + 1), at(i, j + 1)});
        }
    return s;
}

// Where the line from the viewer through p meets the flat triangle: how far, in w; or 0.
static double met(const Vec &p, const std::array<Vec, 3> &t) {
    const Vec way = p * (-1 / p.z), n = cross(t[1] - t[0], t[2] - t[0]);
    const double w = dot(t[0], n) / dot(way, n);
    for (size_t k = 0; k < 3; k++)
        if (dot(cross(t[(k + 1) % 3] - t[k], way * w - t[k]), n) < -1e-9 * dot(n, n)) return 0;
    return w;
}

// The new corners of a shape: no gap between the triangles, and the depth of the flat model wherever it is seen.
// `whole`: how much of its corners must have it. Gives the farthest of the corners from `middle`, across the view.
static double corners_of(const Shape &s, double whole, const Vec &middle) {
    Models m;
    give(m, s);
    std::map<std::array<long, 3>, std::vector<Vec>> on_sides; // the new corners of each side, by the side's middle
    int over = 0, right = 0;
    double widest = 0;
    for (uint32_t d = 0; d < s.triangles.size(); d++) {
        uint32_t n = 0;
        if (!m.cuts(d, n)) continue;
        CHECK(n == 1);
        Models::Pieces out;
        m.cut(0, kRows, out);
        const auto &t = s.triangles[d];
        for (const auto &g : out.corner) {
            if (g.same >= 0) continue;
            CHECK(g.clip[3] > 0 && std::isfinite(g.clip[0] + g.clip[1] + g.clip[2]));
            const Vec p = back(g.clip);
            CHECK(std::fabs(g.clip[2] - (0.01f * p.z + 0.5)) < 1e-6); // z goes with w
            widest = std::max(widest, length(middle - unit(p) * dot(middle, unit(p))));
            double nearest = 1e9;
            for (const auto &o : s.triangles)
                if (const double w = met(p, o); w > 0) nearest = std::min(nearest, std::fabs(w + p.z));
            if (nearest < 1e9) over++, right += nearest < 1e-3;
            for (size_t k = 0; k < 3; k++) {
                if (g.part[k] != 0) continue;
                const Vec h = t[(k + 1) % 3] + t[(k + 2) % 3];
                on_sides[{std::lround(h.x * 100), std::lround(h.y * 100), std::lround(h.z * 100)}].push_back(p);
            }
        }
    }
    CHECK(over > 100 && right >= over * whole);
    if (right < over * whole) std::printf("  %d of %d\n", right, over);
    for (const auto &[side, points] : on_sides)
        for (const Vec &p : points) {
            size_t twins = 0;
            for (const Vec &q : points) twins += length(p - q) < 1e-6;
            CHECK(twins * 3 == points.size());
        }
    return widest;
}

static Shape both_ways(const Shape &s, bool mixed) { // each triangle with its back
    Shape to;
    for (size_t i = 0; i < s.triangles.size(); i++) {
        const auto &t = s.triangles[i];
        const std::array<Vec, 3> turned = {t[0], t[2], t[1]};
        if (mixed && i % 2) to.triangles.push_back(turned), to.triangles.push_back(t);
        else to.triangles.push_back(t), to.triangles.push_back(turned);
    }
    return to;
}

static void test_ball() {
    const Vec middle{1, 2, -40};
    const Shape s = ball(middle, 5);
    const double flat_edge = 5 * std::cos(3.14159265358979 / 8); // the middle of a side on its outline
    const double widest = corners_of(s, 0.9, middle);
    CHECK(widest > flat_edge && widest < 5.2);
    corners_of(both_ways(s, false), 0.9, middle);
    corners_of(both_ways(s, true), 0.9, middle);
    // a waist: its outline folds inwards; and the same triangles in the other order
    Shape waist;
    const auto at = [&](int i, int j) {
        const double a = 2 * 3.14159265358979 * (i % 10) / 10, y = j - 3, radius = 2 + y * y * 0.3;
        return middle + Vec{std::cos(a) * radius, y * 1.5, std::sin(a) * radius};
    };
    for (int j = 0; j < 6; j++)
        for (int i = 0; i < 10; i++) {
            waist.triangles.push_back({at(i, j), at(i + 1, j), at(i, j + 1)});
            waist.triangles.push_back({at(i + 1, j), at(i + 1, j + 1), at(i, j + 1)});
        }
    corners_of(waist, 0.9, middle);
    std::reverse(waist.triangles.begin(), waist.triangles.end());
    corners_of(waist, 0.9, middle);
}

static void test_whole_neighbour() {
    // a sheet that bends, then goes on flat: where the triangles that are cut meet the others, no new corner
    Shape s;
    const auto at = [](int i, int j) {
        const double a = std::min(i, 5) * 0.25;
        return Vec{std::sin(a) * 4 + std::max(i - 5, 0) * 2 * std::cos(1.25), std::cos(a) * 4 - std::max(i - 5, 0) * 2 * std::sin(1.25), -20.0 - j};
    };
    for (int i = 0; i < 9; i++)
        for (int j = 0; j < 3; j++) {
            s.triangles.push_back({at(i, j), at(i + 1, j), at(i, j + 1)});
            s.triangles.push_back({at(i + 1, j), at(i + 1, j + 1), at(i, j + 1)});
        }
    Models m;
    give(m, s);
    std::vector<Models::Pieces> pieces(s.triangles.size());
    std::vector<bool> cut(s.triangles.size());
    for (uint32_t d = 0; d < s.triangles.size(); d++) {
        uint32_t n = 0;
        cut[d] = m.cuts(d, n);
        if (cut[d]) m.cut(0, kRows, pieces[d]);
    }
    const auto same = [](const Vec &a, const Vec &b) { return length(a - b) < 1e-9; };
    int met = 0;
    for (size_t d = 0; d < cut.size(); d++)
        for (size_t o = 0; o < cut.size(); o++) {
            if (!cut[d] || cut[o]) continue;
            for (size_t k = 0; k < 3; k++) {
                int common = 0;
                for (const Vec &q : s.triangles[o]) common += same(q, s.triangles[d][(k + 1) % 3]) || same(q, s.triangles[d][(k + 2) % 3]);
                if (common < 2) continue;
                met++;
                for (int i = 0; i <= kCut; i++)
                    for (int j = 0, c = i * (kCut + 1) - i * (i - 1) / 2; j <= kCut - i; j++, c++)
                        if ((k == 0 ? kCut - i - j : k == 1 ? i : j) == 0) CHECK(pieces[d].corner[c].same >= 0 && pieces[d].corner[c].same != int(k));
            }
        }
    CHECK(met >= 3);
}

static void test_strip_joint() {
    // a triangle with a point twice, between two strips of a ball: all its pieces are one point
    Shape s = ball({0, 0, -40}, 5);
    const size_t joint = s.triangles.size();
    s.triangles.push_back({s.triangles[20][0], s.triangles[20][1], s.triangles[20][0]});
    Models m;
    give(m, s);
    uint32_t n = 0;
    CHECK(m.cuts(uint32_t(joint), n));
    Models::Pieces out;
    m.cut(0, kRows, out);
    for (const auto &of : out.of) CHECK(out.corner[of[0]].same == 0 && out.corner[of[1]].same == 0 && out.corner[of[2]].same == 0);
    // a thin one, whose two corners are only near each other, is still painted
    s.triangles.back()[2] = s.triangles[20][0] + Vec{0, 0.0005, 0};
    give(m, s);
    CHECK(m.cuts(uint32_t(joint), n));
    m.cut(0, kRows, out);
    bool one = false, other = false;
    for (const auto &c : out.corner) one |= c.same == 1, other |= c.same == 2;
    CHECK(one && other);
}

static void test_behind() {
    // a hollow of the ground that goes on behind the viewer
    Shape s;
    const auto at = [](int x, int z) { return Vec{x * 6.0 - 18, -4 + (x - 3) * (x - 3) * 0.3, 9.0 - z * 6}; };
    for (int i = 0; i < 6; i++)
        for (int j = 0; j < 6; j++) {
            s.triangles.push_back({at(i, j), at(i + 1, j), at(i, j + 1)});
            s.triangles.push_back({at(i + 1, j), at(i + 1, j + 1), at(i, j + 1)});
        }
    Models m;
    give(m, s);
    int before = 0, right = 0;
    for (uint32_t d = 0; d < s.triangles.size(); d++) {
        uint32_t n = 0;
        if (!m.cuts(d, n)) continue;
        Models::Pieces out;
        m.cut(0, kRows, out);
        bool crosses = false, all = true;
        for (const Vec &p : s.triangles[d]) crosses |= p.z >= 0, all &= p.z >= 0;
        if (!crosses || all) continue;
        for (const auto &g : out.corner) {
            if (g.same >= 0 || !(g.clip[3] > 0)) continue;
            const Vec p = back(g.clip);
            double nearest = 1e9;
            for (const auto &o : s.triangles)
                if (const double w = met(p, o); w > 0) nearest = std::min(nearest, std::fabs(w + p.z));
            if (nearest < 1e9) before++, right += nearest < 1e-3;
        }
    }
    CHECK(before > 20 && right >= before * 0.9);
    if (right < before * 0.9) std::printf("  %d of %d\n", right, before);
}

static void test_flat_and_sharp() {
    Models m;
    uint32_t n = 0;
    // a ground of many triangles stays as it is
    Shape ground;
    for (int i = 0; i < 6; i++)
        for (int j = 0; j < 6; j++) {
            const auto at = [](int x, int z) { return Vec{x * 3.0 - 9, -4 + x * 0.1, -20 - z * 3.0}; };
            ground.triangles.push_back({at(i, j), at(i + 1, j), at(i, j + 1)});
            ground.triangles.push_back({at(i + 1, j), at(i + 1, j + 1), at(i, j + 1)});
        }
    give(m, ground);
    for (uint32_t d = 0; d < ground.triangles.size(); d++) CHECK(!m.cuts(d, n));
    // so does a box
    Shape box;
    const auto corner = [](int c) { return Vec{c & 1 ? 2.0 : -2.0, c & 2 ? 2.0 : -2.0, c & 4 ? -22.0 : -18.0}; };
    for (const auto &q : {std::array{0, 1, 3, 2}, {5, 4, 6, 7}, {4, 0, 2, 6}, {1, 5, 7, 3}, {2, 3, 7, 6}, {4, 5, 1, 0}}) {
        box.triangles.push_back({corner(q[0]), corner(q[1]), corner(q[2])});
        box.triangles.push_back({corner(q[0]), corner(q[2]), corner(q[3])});
    }
    give(m, box);
    for (uint32_t d = 0; d < box.triangles.size(); d++) CHECK(!m.cuts(d, n));
}

static void test_steady() {
    // Far away it needs no cut; but a draw that was cut goes on, for the in-between frames.
    Models near_first, far_only;
    uint32_t n = 0;
    give(far_only, ball({0, 0, -20000}, 5));
    CHECK(!far_only.cuts(20, n));
    give(near_first, ball({0, 0, -40}, 5));
    CHECK(near_first.cuts(20, n));
    give(near_first, ball({0, 0, -20000}, 5));
    CHECK(near_first.cuts(20, n));
    // an empty list, and one cut short
    near_first.begin();
    near_first.finish(480, 800);
    CHECK(!near_first.cuts(0, n));
}

static void test_clean_texture() {
    using namespace ntr::clean;
    Picture in(16, 16);
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) in.at(x, y) = x < 8 ? Pixel{20, 10, 5, 31} : Pixel{5, 10, 20, 31};
    const Picture out = clean(in, {});
    CHECK(out.w == 64 && out.h == 64);
    for (int y = 0; y < 64; y++) {
        CHECK(std::fabs(out.at(8, y).r - 20) < 0.01f && std::fabs(out.at(56, y).b - 20) < 0.01f);
        for (int x = 0; x < 64; x++) CHECK(out.at(x, y).a == 31);
    }
}

int main() {
    test_ball();
    test_behind();
    test_whole_neighbour();
    test_strip_joint();
    test_flat_and_sharp();
    test_steady();
    test_clean_texture();
    if (!failures) std::printf("round_models: ok\n");
    return failures != 0;
}
