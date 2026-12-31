#include "pitch_marks.h"

#include "internal.h"
#include "gx_capture.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <vector>

namespace pica::pitch_marks {
namespace {

using game::ground::Kind;
using game::ground::Mark;
using game::ground::Marks;

// The small screen in the pitch's units: the constants of the game's flat projection.
constexpr float kWide = 256, kHigh = 192;
constexpr int kModel = 25;        // c25-c27: where the piece being drawn is
constexpr float kUnit = 1.75f;    // of the match, for one of a film, where a player is some 14 high

struct Frame {
    Marks marks;
    bool film = false;
    float view_x = 0, view_z = 0;
};
std::mutex lock;
Frame given;
std::atomic<int> any{0}; // 1: on the match, 2: in a film

// ---- the look of a mark ----

float smooth(float from, float to, float x) {
    const float t = std::clamp((x - from) / (to - from), 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}
float chance(int x, int z) {
    uint32_t h = uint32_t(x) * 73856093u ^ uint32_t(z) * 19349663u;
    h = (h ^ (h >> 13)) * 0x5BD1E995u;
    return float((h ^ (h >> 15)) & 0xFFFF) / 65535;
}
// Soft spots, 0 to 1, some four units wide.
float cloud(float x, float z) {
    const auto layer = [](float u, float v) {
        const float fu = std::floor(u), fv = std::floor(v), tu = smooth(0, 1, u - fu), tv = smooth(0, 1, v - fv);
        const int iu = int(fu), iv = int(fv);
        const float a = chance(iu, iv) + (chance(iu + 1, iv) - chance(iu, iv)) * tu;
        const float b = chance(iu, iv + 1) + (chance(iu + 1, iv + 1) - chance(iu, iv + 1)) * tu;
        return a + (b - a) * tv;
    };
    return layer(x * 0.25f, z * 0.25f) * 0.65f + layer(x * 0.55f + 31, z * 0.55f + 7) * 0.35f;
}

void cover_with(Paint &p, float r, float g, float b, float much) { // over what is there
    p.r += (r - p.r) * much, p.g += (g - p.g) * much, p.b += (b - p.b) * much;
    p.a += (1 - p.a) * much;
}
void light_with(Paint &p, float r, float g, float b, float much) { // added to it
    p.r += r * much, p.g += g * much, p.b += b * much;
}

} // namespace

Paint paint_at(const Mark &m, float at_x, float at_z, float time) {
    Paint p;
    const float ox = at_x - m.x, oz = at_z - m.z, along = ox * m.dx + oz * m.dz, across = oz * m.dx - ox * m.dz;
    const float beyond = along - std::clamp(along, 0.0f, m.length);
    const float far = std::sqrt(beyond * beyond + across * across) / (m.width * m.grown);
    if (far > 1.7f) return p;
    const float x = at_x / kUnit, z = at_z / kUnit;
    const float rough = cloud(x * 0.9f + m.seed, z * 0.9f), fine = cloud(x * 3.1f + m.seed, z * 3.1f + 50);
    const float edge = far + (rough - 0.5f) * 0.9f + (fine - 0.5f) * 0.3f;
    const float cover = (1 - smooth(0.6f, 1.0f, edge)) * m.left, around = (1 - smooth(0.8f, 1.35f, edge)) * m.left;
    if (around <= 0) return p;
    if (m.kind == Kind::Fire) { // burnt grass, embers, then flames that go up
        cover_with(p, 0.20f, 0.13f, 0.03f, around * 0.40f);
        cover_with(p, 0.10f * (0.5f + fine), 0.085f * (0.5f + fine), 0.07f * (0.5f + fine), cover * 0.72f);
        if (m.strong > 0) {
            const float vein = 1 - std::fabs(cloud(x * 1.8f + m.seed, z * 1.8f + time * 0.008f) * 2 - 1);
            const float ember = smooth(0.8f, 1.0f, vein) * cover * m.strong * (0.75f + 0.25f * std::sin(time * 0.26f + rough * 20));
            light_with(p, 1.0f, 0.36f, 0.06f, ember);
            const float tongue = cloud(x * 1.3f + m.seed, z * 0.7f + time * 0.22f) * 0.75f + cloud(x * 2.9f, z * 1.4f + time * 0.38f) * 0.25f;
            const float flame = smooth(0.50f, 0.70f, tongue + (around - 1) * 0.35f) * std::min(1.0f, around * 2) * m.strong;
            const float hot = smooth(0.55f, 0.95f, flame);
            cover_with(p, 0.92f + 0.08f * hot, 0.2f + 0.62f * hot, 0.02f + 0.26f * hot, flame * 0.95f);
        }
    } else if (m.kind == Kind::Ice) { // ice: its cracks, its shine
        const float crack = 1 - smooth(0.0f, 0.07f, std::fabs(cloud(x * 1.2f + m.seed + 20, z * 1.2f) - 0.5f));
        const float sheen = std::clamp(cloud((x + z) * 0.6f + m.seed, (x - z) * 0.2f) * 1.3f - 0.25f, 0.0f, 1.0f);
        const float white = std::max(crack * 0.8f, 0.0f);
        const float r = 0.42f + 0.44f * sheen, g = 0.70f + 0.26f * sheen, b = 0.92f + 0.08f * sheen;
        cover_with(p, 0.88f, 0.95f, 1.0f, std::max(0.0f, around - cover) * 0.5f * smooth(0.45f, 0.6f, fine)); // frosted blades
        cover_with(p, r + (0.95f - r) * white, g + (0.99f - g) * white, b + (1.0f - b) * white, cover * 0.85f);
        const float spark = chance(int(std::floor(at_x)), int(std::floor(at_z)));
        const float turn = std::max(0.0f, std::sin(time * 0.18f + spark * 9000));
        if (spark > 0.93f) light_with(p, 0.8f, 0.95f, 1.0f, turn * turn * cover * (0.25f + 0.75f * m.strong));
        const float mist = cloud(x * 0.5f + time * 0.024f, z * 0.5f - time * 0.016f);
        cover_with(p, 0.9f, 0.96f, 1.0f, around * m.strong * smooth(0.45f, 0.8f, mist) * 0.6f);
    } else if (m.kind == Kind::Force) { // torn turf: earth in strips along the shot, dust that spreads
        const float strip = cloud(along / kUnit * 0.3f + m.seed, across / kUnit * 2.0f + m.seed);
        const float bare = smooth(0.32f, 0.6f, cover * (0.35f + strip * 0.9f)) * m.left, tone = 0.55f + fine * 0.8f;
        cover_with(p, 0.17f, 0.14f, 0.05f, around * 0.24f);
        cover_with(p, 0.46f * tone, 0.31f * tone, 0.18f * tone, bare * 0.85f);
        const float puff = smooth(0.4f, 0.75f, cloud(x * 0.85f - time * 0.04f, z * 0.85f + time * 0.06f) + (around - 0.6f) * 0.3f);
        cover_with(p, 0.80f, 0.73f, 0.58f, puff * std::min(1.0f, around * 1.5f) * m.strong * 0.7f);
    }
    p.r = std::min(p.r, 1.0f), p.g = std::min(p.g, 1.0f), p.b = std::min(p.b, 1.0f);
    return p;
}

void set(const Marks &marks, bool film, float view_x, float view_z) {
    std::lock_guard hold(lock);
    given.marks = marks, given.film = film, given.view_x = view_x, given.view_z = view_z;
    any.store(!marks.count ? 0 : film ? 2 : 1, std::memory_order_release);
}

namespace {

// ---- where the pitch is ----

enum class Stage { Before, Pitch, Done };
struct Picture {
    bool active = false; // it has marks
    Stage stage = Stage::Before;
} field, film;             // the small screen's and the large one's, being drawn
Vec4 pitch[3];             // the model of the pitch's pieces, in the small screen's picture
float depth = 0;           // and how far they are
float middle[2] = {0, 0};  // where the pitch's own zero is on the pitch
bool middle_known = false;
float last_seen[4] = {0, 0, 0, 0};
float now = 0; // pictures drawn with a mark, for what moves

bool near(float a, float b) { return std::fabs(a - b) < 1e-4f; }
bool is(const Vec4 &row, float x, float y, float z, float w) { return near(row[0], x) && near(row[1], y) && near(row[2], z) && near(row[3], w); }
bool same(const Vec4 *a, const Vec4 *b) { return std::memcmp(a, b, 3 * sizeof(Vec4)) == 0; }

// The small screen, by the flat projection of the match seen from above: 256 x 192 units, z towards the bottom.
bool flat_view() { return is(vs.f[86], 0, 2 / kHigh, 0, 1) && is(vs.f[87], -2 / kWide, 0, 0, 1); }

// The view the game's thread gives can be a frame ahead of the picture, so a mark is placed by the pitch itself, whose
// zero does not move in a match: read while neither the view nor the picture moves.
void find_middle(const Frame &frame) {
    const float at[4] = {pitch[0][3], pitch[1][3], frame.view_x, frame.view_z};
    const bool still = std::memcmp(at, last_seen, sizeof at) == 0;
    std::memcpy(last_seen, at, sizeof at);
    if (still || !middle_known) middle[0] = at[2] + at[0], middle[1] = at[3] - at[1];
    middle_known |= still;
}

// In a film the ground is at the height 0, y up, and what stands on it has a round shadow there: the first thing drawn
// over the pitch, and where the technique happens.
bool is_shadow() {
    if (!near(vs.f[89][3], 0) || std::fabs(vs.f[89][2]) < 0.5f || (regs[DEPTH_COLOR_MASK] & 0x1001) != 1) return false; // flat, or solid
    const Vec4 *m = &vs.f[kModel];
    const float size = m[0][0];
    return size > 0.3f && size < 4 && is(m[0], size, 0, 0, m[0][3]) && is(m[1], 0, 1, 0, 0) && is(m[2], 0, 0, size, m[2][3]) && !near(size, 1);
}
float spot[2] = {0, 0}; // of the film: where its first shadow was once it had a mark
bool spot_known = false;

// ---- drawing ----

// The game's registers, as they were once ours are drawn.
class Borrowed {
public:
    explicit Borrowed(uint32_t depth) {
        std::memcpy(kept_, regs, sizeof kept_);
        regs[CULL_MODE] = 0;
        regs[LIGHTING_OFF] |= 1;
        regs[TEV_BUFFER_CONFIG] = 0;
        regs[TEX_CONFIG] &= ~7u, regs[TEX0_ADDR] = 0; // no texture: the pictures made in between know a mark by it
        regs[ALPHA_TEST] = 0;
        regs[STENCIL_TEST] = 0;
        regs[DEPTH_COLOR_MASK] = 0x700 | depth; // red, green, blue
        regs[COLOR_OP] = 0x00E40100;
        regs[BLEND_FUNC] = 0x10710000; // ours + theirs x (1 - our alpha)
        constexpr uint32_t kStages[6] = {0x0C0, 0x0C8, 0x0D0, 0x0D8, 0x0F0, 0x0F8};
        for (const uint32_t at : kStages) {
            regs[at] = at == kStages[0] ? 0 : 0x000F000F; // the vertices' colour, then the same
            regs[at + 1] = regs[at + 2] = regs[at + 3] = regs[at + 4] = 0;
        }
    }
    ~Borrowed() { std::memcpy(regs, kept_, sizeof kept_); }
    Borrowed(const Borrowed &) = delete;
    Borrowed &operator=(const Borrowed &) = delete;

private:
    uint32_t kept_[REG_COUNT];
};

// `put(x, z, vertex)`: where a place of the pitch is in the picture; `step`: the side of the squares.
template <class Put>
void paint(const Mark &m, float step, Put &&put) {
    // All of it at every frame, and a trail grows by few steps, so the pictures made in between find the same triangles.
    const float half = m.width * 1.45f, longest = std::ceil(m.length / 64) * 64 + 2 * half;
    const int columns = std::max(2, int(std::ceil(longest / (m.length > 0 ? 1.5f * step : step))));
    const int rows = std::max(2, int(std::ceil(2 * half / step)));
    static std::vector<Vertex> points;
    points.assign(size_t(columns + 1) * size_t(rows + 1), Vertex{});
    for (int r = 0; r <= rows; r++)
        for (int c = 0; c <= columns; c++) {
            const float along = -half + (m.length + 2 * half) * float(c) / float(columns), across = -half + 2 * half * float(r) / float(rows);
            const float x = m.x + along * m.dx - across * m.dz, z = m.z + along * m.dz + across * m.dx;
            const Paint p = paint_at(m, x, z, now);
            Vertex &v = points[size_t(r) * size_t(columns + 1) + size_t(c)];
            put(x, z, v.a + POS);
            v.a[COLOR] = p.r, v.a[COLOR + 1] = p.g, v.a[COLOR + 2] = p.b, v.a[COLOR + 3] = p.a;
        }
    begin_draw();
    for (int r = 0; r < rows; r++)
        for (int c = 0; c < columns; c++) {
            const Vertex *a = &points[size_t(r) * size_t(columns + 1) + size_t(c)], *b = a + columns + 1;
            draw_triangle(a[0], a[1], b[0]);
            draw_triangle(a[1], b[1], b[0]);
        }
    end_draw();
}

Frame latest() {
    std::lock_guard hold(lock);
    return given;
}

void paint_field() {
    const Frame frame = latest();
    if (frame.film) return; // the film has begun
    find_middle(frame);
    now += 1;
    const float left = middle[0] - pitch[0][3], top = middle[1] + pitch[1][3];
    const Borrowed state(0); // over the pitch, whatever its height
    for (int k = 0; k < frame.marks.count; k++) {
        const Mark &m = frame.marks.of[size_t(k)];
        const float reach = m.width * 1.45f, x = m.x + m.dx * m.length, z = m.z + m.dz * m.length;
        if (std::max(m.z, z) + reach < top || std::min(m.z, z) - reach > top + kHigh) continue;
        if (std::max(m.x, x) + reach < left - kWide || std::min(m.x, x) - reach > left + 2 * kWide) continue; // a wide window shows more
        paint(m, 1.5f, [&](float at_x, float at_z, float *out) {
            out[0] = 1 - 2 * (at_z - top) / kHigh, out[1] = 1 - 2 * (at_x - left) / kWide, out[2] = depth, out[3] = 1;
        });
    }
}

void paint_film() {
    const Frame frame = latest();
    if (!frame.film) return;
    now += 1;
    if (!spot_known) spot[0] = vs.f[kModel][3], spot[1] = vs.f[kModel + 2][3];
    spot_known = true;
    float shown[4][4]; // the projection, as photo mode's free camera moves it
    std::memcpy(shown, &vs.f[photo::kProjection], sizeof shown);
    if (photo::camera && photo::is_perspective(shown)) photo::move_projection(shown, photo::camera->view, photo::camera->pivot[0]);
    const Borrowed state(0x41); // behind the players: their depth is there already
    for (int k = 0; k < frame.marks.count; k++)
        paint(frame.marks.of[size_t(k)], 1.8f, [&](float at_x, float at_z, float *out) {
            const float from[4] = {spot[0] + at_x / kUnit, 0.06f, spot[1] + at_z / kUnit, 1};
            float seen[4] = {0, 0, 0, 1};
            const auto times = [](const auto &row, const float *v) { return row[0] * v[0] + row[1] * v[1] + row[2] * v[2] + row[3] * v[3]; };
            for (int r = 0; r < 3; r++) seen[r] = times(vs.f[90 + r], from);
            for (int r = 0; r < 4; r++) out[r] = times(shown[r], seen);
        });
}

} // namespace

void before_draw() {
    if (!field.active && !film.active) return;
    const ScreenKind screen = current_target_geometry().screen;
    if (screen == ScreenKind::Bottom && field.active && field.stage != Stage::Done) {
        const bool flat = flat_view();
        if (field.stage == Stage::Before) {
            if (flat) field.stage = Stage::Pitch, std::memcpy(pitch, &vs.f[kModel], sizeof pitch), depth = vs.f[88][2] * pitch[2][3] + vs.f[88][3];
        } else if (!flat || !same(pitch, &vs.f[kModel])) {
            field.stage = Stage::Done; // its last piece is drawn, and nothing that stands on it yet
            paint_field();
        }
    } else if (screen == ScreenKind::Top && film.active && film.stage != Stage::Done && is_shadow()) {
        film.stage = Stage::Done;
        paint_film();
    }
}

void frame_done(bool large) {
    const int marks = any.load(std::memory_order_acquire);
    if (large) {
        film = {marks == 2, Stage::Before};
        spot_known = spot_known && film.active;
        return;
    }
    field = {marks == 1, Stage::Before};
    if (marks != 1) middle_known = false;
}

} // namespace pica::pitch_marks
