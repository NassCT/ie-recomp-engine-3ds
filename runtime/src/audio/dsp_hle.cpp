// DSP firmware HLE. The game and the DSP share two copies ("regions") of a block of DSP RAM;
// the game fills the one with the newer frame counter, the DSP reads it and writes results to
// the other. Layout and behavior follow 3dbrew and Citra's audio_core, which documented the
// firmware's structures.
//
// Within a region, multi-word integers are "middle-endian" (two 16-bit halves, high first)
// unless noted; floats, dirty-flag words, and the auxiliary PCM32 mixes are plain little-endian.
#include "dsp_hle.h"
#include "state_io.h"

#include "frontend/frontend.h"
#include "log.h"
#include "memory.h"
#include "video/pica.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <vector>

namespace audio {
namespace {

constexpr uint32_t REGION0 = 0x1FF50000, REGION1 = 0x1FF70000;
constexpr int SOURCES = 24;

// byte offsets inside a region (DSP word address - 0x8000, times two)
constexpr uint32_t FRAME_COUNTER = 0x7FFE;
constexpr uint32_t SOURCE_CONFIG = 0x3D24, SOURCE_CONFIG_SIZE = 192;
constexpr uint32_t SOURCE_STATUS = 0x0D00, SOURCE_STATUS_SIZE = 12;
constexpr uint32_t ADPCM_COEFFS = 0x4F24; // 16 x s16 per source
constexpr uint32_t DSP_CONFIG = 0x2860;
constexpr uint32_t DSP_STATUS = 0x0800;
constexpr uint32_t FINAL_SAMPLES = 0x0A80;
constexpr uint32_t INTERMEDIATE = 0x2924; // two aux mixes of 4 channels x 160 s32

// source configuration fields
enum : uint32_t {
    C_DIRTY = 0, C_GAIN = 4, C_RATE = 52, C_INTERP = 56, C_FILTERS = 58, C_SIMPLE = 60, C_BIQUAD = 64,
    C_BUFFERS_DIRTY = 74, C_BUFFERS = 76, C_LOOP_RELATED = 156, C_ENABLE = 160, C_SYNC = 162, C_PLAY_POS = 164,
    C_ADDR = 172, C_LENGTH = 176, C_FLAGS1 = 180, C_ADPCM_PS = 182, C_ADPCM_YN = 184, C_FLAGS2 = 188,
    C_BUFFER_ID = 190,
};
// dirty bits
enum : uint32_t {
    D_FORMAT = 1u << 0, D_MONO_STEREO = 1u << 1, D_ADPCM_COEFFS = 1u << 2, D_PARTIAL_EMBEDDED = 1u << 3,
    D_PARTIAL_RESET = 1u << 4, D_ENABLE = 1u << 16, D_INTERP = 1u << 17, D_RATE = 1u << 18, D_QUEUE = 1u << 19,
    D_PLAY_POS = 1u << 21, D_FILTERS = 1u << 22, D_SIMPLE = 1u << 23, D_BIQUAD = 1u << 24, D_GAIN0 = 1u << 25,
    D_SYNC = 1u << 28, D_RESET = 1u << 29, D_EMBEDDED = 1u << 30,
};
enum Format : uint8_t { PCM8 = 0, PCM16 = 1, ADPCM = 2 };

using Sample = std::array<int16_t, 2>;
using Quad = std::array<int32_t, 4>;

inline int16_t clamp16(int32_t v) { return int16_t(std::clamp(v, -32768, 32767)); }
// The console's "soft" clipping: a peak too loud is rounded, not cut flat, which crackles. Its exact curve is not known
// (Azahar's source says so too). Ours leaves everything under three quarters of the range as it is, then bends without a corner.
inline int16_t soft_clip16(int32_t v) {
    constexpr int32_t KNEE = 24576;
    if (v >= -KNEE && v <= KNEE) return int16_t(v);
    constexpr double ROOM = 32767.0 - KNEE;
    const double over = (std::abs(double(v)) - KNEE) / ROOM;
    const int32_t bent = KNEE + int32_t(ROOM * std::tanh(over));
    return int16_t(v < 0 ? -bent : bent);
}
inline int16_t round_clamp16(double v) {
    double r = v >= 0.0 ? v + 0.5 : v - 0.5;
    if (r >= 32767.0) return 32767;
    if (r <= -32768.0) return -32768;
    return int16_t(r);
}

// ---- region access ----

struct Region {
    uint8_t *base;
    uint8_t *at(uint32_t off) const { return base + off; }
    uint16_t u16(uint32_t off) const { return uint16_t(base[off] | (base[off + 1] << 8)); }
    int16_t s16(uint32_t off) const { return int16_t(u16(off)); }
    uint32_t u32le(uint32_t off) const { return u16(off) | (uint32_t(u16(off + 2)) << 16); }
    uint32_t u32dsp(uint32_t off) const { return (uint32_t(u16(off)) << 16) | u16(off + 2); }
    float f32(uint32_t off) const {
        float f;
        std::memcpy(&f, base + off, 4);
        return f;
    }
    void put16(uint32_t off, uint32_t v) const {
        base[off] = uint8_t(v);
        base[off + 1] = uint8_t(v >> 8);
    }
    void put32le(uint32_t off, uint32_t v) const {
        put16(off, v);
        put16(off + 2, v >> 16);
    }
    void put32dsp(uint32_t off, uint32_t v) const {
        put16(off, v >> 16);
        put16(off + 2, v);
    }
};

// ---- per-voice filters ----

struct Filters {
    bool simple_on = false, biquad_on = false;
    int32_t s_b0 = 1 << 15, s_a1 = 0;
    Sample s_y1{};
    int32_t b_a1 = 0, b_a2 = 0, b_b0 = 1 << 14, b_b1 = 0, b_b2 = 0;
    Sample b_x1{}, b_x2{}, b_y1{}, b_y2{};

