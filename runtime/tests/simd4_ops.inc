// Every operation of video/simd4.h on the same awkward inputs, for test_simd4.cpp: included once with the
// processor's vectors and once with the plain loops, each in a namespace of its own.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "video/simd4.h"

#include <limits>
#include <random>
#include <string>
#include <utility>
#include <vector>

void SIMD4_OPS(std::vector<std::pair<std::string, std::vector<uint32_t>>> &out) {
    using namespace pica::simd;
    std::mt19937 random(1234);
    constexpr float INF = std::numeric_limits<float>::infinity(), NOT = std::numeric_limits<float>::quiet_NaN();
    const std::vector<float> odd{0.0f, -0.0f, 1.0f, -1.0f, 0.5f, -0.5f, 1e-40f, -1e-40f, 3.4e38f, -3.4e38f, INF, -INF, NOT,
                                 2147483648.0f, -2147483648.0f, 2147483520.0f, 16777215.0f, -7.25f, 255.0f, 1e6f, -1e6f};
    const auto pick = [&](bool small) {
        if (!small && random() % 3 == 0) return odd[random() % odd.size()];
        return float(int32_t(random())) / float(1u << (13 + random() % 12));
    };
    const auto note = [&](const char *name, const auto &value) {
        uint32_t words[4];
        std::memcpy(words, &value, sizeof words);
        std::vector<uint32_t> &all = (out.empty() || out.back().first != name ? out.emplace_back(name, std::vector<uint32_t>{}) : out.back()).second;
        for (uint32_t w : words) all.push_back(w);
    };
    // a NaN is a NaN: processors do not agree on its sign and payload
    const auto note_f = [&](const char *name, F4 value) {
        float f[4];
        store(f, value);
        for (float &x : f)
            if (x != x) x = NOT;
        note(name, f);
    };
    const auto note_i = [&](const char *name, I4 value) {
        int32_t i[4];
        store(i, value);
        note(name, i);
    };
    const auto note_b = [&](const char *name, B16 value) {
        uint8_t b[16];
        store_bytes(b, value);
        note(name, b);
    };
    const auto note_w = [&](const char *name, uint32_t value) {
        const uint32_t w[4] = {value, 0, 0, 0};
        note(name, w);
    };
    for (int round = 0; round < 20000; round++) {
        float f[4][4], within[4];
        int32_t n[4][4], part[4][4];
        uint8_t b[3][16];
        for (auto &row : f)
            for (float &x : row) x = pick(false);
        for (float &x : within) do x = pick(true); while (std::fabs(x) > 1e6f);
        for (auto &row : n)
            for (int32_t &x : row) x = int32_t(random());
        for (auto &row : part)
            for (int32_t &x : row) x = int32_t(random() & 255);
        for (auto &row : b)
            for (uint8_t &x : row) x = random() % 4 ? uint8_t(random()) : random() % 2 ? 255 : 0;
        F4 p = load(f[0]), q = load(f[1]), r = load(f[2]), s = load(f[3]);
        const I4 i = load(n[0]), j = load(n[1]);
        const B16 x = load_bytes(b[0]), y = load_bytes(b[1]), z = load_bytes(b[2]);
        note_f("+", p + q), note_f("-", p - q), note_f("*", p * q), note_f("/", p / q);
        note_f("least", least(p, q)), note_f("most", most(p, q)), note_f("splat f", splat(f[0][0]));
        note_f("if_finite", if_finite(p, q)), note_f("if_nonzero", if_nonzero(p, q));
        note_f("negate", negate(p)), note_f("root", root(p)), note_f("times", times(p, q));
        note_f("one_if_ge", one_if_ge(p, q)), note_f("one_if_lt", one_if_lt(p, q));
        note_w("bits_eq", bits_eq(p, q)), note_w("bits_lt", bits_lt(p, q)), note_w("bits_le", bits_le(p, q));
        note_w("any_nan", any_nan(p));
        note_i("+ i", i + j), note_i("splat i", splat(n[0][0])), note_f("to_float", to_float(i));
        note_i("truncate", truncate(p)), note_i("floor_i", floor_i(load(within)));
        note_i("if_finite2", if_finite2(p, q, i, j));
        note_b("pack_rgba", pack_rgba(load(part[0]), load(part[1]), load(part[2]), load(part[3])));
        note_b("splat_word", splat_word(uint32_t(n[0][0]))), note_b("invert", invert(x));
        note_b("add_sat", add_sat(x, y)), note_b("sub_sat", sub_sat(x, y)), note_b("choose", choose(z, x, y));
        note_b("spread 0", spread<0>(x)), note_b("spread 1", spread<1>(x));
        note_b("spread 2", spread<2>(x)), note_b("spread 3", spread<3>(x));
        note_i("channel 0", channel<0>(x)), note_i("channel 1", channel<1>(x));
        note_i("channel 2", channel<2>(x)), note_i("channel 3", channel<3>(x));
        note_b("mul255", mul255(x, y)), note_b("mix255", mix255(x, y, z)), note_b("add_signed", add_signed(x, y));
        note_b("reverse_words", reverse_words(x));
        uint32_t mixed = 0;
        mix_four(b[0], b[1], int(random() % 257), int(random() % 257), &mixed);
        note_w("mix_four", mixed);
        transpose(p, q, r, s);
        note_f("transpose a", p), note_f("transpose b", q), note_f("transpose c", r), note_f("transpose d", s);
    }
}
