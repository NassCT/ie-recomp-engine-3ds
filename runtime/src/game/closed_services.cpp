// The answer in the place of the closed Nintendo Network (closed_services.h).
//
// "Update?", Yes: the screen would look for a network once its button has moved. The engine puts it on its result before,
// with the gifts given by the game's own function: "Data updated", then the game's own question to save (No puts back what
// was there). With everything already there, it says that there is nothing new.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "closed_services.h"

#include "log.h"
#include "native_page.h"

namespace game::closed_services {
namespace {

using namespace native;

// The download's screen: its class and its function of each frame.
constexpr uint32_t kClass = 0x00F3D860u, kFrame = kModule + 0xA5B14u;
constexpr uint32_t kSize = 0x220;
constexpr uint32_t kRunning = 12, kState = 13, kButton = 27; // 4: it runs; a state below; the button being pressed
constexpr uint32_t kCount = 268, kSaves = 274, kResult = 528, kDownload = 540;
constexpr uint8_t kQuestion = 0, kNewData = 2, kNothingNew = 10;
constexpr uint8_t kYes = 4, kYesToo = 5; // the game takes both
constexpr uint32_t kResultNothing = uint32_t(-400), kCountNothing = 150; // as the game sets them there
constexpr uint32_t kSetState = kModule + 0x151180u;  // (screen, state)

// The gifts in the save, and the copy the download keeps to put back.
constexpr uint32_t kGifts = 0x08B415F8u, kGiftsSize = 212, kGiftPlayers = 6;
constexpr uint32_t kCopy = 4, kCopied = 216;
constexpr uint32_t kGive = kModule + 0x9AECu; // (what was sent)
constexpr uint32_t kGiveCode = 0xE92D4FF0u;   // its first instruction: another edition has something else there

bool on_frame(Ctx *ctx, uint32_t, RecompFn) {
    const uint32_t screen = ctx->r[0];
    if (!memory.readable(screen, kSize) || memory.u32(screen) != kClass) return false;
    if (memory.u8(screen + kRunning) != 4 || memory.u8(screen + kState) != kQuestion) return false;
    if (const uint8_t button = memory.u8(screen + kButton); button != kYes && button != kYesToo) return false;
    const uint32_t download = memory.u32(screen + kDownload);
    if (!memory.readable(download, kCopied + 1) || memory.u32(kGive) != kGiveCode) return false;
    const Game game{ctx};

    const uint16_t things[3] = {memory.u16(kGifts), memory.u16(kGifts + 2), memory.u16(kGifts + 4)};
    const bool added = missing(things, memory.u8(kGifts + kGiftPlayers));
    if (added) {
        std::memcpy(mem::ptr(download + kCopy), mem::ptr(kGifts), kGiftsSize);
        write8(download + kCopied, 1);
        const uint32_t stack = ctx->r[13], sent = (stack - kSentSize) & ~7u;
        std::memset(mem::ptr(sent), 0, kSentSize);
        write8(sent, kPlayers);
        for (uint32_t i = 0; i < 3; i++) write16(sent + 2 + 2 * i, kThings[i]);
        ctx->r[13] = sent;
        game(kGive, {sent});
        ctx->r[13] = stack;
        write8(screen + kSaves, 1);
    } else {
        mem::write32(screen + kResult, kResultNothing);
        mem::write32(screen + kCount, kCountNothing);
    }
    write8(screen + kButton, 0);
    game(kSetState, {screen, added ? kNewData : kNothingNew});
    LOG("[services] download screen answered: %s", added ? "new data" : "nothing new");
    return false;
}

} // namespace

void install() { kernel::add_call_hook({kFrame}, on_frame); }

} // namespace game::closed_services