    void enable(bool simple, bool biquad) {
        simple_on = simple, biquad_on = biquad;
        if (!simple) s_b0 = 1 << 15, s_a1 = 0, s_y1 = {};
        if (!biquad) b_a1 = b_a2 = b_b1 = b_b2 = 0, b_b0 = 1 << 14, b_x1 = b_x2 = b_y1 = b_y2 = {};
    }

    void process(std::array<Sample, SAMPLES_PER_FRAME> &frame) {
        if (!simple_on && !biquad_on) return;
        for (Sample &x : frame) {
            if (simple_on) {
                for (int c = 0; c < 2; c++) {
                    int64_t v = (int64_t(s_b0) * x[c] + int64_t(s_a1) * s_y1[c]) >> 15;
                    x[c] = int16_t(std::clamp<int64_t>(v, -32768, 32767));
                }
                s_y1 = x;
            }
            if (biquad_on) {
                Sample y;
                for (int c = 0; c < 2; c++) {
                    int64_t v = (int64_t(b_b0) * x[c] + int64_t(b_b1) * b_x1[c] + int64_t(b_b2) * b_x2[c] +
                                 int64_t(b_a1) * b_y1[c] + int64_t(b_a2) * b_y2[c]) >> 14;
                    y[c] = int16_t(std::clamp<int64_t>(v, -32768, 32767));
                }
                b_x2 = b_x1, b_x1 = x, b_y2 = b_y1, b_y1 = y;
                x = y;
            }
        }
    }
};

// ---- voices ----

struct Buffer {
    uint32_t addr, length;
    uint8_t adpcm_ps;
    int16_t yn1, yn2;
    bool adpcm_dirty, looping;
    uint16_t id;
    bool stereo;
    uint8_t format;
    bool from_queue;
    uint32_t play_position;
    bool has_played;
};

// Decodes voice samples directly into `out`, reusing its allocated capacity across frames.
// Returns false without clobbering `out` if the source address/length cannot be read.
bool decode_into(std::vector<Sample> &out, uint8_t format, bool stereo, uint32_t addr, uint32_t count,
                 const int16_t coeffs[16], int16_t &yn1, int16_t &yn2) {
    if (!count) return false;
    uint32_t channels = stereo ? 2 : 1;
    uint64_t bytes64 = format == PCM8 ? uint64_t(count) * channels
                     : format == PCM16 ? uint64_t(count) * channels * 2
                                       : (uint64_t(count) + 13) / 14 * 8;
    constexpr uint64_t MAX_DECODE_BYTES = 64ull * 1024u * 1024u;
    if (!bytes64 || bytes64 > MAX_DECODE_BYTES) return false;
    uint32_t aligned = format == ADPCM ? (addr & ~3u) : format == PCM16 ? (addr & ~1u) : addr;
    const uint8_t *p = pica::phys(aligned, uint32_t(bytes64));
    if (!p) return false;
    out.resize(count);
    if (format == PCM8) {
        for (uint32_t i = 0; i < count; i++) {
            int16_t l = int16_t(int8_t(p[i * channels]) * 256);
            out[i] = {l, stereo ? int16_t(int8_t(p[i * 2 + 1]) * 256) : l};
        }
    } else if (format == PCM16) {
        if (stereo) {
            if constexpr (std::endian::native == std::endian::little) {
                static_assert(sizeof(Sample) == 4);
                std::memcpy(out.data(), p, size_t(count) * 4);
            } else {
                for (uint32_t i = 0; i < count; i++) {
                    int16_t l = int16_t(uint16_t(p[size_t(i) * 4] | (p[size_t(i) * 4 + 1] << 8)));
                    int16_t r = int16_t(uint16_t(p[size_t(i) * 4 + 2] | (p[size_t(i) * 4 + 3] << 8)));
                    out[i] = {l, r};
                }
            }
        } else {
            for (uint32_t i = 0; i < count; i++) {
                int16_t l;
                std::memcpy(&l, p + size_t(i) * 2, 2);
                out[i] = {l, l};
            }
        }
    } else { // DSP-ADPCM: 8-byte frames of a scale/predictor byte and 14 4-bit samples
        int64_t y1 = yn1, y2 = yn2;
        for (uint32_t i = 0; i < count; i++) {
            const uint8_t *frame = p + (size_t(i) / 14) * 8;
            int64_t scale = int64_t(1) << (frame[0] & 0xF);
            int idx = (frame[0] >> 4) & 7;
            uint32_t k = i % 14;
            int nibble = (k & 1) ? frame[1 + k / 2] & 0xF : frame[1 + k / 2] >> 4;
            if (nibble >= 8) nibble -= 16;
            int64_t v = (((int64_t(nibble) * scale) << 11) + 0x400 + int64_t(coeffs[idx * 2]) * y1 +
                         int64_t(coeffs[idx * 2 + 1]) * y2) >> 11;
            v = std::clamp<int64_t>(v, -32768, 32767);
            y2 = y1, y1 = v;
            out[i] = {int16_t(v), int16_t(v)};
        }
        yn1 = int16_t(y1), yn2 = int16_t(y2);
    }
    return true;
}

struct Voice {
    bool enabled = false;
    uint16_t sync_count = 0;
    float rate = 1.0f;
    uint8_t interp = 0;
    std::array<std::array<float, 4>, 3> gain{}, ramp_start{};
    std::array<bool, 3> ramp_active{};
    Filters filters;
    int16_t coeffs[16] = {};
    int16_t yn1 = 0, yn2 = 0;
    uint8_t format = PCM16;
    bool stereo = false;

