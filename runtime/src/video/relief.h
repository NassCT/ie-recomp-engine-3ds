#pragma once
// The scenery's heights around the camera, for the weather that knows them (weather_volume.h).
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace pica::weather {

// A square of the world around what the camera looks at, by cells that stay where they are in the world.
struct Plot {
    static constexpr int kSide = 128;
    static constexpr float kCell = .5f;
    int x = 0, z = 0; // of the world's cell in the corner
    static size_t at(int i, int k) { return size_t(k) * kSide + size_t(i); }
    static Plot around(float wx, float wz) { // by steps of 8 cells, not to move the fluid at each breath of the camera
        const auto corner = [](float w) { return int(std::floor(w / kCell / 8)) * 8 - kSide / 2; };
        return {corner(wx), corner(wz)};
    }
    bool operator==(const Plot &) const = default;
};

inline constexpr float kNoGround = -1e9f;

// What the picture shows over each cell: its highest thing, and whether something stands on the ground there.
class Relief {
public:
    Plot plot;
    float floor = 0; // the ground one walks on
    void begin(Plot p, float ground) {
        plot = p, floor = ground;
        top_.assign(size_t(Plot::kSide) * Plot::kSide, kNoGround), stands_.assign(top_.size(), 0);
    }
    void triangle(const std::array<float, 3> &a, const std::array<float, 3> &b, const std::array<float, 3> &c) {
        // walls and people have no width from above: along their edges, from their feet to their top
        const float ux = b[0] - a[0], uy = b[1] - a[1], uz = b[2] - a[2], vx = c[0] - a[0], vy = c[1] - a[1], vz = c[2] - a[2];
        const float nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
        const bool steep = std::fabs(ny) < .5f * std::hypot(nx, ny, nz);
        const bool stands = steep && std::min({a[1], b[1], c[1]}) < floor + kHead && std::max({a[1], b[1], c[1]}) > floor + kKnee;
        edge(a, b, stands), edge(b, c, stands), edge(c, a, stands);
        const float ax = cell_x(a), az = cell_z(a), bx = cell_x(b), bz = cell_z(b), cx = cell_x(c), cz = cell_z(c);
        const float area = (bx - ax) * (cz - az) - (bz - az) * (cx - ax);
        if (!std::isfinite(area) || std::fabs(area) < 1e-3f) return;
        const auto from = [](float v) { return int(std::ceil(std::clamp(v, 0.0f, float(Plot::kSide)))); };
        const auto to = [](float v) { return int(std::floor(std::clamp(v, -1.0f, float(Plot::kSide - 1)))); };
        for (int k = from(std::min({az, bz, cz})); k <= to(std::max({az, bz, cz})); k++)
            for (int i = from(std::min({ax, bx, cx})); i <= to(std::max({ax, bx, cx})); i++) {
                const float x = float(i), z = float(k);
                const float u = ((bx - x) * (cz - z) - (bz - z) * (cx - x)) / area;
                const float v = ((cx - x) * (az - z) - (cz - z) * (ax - x)) / area, w = 1 - u - v;
                if (u >= 0 && v >= 0 && w >= 0) raise(i, k, u * a[1] + v * b[1] + w * c[1], stands);
            }
    }
    float cell(int i, int k) const {
        return i < 0 || k < 0 || i >= Plot::kSide || k >= Plot::kSide || top_.empty() ? kNoGround : top_[Plot::at(i, k)];
    }
    float top(float x, float z) const {
        return cell(int(std::floor(x / Plot::kCell + .5f)) - plot.x, int(std::floor(z / Plot::kCell + .5f)) - plot.z);
    }

    // Something the mist goes around; what hangs overhead lets it by.
    bool stands(int i, int k) const { return i >= 0 && k >= 0 && i < Plot::kSide && k < Plot::kSide && !stands_.empty() && stands_[Plot::at(i, k)]; }
    // The roof over a place: a cable is none, all that is around the cell has to be up there too.
    float roof(float x, float z) const {
        const int i = int(std::floor(x / Plot::kCell + .5f)) - plot.x, k = int(std::floor(z / Plot::kCell + .5f)) - plot.z;
        return std::min({cell(i, k), cell(i - 1, k), cell(i + 1, k), cell(i, k - 1), cell(i, k + 1)});
    }

private:
    static constexpr float kKnee = .7f, kHead = 2.2f;
    float cell_x(const std::array<float, 3> &p) const { return p[0] / Plot::kCell - float(plot.x); }
    float cell_z(const std::array<float, 3> &p) const { return p[2] / Plot::kCell - float(plot.z); }
    void raise(int i, int k, float y, bool stands) {
        const size_t c = Plot::at(i, k);
        top_[c] = std::max(top_[c], y);
        if (stands || (y > floor + kKnee && y < floor + kHead)) stands_[c] = 1;
    }
    void edge(const std::array<float, 3> &a, const std::array<float, 3> &b, bool stands) {
        const float ax = cell_x(a), az = cell_z(a), bx = cell_x(b), bz = cell_z(b);
        const float n = std::max(std::fabs(bx - ax), std::fabs(bz - az));
        if (!(n < 4 * Plot::kSide)) return;
        const int steps = int(std::ceil(n)) + 1;
        for (int s = 0; s <= steps; s++) {
            const float t = float(s) / float(steps), x = std::floor(ax + (bx - ax) * t + .5f), z = std::floor(az + (bz - az) * t + .5f);
            if (x >= 0 && z >= 0 && x < Plot::kSide && z < Plot::kSide) raise(int(x), int(z), a[1] + (b[1] - a[1]) * t, stands);
        }
    }
    std::vector<float> top_;
    std::vector<uint8_t> stands_;
};

// The flat ground near the height one walks at, as it has been seen since one came: someone who stands on it hides it
// for a while, and it is still there.
class Ground {
public:
    void forget() { level_.clear(); }
    void survey(const Relief &relief) {
        bool fresh = level_.empty();
        if (fresh || !(plot_ == relief.plot)) move(relief.plot), fresh = true;
        for (int k = 1; k < Plot::kSide - 1; k++)
            for (int i = 1; i < Plot::kSide - 1; i++) {
                const float y = relief.cell(i, k);
                if (!(std::fabs(y - relief.floor) < .6f)) continue;
                const auto level = [&](int a, int b) { return std::fabs(relief.cell(a, b) - y) < .02f; };
                if (!level(i - 1, k) || !level(i + 1, k) || !level(i, k - 1) || !level(i, k + 1)) continue;
                float &known = level_[Plot::at(i, k)];
                fresh |= known == kNoGround, known = y;
            }
        if (!fresh) return;
        open_.assign(level_.size(), 0);
        for (int k = 1; k < Plot::kSide - 1; k++)
            for (int i = 1; i < Plot::kSide - 1; i++) {
                int around = 0;
                for (int b = -1; b <= 1; b++)
                    for (int a = -1; a <= 1; a++) around += level(i + a, k + b) != kNoGround;
                open_[Plot::at(i, k)] = float(around) / 9;
            }
    }
    const Plot &plot() const { return plot_; }
    float level(int i, int k) const { return i < 0 || k < 0 || i >= Plot::kSide || k >= Plot::kSide || level_.empty() ? kNoGround : level_[Plot::at(i, k)]; }
    // How much of the ground around a cell is flat.
    float open(int i, int k) const { return i < 0 || k < 0 || i >= Plot::kSide || k >= Plot::kSide || open_.empty() ? 0 : open_[Plot::at(i, k)]; }
    // At any place: the highest flat ground beside it, or else `floor`.
    float under(float x, float z, float floor) const {
        const int i = int(std::floor(x / Plot::kCell + .5f)) - plot_.x, k = int(std::floor(z / Plot::kCell + .5f)) - plot_.z;
        if (const float here = level(i, k); here != kNoGround) return here;
        float y = kNoGround;
        for (int b = -1; b <= 1; b++)
            for (int a = -1; a <= 1; a++) y = std::max(y, level(i + a, k + b));
        return y == kNoGround ? floor : y;
    }

private:
    void move(Plot to) { // what was known stays known, where the two plots meet
        std::vector<float> next(size_t(Plot::kSide) * Plot::kSide);
        for (int k = 0; k < Plot::kSide; k++)
            for (int i = 0; i < Plot::kSide; i++) next[Plot::at(i, k)] = level(i + to.x - plot_.x, k + to.z - plot_.z);
        level_.swap(next), plot_ = to;
    }
    Plot plot_;
    std::vector<float> level_, open_;
};

inline bool sheltered(const Relief &relief, const std::array<float, 3> &p) { return p[1] < relief.roof(p[0], p[2]); }

} // namespace pica::weather
