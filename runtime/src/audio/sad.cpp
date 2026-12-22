#include "sad.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace audio {

namespace {

uint16_t le16(const uint8_t *p) { return uint16_t(p[0] | (p[1] << 8)); }
uint32_t le32(const uint8_t *p) { return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24); }
void put32(uint8_t *p, uint32_t v) {
    p[0] = uint8_t(v), p[1] = uint8_t(v >> 8), p[2] = uint8_t(v >> 16), p[3] = uint8_t(v >> 24);
}

int16_t clamp16(int32_t v) { return int16_t(std::clamp<int32_t>(v, -32768, 32767)); }

// Procyon's predictors (x / 64)
constexpr int32_t kCoef[5][2] = {{0, 0}, {60, 0}, {115, -52}, {98, -55}, {122, -60}};

// one sample's step: the nibble times 4096, scaled (scale = 12 - the header's low nibble)
int32_t step_of(int nibble, int scale) {
    const int32_t s = nibble * 4096;
    return scale < 0 ? s * (1 << -scale) : s / (1 << scale);
}

} // namespace

// ---- WAV ----

std::optional<Pcm> read_wav(const std::vector<uint8_t> &file, std::string &error) {
    if (file.size() < 12 || std::memcmp(file.data(), "RIFF", 4) != 0 || std::memcmp(file.data() + 8, "WAVE", 4) != 0) {
        error = "not a WAV file";
        return std::nullopt;
    }
    int format = 0, channels = 0, bits = 0;
    uint32_t rate = 0;
    const uint8_t *data = nullptr;
    size_t data_size = 0;
    for (size_t at = 12; at + 8 <= file.size();) {
        const uint32_t size = le32(&file[at + 4]);
        const uint8_t *body = &file[at + 8];
        const size_t avail = std::min<size_t>(size, file.size() - at - 8);
        if (std::memcmp(&file[at], "fmt ", 4) == 0 && avail >= 16) {
            format = le16(body), channels = le16(body + 2), rate = le32(body + 4), bits = le16(body + 14);
            if (format == 0xFFFE && avail >= 26) format = le16(body + 24); // WAVE_FORMAT_EXTENSIBLE: its sub-format
        } else if (std::memcmp(&file[at], "data", 4) == 0) {
            data = body, data_size = avail;
        }
        at += 8 + size + (size & 1);
    }
    const bool pcm = format == 1 && (bits == 8 || bits == 16 || bits == 24 || bits == 32);
    const bool flt = format == 3 && bits == 32;
    if (!data || channels < 1 || rate < 1000 || rate > 384000 || (!pcm && !flt)) {
        error = "a WAV this can't read (PCM 8, 16, 24 or 32 bits or 32-bit float)";
        return std::nullopt;
    }
    Pcm out;
    out.rate = rate;
    out.channels = std::min(channels, 2);
    const size_t bytes = size_t(bits / 8), frame = bytes * size_t(channels), frames = data_size / frame;
    out.samples.reserve(frames * size_t(out.channels));
    for (size_t f = 0; f < frames; f++)
        for (int c = 0; c < out.channels; c++) {
            const uint8_t *p = data + f * frame + size_t(c) * bytes;
            int32_t v = 0;
            if (flt) {
                float x;
                std::memcpy(&x, p, 4);
                v = std::isfinite(x) ? int32_t(std::lround(std::clamp(x, -1.0f, 1.0f) * 32767.0f)) : 0;
            } else if (bits == 8) v = (int32_t(p[0]) - 128) << 8;
            else if (bits == 16) v = int16_t(le16(p));
            else if (bits == 24) v = int32_t(uint32_t(p[0]) << 8 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 24) >> 16;
            else v = int32_t(le32(p)) >> 16;
            out.samples.push_back(clamp16(v));
        }
    if (out.samples.empty()) {
        error = "the WAV has no sound";
        return std::nullopt;
    }
    return out;
}

