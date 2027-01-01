#include "soft_shadows.h"

#include "color.h"
#include "gx_capture.h"
#include "internal.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace pica::soft_shadows {

std::atomic<bool> on{false}, sunny{false};

namespace {

constexpr int kFewSolids = 20; // draws: less is no scene (a menu's model, a portrait)
struct Picture {
    int solids = 0;
    bool done = false;
    uint64_t depth_from = 0; // where the last solid draw left its depth, and how
    Sun sun;
} pictures[2]; // the large screen's, the small one's

// The camera of the 3D scenes: clip x from y, clip y from x (the screens are on their side), w = -z. The free camera of
// photo mode only moves what is after it, so the depth it gives is read the same way.
bool is_camera(const Vec4 *p) {
    const auto none = [](float v) { return std::fabs(v) < 1e-4f; };
    return none(p[0][0]) && none(p[0][2]) && none(p[0][3]) && none(p[1][1]) && none(p[1][2]) && none(p[1][3]) && none(p[2][0]) &&
           none(p[2][1]) && none(p[3][0]) && none(p[3][1]) && none(p[3][3]) && std::fabs(p[3][2] + 1) < 1e-3f && !none(p[0][1]) &&
           !none(p[1][0]) && !none(p[2][3]);
}

// The target, the viewport and the scale of the depth: a draw that has others says nothing of the solid ones' distances.
uint64_t depth_state() {
    uint64_t h = 0;
    for (const uint32_t reg : {COLOR_ADDR, DEPTH_ADDR, DEPTH_FORMAT, DEPTH_SCALE, DEPTH_OFFSET, DEPTHMAP_ENABLE, VIEWPORT_WIDTH,
                               VIEWPORT_HEIGHT, VIEWPORT_XY})
        h = (h ^ regs[reg]) * 0x9E3779B97F4A7C15ull, h ^= h >> 29;
    return h;
}

} // namespace

bool due(bool has_depth) {
    if (!on.load(std::memory_order_relaxed)) return false;
    const ScreenKind screen = current_target_geometry().screen;
    if (screen != ScreenKind::Top && screen != ScreenKind::Bottom) return false;
    Picture &picture = pictures[screen == ScreenKind::Top ? 0 : 1];
    if (picture.done) return false;
    if (!is_camera(&vs.f[photo::kProjection])) { // something flat over the 3D: too late for the shadows, which would be on it
        if (picture.solids >= kFewSolids) picture.done = true;
        return false;
    }
    constexpr uint32_t kTestAndWrite = 0x1001;
    const bool blends = (regs[COLOR_OP] & 0x100) && regs[BLEND_FUNC] != 0x01010000; // one, zero: what is there is not seen
    if ((regs[DEPTH_COLOR_MASK] & kTestAndWrite) == kTestAndWrite && !blends) return picture.solids++, picture.depth_from = depth_state(), false;
    if (picture.solids < kFewSolids || !has_depth || picture.depth_from != depth_state()) return false; // (the next one, perhaps)
    return picture.done = true;
}

void frame_done(bool large) { pictures[large ? 0 : 1] = {}; }
void shine(bool large, const Sun &sun) { pictures[large ? 0 : 1].sun = sun; }

bool view_of(float left, float half_w, float top, float half_h, float zoom, View &out) {
    const Vec4 *p = &vs.f[photo::kProjection];
    if (!is_camera(p) || half_w == 0 || half_h == 0 || zoom <= 0) return false;
    const float scale = f24(regs[DEPTH_SCALE]), offset = f24(regs[DEPTH_OFFSET]);
    // column = left + half_w * (1 + clip x / w), read at the middle of the pixel; clip x = p[0][1] * y
    out.ax = 1 / (half_w * zoom * p[0][1]), out.cx = ((0.5f - left) / half_w - 1) / (zoom * p[0][1]);
    out.ay = 1 / (half_h * zoom * p[1][0]), out.cy = ((0.5f - top) / half_h - 1) / (zoom * p[1][0]);
    // depth = scale * z + offset (z = clip z / w), times w with a W-buffer; clip z = c * -w + d
    const float c = p[2][2], d = p[2][3];
    out.w_buffer = !(regs[DEPTHMAP_ENABLE] & 1);
    if (out.w_buffer) {
        if (offset - scale * c == 0) return false;
        out.a = 1 / (offset - scale * c), out.b = -scale * d;
    } else {
        out.a = scale * d, out.b = scale * c - offset;
    }
    const Sun sun = sunny.load(std::memory_order_relaxed) ? pictures[current_target_geometry().screen == ScreenKind::Top ? 0 : 1].sun : Sun{};
    out.sun = {sun.y, sun.x, sun.z, sun.much};
    return std::isfinite(out.a) && std::isfinite(out.b) && std::isfinite(out.ax) && std::isfinite(out.ay);
}

