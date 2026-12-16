#pragma once
// Clean-room 3DS BCFNT (CFNU) shared font synthesizer and pointer relocator.
// Used by APT:GetSharedFont as an in-memory fallback when no dumped
// sysdata/shared_font.bin is present on disk. Synthesized solely from the
// project's embedded SIL OFL 1.1 text font (Barlow Semi Condensed).
#include <cstdint>
#include <vector>

namespace hle {

// Guest virtual address and upper size bound for the 3DS shared font block (ends before VRAM).
constexpr uint32_t SHARED_FONT_ADDRESS = 0x18000000;
constexpr uint32_t SHARED_FONT_MAX_SIZE = 16u * 1024u * 1024u;

// Returns true when `font` contains the 0x80-byte shared font header followed
// by a valid BCFNT ("CFNU" or "CFNT") signature.
bool is_valid_shared_font(const std::vector<uint8_t> &font);

// Relocates internal FINF / TGLP / CWDH / CMAP absolute pointers in a 3DS
// shared font block to `address`, and sets the header status word to loaded (2).
// Returns true if FINF and TGLP blocks were found and relocated.
bool relocate_shared_font(std::vector<uint8_t> &font, uint32_t address = SHARED_FONT_ADDRESS);

// Synthesizes a complete 3DS shared font block (0x80 header + CFNU + FINF +
// TGLP + CWDH + CMAP chain) in memory from the embedded SIL OFL 1.1 font.
// Internal pointers are emitted relative to buffer offset 0 so they relocate
// cleanly to any guest address via relocate_shared_font().
std::vector<uint8_t> synthesize_shared_font();

} // namespace hle
