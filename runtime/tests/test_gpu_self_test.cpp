// The verdict of the GPU renderer's drawing test (video/gpu/self_test.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "video/gpu/self_test.h"

#include <cstdio>
#include <vector>

using namespace pica::gpu;

static int bad = 0;
#define CHECK(x) \
    do { \
        if (!(x)) std::printf("line %d: %s\n", __LINE__, #x), bad++; \
    } while (0)

int main() {
    const int row = kSelfTestSide * kSelfTestCells;
    std::vector<uint8_t> px(size_t(row) * kSelfTestSide * 4);
    const auto fill = [&](int cell, int r, int g, int b) {
        for (int y = 0; y < kSelfTestSide; y++)
            for (int x = cell * kSelfTestSide; x < (cell + 1) * kSelfTestSide; x++) {
                uint8_t *p = &px[size_t(y * row + x) * 4];
                p[0] = uint8_t(r), p[1] = uint8_t(g), p[2] = uint8_t(b), p[3] = 255;
            }
    };
    for (int c = 0; c < kSelfTestCells; c++) fill(c, 200, 100, 50);
    CHECK(judge_self_test(px.data()).off.empty());
    CHECK(!judge_self_test(px.data()).black);

    fill(kCellFade, 198, 101, 52); // rounded another way
    CHECK(judge_self_test(px.data()).off.empty());

    fill(kCellWDepth, 0, 0, 255); // another colour: said, not a reason to stop using the card
    CHECK(judge_self_test(px.data()).off == "w-depth 0/0/255");
    CHECK(!judge_self_test(px.data()).black);

    fill(kCellTexture, 0, 0, 0);
    CHECK(judge_self_test(px.data()).off == "texture 0/0/0, w-depth 0/0/255");
    CHECK(judge_self_test(px.data()).black);

    // tolerance boundary (+/-4 matches, +/-5 is reported as off)
    for (int c = 0; c < kSelfTestCells; c++) fill(c, 196, 96, 46);
    CHECK(judge_self_test(px.data()).off.empty());
    for (int c = 0; c < kSelfTestCells; c++) fill(c, 204, 104, 54);
    CHECK(judge_self_test(px.data()).off.empty());
    fill(kCellOpaque, 195, 100, 50);
    CHECK(judge_self_test(px.data()).off == "opaque 195/100/50");
    CHECK(!judge_self_test(px.data()).black);

    // black boundary (<=4 in all channels is black; 5 in any channel is off but not black)
    fill(kCellOpaque, 5, 5, 5);
    CHECK(judge_self_test(px.data()).off == "opaque 5/5/5");
    CHECK(!judge_self_test(px.data()).black);
    fill(kCellOpaque, 0, 5, 0);
    CHECK(judge_self_test(px.data()).off == "opaque 0/5/0");
    CHECK(!judge_self_test(px.data()).black);
    fill(kCellOpaque, 4, 4, 4);
    CHECK(judge_self_test(px.data()).off == "opaque 4/4/4");
    CHECK(judge_self_test(px.data()).black);

    CHECK(judge_self_test(nullptr).off.empty());
    CHECK(!judge_self_test(nullptr).black);

    if (!bad) std::puts("ok");
    return bad ? 1 : 0;
}