    std::vector<Buffer> queue; // ordered by buffer id, lowest first

    // the buffer being played; `pos` indexes `samples`
    std::vector<Sample> samples;
    size_t pos = 0;
    uint32_t sample_number = 0;
    uint32_t cur_addr = 0, cur_length = 0;
    uint8_t cur_format = PCM16;
    bool cur_stereo = false, cur_looping = false;
    uint16_t cur_id = 0, last_id = 0;
    // « another buffer plays » (or none is left), said to the game until it has read it: see settle_update()
    bool buffer_update = false;
    bool update_new = false;   // not in a status yet
    bool update_told = false;  // in a status written, and maybe not read
    uint32_t update_until = 0; // the answer of the game (`answers`) by which it has read that status

    // interpolation history (xn3 -> xn2 -> xn1 -> samples[pos])
    uint64_t fpos = 0;
    Sample xn3{}, xn2{}, xn1{};

    std::array<Sample, SAMPLES_PER_FRAME> frame{};

    // A short ring the game keeps refilling (its streamed music and voices): what each place held a lap ago.
    // When the game stops for a moment (a loading, a slow frame), the ring still turns and the same scrap is
    // heard again and again: those laps are silent instead. A loop that never changed is a sound of its own.
    static constexpr uint32_t LONGEST_RING = 16384;
    std::vector<uint32_t> lap;
    std::vector<uint8_t> lap_known;
    uint32_t lap_addr = 0;
    bool refilled = false;
    float level = 1.0f; // 0 while silent for that

    // whether the next frame of the ring is what was played there a lap ago
    bool stale_ring() {
        if (!is_streaming_pcm16() || !cur_length || cur_length > LONGEST_RING) return false;
        const uint32_t bytes = cur_stereo ? 4 : 2;
        const uint8_t *p = pica::phys(cur_addr & ~1u, cur_length * bytes);
        if (!p) return false;
        if (lap_addr != cur_addr || lap.size() != cur_length) {
            lap.assign(cur_length, 0);
            lap_known.assign(cur_length, 0);
            lap_addr = cur_addr, refilled = false;
        }
        const uint32_t count = std::min(cur_length, uint32_t(std::ceil(double(rate) * SAMPLES_PER_FRAME)));
        bool same = true, sound = false;
        for (uint32_t i = 0; i < count; i++) {
            const uint32_t at = (sample_number + i) % cur_length;
            uint32_t now = 0;
            std::memcpy(&now, p + size_t(at) * bytes, bytes);
            if (lap_known[at] && lap[at] != now) refilled = true;
            if (!lap_known[at] || lap[at] != now) same = false;
            sound |= now != 0;
            lap[at] = now, lap_known[at] = 1;
        }
        return same && sound && refilled;
    }

    void forget_lap() {
        lap.clear();
        lap_known.clear();
        refilled = false;
        level = 1.0f;
    }

    void fade_to(float target) {
        if (level == 1.0f && target == 1.0f) return;
        for (int i = 0; i < SAMPLES_PER_FRAME; i++) {
            const float k = level + (target - level) * float(i + 1) / float(SAMPLES_PER_FRAME);
            for (int c = 0; c < 2; c++) frame[i][c] = int16_t(float(frame[i][c]) * k);
        }
        level = target;
    }

    bool empty() const { return pos >= samples.size(); }

    void note_update() { buffer_update = update_new = true; }

    // A status lasts one frame, and the game may miss it: its sound thread is late while the PC is, all the more in
    // fast forward. Inazuma Eleven GO then kept the buffers of its music as still playing, queued one a second time,
    // and turned for ever in a list that had become a ring: no picture came any more.
    void settle_update(uint32_t answer) {
        if (update_told && int32_t(answer - update_until) >= 0) buffer_update = update_told = false;
    }

    bool is_streaming_pcm16() const { return cur_looping && cur_format == PCM16 && cur_addr != 0; }

    uint32_t streaming_window_need(size_t out_remaining) const {
        double effective_rate = double(std::max(rate, 1.0f));
        uint64_t fpos_whole = std::max<uint64_t>(fpos >> 24, uint64_t(std::ceil(effective_rate)));
        uint64_t span = uint64_t(std::ceil(double(out_remaining) * effective_rate)) + 8u;
        uint64_t total = fpos_whole + span;
        return total > 0xFFFFFFFFull ? 0xFFFFFFFFu : uint32_t(total);
    }

