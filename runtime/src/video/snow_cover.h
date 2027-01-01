#pragma once
// The snow that lies, for the weather that knows the scenery (weather_volume.h): everything that faces up is drawn again
// in white, through the holes of what it is painted with. It comes by patches, and not under a roof.
#include "weather_volume.h"

namespace pica::weather {

inline constexpr float kPerson = 3.2f; // what is smaller and leans is a person, a flat picture

// Under a roof there is no snow; a person is no roof, nor is a cable, nor the top of a tree: it goes on all around.
inline float sheltered(const Volume &v, const std::array<float, 3> &p) {
    float roof = v.relief.roof(p[0], p[2]);
    for (const auto &[dx, dz] : {std::pair{2.2f, 0.0f}, {-2.2f, 0.0f}, {0.0f, 2.2f}, {0.0f, -2.2f}}) roof = std::min(roof, v.relief.roof(p[0] + dx, p[2] + dz));
    return roof == kNoGround ? 0 : smooth((roof - p[1] - 2.6f) / .8f);
}
// How much of it lies at a point, 0 to 1: by patches.
inline float lies(const Volume &v, const std::array<float, 3> &p) {
    const double x = double(p[0]), z = double(p[2]);
    const float drift = .7f * soft_noise(x / 5.3, z / 4.7, 101) + .3f * soft_noise(x / 2.1, z / 1.9, 102);
    return smooth((drift - (1 - v.snow.much() * 1.25f) + .12f) / .34f) * (1 - sheltered(v, p));
}
// The shadows of who stands there: of all the marks, those left ahead.
inline void find_shadows(Volume &v, const Camera &c) {
    const Unproject back(c);
    for (Volume::Shape &s : v.marks) {
        s.ahead = s.clip[0][3] > 0 && s.clip[1][3] > 0 && s.clip[2][3] > 0;
        if (!s.ahead) continue;
        for (size_t i = 0; i < 3; i++) s.at[i] = back.world(s.clip[i]);
        const auto &[a, b, d] = s.at;
        const float low = std::min({a[1], b[1], d[1]}), high = std::max({a[1], b[1], d[1]});
        const float wide = std::max({std::hypot(a[0] - b[0], a[2] - b[2]), std::hypot(b[0] - d[0], b[2] - d[2]), std::hypot(d[0] - a[0], d[2] - a[2])});
        s.ahead = high - low <= .1f && wide <= kPerson && std::fabs(low - v.ground.under(a[0], a[2], v.relief.floor)) <= .3f;
    }
}
// Those who walk tread the snow. Each shadow is a square of two triangles: its middle is that of their longest side.
inline void tread(Volume &v, float snow, double seconds) {
    std::vector<std::array<float, 3>> standing;
    for (const Volume::Shape &s : v.marks) {
        if (!s.ahead) continue;
        std::array<float, 3> middle{};
        float most = 0;
        for (size_t i = 0; i < 3; i++) {
            const auto &p = s.at[i], &q = s.at[(i + 1) % 3];
            if (const float d = std::hypot(p[0] - q[0], p[2] - q[2]); d > most) most = d, middle = {(p[0] + q[0]) / 2, (p[1] + q[1]) / 2, (p[2] + q[2]) / 2};
        }
        const auto same = [&](const auto &o) { return std::hypot(o[0] - middle[0], o[2] - middle[2]) < .2f; };
        if (most > .4f && std::none_of(standing.begin(), standing.end(), same)) standing.push_back(middle);
    }
    v.prints.walk(standing, snow, seconds);
}
// The footprints: a hollow in the shade, and a little snow pushed up around it. `out(number, corners)`.
template <class Out>
void footprints(const Volume &v, const Camera &c, const Air &air, Tint light, Out &&out) {
    for (uint32_t n = 0; n < Footprints::kMost; n++) {
        const Footprints::Print &p = v.prints.prints()[n];
        const float deep = v.prints.deep(p);
        if (deep <= 0) continue;
        const float much = smooth(deep * 1.5f) * lies(v, p.at);
        if (much < .02f) continue;
        const auto corner = [&](float along, float across, Tint colour, float alpha) {
            const float at[3] = {p.at[0] + p.ux * along - p.uz * across, p.at[1] + .02f, p.at[2] + p.uz * along + p.ux * across};
            float e[3];
            for (int r = 0; r < 3; r++) e[r] = .9965f * (c.view[r][0] * at[0] + c.view[r][1] * at[1] + c.view[r][2] * at[2] + c.view[r][3]);
            Corner k;
            for (int r = 0; r < 4; r++) k.clip[r] = c.projection[r][0] * e[0] + c.projection[r][1] * e[1] + c.projection[r][2] * e[2] + c.projection[r][3];
            const Tint seen = daylight::mix(colour, kMist, 1 - kept(e[2] < 0 ? -e[2] : 0, c.look, air.fog)) * light;
            k.rgba[0] = std::min(1.0f, seen.r), k.rgba[1] = std::min(1.0f, seen.g), k.rgba[2] = std::min(1.0f, seen.b), k.rgba[3] = alpha * much;
            return k;
        };
        constexpr Tint shade{.46f, .54f, .72f}, edge{.98f, 1, 1};
        const Corner middle = corner(0, 0, shade, .66f);
        if (!(middle.clip[3] > .2f * c.look) || std::fabs(middle.clip[0]) > 1.6f * middle.clip[3] || std::fabs(middle.clip[1]) > 2.8f * middle.clip[3]) continue;
        uint32_t id = n * kPrintTriangles;
        for (uint32_t s = 0; s < kPrintSides; s++) {
            const auto ring = [&](uint32_t t, float wide, Tint colour, float alpha) {
                const float turn = float(t) * 6.2831853f / float(kPrintSides);
                return corner(std::cos(turn) * Footprints::kLong * wide, std::sin(turn) * Footprints::kWide * wide, colour, alpha);
            };
            const Corner a = ring(s, .85f, shade, .60f), b = ring(s + 1, .85f, shade, .60f), d = ring(s, 1.35f, edge, 0), e = ring(s + 1, 1.35f, edge, 0);
            out(id++, middle, a, b), out(id++, a, d, b), out(id++, b, d, e);
        }
    }
}

// `out(shape, corners, paint)`: each piece, its colour at its corners and its place on what it is painted with.
// `holes(shape)`: whether what it is painted with has some, as leaves do. `all`: as for the light of the lamps.
template <class Holes, class Out>
class SnowCover {
public:
    SnowCover(const Volume &v, const Camera &c, const Air &air, Tint light, bool all, Holes &holes, Out &out)
        : v_(v), c_(c), fog_(air.fog), light_(light), all_(all), holes_(holes), out_(out) {}
    void draw() {
        for (const Volume::Shape &s : v_.seen)
            if (s.ahead) shape(s);
        // The shadows of who stands there, that the snow covered: dark on it too.
        shadow_ = true, faces_ = 1;
        for (const Volume::Shape &s : v_.marks)
            if (s.ahead) shape_ = &s, whole(s);
    }

private:
    using P = std::array<float, 3>;
    struct Point {
        P at;
        float u, v;
    };
    // Pieces no longer than this, wherever the camera is: between two pictures the same ones are found again.
    static constexpr float kPatch = 3;
    static float far(const P &a, const P &b) { return length(a[0] - b[0], a[1] - b[1], a[2] - b[2]); }

