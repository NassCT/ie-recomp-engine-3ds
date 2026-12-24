// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "music_volume.h"

namespace game::music_volume {
namespace {

constexpr uint32_t kFirstPlayer = 0x002CB520u + 128u, kNextPlayer = 904u;
constexpr uint32_t kVoicesPlaying = 17u, kLocked = 18u, kChannelVolume = 44u;
constexpr uint32_t kLevel = 48u, kTarget = 56u, kFadeLeft = 60u; // 16.16, 16.16, sound frames
constexpr uint32_t kVoiceCount = 478u, kVoices = 524u, kMostVoices = 2u;

uint32_t player_of(const button_play::Memory &m, uint32_t handle) {
    if (!handle || !m.readable(kFirstPlayer, 4)) return 0;
    uint32_t p = m.u32(kFirstPlayer);
    for (int i = 0; p && i < 32; i++, p = m.u32(p + kNextPlayer)) {
        if (!m.readable(p, kNextPlayer + 4)) return 0;
        if (m.u32(p) == handle) return p;
    }
    return 0;
}

} // namespace

std::vector<match_ai::Write> waiting(const button_play::Memory &m, uint32_t handle, uint32_t request) {
    const uint32_t p = player_of(m, handle);
    if (!p || m.u8(p + kVoicesPlaying) || m.u8(p + kLocked) || !m.readable(request, 16)) return {};
    bool missing = false;
    const uint32_t count = m.u8(p + kVoiceCount);
    for (uint32_t i = 0; i < count && i < kMostVoices; i++) missing |= m.u32(p + kVoices + 4 * i) == 0;
    if (!missing) return {};
    const uint32_t volume = m.u16(request + 12), target = volume << 16;
    // a fade to another volume only fills the player in, the voices are not touched: the game's own does it
    if (m.u16(request + 14) && m.u32(p + kLevel) != target) return {};
    return {{p + kChannelVolume, volume & 0xFFu, 1},
            {p + kTarget, target, 4},
            {p + kLevel, target, 4},
            {p + kFadeLeft, 0, 1},
            {p + kFadeLeft + 1, 0, 1}};
}

} // namespace game::music_volume