    bool decode_streaming_pcm16_window(uint32_t addr, uint32_t length, bool is_stereo, uint32_t start_sample,
                                       size_t out_remaining) {
        if (!addr || start_sample >= length) return false;
        uint32_t remaining = length - start_sample;
        uint32_t need = std::min(remaining, streaming_window_need(out_remaining));
        uint32_t channels = is_stereo ? 2 : 1;
        uint32_t base_addr = addr & ~1u;
        uint64_t byte_off = uint64_t(start_sample) * channels * 2;
        if (byte_off > 0xFFFFFFFFull - base_addr) return false;
        int16_t a = 0, b = 0;
        if (!decode_into(samples, PCM16, is_stereo, uint32_t(base_addr + byte_off), need, coeffs, a, b))
            return false;
        pos = 0;
        return true;
    }

    // Resets all voice state in place while retaining `queue` and `samples` heap capacity.
    void reset_in_place() {
        std::vector<Buffer> saved_queue;
        std::vector<Sample> saved_samples;
        saved_queue.swap(queue);
        saved_samples.swap(samples);
        saved_queue.clear();
        saved_samples.clear();
        *this = Voice{};
        queue.swap(saved_queue);
        samples.swap(saved_samples);
    }

    void enqueue(const Buffer &b) {
        auto it = std::upper_bound(queue.begin(), queue.end(), b.id,
                                   [](uint16_t id, const Buffer &x) { return seq16_less(id, x.id); });
        queue.insert(it, b);
    }

    void parse(const Region &r, uint32_t c, uint32_t coeff_off) {
        uint32_t dirty = r.u32le(c + C_DIRTY);
        if (!dirty) return;
        LOG_DSP("voice %u dirty %08x enable %u format %u flags1 %04x rate %g gain0 %g %g addr %08x len %u queue %04x",
                (c - SOURCE_CONFIG) / SOURCE_CONFIG_SIZE, dirty, r.at(c + C_ENABLE)[0], (r.u16(c + C_FLAGS1) >> 2) & 3,
                r.u16(c + C_FLAGS1), double(r.f32(c + C_RATE)), double(r.f32(c + C_GAIN)), double(r.f32(c + C_GAIN + 4)),
                r.u32dsp(c + C_ADDR), r.u32dsp(c + C_LENGTH), r.u16(c + C_BUFFERS_DIRTY));
        if (dirty & D_RESET) reset_in_place();
        if (dirty & D_PARTIAL_RESET) queue.clear();
        if (dirty & D_ENABLE) enabled = r.at(c + C_ENABLE)[0] != 0;
        if (dirty & D_SYNC) sync_count = r.u16(c + C_SYNC);
        if (dirty & D_RATE) {
            rate = r.f32(c + C_RATE);
            if (!std::isfinite(rate) || rate <= 0.0f) rate = 1.0f;
            else if (rate > 16.0f) rate = 16.0f;
        }
        if (dirty & D_ADPCM_COEFFS)
            for (int i = 0; i < 16; i++) coeffs[i] = r.s16(coeff_off + 2 * i);
        for (int m = 0; m < 3; m++) {
            if (!(dirty & (D_GAIN0 << m))) continue;
            ramp_start[m] = gain[m];
            ramp_active[m] = true;
            for (int ch = 0; ch < 4; ch++) {
                float g = r.f32(c + C_GAIN + 16 * m + 4 * ch);
                gain[m][ch] = std::isfinite(g) ? std::clamp(g, -64.0f, 64.0f) : 0.0f;
            }
        }
        if (dirty & D_FILTERS) {
            uint16_t f = r.u16(c + C_FILTERS);
            filters.enable(f & 1, f & 2);
        }
        if (dirty & D_SIMPLE) filters.s_b0 = r.s16(c + C_SIMPLE), filters.s_a1 = r.s16(c + C_SIMPLE + 2);
        if (dirty & D_BIQUAD) {
            filters.b_a2 = r.s16(c + C_BIQUAD), filters.b_a1 = r.s16(c + C_BIQUAD + 2);
            filters.b_b2 = r.s16(c + C_BIQUAD + 4), filters.b_b1 = r.s16(c + C_BIQUAD + 6);
            filters.b_b0 = r.s16(c + C_BIQUAD + 8);
        }
        if (dirty & D_INTERP) interp = r.at(c + C_INTERP)[0];
        uint16_t flags1 = r.u16(c + C_FLAGS1), flags2 = r.u16(c + C_FLAGS2);
        if (dirty & (D_FORMAT | D_EMBEDDED)) format = uint8_t((flags1 >> 2) & 3);
        if (dirty & (D_MONO_STEREO | D_EMBEDDED)) stereo = (flags1 & 3) == 2;
        uint32_t play_position = dirty & D_PLAY_POS ? r.u32dsp(c + C_PLAY_POS) : 0;

        // new data written into the playing PCM16 buffer
        if ((dirty & D_PARTIAL_EMBEDDED) && format == PCM16) {
            uint32_t len = r.u32dsp(c + C_LENGTH);
            cur_length = len, cur_stereo = stereo, cur_format = format;
            cur_looping = flags2 & 2;
            if (cur_length < sample_number) sample_number = 0;
            if (cur_looping && cur_addr) {
                if (!decode_streaming_pcm16_window(cur_addr, cur_length, cur_stereo, sample_number,
                                                   SAMPLES_PER_FRAME)) {
                    samples.clear();
                    pos = 0;
                }
            } else {
                int16_t a = 0, b = 0;
                if (!decode_into(samples, PCM16, stereo, cur_addr, len, coeffs, a, b)) samples.clear();
                pos = std::min<size_t>(sample_number, samples.size());
                if (samples.size() < sample_number) sample_number = 0, pos = 0;
            }
        }
        if (dirty & D_EMBEDDED) {
            int32_t length = int32_t(r.u32dsp(c + C_LENGTH));
            if (length >= 0) {
                uint16_t ps = r.u16(c + C_ADPCM_PS);
                enqueue({r.u32dsp(c + C_ADDR), uint32_t(length), uint8_t(ps), r.s16(c + C_ADPCM_YN),
                         r.s16(c + C_ADPCM_YN + 2), bool(flags2 & 1), bool(flags2 & 2), r.u16(c + C_BUFFER_ID), stereo,
                         format, false, play_position, false});
            }
        }
        if (dirty & D_QUEUE) {
            uint16_t which = r.u16(c + C_BUFFERS_DIRTY);
            for (int i = 0; i < 4; i++) {
                if (!(which & (1 << i))) continue;
                uint32_t b = c + C_BUFFERS + 20 * i;
                int32_t length = int32_t(r.u32dsp(b + 4));
                if (length < 0) continue;
                enqueue({r.u32dsp(b), uint32_t(length), uint8_t(r.u16(b + 8)), r.s16(b + 10), r.s16(b + 12),
                         r.at(b + 14)[0] != 0, r.at(b + 15)[0] != 0, r.u16(b + 16), stereo, format, true, 0, false});
            }
            r.put16(c + C_BUFFERS_DIRTY, 0);
        }
        r.put32le(c + C_DIRTY, 0);
    }

