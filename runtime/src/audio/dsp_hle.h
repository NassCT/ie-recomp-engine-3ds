#pragma once
// High-level emulation of the 3DS audio DSP firmware: every audio frame (160 samples at
// ~32.7 kHz) it reads the voice and mixer configuration the game wrote to DSP RAM, plays the
// queued sample buffers of its 24 voices, mixes them, reports voice status back, and sends
// the stereo result to the host's audio output.
#include <cstddef>
#include <cstdint>

namespace state {
class Io;
}

namespace audio {

constexpr int SAMPLES_PER_FRAME = 160;
constexpr int SAMPLE_RATE = 32728;

// 16-bit modular signed wraparound comparisons for DSP buffer IDs and frame counters
constexpr bool seq16_less(uint16_t a, uint16_t b) { return int16_t(uint16_t(a - b)) < 0; }
constexpr bool seq16_ge(uint16_t a, uint16_t b) { return int16_t(uint16_t(a - b)) >= 0; }

// clears all voices and mixer state (the game (re)initialized the DSP)
void reset();
// phase 1 (kernel lock held): reads DSP shared memory and updates voice/mixer parameters
void begin_frame();
// phase 2 (no kernel lock): generates, filters and mixes all voices into `out_stereo`
// (`SAMPLES_PER_FRAME * 2` stereo s16 samples)
void mix_frame(int16_t *out_stereo);
// phase 3 (kernel lock held): writes voice/mixer status and final samples back to DSP shared RAM
void end_frame(const int16_t *out_stereo);
// savestates: every voice, the mixer and the frame bookkeeping; then the voices' buffers, which
// change size (savestate.cpp puts them last)
void state(state::Io &io);
void state_buffers(state::Io &io);
// produces one audio frame synchronously (convenience wrapper)
void tick();
// whether the game has written a new frame (a larger frame counter) since the last frame: it
// answers each frame's interrupt by filling the next one
bool game_answered();

// Read-only voice buffer stats for unit tests (buffer window bounds and capacity reuse)
struct VoiceDebugStats {
    size_t samples_size = 0;
    size_t samples_capacity = 0;
    size_t queue_size = 0;
    size_t queue_capacity = 0;
};
VoiceDebugStats voice_debug_stats(int index);

} // namespace audio
