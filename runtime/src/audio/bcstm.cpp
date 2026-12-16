#include "bcstm.h"

#include <algorithm>
#include <cstring>

// Layout (3dbrew, "BCSTM"): a header listing blocks (INFO, SEEK, DATA). INFO holds the stream's
// format and loop, and per channel its DSP-ADPCM coefficients. DATA holds the samples in blocks,
// each block one run per channel in turn. Offsets inside INFO are relative to the reference table
// they're in.
namespace audio {
namespace {

constexpr uint16_t INFO_BLOCK = 0x4000, DATA_BLOCK = 0x4002;
enum Codec : uint8_t { PCM8 = 0, PCM16 = 1, DSP_ADPCM = 2 };

struct Reader {
    const std::vector<uint8_t> &d;
    bool ok = true;
    template <typename T> T get(size_t at) {
        T v{};
        if (at > d.size() || sizeof(T) > d.size() - at) {
            ok = false;
            return v;
        }
        std::memcpy(&v, &d[at], sizeof(T));
        return v;
    }
};

struct Channel {
    int16_t coeffs[16] = {};
    int16_t y1 = 0, y2 = 0;
};

bool add_rel(size_t base, int32_t rel, size_t limit, size_t &out) {
    if (rel < 0) return false;
    size_t u = size_t(rel);
    if (base > limit || u > limit - base) return false;
    out = base + u;
    return true;
}

} // namespace

std::optional<Stream> decode_bcstm(const std::vector<uint8_t> &file) {
    Reader r{file};
    if (file.size() < 0x40 || std::memcmp(file.data(), "CSTM", 4) != 0 || r.get<uint16_t>(4) != 0xFEFF)
        return std::nullopt;
    uint32_t info = 0, data = 0;
    for (uint16_t i = 0, n = r.get<uint16_t>(0x10); i < n && i < 8; i++) {
        size_t ref = 0x14 + size_t(i) * 12;
        uint16_t type = r.get<uint16_t>(ref);
        uint32_t off = r.get<uint32_t>(ref + 4);
        if (type == INFO_BLOCK) info = off;
        if (type == DATA_BLOCK) data = off;
    }
    if (!r.ok || !info || !data) return std::nullopt;
    if (size_t(info) > file.size() || file.size() - size_t(info) < 8 || std::memcmp(&file[info], "INFO", 4) != 0)
        return std::nullopt;
    if (size_t(data) > file.size() || file.size() - size_t(data) < 8 || std::memcmp(&file[data], "DATA", 4) != 0)
        return std::nullopt;

    // INFO: references to the stream info, the track table and the channel table
    size_t base = size_t(info) + 8;
    size_t stream = 0, channels_table = 0;
    if (!add_rel(base, r.get<int32_t>(base + 4), file.size(), stream) ||
        !add_rel(base, r.get<int32_t>(base + 0x14), file.size(), channels_table) || !r.ok)
        return std::nullopt;
    uint8_t codec = r.get<uint8_t>(stream), loop = r.get<uint8_t>(stream + 1), count = r.get<uint8_t>(stream + 2);
    uint32_t rate = r.get<uint32_t>(stream + 4), loop_start = r.get<uint32_t>(stream + 8), total = r.get<uint32_t>(stream + 12);
    uint32_t blocks = r.get<uint32_t>(stream + 16), block_size = r.get<uint32_t>(stream + 20);
    uint32_t block_samples = r.get<uint32_t>(stream + 24), last_size = r.get<uint32_t>(stream + 28);
    uint32_t last_samples = r.get<uint32_t>(stream + 32), last_padded = r.get<uint32_t>(stream + 36);
    uint32_t sample_rel = r.get<uint32_t>(stream + 0x34);
    (void)last_size;
    if (!r.ok || !count || count > 16 || !rate || !blocks || !total || codec > DSP_ADPCM) return std::nullopt;
    if (blocks > 1 && (block_size == 0 || block_samples == 0)) return std::nullopt;
    uint64_t data_start = uint64_t(data) + 8 + uint64_t(sample_rel);
    if (data_start > file.size()) return std::nullopt;

    // Guard total sample count and block stride against uint64 overflow / OOM crafted headers
    constexpr uint64_t MAX_SAMPLES = 64ull * 1024u * 1024u;
    if (total > MAX_SAMPLES || last_samples > MAX_SAMPLES) return std::nullopt;
    if (blocks > 1 && block_samples > (MAX_SAMPLES - last_samples) / uint64_t(blocks - 1)) return std::nullopt;
    uint64_t decoded_samples = uint64_t(blocks - 1) * uint64_t(block_samples) + uint64_t(last_samples);
    if (decoded_samples == 0 || decoded_samples > MAX_SAMPLES) return std::nullopt;
    const uint64_t data_avail = uint64_t(file.size()) - data_start;
    const uint64_t block_stride = uint64_t(block_size) * uint64_t(count);
    if (blocks > 1 && uint64_t(blocks - 1) > data_avail / block_stride) return std::nullopt;

    std::vector<Channel> ch(count);
    if (codec == DSP_ADPCM) {
        uint32_t listed = r.get<uint32_t>(channels_table);
        if (!r.ok || listed < count) return std::nullopt;
        for (uint32_t c = 0; c < count; c++) {
            size_t entry = 0, adpcm = 0;
            if (!add_rel(channels_table, r.get<int32_t>(channels_table + 4 + size_t(c) * 8 + 4), file.size(), entry) ||
                !add_rel(entry, r.get<int32_t>(entry + 4), file.size(), adpcm) || !r.ok)
                return std::nullopt;
            for (int k = 0; k < 16; k++) ch[c].coeffs[k] = r.get<int16_t>(adpcm + size_t(k) * 2);
            ch[c].y1 = r.get<int16_t>(adpcm + 0x22), ch[c].y2 = r.get<int16_t>(adpcm + 0x24);
        }
    }
    if (!r.ok) return std::nullopt;

    // decode each channel, block by block (each channel's run is block_size bytes, the last padded)
    std::vector<std::vector<int16_t>> pcm(count);
    size_t reserve_n = size_t(std::min<uint64_t>(std::min<uint64_t>(total, decoded_samples), uint64_t(file.size()) * 2 + 16));
    for (auto &p : pcm) p.reserve(reserve_n);
    for (uint32_t b = 0; b < blocks; b++) {
        bool last = b + 1 == blocks;
        uint32_t stride = last ? last_padded : block_size, samples = last ? last_samples : block_samples;
        uint64_t need = codec == DSP_ADPCM ? (uint64_t(samples) + 13) / 14 * 8
                      : uint64_t(samples) * (codec == PCM16 ? 2 : 1);
        for (uint32_t c = 0; c < count; c++) {
            uint64_t block_off = uint64_t(b) * block_stride;
            uint64_t chan_off = uint64_t(c) * uint64_t(stride);
            if (block_off > data_avail || chan_off > data_avail - block_off)
                return std::nullopt;
            uint64_t at = data_start + block_off + chan_off;
            if (need > file.size() - at) return std::nullopt;
            const uint8_t *p = &file[size_t(at)];
            auto &out = pcm[c];
            if (codec == PCM8) {
                for (uint32_t i = 0; i < samples; i++) out.push_back(int16_t(int8_t(p[i]) * 256));
            } else if (codec == PCM16) {
                for (uint32_t i = 0; i < samples; i++) {
                    int16_t v;
                    std::memcpy(&v, p + size_t(i) * 2, 2);
                    out.push_back(v);
                }
            } else { // DSP-ADPCM: 8-byte frames of a scale/predictor byte and 14 4-bit samples
                Channel &s = ch[c];
                int64_t y1 = s.y1, y2 = s.y2;
                for (uint32_t i = 0; i < samples; i++) {
                    const uint8_t *frame = p + (size_t(i) / 14) * 8;
                    int64_t scale = int64_t(1) << (frame[0] & 0xF);
                    int idx = (frame[0] >> 4) & 7;
                    uint32_t k = i % 14;
                    int nibble = (k & 1) ? frame[1 + k / 2] & 0xF : frame[1 + k / 2] >> 4;
                    if (nibble >= 8) nibble -= 16;
                    int64_t v = (((int64_t(nibble) * scale) << 11) + 0x400 + int64_t(s.coeffs[idx * 2]) * y1 +
                                 int64_t(s.coeffs[idx * 2 + 1]) * y2) >> 11;
                    v = std::clamp<int64_t>(v, -32768, 32767);
                    y2 = y1, y1 = v;
                    out.push_back(int16_t(v));
                }
                s.y1 = int16_t(y1), s.y2 = int16_t(y2);
            }
        }
    }

    // stereo: the first two channels (the first track), or the one twice
    Stream st;
    st.rate = rate, st.loops = loop != 0;
    size_t n = std::min<size_t>(pcm[0].size(), total);
    if (n == 0 || n > MAX_SAMPLES) return std::nullopt;
    st.loop_start = st.loops && loop_start < n ? loop_start : 0;
    st.frames.resize(n * 2);
    const auto &left = pcm[0], &right = pcm[count > 1 ? 1 : 0];
    for (size_t i = 0; i < n; i++) st.frames[i * 2] = left[i], st.frames[i * 2 + 1] = i < right.size() ? right[i] : left[i];
    return st;
}

} // namespace audio