// ---- with the processor; gpu/shaders/soft_shadows.frag does the same on the graphics card ----

namespace {

struct V3 {
    float x = 0, y = 0, z = 0;
    V3 operator-(const V3 &o) const { return {x - o.x, y - o.y, z - o.z}; }
    V3 operator*(float k) const { return {x * k, y * k, z * k}; }
};
float dot(const V3 &a, const V3 &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 cross(const V3 &a, const V3 &b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

struct Work {
    Target target{};
    View view;
    int step = 1, w = 0, h = 0; // the squares of pixels they are worked out for
    float zoom = 1;             // how many squares something 1 unit high takes at a distance of 1
    std::vector<float> far, light, faces; // the distance (0: nothing there), the light left, how much it faces the sun
} work;

float near_enough(float distance) { return 0.4f + distance * 0.02f; }

float far_at(uint32_t x, uint32_t y) {
    const Target &t = work.target;
    const uint32_t bytes = t.depth_format == 0 ? 2 : t.depth_format == 3 ? 4 : 3, most = t.depth_format == 0 ? 0xFFFF : 0xFFFFFF;
    const uint8_t *p = t.depth + size_t(tiled_index(x, y, t.width)) * bytes;
    const uint32_t depth = bytes == 2 ? uint32_t(p[0] | p[1] << 8) : uint32_t(p[0] | p[1] << 8) | uint32_t(p[2]) << 16;
    if (depth >= most) return 0;
    const float w = work.view.distance(float(depth) / float(most));
    return w > 0 && w < kNothingBeyond * 4 ? w : 0;
}
V3 place(int x, int y, float w) {
    const View &v = work.view;
    const float px = float(x * work.step + work.step / 2), py = float(y * work.step + work.step / 2);
    return {(px * v.ax + v.cx) * w, (py * v.ay + v.cy) * w, -w};
}
size_t cell(int x, int y) { return size_t(y) * size_t(work.w) + size_t(x); }

const std::array<std::array<float, 2 * kTaps>, 16> kAround = [] { // a spiral turned by a 16th from one place to the next
    std::array<std::array<float, 2 * kTaps>, 16> out{};
    for (int turn = 0; turn < 16; turn++)
        for (int k = 0; k < kTaps; k++) {
            const float r = (float(k) + 0.5f) / float(kTaps), angle = float(turn) * (6.2831853f / 16) + float(k) * 2.3999632f;
            out[size_t(turn)][size_t(2 * k)] = std::cos(angle) * r, out[size_t(turn)][size_t(2 * k + 1)] = std::sin(angle) * r;
        }
    return out;
}();

// The sun's colour on a surface and the shade's, from how much it faces the sun: 0 for the ground, which keeps its own.
struct Light {
    float r = 1, g = 1, b = 1;
};
Light sunlit(float faces, float light) {
    const bool warm = faces > 0;
    const float much = std::min(1.0f, warm ? faces * 2 : faces * -1.3f);
    const Light to = warm ? Light{1.50f, 1.26f, 0.92f} : Light{0.55f, 0.62f, 0.84f};
    return {light * (1 + (to.r - 1) * much), light * (1 + (to.g - 1) * much), light * (1 + (to.b - 1) * much)};
}

float light_at(int x, int y, float &faces) {
    faces = 0;
    const float here = work.far[cell(x, y)];
    if (here <= 0 || here > kNothingBeyond) return 1;
    const float reach = std::min(kReach * work.zoom / here, 48.0f);
    const Sun &sun = work.view.sun;
    if (reach < 1.5f && sun.much <= 0) return 1;
    const V3 p = place(x, y, here);
    // The way the surface faces: from the neighbours on the side where the distance changes least.
    const auto side = [&](int dx, int dy, V3 &way) {
        float least = 1e9f;
        for (const int s : {-1, 1}) {
            const int xx = x + dx * s, yy = y + dy * s;
            if (xx < 0 || yy < 0 || xx >= work.w || yy >= work.h) continue;
            const float there = work.far[cell(xx, yy)];
            if (there <= 0 || std::fabs(there - here) >= least) continue;
            least = std::fabs(there - here), way = (place(xx, yy, there) - p) * float(s);
        }
        return least < 1e9f;
    };
    V3 across, down;
    if (!side(1, 0, across) || !side(0, 1, down)) return 1;
    V3 n = cross(down, across);
    const float length = std::sqrt(dot(n, n));
    if (length <= 0) return 1;
    n = n * ((dot(n, p) > 0 ? -1.0f : 1.0f) / length); // to the viewer
    const float fade = std::clamp((kNothingBeyond - here) / (kNothingBeyond * 0.3f), 0.0f, 1.0f);
    faces = (dot(n, {sun.x, sun.y, sun.z}) - kSunWay[1]) * sun.much * fade;
    if (reach < 1.5f) return 1;
    const auto &around = kAround[size_t((x & 3) * 4 + (y & 3))];
    const float bias = 0.12f + here * 0.0006f, reach2 = kReach * kReach;
    float taken = 0;
    for (size_t k = 0; k < size_t(kTaps); k++) {
        const int xx = x + int(std::floor(around[2 * k] * reach + 0.5f)), yy = y + int(std::floor(around[2 * k + 1] * reach + 0.5f));
        if (xx < 0 || yy < 0 || xx >= work.w || yy >= work.h) continue;
        const float there = work.far[cell(xx, yy)];
        if (there <= 0) continue;
        const V3 to = place(xx, yy, there) - p;
        const float d2 = dot(to, to), above = dot(to, n) - bias;
        if (above <= 0 || d2 >= reach2) continue;
        taken += above / std::sqrt(d2 + 0.01f) * (1 - d2 / reach2);
    }
    return 1 - fade * std::min(0.75f, taken / float(kTaps) * 2 * kDark);
}

// The mean of the 4 x 4 squares around a pixel that are as far: the spiral turns once over them. For the sun, they stand
// further apart on what is near in a scene of a match, or the few faces of a body would show; a town's walls have edges.
Light softened(uint32_t px, uint32_t py) {
    const float here = far_at(px, py);
    if (here <= 0 || here > kNothingBeyond) return {};
    const int x = int(px) / work.step, y = int(py) / work.step;
    const int left = int(px) % work.step * 2 >= work.step ? -1 : -2, top = int(py) % work.step * 2 >= work.step ? -1 : -2;
    const float apart = work.view.w_buffer ? std::clamp(kRound * work.zoom / here, 1.0f, 6.0f) : 1;
    float sum = 0, faces = 0, n = 0, m = 0;
    for (int j = top; j < top + 4; j++)
        for (int i = left; i < left + 4; i++) {
            const auto as_far = [&](int xx, int yy) {
                if (xx < 0 || yy < 0 || xx >= work.w || yy >= work.h) return false;
                const float there = work.far[cell(xx, yy)];
                return there > 0 && std::fabs(there - here) <= near_enough(here);
            };
            if (as_far(x + i, y + j)) sum += work.light[cell(x + i, y + j)], n++;
            if (work.view.sun.much <= 0) continue;
            const int xx = x + left + 2 + int(std::floor((float(i - left) - 1.5f) * apart));
            const int yy = y + top + 2 + int(std::floor((float(j - top) - 1.5f) * apart));
            if (as_far(xx, yy)) faces += work.faces[cell(xx, yy)], m++;
        }
    return n > 0 ? sunlit(m > 0 ? faces / m : 0, sum / n) : Light{};
}

} // namespace

void darken(const Target &target, const View &view, Lanes lanes) {
    if (!target.color || !target.depth) return;
    work.target = target, work.view = view;
    work.step = std::max(1, target.scale / 2);
    work.w = int(target.width) / work.step, work.h = int(target.height) / work.step;
    work.zoom = 1 / (std::fabs(view.ax) * float(work.step));
    work.far.resize(size_t(work.w) * size_t(work.h)), work.light.resize(work.far.size()), work.faces.resize(work.far.size());
    lanes([](int lane, int count) {
        for (int y = lane; y < work.h; y += count)
            for (int x = 0; x < work.w; x++)
                work.far[cell(x, y)] = far_at(uint32_t(x * work.step + work.step / 2), uint32_t(y * work.step + work.step / 2));
    });
    lanes([](int lane, int count) {
        for (int y = lane; y < work.h; y += count)
            for (int x = 0; x < work.w; x++) work.light[cell(x, y)] = light_at(x, y, work.faces[cell(x, y)]);
    });
    lanes([](int lane, int count) {
        const Target &t = work.target;
        const uint32_t bytes = fb_bpp(t.color_format);
        for (uint32_t row = uint32_t(lane) * 8; row < t.height; row += uint32_t(count) * 8) // whole tiles
            for (uint32_t y = row; y < std::min(row + 8, t.height); y++)
                for (uint32_t x = 0; x < t.width; x++) {
                    const Light light = softened(x, y);
                    const auto none = [](float v) { return v >= 0.995f && v <= 1.005f; };
                    if (none(light.r) && none(light.g) && none(light.b)) continue;
                    uint8_t *p = t.color + size_t(tiled_index(x, y, t.width)) * bytes;
                    Rgba c = fb_decode(t.color_format, p);
                    const auto times = [](uint8_t v, float by) { return uint8_t(std::min(255.0f, float(v) * by + 0.5f)); };
                    c.r = times(c.r, light.r), c.g = times(c.g, light.g), c.b = times(c.b, light.b);
                    fb_encode(t.color_format, c, p);
                }
    });
}

} // namespace pica::soft_shadows
