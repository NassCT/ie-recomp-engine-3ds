// Rounder models (video/round_models.h) and cleaner textures (video/clean_texture.h), without the game.
#include "video/clean_texture.h"
#include "video/round_models.h"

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

static void test_ball() {
    const Vec middle{1, 2, -40};
    const Shape s = ball(middle, 5);
    Models m;
    give(m, s);
    double worst = 0, flat_worst = 0;
    int inside = 0; // the ball: at the flat model's depth
    std::map<std::array<long, 3>, std::vector<Vec>> on_sides; // the new corners of each side, by the side's middle
    for (uint32_t d = 0; d < s.triangles.size(); d++) {
        uint32_t n = 0;
        CHECK(m.cuts(d, n) && n == 1);
        Models::Pieces out;
        m.cut(0, kRows, out);
        for (const auto &g : out.corner) {
            if (g.same >= 0) continue;
            const Vec p = back(g.clip);
            const auto &t = s.triangles[d];
            const Vec flat = t[0] * g.part[0] + t[1] * g.part[1] + t[2] * g.part[2] - middle, round = middle + unit(flat) * 5;
            // it is seen where the ball's point is
            worst = std::max(worst, length(round - unit(p) * dot(round, unit(p))));
            flat_worst = std::max(flat_worst, 5 - length(flat));
            // but as far as the flat model, or as the ball past its edge: both its measures of depth
            const double far = length(p - middle);
            CHECK(far > 4 && far < 5.3);
            inside += far < 4.9;
            CHECK(std::fabs(g.clip[2] - (0.01f * p.z + 0.5)) < 1e-6);
            for (size_t k = 0; k < 3; k++) {
                if (g.part[k] != 0) continue;
                const Vec h = t[(k + 1) % 3] + t[(k + 2) % 3];
                on_sides[{std::lround(h.x * 100), std::lround(h.y * 100), std::lround(h.z * 100)}].push_back(p);
            }
        }
    }
    CHECK(flat_worst > 0.5 && worst < 0.2);
    CHECK(inside > 100);
    // no gap: the two triangles of a side have the same corners on it
    for (const auto &[side, points] : on_sides) {
        CHECK(points.size() == 6);
        for (const Vec &p : points) {
            int twins = 0;
            for (const Vec &q : points) twins += length(p - q) < 1e-6;
            CHECK(twins == 2);
        }
    }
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
    test_flat_and_sharp();
    test_steady();
    test_clean_texture();
    if (!failures) std::printf("round_models: ok\n");
    return failures != 0;
}
