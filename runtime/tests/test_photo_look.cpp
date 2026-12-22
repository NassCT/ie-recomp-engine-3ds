// runtime/src/frontend/photo_look.h on its own: photo mode's looks (the DS engine's
// photo_apply_look, same maths) and the photo's picture (the touch screen under the top one).
// Prints one line per failed check and "ok" at the end; exits with 1 if any failed.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "frontend/photo_look.h"

namespace {

int g_failures = 0;

void expect(bool ok, const char *what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        g_failures++;
    }
}

photo::Picture solid(int w, int h, uint8_t r, uint8_t g, uint8_t b) {
    photo::Picture p;
    p.w = w, p.h = h;
    p.rgba.resize(size_t(w) * size_t(h) * 4);
    for (size_t i = 0; i < p.rgba.size(); i += 4) p.rgba[i] = r, p.rgba[i + 1] = g, p.rgba[i + 2] = b, p.rgba[i + 3] = 255;
    return p;
}

const uint8_t *px(const photo::Picture &p, int x, int y) { return &p.rgba[(size_t(y) * size_t(p.w) + size_t(x)) * 4]; }

} // namespace

int main() {
    // a neutral look changes nothing
    {
        photo::Picture p = solid(8, 6, 10, 200, 90);
        const std::vector<uint8_t> before = p.rgba;
        photo::apply_look(p.rgba.data(), p.w, p.h, photo::Look{});
        expect(p.rgba == before, "a neutral look leaves the picture as it is");
    }
    // black and white: the three channels equal, alpha kept
    {
        photo::Picture p = solid(4, 4, 200, 40, 10);
        photo::Look l;
        l.tone = 1;
        photo::apply_look(p.rgba.data(), p.w, p.h, l);
        const uint8_t *c = px(p, 1, 1);
        expect(c[0] == c[1] && c[1] == c[2], "black and white: grey");
        expect(c[3] == 255, "alpha kept");
        // the luminance (0.299, 0.587, 0.114) of 200, 40, 10: 84.4
        expect(std::abs(int(c[0]) - 84) <= 1, "black and white: the luminance");
    }
    // contrast around mid grey: 128 stays, a darker grey darkens
    {
        photo::Picture p = solid(2, 2, 128, 128, 128), q = solid(2, 2, 100, 100, 100);
        photo::Look l;
        l.contrast = 2;
        photo::apply_look(p.rgba.data(), p.w, p.h, l);
        photo::apply_look(q.rgba.data(), q.w, q.h, l);
        expect(px(p, 0, 0)[0] == 128, "contrast: mid grey stays");
        expect(px(q, 0, 0)[0] == 72, "contrast x2: 100 becomes 72");
    }
    // saturation 0: grey; brightness +0.5 on black: about 128
    {
        photo::Picture p = solid(2, 2, 255, 0, 0);
        photo::Look l;
        l.saturation = 0;
        photo::apply_look(p.rgba.data(), p.w, p.h, l);
        expect(px(p, 0, 0)[0] == px(p, 0, 0)[1], "saturation 0: grey");
        photo::Picture b = solid(2, 2, 0, 0, 0);
        photo::Look k;
        k.brightness = 0.5f;
        photo::apply_look(b.rgba.data(), b.w, b.h, k);
        expect(std::abs(int(px(b, 0, 0)[0]) - 128) <= 1, "brightness +50 %: black becomes mid grey");
    }
    // vignette: the corners darker than the centre, the centre unchanged
    {
        photo::Picture p = solid(41, 21, 200, 200, 200);
        photo::Look l;
        l.vignette = 1;
        photo::apply_look(p.rgba.data(), p.w, p.h, l);
        expect(px(p, 20, 10)[0] == 200, "vignette: the centre is kept");
        expect(px(p, 0, 0)[0] < 60, "vignette: the corner is darkened");
    }
    // sepia, warm and cold tones
    {
        photo::Picture s = solid(2, 2, 100, 100, 100), w = s, c = s;
        photo::Look l;
        l.tone = 2;
        photo::apply_look(s.rgba.data(), 2, 2, l);
        expect(px(s, 0, 0)[0] > px(s, 0, 0)[1] && px(s, 0, 0)[1] > px(s, 0, 0)[2], "sepia: red over green over blue");
        l.tone = 3;
        photo::apply_look(w.rgba.data(), 2, 2, l);
        expect(px(w, 0, 0)[0] > px(w, 0, 0)[2], "warm: more red than blue");
        l.tone = 4;
        photo::apply_look(c.rgba.data(), 2, 2, l);
        expect(px(c, 0, 0)[2] > px(c, 0, 0)[0], "cold: more blue than red");
    }
    // the photo with the touch screen: 400 x 240 over 320 x 240, at the top screen's scale
    {
        const photo::Picture top = solid(800, 480, 255, 0, 0), bottom = solid(320, 240, 0, 0, 255);
        const photo::Picture both = photo::compose(top, &bottom);
        expect(both.w == 800 && both.h == 960, "top and touch screen: 800 x 960");
        expect(px(both, 400, 100)[0] == 255, "the top screen on top");
        expect(px(both, 400, 700)[2] == 255 && px(both, 400, 700)[0] == 0, "the touch screen under it");
        expect(px(both, 10, 700)[0] == 0 && px(both, 10, 700)[2] == 0 && px(both, 10, 700)[3] == 255,
               "black on the sides of the touch screen (centred, 640 wide)");
        expect(px(both, 80, 700)[2] == 255 && px(both, 79, 700)[2] == 0, "the touch screen starts at x = 80");
        const photo::Picture alone = photo::compose(top, nullptr);
        expect(alone.w == 800 && alone.h == 480, "without the touch screen: the top screen only");
    }
    if (g_failures) return 1;
    std::printf("ok\n");
    return 0;
}
