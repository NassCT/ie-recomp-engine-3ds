// runtime/src/frontend/accessibility.h on its own (the DS engine's test, same checks): a ctest.
// Colour filters (daltonization matrices) and the flash limiter. Prints one line per failed
// check and "ok" at the end; exits with 1 if any failed.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "frontend/accessibility.h"

namespace {

using namespace a11y;

int g_failures = 0;

void expect(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        g_failures++;
    }
}

uint32_t argb(int r, int g, int b, int a = 255) {
    return (uint32_t(a) << 24) | (uint32_t(r) << 16) | (uint32_t(g) << 8) | uint32_t(b);
}
int ch(uint32_t p, int shift) { return int((p >> shift) & 0xFF); }

// Distance between two colours as a person with that colour vision sees them (simulated, in
// linear RGB).
double seen_distance(ColorFilter f, uint32_t a, uint32_t b) {
    ColorMatrixFilter sim;
    sim.set(simulation(f));
    const uint32_t sa = sim.apply(a), sb = sim.apply(b);
    double d = 0;
    for (int s : {16, 8, 0}) {
        const double x = srgb_to_linear(ch(sa, s) / 255.0f) - srgb_to_linear(ch(sb, s) / 255.0f);
        d += x * x;
    }
    return std::sqrt(d);
}

void test_matrices() {
    for (ColorFilter f : {ColorFilter::Protanopia, ColorFilter::Deuteranopia, ColorFilter::Tritanopia}) {
        const Mat3 m = correction(f);
        for (int r = 0; r < 3; r++) {
            expect(std::fabs(m[r * 3] + m[r * 3 + 1] + m[r * 3 + 2] - 1) < 1e-3f, "each row sums to 1 (greys kept)");
        }
        expect(correction(f, 0) == kIdentity, "strength 0 is the identity");
        const Mat3 sim = simulation(f);
        for (int r = 0; r < 3; r++) {
            expect(std::fabs(sim[r * 3] + sim[r * 3 + 1] + sim[r * 3 + 2] - 1) < 1e-3f, "simulation keeps white");
        }
    }
    expect(correction(ColorFilter::Off) == kIdentity, "off is the identity");
    expect(color_filter_from("Deuteranopia") == ColorFilter::Deuteranopia, "name read without case");
    expect(color_filter_from("protanopia") == ColorFilter::Protanopia, "protanopia read");
    expect(color_filter_from("tritanopia") == ColorFilter::Tritanopia, "tritanopia read");
    expect(color_filter_from("nonsense") == ColorFilter::Off, "unknown name is off");
}

void test_pixels() {
    for (ColorFilter f : {ColorFilter::Protanopia, ColorFilter::Deuteranopia, ColorFilter::Tritanopia}) {
        ColorMatrixFilter m;
        m.set(correction(f));
        for (int v : {0, 1, 64, 128, 200, 255}) {
            const uint32_t out = m.apply(argb(v, v, v, 77));
            expect(std::abs(ch(out, 16) - v) <= 1 && std::abs(ch(out, 8) - v) <= 1 && std::abs(ch(out, 0) - v) <= 1,
                   "greys unchanged");
            expect(ch(out, 24) == 77, "alpha kept");
        }
    }
    ColorMatrixFilter off;
    off.set(kIdentity);
    for (int i = 0; i < 4096; i += 37) {
        const uint32_t p = argb(i & 255, (i * 7) & 255, (i * 13) & 255);
        expect(off.apply(p) == p, "identity leaves every pixel alone");
    }
    expect(off.identity(), "identity flagged");
}

// The pairs each colour vision confuses must become easier to tell apart once corrected.
void test_daltonization_helps() {
    struct Case {
        ColorFilter f;
        uint32_t a, b;
        const char* what;
    };
    const Case cases[] = {
        {ColorFilter::Protanopia, argb(220, 40, 40), argb(40, 160, 40), "protanopia: red vs green"},
        {ColorFilter::Deuteranopia, argb(220, 40, 40), argb(40, 160, 40), "deuteranopia: red vs green"},
        {ColorFilter::Deuteranopia, argb(230, 120, 30), argb(140, 170, 40), "deuteranopia: orange vs olive"},
        {ColorFilter::Tritanopia, argb(40, 80, 230), argb(40, 170, 120), "tritanopia: blue vs teal"},
    };
    for (const Case& c : cases) {
        ColorMatrixFilter fix;
        fix.set(correction(c.f));
        const double before = seen_distance(c.f, c.a, c.b);
        const double after = seen_distance(c.f, fix.apply(c.a), fix.apply(c.b));
        if (!(after > before * 1.15)) std::printf("  %s: %.4f -> %.4f\n", c.what, before, after);
        expect(after > before * 1.15, c.what);
    }
    // What was already told apart stays so: blue and yellow shirts, the red ring on the green
    // pitch, the blue and the red teams.
    const uint32_t kept[][2] = {{argb(30, 90, 200), argb(235, 200, 40)}, {argb(190, 25, 50), argb(45, 125, 40)},
                                {argb(45, 80, 160), argb(165, 50, 50)}};
    for (const auto& p : kept) {
        ColorMatrixFilter fix;
        fix.set(correction(ColorFilter::Tritanopia));
        const double before = seen_distance(ColorFilter::Tritanopia, p[0], p[1]);
        const double after = seen_distance(ColorFilter::Tritanopia, fix.apply(p[0]), fix.apply(p[1]));
        if (!(after > before * 0.85)) std::printf("  kept: %.4f -> %.4f\n", before, after);
        expect(after > before * 0.85, "tritanopia: what was told apart stays so");
    }
}

