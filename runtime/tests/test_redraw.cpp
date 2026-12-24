// The game's pictures drawn again larger (video/redraw.h), on made-up ones.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "video/redraw.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

int failures = 0;
void check(bool ok, const char *what, int scale) {
    if (ok) return;
    std::printf("FAIL (x%d): %s\n", scale, what);
    failures++;
}

using Rows = std::vector<std::string>;
struct Picture {
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
    const uint8_t *at(int x, int y) const { return &rgba[size_t(y * w + x) * 4]; }
};

// '#': white, '.': dark blue, ' ': transparent (with a colour of its own, which must never show)
Picture picture(const Rows &rows) {
    Picture p{int(rows[0].size()), int(rows.size()), {}};
    for (const std::string &row : rows)
        for (const char c : row) {
            const uint8_t white[4] = {255, 255, 255, 255}, blue[4] = {0, 0, 96, 255}, none[4] = {255, 0, 0, 0};
            const uint8_t *from = c == '#' ? white : c == '.' ? blue : none;
            p.rgba.insert(p.rgba.end(), from, from + 4);
        }
    return p;
}

Picture larger(const Picture &p, int scale) {
    return {p.w * scale, p.h * scale, redraw::enlarge(p.rgba.data(), uint32_t(p.w), uint32_t(p.h), scale)};
}

Picture mirrored(const Picture &p, bool across, bool down) {
    Picture out = p;
    for (int y = 0; y < p.h; y++)
        for (int x = 0; x < p.w; x++) std::memcpy(&out.rgba[size_t(y * p.w + x) * 4], p.at(across ? p.w - 1 - x : x, down ? p.h - 1 - y : y), 4);
    return out;
}

// Every pixel only repeated: the picture's squares are kept.
bool unchanged(const Picture &from, const Picture &to, int scale) {
    if (to.w != from.w * scale || to.h != from.h * scale || to.rgba.size() != size_t(to.w * to.h) * 4) return false;
    for (int y = 0; y < to.h; y++)
        for (int x = 0; x < to.w; x++)
            if (std::memcmp(to.at(x, y), from.at(x / scale, y / scale), 4)) return false;
    return true;
}

const Rows kFrame = {"........", ".######.", ".#....#.", ".#....#.", ".#....#.", ".######.", "........"};
const Rows kLetterI = {".....", "..#..", ".....", "..#..", "..#..", "..#..", "....."};
const Rows kSlant = {"#.......", "##......", "###.....", "####....", "#####...", "######..", "#######.", "########"};
const Rows kFlat = {"........", "##......", "####....", "######..", "########", "########"};
const Rows kSprite = {"        ", "   ##   ", "  ####  ", " ###### ", " ###### ", "  ####  ", "   ##   ", "        "};

} // namespace

int main() {
    for (int scale = 2; scale <= 8; scale++) {
        const Picture frame = picture(kFrame), i = picture(kLetterI);
        check(unchanged(frame, larger(frame, scale), scale), "a frame keeps its square corners", scale);
        check(unchanged(i, larger(i, scale), scale), "an i keeps its dot and its straight stroke", scale);

        for (const Rows &rows : {kSlant, kFlat, kSprite}) {
            const Picture p = picture(rows), big = larger(p, scale);
            check(!unchanged(p, big, scale), "the steps of an outline are redrawn", scale);
            for (int k = 1; k < 4; k++)
                check(larger(mirrored(p, k & 1, k & 2), scale).rgba == mirrored(big, k & 1, k & 2).rgba, "a mirrored picture is redrawn the same", scale);
        }

        // the inside of a step is filled, its outside is cut: along the line, white and blue in equal parts
        const Picture slant = larger(picture(kSlant), scale);
        long white = 0;
        for (int y = 3 * scale; y < 5 * scale; y++)
            for (int x = 0; x < slant.w; x++) white += slant.at(x, y)[0];
        const long before = 255L * scale * scale * (4 + 5);
        check(std::abs(white - before) < before / 20, "a redrawn line stays where it was", scale);

        const Picture sprite = larger(picture(kSprite), scale);
        bool red = false, partly = false, beside = false;
        for (int y = 0; y < sprite.h; y++)
            for (int x = 0; x < sprite.w; x++) {
                const uint8_t *c = sprite.at(x, y);
                if (c[3] && (c[0] != 255 || c[1] != 255 || c[2] != 255)) red = true;
                if (c[3] && c[3] != 255) partly = true;
                // hidden, but next to a visible one: a linear filter would show it
                for (int k = 0; k < 9 && !c[3]; k++) {
                    const int nx = x + k % 3 - 1, ny = y + k / 3 - 1;
                    if (nx >= 0 && ny >= 0 && nx < sprite.w && ny < sprite.h && sprite.at(nx, ny)[3] && !c[1]) beside = true;
                }
            }
        check(!red, "a transparent pixel gives no colour to the edge of a sprite", scale);
        check(!beside, "nor through a linear filter", scale);
        check(partly, "the edge of a sprite is smooth", scale);
    }

    check(redraw::scale_for(64, 64) == 8 && redraw::scale_for(256, 256) == 6, "a usual texture is six or eight times larger", 8);
    check(redraw::scale_for(512, 256) == 2 && redraw::scale_for(512, 512) == 2, "a large one twice", 2);
    check(redraw::scale_for(1024, 512) == 1 && redraw::scale_for(2, 64) == 1, "a very large or tiny one is left as it is", 1);

    if (!failures) std::printf("redraw: ok\n");
    return failures != 0;
}
