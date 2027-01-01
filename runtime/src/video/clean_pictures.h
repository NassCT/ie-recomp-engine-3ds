#pragma once
// Cleaner textures for the 3D scenes (experiment, off: NTR_CLEAN_TEXTURES=1; docs/SMOOTH-3D.md): the clean pictures of the
// textures the game draws with, made by threads of their own and kept by content. Until one is ready, the game's is drawn.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "internal.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace pica::clean_pictures {

inline constexpr uint32_t kZoom = 4;

struct Picture {
    std::vector<uint8_t> rgba; // kZoom times the texture's width and height, its rows in the order they were given
    std::atomic<bool> ready{false};
    uint64_t last_used = 0;
    size_t size = 0;
};

bool on();
void next_list(); // a command list begins
void set(bool on, bool wait = false); // `wait`: made at once (tools, tests)

// Whether the draw that begins (its registers are set) is one whose texture `t` may be cleaned: the 3D of a scene, and
// not a letter.
bool wanted(const Texture &t);

// The clean picture of `t`, or null while there is none (never for a character of the
// towns, whose pixels are drawn one by one, nor for what shows the player's keys). `hash`: of its content. `decode` gives its pixels (4 bytes each)
// and is only called for a new one. One thread at a time (the GPU's).
std::shared_ptr<const Picture> find(const Texture &t, uint64_t hash, const std::function<void(uint8_t *)> &decode);

} // namespace pica::clean_pictures