    void shape(const Volume::Shape &s) {
        const auto &[a, b, c] = s.at;
        const float size = std::max({far(a, b), far(b, c), far(c, a)});
        if (!(size < 200)) return;
        const float ux = b[0] - a[0], uy = b[1] - a[1], uz = b[2] - a[2], vx = c[0] - a[0], vy = c[1] - a[1], vz = c[2] - a[2];
        const float nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx, n = length(nx, ny, nz);
        if (!(n > 1e-6f)) return;
        const float up = std::fabs(ny) / n;
        if (up < .45f || (size < kPerson && up < .9f)) return;
        faces_ = smooth((up - .45f) / .35f), shape_ = &s;
        if (a[1] > v_.relief.floor + 1.5f && holes_(s)) faces_ *= .5f; // leaves stay green under it
        whole(s);
    }
    void whole(const Volume::Shape &s) {
        const auto point = [&](size_t i) { return Point{s.at[i], s.paint[i][0], s.paint[i][1]}; };
        piece(point(0), point(1), point(2), 0);
    }
    void piece(const Point &a, const Point &b, const Point &c, int depth) {
        if (!all_ && off_picture(c_, a.at, b.at, c.at)) return;
        const float ab = far(a.at, b.at), bc = far(b.at, c.at), ca = far(c.at, a.at), most = std::max({ab, bc, ca});
        if (most > kPatch && depth < 16) {
            const auto half = [](const Point &p, const Point &q) {
                return Point{{(p.at[0] + q.at[0]) / 2, (p.at[1] + q.at[1]) / 2, (p.at[2] + q.at[2]) / 2}, (p.u + q.u) / 2, (p.v + q.v) / 2};
            };
            if (ab == most) { const Point m = half(a, b); piece(a, m, c, depth + 1), piece(m, b, c, depth + 1); }
            else if (bc == most) { const Point m = half(b, c); piece(a, b, m, depth + 1), piece(a, m, c, depth + 1); }
            else { const Point m = half(c, a); piece(a, b, m, depth + 1), piece(m, b, c, depth + 1); }
            return;
        }
        const Point *p[3] = {&a, &b, &c};
        Corner k[3];
        float paint[3][2];
        for (int i = 0; i < 3; i++) k[i] = corner(p[i]->at), paint[i][0] = p[i]->u, paint[i][1] = p[i]->v;
        out_(*shape_, k, paint);
    }
    // A little nearer the eye than what it covers, to win over it.
    Corner corner(const P &p) const {
        float v[3];
        for (int r = 0; r < 3; r++) v[r] = (shadow_ ? .996f : .998f) * (c_.view[r][0] * p[0] + c_.view[r][1] * p[1] + c_.view[r][2] * p[2] + c_.view[r][3]);
        Corner k;
        for (int r = 0; r < 4; r++) k.clip[r] = c_.projection[r][0] * v[0] + c_.projection[r][1] * v[1] + c_.projection[r][2] * v[2] + c_.projection[r][3];
        const double x = double(p[0]), z = double(p[2]);
        const float cover = faces_ * lies(v_, p);
        const float hills = .90f + .14f * soft_noise(x / 3.1 + 7, z / 2.3, 103), veil = 1 - kept(v[2] < 0 ? -v[2] : 0, c_.look, fog_);
        const Tint white = daylight::mix(Tint{.91f, .94f, 1} * Tint{hills, hills, hills}, kMist, veil) * light_;
        k.rgba[0] = std::min(1.0f, white.r), k.rgba[1] = std::min(1.0f, white.g), k.rgba[2] = std::min(1.0f, white.b), k.rgba[3] = .84f * cover;
        if (shadow_)
            for (int i = 0; i < 4; i++) k.rgba[i] *= i < 3 ? .35f : .5f;
        return k;
    }
    const Volume &v_;
    const Camera &c_;
    const float fog_;
    const Tint light_;
    const bool all_;
    Holes &holes_;
    Out &out_;
    float faces_ = 0;
    bool shadow_ = false;
    const Volume::Shape *shape_ = nullptr;
};
template <class Holes, class Out>
void snow_cover(const Volume &v, const Camera &c, const Air &air, Tint light, bool all, Holes &&holes, Out &&out) {
    SnowCover<std::remove_reference_t<Holes>, std::remove_reference_t<Out>>(v, c, air, light, all, holes, out).draw();
}

} // namespace pica::weather
