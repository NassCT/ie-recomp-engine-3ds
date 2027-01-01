// The soft shadows (video/soft_shadows.h) with the processor: a wall that stands out of another one, seen from the front.
#include "video/color.h"
#include "video/gpu/gpu.h"
#include "video/internal.h"
#include "video/pica.h"
#include "video/photo_camera.h"
#include "video/soft_shadows.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

// The GPU renderer is not part of this program.
namespace kernel {
uint64_t ticks() { return 0; }
}

namespace pica::gpu {
Costs costs{};
void shutdown() {}
bool active() { return false; }
int take_readback_count(int64_t *) { return 0; }
void take_pass_counts(int *passes, int *flushes) { *passes = 0, *flushes = 0; }
void begin_list() {}
void begin_draw() {}
void triangle(const Vertex &, const Vertex &, const Vertex &) {}
void end_draw() {}
void drifting(uint32_t) {}
void flush() {}
bool memory_fill(uint32_t, uint32_t, uint32_t, uint32_t) { return false; }
bool display_transfer(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) { return false; }
void before_cpu_read(uint32_t, uint32_t) {}
void invalidate(uint32_t, uint32_t) {}
void vblank(uint64_t) {}
SDL_GPUTexture *screen_frame(int, int *, int *, bool *) { return nullptr; }
SDL_GPUTexture *lcd_frame(uint32_t, int *, int *, bool *) { return nullptr; }
} // namespace pica::gpu

using namespace pica;

namespace {

int g_failed = 0;
void check(bool ok, const char *what, int line) {
    if (ok) return;
    std::printf("line %d: %s\n", line, what);
    g_failed++;
}
#define CHECK(x) check((x), #x, __LINE__)

uint32_t to_f24(float v) {
    if (v == 0) return 0;
    uint32_t b;
    std::memcpy(&b, &v, 4);
    return (b >> 31) << 23 | (((b >> 23 & 0xFF) - 127 + 63) & 0x7F) << 16 | (b >> 7 & 0xFFFF);
}

constexpr uint32_t W = 240, H = 400;
constexpr uint32_t kDepth24 = 2, kSky = 0xFFFFFF;

void camera(bool w_buffer) { // the films' (docs/IE3-SOFT-SHADOWS.md), or the towns'
    Vec4 *p = &vs.f[photo::kProjection];
    for (int i = 0; i < 4; i++) p[i] = {0, 0, 0, 0};
    p[0][1] = 2.90306f, p[1][0] = -1.74201f, p[3][2] = -1;
    p[2][2] = 1.0001f, p[2][3] = 0.100107f;
    regs[DEPTH_SCALE] = to_f24(w_buffer ? -0.001f : -1.0f), regs[DEPTH_OFFSET] = 0;
    regs[DEPTHMAP_ENABLE] = w_buffer ? 0 : 1;
}

struct Scene {
    std::vector<uint8_t> color = std::vector<uint8_t>(W * H * 4), depth = std::vector<uint8_t>(W * H * 3);
    soft_shadows::View view;
    void put(uint32_t x, uint32_t y, float distance) { // 0: the sky
        uint32_t d = kSky;
        if (distance > 0) {
            const float z = (vs.f[photo::kProjection + 2][2] * -distance + vs.f[photo::kProjection + 2][3]) / distance;
            float depth = f24(regs[DEPTH_SCALE]) * z + f24(regs[DEPTH_OFFSET]);
            if (view.w_buffer) depth *= distance;
            CHECK(std::fabs(view.distance(depth) - distance) < distance * 0.02f);
            d = uint32_t(double(depth) * kSky);
        }
        uint8_t *p = &depth[size_t(tiled_index(x, y, W)) * 3];
        p[0] = uint8_t(d), p[1] = uint8_t(d >> 8), p[2] = uint8_t(d >> 16);
    }
    Rgba colour(uint32_t x, uint32_t y) const { return fb_decode(0, &color[size_t(tiled_index(x, y, W)) * 4]); }
    int seen(uint32_t x, uint32_t y) const { return fb_decode(0, &color[size_t(tiled_index(x, y, W)) * 4]).g; }
    void darken() {
        for (uint32_t i = 0; i < W * H; i++) fb_encode(0, {200, 200, 200, 255}, &color[size_t(i) * 4]);
        soft_shadows::darken({color.data(), depth.data(), W, H, 0, kDepth24, 1}, view, [](void (*work)(int, int)) {
            for (int lane = 0; lane < 3; lane++) work(lane, 3);
        });
    }
};

void corner(bool w_buffer) {
    camera(w_buffer);
    Scene s;
    CHECK(soft_shadows::view_of(0, W / 2.0f, H, -(H / 2.0f), 1, s.view));
    CHECK(s.view.w_buffer == w_buffer);
    for (uint32_t y = 0; y < H; y++)
        for (uint32_t x = 0; x < W; x++) s.put(x, y, y >= 350 ? 0 : y >= 200 ? 18.0f : 20.0f); // sky, the wall in front, the one behind
    s.darken();
    CHECK(s.seen(120, 197) < 185); // at the foot of the one in front
    CHECK(s.seen(120, 197) > 60);  // (and never black)
    CHECK(s.seen(120, 100) == 200); // away from it
    CHECK(s.seen(120, 210) == 200); // what stands out loses nothing
    CHECK(s.seen(120, 380) == 200); // nor does the sky
    for (uint32_t y = 0; y < H; y++)
        for (uint32_t x = 0; x < W; x++) s.put(x, y, y >= 200 ? 12.0f : 20.0f); // much nearer: they do not touch
    s.darken();
    CHECK(s.seen(120, 197) == 200);
}

// A wall turned half away to one side, then to the other, with the sun on one side: warm, or in the shade.
void wall_in_the_sun() {
    camera(true);
    const auto paint = [](float slope, float much) {
        soft_shadows::shine(current_target_geometry().screen == ScreenKind::Top, {-.8f, 0, .6f, much});
        Scene s;
        CHECK(soft_shadows::view_of(0, W / 2.0f, H, -(H / 2.0f), 1, s.view));
        for (uint32_t y = 0; y < H; y++)
            for (uint32_t x = 0; x < W; x++) s.put(x, y, 20.0f + slope * float(int(y) - 200) * .06f);
        s.darken();
        return s.colour(120, 200);
    };
    const Rgba one = paint(1, 1), other = paint(-1, 1);
    CHECK(one.r == paint(1, 1).r);
    const Rgba &warm = one.r > other.r ? one : other, &shade = one.r > other.r ? other : one;
    CHECK(warm.r > 220 && warm.r > warm.b + 20);
    CHECK(shade.r < 190 && shade.b > shade.r);
    CHECK(paint(1, 0).r == 200); // no sun
    soft_shadows::sunny = false;
    CHECK(paint(1, 1).r == 200);
    soft_shadows::sunny = true;
}

} // namespace

int main() {
    corner(true), corner(false);
    soft_shadows::sunny = true;
    wall_in_the_sun();
    vs.f[photo::kProjection + 3][2] = 0, vs.f[photo::kProjection + 3][3] = 1; // the flat pictures: no camera
    soft_shadows::View v;
    CHECK(!soft_shadows::view_of(0, 120, 400, -200, 1, v));
    CHECK(!soft_shadows::due(true)); // off at the start
    if (g_failed) return std::printf("%d failed\n", g_failed), 1;
    std::puts("soft shadows: ok");
    return 0;
}