void test_flash_limiter() {
    FlashLimiter lim(0.06f);
    expect(lim.feed(0.2f) == 1.0f, "first frame untouched");
    expect(lim.feed(0.22f) == 1.0f, "small change untouched");
    // A white flash: dark, then 6 frames of white, then dark again.
    float prev = lim.shown();
    for (int i = 0; i < 6; i++) {
        const float k = lim.feed(1.0f);
        expect(k < 1.0f, "white flash darkened");
        expect(lim.shown() - prev <= 0.0601f, "rise capped per frame");
        prev = lim.shown();
    }
    expect(lim.feed(0.2f) == 1.0f, "darker frame shown as is");
    // A lasting white screen still arrives.
    float k = 0;
    for (int i = 0; i < 40; i++) k = lim.feed(0.95f);
    expect(k == 1.0f, "lasting bright screen reached");
    // A slow fade in is never touched.
    FlashLimiter slow(0.06f);
    bool touched = false;
    for (int i = 0; i <= 50; i++) touched |= slow.feed(i / 50.0f) != 1.0f;
    expect(!touched, "slow fade untouched");
}

void test_screen_filters() {
    std::vector<uint32_t> dark(256 * 192, argb(30, 30, 40)), white(256 * 192, argb(255, 255, 255));
    ScreenFilters f;
    expect(!f.active(), "off by default");
    expect(f.process(0, dark.data(), 256, 192) == dark.data(), "off returns the same buffer");
    f.configure(ColorFilter::Off, 1, true);
    expect(f.process(0, dark.data(), 256, 192) == dark.data(), "steady frame not copied");
    const uint32_t* out = f.process(0, white.data(), 256, 192);
    expect(out != white.data() && ch(out[0], 16) < 128, "flash on the top screen darkened");
    expect(f.process(1, white.data(), 256, 192) == white.data(), "each screen has its own limiter");
    f.configure(ColorFilter::Deuteranopia, 1, false);
    const uint32_t red = argb(220, 40, 40);
    std::vector<uint32_t> reds(16, red);
    out = f.process(1, reds.data(), 4, 4);
    expect(out != reds.data() && out[0] != red, "colour filter changes red");
}

// The 3DS frames are RGBA bytes: the same picture filtered in either order gives the same colours.
void test_rgba_order() {
    auto to_rgba_word = [](uint32_t argb_px) {  // the bytes R, G, B, A read as a little-endian word
        return (argb_px & 0xFF00FF00u) | ((argb_px >> 16) & 0xFF) | ((argb_px & 0xFF) << 16);
    };
    const uint32_t colours[] = {argb(220, 40, 40), argb(30, 160, 60), argb(20, 60, 230), argb(128, 128, 128)};
    for (ColorFilter f : {ColorFilter::Protanopia, ColorFilter::Deuteranopia, ColorFilter::Tritanopia}) {
        ScreenFilters a, b;
        a.configure(f, 0.75f, false);
        b.configure(f, 0.75f, false, true);
        for (uint32_t c : colours) {
            const uint32_t in_rgba = to_rgba_word(c);
            const uint32_t out_argb = *a.process(0, &c, 1, 1);
            const uint32_t out_rgba = *b.process(0, &in_rgba, 1, 1);
            expect(to_rgba_word(out_argb) == out_rgba, "RGBA bytes give the same colours as ARGB words");
        }
    }
    const uint32_t red = argb(255, 0, 0), red_rgba = to_rgba_word(red);
    expect(std::fabs(mean_luma(&red, 1) - mean_luma(&red_rgba, 1, 7, true)) < 1e-6f, "luma of RGBA bytes");
}

}  // namespace

int main() {
    test_rgba_order();
    test_matrices();
    test_pixels();
    test_daltonization_helps();
    test_flash_limiter();
    test_screen_filters();
    if (g_failures) return 1;
    std::printf("ok\n");
    return 0;
}