    bool dequeue() {
        if (queue.empty()) return false;
        Buffer b = queue.front();
        queue.erase(queue.begin());
        if (b.adpcm_dirty) yn1 = b.yn1, yn2 = b.yn2;
        uint32_t start_pos = b.has_played ? 0 : b.play_position;
        if (b.looping && b.format == PCM16 && b.length) {
            bool ok = false;
            if (start_pos < b.length) {
                ok = decode_streaming_pcm16_window(b.addr, b.length, b.stereo, start_pos, SAMPLES_PER_FRAME);
            } else {
                uint32_t sample_bytes = b.stereo ? 4u : 2u;
                ok = pica::phys(b.addr & ~1u, sample_bytes) != nullptr;
                samples.clear();
                pos = 0;
            }
            if (!ok) {
                samples.clear();
                pos = 0;
                static bool warned;
                if (!warned) LOG("dsp: voice buffer at %08x is not in GPU-visible memory", b.addr);
                warned = true;
                return true;
            }
            sample_number = start_pos;
            cur_addr = b.addr, cur_length = b.length, cur_stereo = b.stereo, cur_format = b.format;
            cur_looping = b.looping, cur_id = b.id, last_id = 0;
            if (b.from_queue && !b.has_played) note_update();
            else if (!update_told) buffer_update = false;
            b.has_played = true;
            enqueue(b);
            return true;
        }
        if (!decode_into(samples, b.format, b.stereo, b.addr, b.length, coeffs, yn1, yn2)) samples.clear();
        pos = 0;
        if (samples.empty() && b.length) {
            static bool warned;
            if (!warned) LOG("dsp: voice buffer at %08x is not in GPU-visible memory", b.addr);
            warned = true;
            return true;
        }
        sample_number = start_pos;
        cur_addr = b.addr, cur_length = b.length, cur_stereo = b.stereo, cur_format = b.format;
        cur_looping = b.looping, cur_id = b.id, last_id = 0;
        if (b.from_queue && !b.has_played) note_update();
        else if (!update_told) buffer_update = false;
        if (b.looping) {
            b.has_played = true;
            enqueue(b);
        }
        pos = std::min<size_t>(sample_number, samples.size());
        return true;
    }

    // 4-tap Catmull-Rom (interp == 0), linear (interp == 1), or nearest (interp == 2) resampling
    void resample(size_t &out) {
        if (empty()) return;
        size_t avail = samples.size() - pos + 2; // with xn2, xn1 in front
        auto at = [&](size_t k) -> const Sample & { return k == 0 ? xn2 : k == 1 ? xn1 : samples[pos + k - 2]; };
        constexpr uint64_t ONE = 1ull << 24;
        uint64_t step = uint64_t(double(rate) * double(ONE));
        size_t i = 0;
        while (out < frame.size()) {
            i = size_t(fpos >> 24);
            if (i + 2 >= avail) {
                i = avail - 2;
                break;
            }
            const Sample &p1 = at(i);
            uint64_t frac = fpos & (ONE - 1);
            if (interp == 2 || frac == 0) {
                frame[out++] = p1;
            } else if (interp == 0) {
                const Sample &p0 = i > 0 ? at(i - 1) : xn3;
                const Sample &p2 = at(i + 1);
                const Sample &p3 = at(i + 2);
                const double t = double(frac) * (1.0 / double(ONE));
                const double t2 = t * t;
                const double t3 = t2 * t;
                const double w0 = 0.5 * (-t + 2.0 * t2 - t3);
                const double w1 = 0.5 * (2.0 - 5.0 * t2 + 3.0 * t3);
                const double w2 = 0.5 * (t + 4.0 * t2 - 3.0 * t3);
                const double w3 = 0.5 * (-t2 + t3);
                Sample s;
                for (int ch = 0; ch < 2; ch++) {
                    double v = w0 * p0[ch] + w1 * p1[ch] + w2 * p2[ch] + w3 * p3[ch];
                    s[ch] = round_clamp16(v);
                }
                frame[out++] = s;
            } else {
                const Sample &p2 = at(i + 1);
                Sample s;
                for (int ch = 0; ch < 2; ch++) {
                    int32_t d = int32_t(p2[ch]) - int32_t(p1[ch]);
                    int32_t v = int32_t(p1[ch]) + int32_t((int64_t(frac) * d) / int64_t(ONE));
                    s[ch] = clamp16(v);
                }
                frame[out++] = s;
            }
            fpos += step;
        }
        Sample n3 = i > 0 ? at(i - 1) : xn3;
        Sample n2 = at(i), n1 = at(i + 1);
        xn3 = n3, xn2 = n2, xn1 = n1;
        fpos -= uint64_t(i) << 24;
        pos += i;
        sample_number += uint32_t(i);
    }