std::vector<std::vector<int16_t>> convert(const Pcm &pcm, uint32_t rate, int channels) {
    const size_t frames = pcm.samples.size() / size_t(pcm.channels);
    auto at = [&](int c, int64_t i) -> float {
        i = std::clamp<int64_t>(i, 0, int64_t(frames) - 1);
        if (pcm.channels == 1) return pcm.samples[size_t(i)];
        if (channels == 1) return 0.5f * (float(pcm.samples[size_t(i) * 2]) + float(pcm.samples[size_t(i) * 2 + 1]));
        return pcm.samples[size_t(i) * 2 + size_t(c)];
    };
    const double ratio = double(pcm.rate) / double(rate);
    const size_t out_frames = size_t(double(frames) / ratio);
    std::vector<std::vector<int16_t>> out(static_cast<size_t>(channels), std::vector<int16_t>(out_frames, 0));
    for (int c = 0; c < channels; c++)
        for (size_t o = 0; o < out_frames; o++) {
            const double pos = double(o) * ratio;
            const int64_t i = int64_t(pos);
            const float t = float(pos - double(i));
            if (pcm.rate == rate) {
                out[size_t(c)][o] = clamp16(int32_t(at(c, i)));
                continue;
            }
            // Catmull-Rom between i and i + 1
            const float p0 = at(c, i - 1), p1 = at(c, i), p2 = at(c, i + 1), p3 = at(c, i + 2);
            const float v = p1 + 0.5f * t * (p2 - p0 + t * (2 * p0 - 5 * p1 + 4 * p2 - p3 + t * (3 * (p1 - p2) + p3 - p0)));
            out[size_t(c)][o] = clamp16(int32_t(std::lround(v)));
        }
    return out;
}

// ---- Procyon ADPCM ----
//
// Each 16-byte frame: 15 bytes of 4-bit codes (low nibble first), then a header byte (filter in the
// high nibble, scale in the low one), all XORed with 0x80. Per sample (C integer division):
//   s = (h1 * c1 + h2 * c2 + 32) / 64 + step * 64,   out = clamp16((s + 32) / 64) / 64 * 64
// Checked against the game: a SAD decoded this way matches what IE3 plays (correlation 0.9996).

void procyon_decode_frame(const uint8_t frame[16], ProcyonHistory &h, int16_t out[30]) {
    const uint8_t header = frame[15] ^ 0x80;
    const int scale = 12 - (header & 0xF);
    int coef = (header >> 4) & 0xF;
    if (coef > 4) coef = 0;
    for (int i = 0; i < 30; i++) {
        const uint8_t b = frame[i / 2] ^ 0x80;
        int nibble = (i & 1) ? (b >> 4) : (b & 0xF);
        if (nibble >= 8) nibble -= 16;
        const int32_t s = (h.h1 * kCoef[coef][0] + h.h2 * kCoef[coef][1] + 32) / 64 + step_of(nibble, scale) * 64;
        h.h2 = h.h1, h.h1 = s;
        out[i] = int16_t(clamp16((s + 32) / 64) / 64 * 64);
    }
}

