#include "audio/bcstm.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
            std::abort();                                                                          \
        }                                                                                          \
    } while (0)

namespace {

void put16(std::vector<uint8_t> &buf, size_t at, uint16_t v) { std::memcpy(&buf[at], &v, 2); }
void put32(std::vector<uint8_t> &buf, size_t at, uint32_t v) { std::memcpy(&buf[at], &v, 4); }

std::vector<uint8_t> make_pcm16_bcstm(uint32_t rate, const std::vector<int16_t> &left,
                                      const std::vector<int16_t> &right) {
    const uint32_t samples = uint32_t(left.size());
    const uint32_t block_bytes = samples * 2;
    const size_t info_off = 0x40;
    const size_t stream_rel = 0x20; // relative to info + 8
    const size_t data_off = 0x100;
    const size_t sample_rel = 0x18; // relative to data + 8
    const size_t total_size = data_off + 8 + sample_rel + block_bytes * 2;

    std::vector<uint8_t> buf(total_size, 0);
    std::memcpy(&buf[0], "CSTM", 4);
    put16(buf, 4, 0xFEFF);
    put16(buf, 0x10, 2); // 2 blocks: INFO, DATA
    put16(buf, 0x14, 0x4000);
    put32(buf, 0x18, uint32_t(info_off));
    put16(buf, 0x20, 0x4002);
    put32(buf, 0x24, uint32_t(data_off));

    std::memcpy(&buf[info_off], "INFO", 4);
    put32(buf, info_off + 8 + 4, uint32_t(stream_rel));
    put32(buf, info_off + 8 + 0x14, uint32_t(stream_rel + 0x40));

    const size_t st = info_off + 8 + stream_rel;
    buf[st + 0] = 1; // PCM16
    buf[st + 1] = 1; // loops
    buf[st + 2] = 2; // stereo
    put32(buf, st + 4, rate);
    put32(buf, st + 8, 1);       // loop_start
    put32(buf, st + 12, samples);
    put32(buf, st + 16, 1);      // 1 block
    put32(buf, st + 20, block_bytes);
    put32(buf, st + 24, samples);
    put32(buf, st + 28, block_bytes);
    put32(buf, st + 32, samples);
    put32(buf, st + 36, block_bytes);
    put32(buf, st + 0x34, uint32_t(sample_rel));

    std::memcpy(&buf[data_off], "DATA", 4);
    const size_t p0 = data_off + 8 + sample_rel;
    std::memcpy(&buf[p0], left.data(), block_bytes);
    std::memcpy(&buf[p0 + block_bytes], right.data(), block_bytes);
    return buf;
}

} // namespace

static void test_valid_pcm16() {
    auto raw = make_pcm16_bcstm(32728, {100, -200, 300, -400}, {10, -20, 30, -40});
    auto st = audio::decode_bcstm(raw);
    CHECK(st.has_value());
    CHECK(st->rate == 32728);
    CHECK(st->loops == true);
    CHECK(st->loop_start == 1);
    CHECK(st->frames.size() == 8);
    CHECK(st->frames[0] == 100 && st->frames[1] == 10);
    CHECK(st->frames[2] == -200 && st->frames[3] == -20);
    CHECK(st->frames[6] == -400 && st->frames[7] == -40);
}

static void test_rejects_malformed_headers() {
    // Empty / short
    CHECK(!audio::decode_bcstm({}).has_value());
    CHECK(!audio::decode_bcstm(std::vector<uint8_t>(0x30, 0)).has_value());

    // INFO offset past end of file (previously clamped to file.size() - 4)
    auto bad_info = make_pcm16_bcstm(32728, {1, 2}, {3, 4});
    put32(bad_info, 0x18, 0x7FFFFFFFu);
    CHECK(!audio::decode_bcstm(bad_info).has_value());

    // Negative relative stream offset
    auto neg_rel = make_pcm16_bcstm(32728, {1, 2}, {3, 4});
    put32(neg_rel, 0x40 + 8 + 4, 0xFFFFFFF0u);
    CHECK(!audio::decode_bcstm(neg_rel).has_value());

    // Huge total sample count (OOM attempt)
    auto huge_total = make_pcm16_bcstm(32728, {1, 2}, {3, 4});
    put32(huge_total, 0x40 + 8 + 0x20 + 12, 0xFFFFFFFFu);
    CHECK(!audio::decode_bcstm(huge_total).has_value());

    // Many blocks with block_size == 0 (DoS loop attempt)
    auto zero_stride = make_pcm16_bcstm(32728, {1, 2}, {3, 4});
    put32(zero_stride, 0x40 + 8 + 0x20 + 16, 1000000u);
    put32(zero_stride, 0x40 + 8 + 0x20 + 20, 0u);
    CHECK(!audio::decode_bcstm(zero_stride).has_value());

    // Truncated DATA block
    auto truncated = make_pcm16_bcstm(32728, {1, 2, 3, 4}, {5, 6, 7, 8});
    truncated.resize(truncated.size() - 4);
    CHECK(!audio::decode_bcstm(truncated).has_value());

    // Zero total samples
    auto zero_total = make_pcm16_bcstm(32728, {1, 2}, {3, 4});
    put32(zero_total, 0x40 + 8 + 0x20 + 12, 0u);
    CHECK(!audio::decode_bcstm(zero_total).has_value());

    // Multi-block with block_samples == 0
    auto zero_bs = make_pcm16_bcstm(32728, {1, 2}, {3, 4});
    put32(zero_bs, 0x40 + 8 + 0x20 + 16, 4u);
    put32(zero_bs, 0x40 + 8 + 0x20 + 24, 0u);
    CHECK(!audio::decode_bcstm(zero_bs).has_value());

    // uint64 wraparound in (blocks - 1) * block_samples + last_samples
    auto ovf_samples = make_pcm16_bcstm(32728, {1, 2}, {3, 4});
    put32(ovf_samples, 0x40 + 8 + 0x20 + 16, 0xFFFFFFFFu); // blocks
    put32(ovf_samples, 0x40 + 8 + 0x20 + 24, 0xFFFFFFFFu); // block_samples
    put32(ovf_samples, 0x40 + 8 + 0x20 + 32, 0xFFFFFFFFu); // last_samples
    CHECK(!audio::decode_bcstm(ovf_samples).has_value());

    // uint64 wraparound in b * block_size * count
    auto ovf_stride = make_pcm16_bcstm(32728, {1, 2}, {3, 4});
    put32(ovf_stride, 0x40 + 8 + 0x20 + 16, 0x40000001u); // blocks
    put32(ovf_stride, 0x40 + 8 + 0x20 + 20, 0x40000000u); // block_size
    put32(ovf_stride, 0x40 + 8 + 0x20 + 24, 1u);          // block_samples
    CHECK(!audio::decode_bcstm(ovf_stride).has_value());
}

int main() {
    test_valid_pcm16();
    test_rejects_malformed_headers();
    std::printf("test_audio_bcstm: ok\n");
    return 0;
}
