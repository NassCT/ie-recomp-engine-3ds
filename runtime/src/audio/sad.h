#pragma once
// Level-5's SAD streams ("sadl"): IE3 keeps the DS games' sound formats, and its music, jingles and
// the videos' sound are SAD files in the RomFS (<lang>/<tree>/data_iz/sound/*.SAD, sound/logo_l5.SAD),
// stereo, 32728 Hz, in Procyon ADPCM (16-byte frames of 30 samples per channel, the channels'
// frames one after the other).
//
// For music mods (mods.h: music/<stream>.wav): a WAV of the mod's is encoded to a SAD the game plays
// itself in place of its own, so its fades, volumes and the order of a track's parts (a3m03a, then
// a3m03b) stay the game's.
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace audio {

constexpr uint32_t kSadRate = 32728;
constexpr size_t kSadHeader = 0x100;

// PCM read from a WAV file: interleaved 16-bit samples
struct Pcm {
    uint32_t rate = 0;
    int channels = 0;
    std::vector<int16_t> samples;
};

// PCM 8, 16, 24 or 32 bits or 32-bit float, any number of channels (the first two are kept)
std::optional<Pcm> read_wav(const std::vector<uint8_t> &file, std::string &error);

// `pcm` at `rate` (cubic interpolation), `channels` channels (mono doubled, stereo averaged for one)
std::vector<std::vector<int16_t>> convert(const Pcm &pcm, uint32_t rate, int channels);

// Procyon ADPCM, one channel: 30 samples a 16-byte frame, `history` carried from frame to frame
struct ProcyonHistory {
    int32_t h1 = 0, h2 = 0;
};
void procyon_decode_frame(const uint8_t frame[16], ProcyonHistory &history, int16_t out[30]);
void procyon_encode_frame(const int16_t in[30], ProcyonHistory &history, uint8_t frame[16]);

// whether `file` starts like a SAD this can write (sadl, Procyon)
bool is_procyon_sad(const std::vector<uint8_t> &header);
// a SAD with `pcm` in place of the sound of `original_header` (its first 0x100 bytes; their other
// fields are kept): at 32728 Hz, with the original's channel count
std::vector<uint8_t> make_sad(const std::vector<uint8_t> &original_header, const Pcm &pcm);
// the channels of a Procyon SAD (for tests and checks); nullopt if it isn't one
std::optional<std::vector<std::vector<int16_t>>> decode_sad(const std::vector<uint8_t> &file);

} // namespace audio
