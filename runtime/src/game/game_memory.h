// The game's memory, through the small interface the logic that reads it takes (button_play.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstring>

#include "button_play.h"
#include "memory.h"

namespace game {

struct GameMemory final : button_play::Memory {
    bool readable(uint32_t address, uint32_t size) const override {
        for (uint64_t page = mem::page_down(address); page < uint64_t(address) + size; page += mem::PAGE)
            if (page > 0xFFFFFFFFu || !mem::is_committed(uint32_t(page))) return false;
        return true;
    }
    uint8_t u8(uint32_t address) const override { return *mem::ptr(address); }
    uint16_t u16(uint32_t address) const override {
        uint16_t v;
        std::memcpy(&v, mem::ptr(address), 2);
        return v;
    }
    uint32_t u32(uint32_t address) const override { return mem::read32(address); }
};

} // namespace game