void procyon_encode_frame(const int16_t in[30], ProcyonHistory &h, uint8_t frame[16]) {
    int64_t best_err = std::numeric_limits<int64_t>::max();
    int best_coef = 0, best_scale = 12;
    int8_t best_codes[30] = {};
    ProcyonHistory best_h = h;
    for (int coef = 0; coef < 5; coef++)
        for (int code_scale = 0; code_scale < 16; code_scale++) {
            const int scale = 12 - code_scale;
            ProcyonHistory t = h;
            int64_t err = 0;
            int8_t codes[30];
            for (int i = 0; i < 30 && err < best_err; i++) {
                const int32_t p = (t.h1 * kCoef[coef][0] + t.h2 * kCoef[coef][1] + 32) / 64;
                // the code nearest to what the sample needs, then its neighbours (clamping, rounding)
                const int32_t unit = step_of(1, scale) * 64;
                const int32_t want = int32_t(in[i]) * 64;
                int guess = unit ? int(std::lround(double(want - p) / double(unit))) : 0;
                guess = std::clamp(guess, -8, 7);
                int64_t e_best = std::numeric_limits<int64_t>::max();
                int n_best = guess;
                int32_t s_best = 0;
                for (int n = std::max(-8, guess - 1); n <= std::min(7, guess + 1); n++) {
                    const int32_t s = p + step_of(n, scale) * 64;
                    const int32_t o = clamp16((s + 32) / 64) / 64 * 64;
                    const int64_t e = int64_t(o - in[i]) * int64_t(o - in[i]);
                    if (e < e_best) e_best = e, n_best = n, s_best = s;
                }
                err += e_best;
                codes[i] = int8_t(n_best);
                t.h2 = t.h1, t.h1 = s_best;
            }
            if (err < best_err) {
                best_err = err, best_coef = coef, best_scale = code_scale, best_h = t;
                std::memcpy(best_codes, codes, sizeof codes);
            }
        }
    for (int i = 0; i < 30; i += 2)
        frame[i / 2] = uint8_t(((best_codes[i] & 0xF) | ((best_codes[i + 1] & 0xF) << 4)) ^ 0x80);
    frame[15] = uint8_t(((best_coef << 4) | best_scale) ^ 0x80);
    h = best_h;
}

// ---- SAD ----

bool is_procyon_sad(const std::vector<uint8_t> &h) {
    return h.size() >= kSadHeader && std::memcmp(h.data(), "sadl", 4) == 0 && (h[0x33] & 0xF0) == 0xB0 &&
           (h[0x32] == 1 || h[0x32] == 2);
}

std::vector<uint8_t> make_sad(const std::vector<uint8_t> &original, const Pcm &pcm) {
    const int channels = original.size() >= kSadHeader ? std::clamp<int>(original[0x32], 1, 2) : 2;
    std::vector<std::vector<int16_t>> ch = convert(pcm, kSadRate, channels);
    const size_t frames = (ch[0].size() + 29) / 30;
    for (auto &c : ch) c.resize(frames * 30, 0); // the last frame ends in silence
    std::vector<uint8_t> out(kSadHeader + frames * 16 * static_cast<size_t>(channels), 0);
    std::memcpy(out.data(), original.data(), std::min(original.size(), kSadHeader));
    std::vector<ProcyonHistory> hist(static_cast<size_t>(channels));
    uint8_t *p = out.data() + kSadHeader;
    for (size_t f = 0; f < frames; f++)
        for (int c = 0; c < channels; c++, p += 16) procyon_encode_frame(&ch[size_t(c)][f * 30], hist[size_t(c)], p);
    const uint32_t size = uint32_t(out.size());
    out[0x32] = uint8_t(channels);
    out[0x33] = uint8_t((out[0x33] & 0x09) | 0xB0 | 0x04); // Procyon, 32728 Hz
    // file size, one channel's bytes, the start of the sound, and its range (the same fields as the game's)
    put32(&out[0x40], size);
    put32(&out[0x44], uint32_t((size - kSadHeader) / size_t(channels)));
    put32(&out[0x48], uint32_t(kSadHeader));
    put32(&out[0x4C], uint32_t(kSadHeader));
    put32(&out[0x50], size);
    put32(&out[0x54], uint32_t(kSadHeader));
    put32(&out[0x58], size);
    return out;
}

std::optional<std::vector<std::vector<int16_t>>> decode_sad(const std::vector<uint8_t> &file) {
    if (!is_procyon_sad(file)) return std::nullopt;
    const int channels = file[0x32];
    const size_t end = std::min<size_t>(le32(&file[0x40]), file.size());
    std::vector<std::vector<int16_t>> out(static_cast<size_t>(channels));
    std::vector<ProcyonHistory> hist(static_cast<size_t>(channels));
    int16_t buf[30];
    for (size_t at = kSadHeader; at + 16 * size_t(channels) <= end;)
        for (int c = 0; c < channels; c++, at += 16) {
            procyon_decode_frame(&file[at], hist[size_t(c)], buf);
            out[size_t(c)].insert(out[size_t(c)].end(), buf, buf + 30);
        }
    return out;
}

} // namespace audio