    // `late`: the game has not answered for a while, so a note it holds would sound on and on
    void play(bool late) {
        const bool stale = stale_ring();
        generate();
        fade_to(stale || (late && cur_looping) ? 0.0f : 1.0f);
    }

    void generate() {
        frame.fill({});
        // a looping PCM16 buffer may be refilled while it plays (streamed music):
        // decode only the bounded window needed for this frame instead of the entire tail
        if (is_streaming_pcm16() && sample_number < cur_length && !samples.empty()) {
            decode_streaming_pcm16_window(cur_addr, cur_length, cur_stereo, sample_number, frame.size());
        }
        if (empty()) {
            if (is_streaming_pcm16() && sample_number < cur_length) {
                if (!decode_streaming_pcm16_window(cur_addr, cur_length, cur_stereo, sample_number, frame.size()) ||
                    empty())
                    return;
            } else {
                if (!dequeue()) {
                    enabled = false;
                    note_update();
                    last_id = cur_id;
                    cur_id = 0;
                    return;
                }
                if (empty()) return; // unmapped or empty dequeued buffer
            }
        }
        size_t out = 0;
        while (out < frame.size()) {
            if (empty()) {
                if (is_streaming_pcm16() && sample_number < cur_length) {
                    if (!decode_streaming_pcm16_window(cur_addr, cur_length, cur_stereo, sample_number,
                                                       frame.size() - out) ||
                        empty())
                        break;
                } else if (!dequeue() || empty()) {
                    break;
                }
            }
            size_t before_out = out, before_pos = pos;
            uint32_t before_sample = sample_number;
            resample(out);
            if (out == before_out && pos == before_pos && sample_number == before_sample) break;
            if (empty() && out < frame.size() && !(is_streaming_pcm16() && sample_number < cur_length) &&
                queue.empty())
                break;
        }
        filters.process(frame);
    }

    void mix_into(std::array<Quad, SAMPLES_PER_FRAME> &dest, int m) {
        if (!enabled) {
            ramp_start[m] = gain[m];
            ramp_active[m] = false;
            return;
        }
        const auto &g = gain[m], &s = ramp_start[m];
        if (!ramp_active[m]) {
            if (g[0] == 0.0f && g[1] == 0.0f && g[2] == 0.0f && g[3] == 0.0f) return;
            for (int i = 0; i < SAMPLES_PER_FRAME; i++) {
                dest[i][0] += int32_t(g[0] * frame[i][0]);
                dest[i][1] += int32_t(g[1] * frame[i][1]);
                dest[i][2] += int32_t(g[2] * frame[i][0]);
                dest[i][3] += int32_t(g[3] * frame[i][1]);
            }
            return;
        }
        if (s[0] == 0.0f && s[1] == 0.0f && s[2] == 0.0f && s[3] == 0.0f &&
            g[0] == 0.0f && g[1] == 0.0f && g[2] == 0.0f && g[3] == 0.0f) {
            ramp_start[m] = g;
            ramp_active[m] = false;
            return;
        }
        for (int i = 0; i < SAMPLES_PER_FRAME; i++) {
            float t = float(i) / float(SAMPLES_PER_FRAME - 1);
            float k0 = s[0] + (g[0] - s[0]) * t;
            float k1 = s[1] + (g[1] - s[1]) * t;
            float k2 = s[2] + (g[2] - s[2]) * t;
            float k3 = s[3] + (g[3] - s[3]) * t;
            dest[i][0] += int32_t(k0 * frame[i][0]);
            dest[i][1] += int32_t(k1 * frame[i][1]);
            dest[i][2] += int32_t(k2 * frame[i][0]);
            dest[i][3] += int32_t(k3 * frame[i][1]);
        }
        ramp_start[m] = g;
        ramp_active[m] = false;
    }

    // `answer`: the game's answer that comes after it has read this status
    void status(const Region &w, uint32_t off, uint32_t answer) {
        w.at(off)[0] = enabled;
        w.at(off)[1] = buffer_update;
        if (update_new) update_new = false, update_told = true, update_until = answer;
        w.put16(off + 2, sync_count);
        w.put32dsp(off + 4, sample_number);
        w.put16(off + 8, cur_id);
        w.put16(off + 10, last_id);
    }
};

struct Mixer {
    float volume[3] = {0, 0, 0}; // master, aux return 0, aux return 1
    bool aux_enabled[2] = {false, false};
    uint16_t output_format = 1;
    bool soft_clip = false; // the game's clipping mode (1: soft, what Nintendo's library asks for)

