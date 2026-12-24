// The sprites of the game's DS version, as its list keeps them: each one a few parts, each part a piece of a texture.
// Numbers count from 1, as the game's do; 0 and below: none.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>

#include "button_play.h"

namespace game {

class Sprites {
public:
    explicit Sprites(const button_play::Memory &memory) : m(memory) {
        const uint32_t list = m.readable(kList, 4) ? m.u32(kList) : 0;
        if (!list || !m.readable(list, 0x28)) return;
        textures = m.u32(list + 8), texture_count = int16_t(m.u16(list + 0xC));
        sprites = m.u32(list + 0x20);
    }

    struct Part { // in DS pixels
        uint32_t at = 0;
        int picture = 0, palette = 0; // textures
        bool visible = false;
        int alpha = 0;       // 0 to 31
        uint16_t colour = 0; // 5 bits each: red, green, blue
        int w = 0, h = 0, u = 0, v = 0;
        float x = 0, y = 0;  // on the screen
        int32_t depth = 0;   // the greatest is in front
        int light() const { return ((colour & 31) + (colour >> 5 & 31) + (colour >> 10 & 31)) * alpha; }
    };
    struct Texture {
        uint32_t file = 0, size = 0; // in memory; 0: the game kept nothing of it
        uint32_t kind = 0;
        int w = 0, h = 0, format = 0;
        uint32_t place = 0; // in the video memory
    };

    bool visible(int sprite) const {
        const uint32_t at = sprite_at(sprite);
        return at && (m.u8(at + 4) & 2);
    }
    bool part(int sprite, int number, Part &out) const {
        const uint32_t at = sprite_at(sprite);
        if (!at || number < 1 || number > int(m.u16(at + 0x16))) return false;
        const uint32_t p = m.u32(at) + kPartSize * uint32_t(number - 1);
        if (!m.readable(p, kPartSize)) return false;
        out.at = p;
        out.y = float(int32_t(m.u32(at + 0xC)) + int32_t(m.u32(p + 0x20))) / 4096;
        out.x = float(int32_t(m.u32(at + 8)) + int32_t(m.u32(p + 0x1C))) / 4096;
        out.depth = int32_t(m.u32(p + 0x24));
        out.picture = m.u8(p), out.palette = m.u8(p + 1);
        out.visible = m.u16(p + 2) & 2;
        out.alpha = m.u8(p + 4), out.colour = m.u16(p + 6);
        out.w = int16_t(m.u16(p + 8)), out.h = int16_t(m.u16(p + 0xA));
        out.u = int16_t(m.u16(p + 0xC)), out.v = int16_t(m.u16(p + 0xE));
        return true;
    }
    bool owns(int sprite, uint32_t address) const { // the part at `address`
        const uint32_t at = sprite_at(sprite), first = at ? m.u32(at) : 0;
        return first && address >= first && address - first < kPartSize * m.u16(at + 0x16);
    }
    bool texture(int number, Texture &out) const {
        const uint32_t t = textures + kTextureSize * uint32_t(number - 1);
        if (!textures || number < 1 || number > texture_count || !m.readable(t, kTextureSize)) return false;
        out.file = m.u32(t + 4), out.size = m.u32(t + 8), out.kind = m.u32(t + 0xC);
        out.w = 8 << (m.u8(t + 0x1C) & 7), out.h = 8 << (m.u8(t + 0x1D) & 7), out.format = m.u8(t + 0x1E);
        out.place = uint32_t(m.u16(t + 0x24)) * 8;
        return true;
    }

private:
    static constexpr uint32_t kList = 0x08B1E220u; // a pointer to it
    static constexpr uint32_t kTextureSize = 60, kSpriteSize = 0x20, kPartSize = 0xAC;
    static constexpr int kSpriteCount = 0x1000; // more than any scene has

    uint32_t sprite_at(int number) const {
        const uint32_t at = sprites + kSpriteSize * uint32_t(number - 1);
        return sprites && number >= 1 && number < kSpriteCount && m.readable(at, kSpriteSize) ? at : 0;
    }

    const button_play::Memory &m;
    uint32_t textures = 0, sprites = 0;
    int texture_count = 0;
};

} // namespace game
