#pragma once
// Four floats, four integers or sixteen bytes at a time, for the software renderer (raster.cpp): SSE2, which
// every x86-64 processor has, NEON, which every arm64 one has (phones, Macs), or plain loops elsewhere
// (PICA_PLAIN_SIMD forces them, for the tests). All give the same bits as the scalar code they replace: no fused
// multiply-add, no approximate reciprocal.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include <cmath>
#include <cstdint>
#include <cstring>

#if !defined(PICA_PLAIN_SIMD) && (defined(__SSE2__) || defined(_M_X64))
#define PICA_SSE2 1
#include <emmintrin.h>
#else
#define PICA_SSE2 0
#endif
#if !defined(PICA_PLAIN_SIMD) && !PICA_SSE2 && defined(__aarch64__) && defined(__ARM_NEON) && !defined(__ARM_BIG_ENDIAN)
#define PICA_NEON 1
#include <arm_neon.h>
#else
#define PICA_NEON 0
#endif

namespace pica::simd {

#if PICA_SSE2

struct F4 {
    __m128 v;
};
struct I4 {
    __m128i v;
};
struct B16 {
    __m128i v;
};

inline F4 load(const float *p) { return {_mm_loadu_ps(p)}; }
inline void store(float *p, F4 a) { _mm_storeu_ps(p, a.v); }
inline F4 splat(float f) { return {_mm_set1_ps(f)}; }
inline F4 operator+(F4 a, F4 b) { return {_mm_add_ps(a.v, b.v)}; }
inline F4 operator-(F4 a, F4 b) { return {_mm_sub_ps(a.v, b.v)}; }
inline F4 operator*(F4 a, F4 b) { return {_mm_mul_ps(a.v, b.v)}; }
inline F4 operator/(F4 a, F4 b) { return {_mm_div_ps(a.v, b.v)}; }
inline F4 least(F4 a, F4 b) { return {_mm_min_ps(a.v, b.v)}; }  // a < b ? a : b
inline F4 most(F4 a, F4 b) { return {_mm_max_ps(a.v, b.v)}; }   // a > b ? a : b
// `a` where `test` is finite (and not zero), else 0
inline F4 if_finite(F4 test, F4 a) { return {_mm_and_ps(_mm_cmpeq_ps(_mm_sub_ps(test.v, test.v), _mm_setzero_ps()), a.v)}; }
inline F4 if_nonzero(F4 test, F4 a) { return {_mm_and_ps(_mm_cmpneq_ps(test.v, _mm_setzero_ps()), a.v)}; }

inline F4 negate(F4 a) { return {_mm_xor_ps(a.v, _mm_set1_ps(-0.0f))}; }
inline F4 root(F4 a) { return {_mm_sqrt_ps(a.v)}; }
// the PICA's product: 0 when neither side is a NaN and the result is one (0 * infinity)
inline F4 times(F4 a, F4 b) {
    const __m128 r = _mm_mul_ps(a.v, b.v), wrong = _mm_and_ps(_mm_cmpunord_ps(r, r), _mm_cmpord_ps(a.v, b.v));
    return {_mm_andnot_ps(wrong, r)};
}
inline F4 one_if_ge(F4 a, F4 b) { return {_mm_and_ps(_mm_cmpge_ps(a.v, b.v), _mm_set1_ps(1.0f))}; }
inline F4 one_if_lt(F4 a, F4 b) { return {_mm_and_ps(_mm_cmplt_ps(a.v, b.v), _mm_set1_ps(1.0f))}; }
// a bit a float
inline uint32_t bits_eq(F4 a, F4 b) { return uint32_t(_mm_movemask_ps(_mm_cmpeq_ps(a.v, b.v))); }
inline uint32_t bits_lt(F4 a, F4 b) { return uint32_t(_mm_movemask_ps(_mm_cmplt_ps(a.v, b.v))); }
inline uint32_t bits_le(F4 a, F4 b) { return uint32_t(_mm_movemask_ps(_mm_cmple_ps(a.v, b.v))); }
inline bool any_nan(F4 a) { return _mm_movemask_ps(_mm_cmpunord_ps(a.v, a.v)) != 0; }
inline void transpose(F4 &a, F4 &b, F4 &c, F4 &d) { _MM_TRANSPOSE4_PS(a.v, b.v, c.v, d.v); }

inline I4 load(const int32_t *p) { return {_mm_loadu_si128(reinterpret_cast<const __m128i *>(p))}; }
inline void store(int32_t *p, I4 a) { _mm_storeu_si128(reinterpret_cast<__m128i *>(p), a.v); }
inline I4 splat(int32_t i) { return {_mm_set1_epi32(i)}; }
inline I4 operator+(I4 a, I4 b) { return {_mm_add_epi32(a.v, b.v)}; }
inline F4 to_float(I4 a) { return {_mm_cvtepi32_ps(a.v)}; }
inline I4 truncate(F4 a) { return {_mm_cvttps_epi32(a.v)}; }
inline I4 floor_i(F4 a) { // for |a| <= 1e6
    const __m128i i = _mm_cvttps_epi32(a.v);
    return {_mm_add_epi32(i, _mm_castps_si128(_mm_cmplt_ps(a.v, _mm_cvtepi32_ps(i))))};
}
// `a` where both are finite, else `other`
inline I4 if_finite2(F4 x, F4 y, I4 a, I4 other) {
    const __m128 z = _mm_setzero_ps();
    const __m128i m = _mm_castps_si128(
        _mm_and_ps(_mm_cmpeq_ps(_mm_sub_ps(x.v, x.v), z), _mm_cmpeq_ps(_mm_sub_ps(y.v, y.v), z)));
    return {_mm_or_si128(_mm_and_si128(m, a.v), _mm_andnot_si128(m, other.v))};
}
// four integers of 0..255 a channel -> four RGBA pixels
inline B16 pack_rgba(I4 r, I4 g, I4 b, I4 a) {
    return {_mm_or_si128(_mm_or_si128(r.v, _mm_slli_epi32(g.v, 8)),
                         _mm_or_si128(_mm_slli_epi32(b.v, 16), _mm_slli_epi32(a.v, 24)))};
}

inline B16 load_bytes(const void *p) { return {_mm_loadu_si128(static_cast<const __m128i *>(p))}; }
inline void store_bytes(void *p, B16 a) { _mm_storeu_si128(static_cast<__m128i *>(p), a.v); }
inline B16 splat_word(uint32_t w) { return {_mm_set1_epi32(int32_t(w))}; }
inline B16 invert(B16 a) { return {_mm_xor_si128(a.v, _mm_set1_epi32(-1))}; }
inline B16 add_sat(B16 a, B16 b) { return {_mm_adds_epu8(a.v, b.v)}; }
inline B16 sub_sat(B16 a, B16 b) { return {_mm_subs_epu8(a.v, b.v)}; }
// the bits of `a` where the mask has them, of `b` elsewhere
inline B16 choose(B16 mask, B16 a, B16 b) {
    return {_mm_or_si128(_mm_and_si128(mask.v, a.v), _mm_andnot_si128(mask.v, b.v))};
}
// byte `Channel` of each pixel, as a number
template <int Channel> inline I4 channel(B16 a) { return {_mm_and_si128(_mm_srli_epi32(a.v, 8 * Channel), _mm_set1_epi32(0xFF))}; }
// byte `channel` of each pixel, in its four bytes
template <int Channel> inline B16 spread(B16 a) {
    __m128i x = _mm_and_si128(_mm_srli_epi32(a.v, 8 * Channel), _mm_set1_epi32(0xFF));
    x = _mm_or_si128(x, _mm_slli_epi32(x, 8));
    return {_mm_or_si128(x, _mm_slli_epi32(x, 16))};
}
namespace detail {
inline __m128i div255(__m128i x) { // of 0..65025
    return _mm_srli_epi16(_mm_add_epi16(_mm_add_epi16(x, _mm_set1_epi16(1)), _mm_srli_epi16(x, 8)), 8);
}
template <class F> inline B16 wide(B16 a, B16 b, B16 c, F &&f) {
    const __m128i z = _mm_setzero_si128();
    return {_mm_packus_epi16(
        f(_mm_unpacklo_epi8(a.v, z), _mm_unpacklo_epi8(b.v, z), _mm_unpacklo_epi8(c.v, z)),
        f(_mm_unpackhi_epi8(a.v, z), _mm_unpackhi_epi8(b.v, z), _mm_unpackhi_epi8(c.v, z)))};
}
} // namespace detail
inline B16 mul255(B16 a, B16 b) { // a * b / 255
    return detail::wide(a, b, a, [](__m128i x, __m128i y, __m128i) { return detail::div255(_mm_mullo_epi16(x, y)); });
}
inline B16 mix255(B16 a, B16 b, B16 c) { // (a * c + b * (255 - c)) / 255
    return detail::wide(a, b, c, [](__m128i x, __m128i y, __m128i w) {
        const __m128i inv = _mm_sub_epi16(_mm_set1_epi16(255), w);
        return detail::div255(_mm_add_epi16(_mm_mullo_epi16(x, w), _mm_mullo_epi16(y, inv)));
    });
}
inline B16 add_signed(B16 a, B16 b) { // a + b - 128, within 0..255
    return detail::wide(a, b, a, [](__m128i x, __m128i y, __m128i) {
        return _mm_sub_epi16(_mm_add_epi16(x, y), _mm_set1_epi16(128)); // the pack clamps
    });
}
inline B16 reverse_words(B16 a) { // the four bytes of each pixel, last first
    const __m128i pairs = _mm_or_si128(_mm_slli_epi16(a.v, 8), _mm_srli_epi16(a.v, 8));
    return {_mm_or_si128(_mm_slli_epi32(pairs, 16), _mm_srli_epi32(pairs, 16))};
}
// two pixels of a row and the two under them, mixed: `x` and `y` go to the right and down, in 256ths; rounded
inline void mix_four(const void *row, const void *under, int x, int y, void *out) {
    const __m128i zero = _mm_setzero_si128(), left = _mm_set1_epi16(int16_t(256 - x)), right = _mm_set1_epi16(int16_t(x));
    const __m128i across = _mm_unpacklo_epi64(left, right);
    const auto mix_row = [&](const void *p) { // 0..65280, less 32768 to fit a signed word
        const __m128i two = _mm_unpacklo_epi8(_mm_loadl_epi64(static_cast<const __m128i *>(p)), zero);
        const __m128i m = _mm_mullo_epi16(two, across);
        return _mm_xor_si128(_mm_add_epi16(m, _mm_unpackhi_epi64(m, m)), _mm_set1_epi16(INT16_MIN));
    };
    const __m128i sum = _mm_madd_epi16(_mm_unpacklo_epi16(mix_row(row), mix_row(under)), _mm_set1_epi32((y << 16) | (256 - y)));
    const __m128i r = _mm_srli_epi32(_mm_add_epi32(sum, _mm_set1_epi32(32768 * 256 + 32768)), 16);
    const int32_t word = _mm_cvtsi128_si32(_mm_packus_epi16(_mm_packs_epi32(r, r), zero));
    std::memcpy(out, &word, sizeof word);
}

#elif PICA_NEON

struct F4 {
    float32x4_t v;
};
struct I4 {
    int32x4_t v;
};
struct B16 {
    uint8x16_t v;
};
namespace detail {
inline F4 keep(uint32x4_t mask, float32x4_t a) { return {vreinterpretq_f32_u32(vandq_u32(mask, vreinterpretq_u32_f32(a)))}; }
inline uint32x4_t finite(float32x4_t a) { return vceqzq_f32(vsubq_f32(a, a)); }
inline uint32_t bits(uint32x4_t mask) {
    alignas(16) static constexpr uint32_t BIT[4] = {1, 2, 4, 8};
    return vaddvq_u32(vandq_u32(mask, vld1q_u32(BIT)));
}
inline uint32x4_t fits(float32x4_t a) { // in an int32_t
    return vandq_u32(vcgeq_f32(a, vdupq_n_f32(-2147483648.0f)), vcltq_f32(a, vdupq_n_f32(2147483648.0f)));
}
} // namespace detail

inline F4 load(const float *p) { return {vld1q_f32(p)}; }
inline void store(float *p, F4 a) { vst1q_f32(p, a.v); }
inline F4 splat(float f) { return {vdupq_n_f32(f)}; }
inline F4 operator+(F4 a, F4 b) { return {vaddq_f32(a.v, b.v)}; }
inline F4 operator-(F4 a, F4 b) { return {vsubq_f32(a.v, b.v)}; }
inline F4 operator*(F4 a, F4 b) { return {vmulq_f32(a.v, b.v)}; }
inline F4 operator/(F4 a, F4 b) { return {vdivq_f32(a.v, b.v)}; }
// not vminq/vmaxq, which treat NaN and the two zeros otherwise
inline F4 least(F4 a, F4 b) { return {vbslq_f32(vcltq_f32(a.v, b.v), a.v, b.v)}; }
inline F4 most(F4 a, F4 b) { return {vbslq_f32(vcgtq_f32(a.v, b.v), a.v, b.v)}; }
inline F4 if_finite(F4 test, F4 a) { return detail::keep(detail::finite(test.v), a.v); }
inline F4 if_nonzero(F4 test, F4 a) { return detail::keep(vmvnq_u32(vceqzq_f32(test.v)), a.v); }

inline F4 negate(F4 a) { return {vnegq_f32(a.v)}; }
inline F4 root(F4 a) { return {vsqrtq_f32(a.v)}; }
inline F4 times(F4 a, F4 b) {
    const float32x4_t r = vmulq_f32(a.v, b.v);
    const uint32x4_t numbers = vandq_u32(vceqq_f32(a.v, a.v), vceqq_f32(b.v, b.v));
    return detail::keep(vornq_u32(vceqq_f32(r, r), numbers), r);
}
inline F4 one_if_ge(F4 a, F4 b) { return detail::keep(vcgeq_f32(a.v, b.v), vdupq_n_f32(1.0f)); }
inline F4 one_if_lt(F4 a, F4 b) { return detail::keep(vcltq_f32(a.v, b.v), vdupq_n_f32(1.0f)); }
inline uint32_t bits_eq(F4 a, F4 b) { return detail::bits(vceqq_f32(a.v, b.v)); }
inline uint32_t bits_lt(F4 a, F4 b) { return detail::bits(vcltq_f32(a.v, b.v)); }
inline uint32_t bits_le(F4 a, F4 b) { return detail::bits(vcleq_f32(a.v, b.v)); }
inline bool any_nan(F4 a) { return vminvq_u32(vceqq_f32(a.v, a.v)) == 0; }
inline void transpose(F4 &a, F4 &b, F4 &c, F4 &d) {
    const float32x4x2_t ac = vzipq_f32(a.v, c.v), bd = vzipq_f32(b.v, d.v);
    const float32x4x2_t low = vzipq_f32(ac.val[0], bd.val[0]), high = vzipq_f32(ac.val[1], bd.val[1]);
    a.v = low.val[0], b.v = low.val[1], c.v = high.val[0], d.v = high.val[1];
}

inline I4 load(const int32_t *p) { return {vld1q_s32(p)}; }
inline void store(int32_t *p, I4 a) { vst1q_s32(p, a.v); }
inline I4 splat(int32_t i) { return {vdupq_n_s32(i)}; }
inline I4 operator+(I4 a, I4 b) { return {vaddq_s32(a.v, b.v)}; }
inline F4 to_float(I4 a) { return {vcvtq_f32_s32(a.v)}; }
// as SSE2: the smallest integer for what does not fit
inline I4 truncate(F4 a) { return {vbslq_s32(detail::fits(a.v), vcvtq_s32_f32(a.v), vdupq_n_s32(INT32_MIN))}; }
inline I4 floor_i(F4 a) { return {vbslq_s32(detail::fits(a.v), vcvtmq_s32_f32(a.v), vdupq_n_s32(INT32_MIN))}; }
inline I4 if_finite2(F4 x, F4 y, I4 a, I4 other) {
    return {vbslq_s32(vandq_u32(detail::finite(x.v), detail::finite(y.v)), a.v, other.v)};
}
inline B16 pack_rgba(I4 r, I4 g, I4 b, I4 a) {
    const int32x4_t rg = vorrq_s32(r.v, vshlq_n_s32(g.v, 8)), ba = vorrq_s32(vshlq_n_s32(b.v, 16), vshlq_n_s32(a.v, 24));
    return {vreinterpretq_u8_s32(vorrq_s32(rg, ba))};
}

inline B16 load_bytes(const void *p) { return {vld1q_u8(static_cast<const uint8_t *>(p))}; }
inline void store_bytes(void *p, B16 a) { vst1q_u8(static_cast<uint8_t *>(p), a.v); }
inline B16 splat_word(uint32_t w) { return {vreinterpretq_u8_u32(vdupq_n_u32(w))}; }
inline B16 invert(B16 a) { return {vmvnq_u8(a.v)}; }
inline B16 add_sat(B16 a, B16 b) { return {vqaddq_u8(a.v, b.v)}; }
inline B16 sub_sat(B16 a, B16 b) { return {vqsubq_u8(a.v, b.v)}; }
inline B16 choose(B16 mask, B16 a, B16 b) { return {vbslq_u8(mask.v, a.v, b.v)}; }
template <int Channel> inline I4 channel(B16 a) {
    const uint32x4_t up = vshlq_n_u32(vreinterpretq_u32_u8(a.v), 24 - 8 * Channel); // the byte, on top
    return {vreinterpretq_s32_u32(vshrq_n_u32(up, 24))};
}
template <int Channel> inline B16 spread(B16 a) {
    const uint32x4_t up = vshlq_n_u32(vreinterpretq_u32_u8(a.v), 24 - 8 * Channel); // the byte, on top
    return {vreinterpretq_u8_u32(vmulq_n_u32(vshrq_n_u32(up, 24), 0x01010101u))};
}
namespace detail {
inline uint8x8_t div255(uint16x8_t x) { // of 0..65025
    return vshrn_n_u16(vaddq_u16(vaddq_u16(x, vdupq_n_u16(1)), vshrq_n_u16(x, 8)), 8);
}
} // namespace detail
inline B16 mul255(B16 a, B16 b) {
    return {vcombine_u8(detail::div255(vmull_u8(vget_low_u8(a.v), vget_low_u8(b.v))),
                        detail::div255(vmull_u8(vget_high_u8(a.v), vget_high_u8(b.v))))};
}
inline B16 mix255(B16 a, B16 b, B16 c) {
    const uint8x16_t inv = vmvnq_u8(c.v);
    return {vcombine_u8(
        detail::div255(vmlal_u8(vmull_u8(vget_low_u8(a.v), vget_low_u8(c.v)), vget_low_u8(b.v), vget_low_u8(inv))),
        detail::div255(vmlal_u8(vmull_u8(vget_high_u8(a.v), vget_high_u8(c.v)), vget_high_u8(b.v), vget_high_u8(inv))))};
}
inline B16 add_signed(B16 a, B16 b) {
    const auto half = [](uint8x8_t x, uint8x8_t y) {
        return vqmovun_s16(vsubq_s16(vreinterpretq_s16_u16(vaddl_u8(x, y)), vdupq_n_s16(128)));
    };
    return {vcombine_u8(half(vget_low_u8(a.v), vget_low_u8(b.v)), half(vget_high_u8(a.v), vget_high_u8(b.v)))};
}
inline B16 reverse_words(B16 a) { return {vrev32q_u8(a.v)}; }
inline void mix_four(const void *row, const void *under, int x, int y, void *out) {
    const auto mix_row = [&](const void *p) { // 0..65280
        const uint16x8_t two = vmovl_u8(vld1_u8(static_cast<const uint8_t *>(p)));
        return vmla_n_u16(vmul_n_u16(vget_low_u16(two), uint16_t(256 - x)), vget_high_u16(two), uint16_t(x));
    };
    const uint32x4_t sum = vmlal_n_u16(vmull_n_u16(mix_row(row), uint16_t(256 - y)), mix_row(under), uint16_t(y));
    const uint16x4_t r = vrshrn_n_u32(sum, 16); // rounded
    const uint32_t word = vget_lane_u32(vreinterpret_u32_u8(vmovn_u16(vcombine_u16(r, r))), 0);
    std::memcpy(out, &word, sizeof word);
}

#else

struct F4 {
    float v[4];
};
struct I4 {
    int32_t v[4];
};
struct B16 {
    uint8_t v[16];
};
namespace detail {
template <class T, class F> inline T each(int n, F &&f) {
    T r;
    for (int i = 0; i < n; i++) r.v[i] = f(i);
    return r;
}
inline bool finite(float f) { return f - f == 0.0f; }
inline uint8_t div255(int x) { return uint8_t((x + 1 + (x >> 8)) >> 8); }
} // namespace detail

inline F4 load(const float *p) { return detail::each<F4>(4, [&](int i) { return p[i]; }); }
inline void store(float *p, F4 a) { std::memcpy(p, a.v, sizeof a.v); }
inline F4 splat(float f) { return {{f, f, f, f}}; }
inline F4 operator+(F4 a, F4 b) { return detail::each<F4>(4, [&](int i) { return a.v[i] + b.v[i]; }); }
inline F4 operator-(F4 a, F4 b) { return detail::each<F4>(4, [&](int i) { return a.v[i] - b.v[i]; }); }
inline F4 operator*(F4 a, F4 b) { return detail::each<F4>(4, [&](int i) { return a.v[i] * b.v[i]; }); }
inline F4 operator/(F4 a, F4 b) { return detail::each<F4>(4, [&](int i) { return a.v[i] / b.v[i]; }); }
inline F4 least(F4 a, F4 b) { return detail::each<F4>(4, [&](int i) { return a.v[i] < b.v[i] ? a.v[i] : b.v[i]; }); }
inline F4 most(F4 a, F4 b) { return detail::each<F4>(4, [&](int i) { return a.v[i] > b.v[i] ? a.v[i] : b.v[i]; }); }
inline F4 if_finite(F4 test, F4 a) {
    return detail::each<F4>(4, [&](int i) { return detail::finite(test.v[i]) ? a.v[i] : 0.0f; });
}
inline F4 if_nonzero(F4 test, F4 a) {
    return detail::each<F4>(4, [&](int i) { return test.v[i] != 0.0f ? a.v[i] : 0.0f; });
}

inline F4 negate(F4 a) { return detail::each<F4>(4, [&](int i) { return -a.v[i]; }); }
inline F4 root(F4 a) { return detail::each<F4>(4, [&](int i) { return std::sqrt(a.v[i]); }); }
inline F4 times(F4 a, F4 b) {
    return detail::each<F4>(4, [&](int i) {
        const float r = a.v[i] * b.v[i];
        return r != r && a.v[i] == a.v[i] && b.v[i] == b.v[i] ? 0.0f : r;
    });
}
inline F4 one_if_ge(F4 a, F4 b) { return detail::each<F4>(4, [&](int i) { return a.v[i] >= b.v[i] ? 1.0f : 0.0f; }); }
inline F4 one_if_lt(F4 a, F4 b) { return detail::each<F4>(4, [&](int i) { return a.v[i] < b.v[i] ? 1.0f : 0.0f; }); }
namespace detail {
template <class F> inline uint32_t bits(F &&f) {
    uint32_t r = 0;
    for (int i = 0; i < 4; i++) r |= uint32_t(f(i)) << i;
    return r;
}
} // namespace detail
inline uint32_t bits_eq(F4 a, F4 b) { return detail::bits([&](int i) { return a.v[i] == b.v[i]; }); }
inline uint32_t bits_lt(F4 a, F4 b) { return detail::bits([&](int i) { return a.v[i] < b.v[i]; }); }
inline uint32_t bits_le(F4 a, F4 b) { return detail::bits([&](int i) { return a.v[i] <= b.v[i]; }); }
inline bool any_nan(F4 a) { return bits_eq(a, a) != 0xFu; }
inline void transpose(F4 &a, F4 &b, F4 &c, F4 &d) {
    F4 *r[4] = {&a, &b, &c, &d};
    for (int i = 0; i < 4; i++)
        for (int k = 0; k < i; k++) {
            const float t = r[i]->v[k];
            r[i]->v[k] = r[k]->v[i];
            r[k]->v[i] = t;
        }
}

inline I4 load(const int32_t *p) { return detail::each<I4>(4, [&](int i) { return p[i]; }); }
inline void store(int32_t *p, I4 a) { std::memcpy(p, a.v, sizeof a.v); }
inline I4 splat(int32_t v) { return {{v, v, v, v}}; }
inline I4 operator+(I4 a, I4 b) {
    return detail::each<I4>(4, [&](int i) { return int32_t(uint32_t(a.v[i]) + uint32_t(b.v[i])); });
}
inline F4 to_float(I4 a) { return detail::each<F4>(4, [&](int i) { return float(a.v[i]); }); }
// as SSE2: the smallest integer for what does not fit
inline I4 truncate(F4 a) {
    return detail::each<I4>(4, [&](int i) {
        return a.v[i] >= -2147483648.0f && a.v[i] < 2147483648.0f ? int32_t(a.v[i]) : INT32_MIN;
    });
}
inline I4 floor_i(F4 a) {
    const I4 t = truncate(a);
    return detail::each<I4>(4, [&](int i) { return t.v[i] == INT32_MIN ? t.v[i] : t.v[i] - int32_t(a.v[i] < float(t.v[i])); });
}
inline I4 if_finite2(F4 x, F4 y, I4 a, I4 other) {
    return detail::each<I4>(4, [&](int i) { return detail::finite(x.v[i]) && detail::finite(y.v[i]) ? a.v[i] : other.v[i]; });
}
inline B16 pack_rgba(I4 r, I4 g, I4 b, I4 a) {
    const I4 *c[4] = {&r, &g, &b, &a};
    return detail::each<B16>(16, [&](int i) { return uint8_t(c[i & 3]->v[i >> 2]); });
}

inline B16 load_bytes(const void *p) {
    B16 r;
    std::memcpy(r.v, p, sizeof r.v);
    return r;
}
inline void store_bytes(void *p, B16 a) { std::memcpy(p, a.v, sizeof a.v); }
inline B16 splat_word(uint32_t w) {
    return detail::each<B16>(16, [&](int i) { return uint8_t(w >> (8 * (i & 3))); });
}
inline B16 invert(B16 a) { return detail::each<B16>(16, [&](int i) { return uint8_t(~a.v[i]); }); }
inline B16 add_sat(B16 a, B16 b) {
    return detail::each<B16>(16, [&](int i) { return uint8_t(a.v[i] + b.v[i] > 255 ? 255 : a.v[i] + b.v[i]); });
}
inline B16 sub_sat(B16 a, B16 b) {
    return detail::each<B16>(16, [&](int i) { return uint8_t(a.v[i] > b.v[i] ? a.v[i] - b.v[i] : 0); });
}
inline B16 choose(B16 mask, B16 a, B16 b) {
    return detail::each<B16>(16, [&](int i) { return uint8_t((mask.v[i] & a.v[i]) | (~mask.v[i] & b.v[i])); });
}
template <int Channel> inline I4 channel(B16 a) {
    return detail::each<I4>(4, [&](int i) { return int32_t(a.v[4 * i + Channel]); });
}
template <int Channel> inline B16 spread(B16 a) {
    return detail::each<B16>(16, [&](int i) { return a.v[(i & ~3) + Channel]; });
}
inline B16 mul255(B16 a, B16 b) {
    return detail::each<B16>(16, [&](int i) { return detail::div255(a.v[i] * b.v[i]); });
}
inline B16 mix255(B16 a, B16 b, B16 c) {
    return detail::each<B16>(16, [&](int i) { return detail::div255(a.v[i] * c.v[i] + b.v[i] * (255 - c.v[i])); });
}
inline B16 add_signed(B16 a, B16 b) {
    return detail::each<B16>(16, [&](int i) {
        const int s = a.v[i] + b.v[i] - 128;
        return uint8_t(s < 0 ? 0 : s > 255 ? 255 : s);
    });
}
inline B16 reverse_words(B16 a) {
    return detail::each<B16>(16, [&](int i) { return a.v[i ^ 3]; });
}
inline void mix_four(const void *row, const void *under, int x, int y, void *out) {
    const uint8_t *a = static_cast<const uint8_t *>(row), *b = static_cast<const uint8_t *>(under);
    uint8_t r[4];
    for (int k = 0; k < 4; k++)
        r[k] = uint8_t(((a[k] * (256 - x) + a[k + 4] * x) * (256 - y) + (b[k] * (256 - x) + b[k + 4] * x) * y + 32768) >> 16);
    std::memcpy(out, r, sizeof r);
}

#endif

} // namespace pica::simd