    void parse(const Region &r) {
        uint32_t dirty = r.u32le(DSP_CONFIG);
        if (!dirty) return;
        LOG_DSP("mixer dirty %08x master %g format %u aux %u %u", dirty, double(r.f32(DSP_CONFIG + 4)), r.u16(DSP_CONFIG + 22),
                r.u16(DSP_CONFIG + 40), r.u16(DSP_CONFIG + 42));
        if (dirty & (1u << 8)) aux_enabled[0] = r.u16(DSP_CONFIG + 40) != 0;
        if (dirty & (1u << 9)) aux_enabled[1] = r.u16(DSP_CONFIG + 42) != 0;
        auto finite_vol = [](float v) { return std::isfinite(v) ? std::clamp(v, -64.0f, 64.0f) : 0.0f; };
        if (dirty & (1u << 16)) volume[0] = finite_vol(r.f32(DSP_CONFIG + 4));
        if (dirty & (1u << 24)) volume[1] = finite_vol(r.f32(DSP_CONFIG + 8));
        if (dirty & (1u << 25)) volume[2] = finite_vol(r.f32(DSP_CONFIG + 12));
        if (dirty & (1u << 26)) output_format = r.u16(DSP_CONFIG + 22);
        if (dirty & (1u << 27)) soft_clip = r.u16(DSP_CONFIG + 24) == 1;
        r.put32le(DSP_CONFIG, 0);
    }
};

Voice voices[SOURCES];
Mixer mixer;
// Persistent scratch storage reused every audio frame (0 heap allocations in steady state)
std::array<std::array<Quad, SAMPLES_PER_FRAME>, 3> mixes{};
std::array<std::array<Quad, SAMPLES_PER_FRAME>, 2> aux_in{};
bool frame_aux_enabled[2] = {false, false};
bool frame_region_one = false;
std::array<int16_t, SAMPLES_PER_FRAME * 2> tick_out{};

// the region the game wrote most recently (larger frame counter, with modular 16-bit wraparound)
bool region1_is_current() {
    uint16_t f0 = Region{mem::ptr(REGION0)}.u16(FRAME_COUNTER), f1 = Region{mem::ptr(REGION1)}.u16(FRAME_COUNTER);
    return seq16_ge(f1, f0);
}

uint16_t current_counter() {
    uint32_t region = region1_is_current() ? REGION1 : REGION0;
    return Region{mem::ptr(region)}.u16(FRAME_COUNTER);
}

uint16_t consumed_counter = 0; // the frame counter of the region the last frame read
constexpr int LATE_FRAMES = 20; // ~100 ms
int unanswered = 0;             // frames in a row played without the game's answer
bool was_late = false;          // the frame before this one was
uint32_t answers = 0;           // the game's answers, counted

} // namespace

void reset() {
    for (Voice &v : voices) v = Voice{};
    mixer = Mixer{};
    for (auto &bus : mixes) bus.fill({});
    for (auto &bus : aux_in) bus.fill({});
    frame_aux_enabled[0] = frame_aux_enabled[1] = false;
    frame_region_one = false;
    consumed_counter = current_counter();
    unanswered = 0;
}

bool game_answered() { return current_counter() != consumed_counter; }

void state(state::Io &io) {
    io.section("DSPH");
    for (Voice &v : voices) {
        io.flag(v.enabled);
        io.value(v.sync_count);
        io.value(v.rate);
        io.value(v.interp);
        io.value(v.gain);
        io.value(v.ramp_start);
        io.value(v.ramp_active);
        io.value(v.filters);
        io.value(v.coeffs);
        io.value(v.yn1);
        io.value(v.yn2);
        io.value(v.format);
        io.flag(v.stereo);
        uint64_t pos = v.pos;
        io.value(pos);
        v.pos = size_t(pos);
        io.value(v.sample_number);
        io.value(v.cur_addr);
        io.value(v.cur_length);
        io.value(v.cur_format);
        io.flag(v.cur_stereo);
        io.flag(v.cur_looping);
        io.value(v.cur_id);
        io.value(v.last_id);
        io.flag(v.buffer_update);
        io.value(v.fpos);
        io.value(v.xn3);
        io.value(v.xn2);
        io.value(v.xn1);
        io.value(v.frame);
    }
    io.value(mixer.volume);
    io.value(mixer.aux_enabled);
    io.value(mixer.output_format);
    io.flag(mixer.soft_clip);
    io.value(frame_aux_enabled);
    io.flag(frame_region_one);
    io.value(consumed_counter);
    if (!io.saving()) {
        unanswered = 0;
        for (Voice &v : voices) {
            v.forget_lap();
            v.update_new = false, v.update_told = v.buffer_update, v.update_until = answers + 3; // (the game may have been late)
        }
    }
}

void state_buffers(state::Io &io) {
    io.section("DSPB");
    for (Voice &v : voices) {
        io.part();
        io.vector(v.queue);
        io.vector(v.samples);
    }
}

VoiceDebugStats voice_debug_stats(int index) {
    if (index < 0 || index >= SOURCES) return {};
    const Voice &v = voices[index];
    return {v.samples.size(), v.samples.capacity(), v.queue.size(), v.queue.capacity()};
}

void begin_frame() {
    was_late = unanswered > 0;
    unanswered = game_answered() ? 0 : std::min(unanswered + 1, 1 << 20);
    if (!unanswered) {
        answers++;
        for (Voice &v : voices) v.settle_update(answers);
    }
    frame_region_one = region1_is_current();
    Region read{mem::ptr(frame_region_one ? REGION1 : REGION0)};
    consumed_counter = read.u16(FRAME_COUNTER);

    for (int i = 0; i < SOURCES; i++) {
        voices[i].parse(read, SOURCE_CONFIG + i * SOURCE_CONFIG_SIZE, ADPCM_COEFFS + i * 32);
    }

    mixer.parse(read);
    for (int a = 0; a < 2; a++) {
        frame_aux_enabled[a] = mixer.aux_enabled[a];
        if (!frame_aux_enabled[a]) continue;
        uint32_t base = INTERMEDIATE + a * 4 * SAMPLES_PER_FRAME * 4;
        for (int s = 0; s < SAMPLES_PER_FRAME; s++)
            for (int ch = 0; ch < 4; ch++) {
                uint32_t off = base + (ch * SAMPLES_PER_FRAME + s) * 4;
                aux_in[a][s][ch] = int32_t(read.u32le(off));
            }
    }
}

void mix_frame(int16_t *out_stereo) {
    for (auto &bus : mixes) bus.fill({});
    for (int i = 0; i < SOURCES; i++) {
        Voice &v = voices[i];
        if (v.enabled) v.play(unanswered > LATE_FRAMES);
        for (int m = 0; m < 3; m++) v.mix_into(mixes[m], m);
    }

    // Sum main + aux buses in int32_t and clip once at the end (no premature clipping).
    // With an aux bus enabled, the game processes that mix on the CPU and returns it one frame later.
    std::array<int32_t, SAMPLES_PER_FRAME * 2> sum{};
    constexpr int64_t kMin32 = -2147483648ll;
    constexpr int64_t kMax32 = 2147483647ll;
    for (int m = 0; m < 3; m++) {
        float g = mixer.volume[m];
        if (g == 0.0f) continue;
        const auto &bus = (m == 0) ? mixes[0] : (frame_aux_enabled[m - 1] ? aux_in[m - 1] : mixes[m]);
        const double gd = double(g);
        if (mixer.output_format == 0) {
            for (int s = 0; s < SAMPLES_PER_FRAME; s++) {
                const Quad &q = bus[s];
                int64_t mono = int64_t(gd * (double(q[0]) + double(q[1]) + double(q[2]) + double(q[3])) * 0.5);
                sum[s * 2] = int32_t(std::clamp<int64_t>(int64_t(sum[s * 2]) + mono, kMin32, kMax32));
                sum[s * 2 + 1] = int32_t(std::clamp<int64_t>(int64_t(sum[s * 2 + 1]) + mono, kMin32, kMax32));
            }
        } else {
            for (int s = 0; s < SAMPLES_PER_FRAME; s++) {
                const Quad &q = bus[s];
                int64_t l = int64_t(gd * (double(q[0]) + double(q[2])));
                int64_t r = int64_t(gd * (double(q[1]) + double(q[3])));
                sum[s * 2] = int32_t(std::clamp<int64_t>(int64_t(sum[s * 2]) + l, kMin32, kMax32));
                sum[s * 2 + 1] = int32_t(std::clamp<int64_t>(int64_t(sum[s * 2 + 1]) + r, kMin32, kMax32));
            }
        }
    }
    for (int s = 0; s < SAMPLES_PER_FRAME * 2; s++) out_stereo[s] = mixer.soft_clip ? soft_clip16(sum[s]) : clamp16(sum[s]);
}

void end_frame(const int16_t *out_stereo) {
    Region write{mem::ptr(frame_region_one ? REGION0 : REGION1)};
    // By which answer the game has read this status: the next one, when it follows. Late, it may be at work on a status
    // from before, and then, woken by a signal that waited for it, on another: these answers say nothing of this one.
    const uint32_t read_by = answers + (unanswered ? 3 : was_late ? 2 : 1);
    for (int i = 0; i < SOURCES; i++) {
        voices[i].status(write, SOURCE_STATUS + i * SOURCE_STATUS_SIZE, read_by);
    }
    for (int a = 0; a < 2; a++) {
        if (!frame_aux_enabled[a]) continue;
        uint32_t base = INTERMEDIATE + a * 4 * SAMPLES_PER_FRAME * 4;
        for (int s = 0; s < SAMPLES_PER_FRAME; s++)
            for (int ch = 0; ch < 4; ch++) {
                uint32_t off = base + (ch * SAMPLES_PER_FRAME + s) * 4;
                write.put32le(off, uint32_t(mixes[a + 1][s][ch]));
            }
    }
    for (int s = 0; s < SAMPLES_PER_FRAME * 2; s++) write.put16(FINAL_SAMPLES + s * 2, uint16_t(out_stereo[s]));
    write.put16(DSP_STATUS, 0);
    write.put16(DSP_STATUS + 2, 0);
}

void tick() {
    begin_frame();
    mix_frame(tick_out.data());
    end_frame(tick_out.data());
    frontend::play_audio(tick_out.data(), SAMPLES_PER_FRAME);
}

} // namespace audio
