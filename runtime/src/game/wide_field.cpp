// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "wide_field.h"

#include <atomic>
#include <cstring>
#include <iterator>

#include "call_game.h"
#include "frontend/frontend.h"
#include "hidden_sprites.h"
#include "log.h"
#include "native_page.h"
#include "sprites.h"
#include "video/internal.h"

namespace game::wide_field {
namespace {

using native::memory;

// --- The people ----------------------------------------------------------------------------------------------------

// (a place, where to write its column, its row): the place on the touch screen, 0 when it is inside the 4:3 picture.
// The game asks it for each person before drawing them; one it draws comes back at kPersonAsked.
constexpr uint32_t kPersonAsked = native::kModule + 0x180070u;
// Its address is not the same in every edition: these are its first instructions, found once in the main program.
constexpr uint32_t kOnScreen[] = {0xE92D4FF7u, 0xE24DD050u, 0xE59F1248u, 0xE59120A0u, 0xE281104Cu, 0xE20230FFu, 0xE58D3048u};
constexpr uint32_t kProgram = 0x00100000u, kProgramEnd = 0x002C7000u;

uint32_t on_screen_question() { // 0: not found
    uint32_t found = 0;
    for (uint32_t page = kProgram; page < kProgramEnd; page += 0x1000) {
        if (!memory.readable(page, 0x1000)) break;
        for (uint32_t at = page; at < page + 0x1000; at += 4) {
            if (memory.u32(at) != kOnScreen[0] || !memory.readable(at, sizeof kOnScreen)) continue;
            uint32_t i = 1;
            while (i < std::size(kOnScreen) && memory.u32(at + 4 * i) == kOnScreen[i]) i++;
            if (i < std::size(kOnScreen)) continue;
            if (found) return 0;
            found = at;
        }
    }
    return found;
}

bool on_question(Ctx *ctx, uint32_t, RecompFn fn) {
    int margin = 0, scale = 1;
    pica::requested_enhancement(&margin, &scale);
    if (ctx->r[14] != kPersonAsked || margin <= 0) return false;
    const uint32_t x = ctx->r[1], y = ctx->r[2];
    constexpr uint32_t kNowhere = 0x40000000u; // left there for a place behind the camera
    mem::write32(x, kNowhere);
    mem::write32(y, kNowhere);
    fn(ctx);
    if (ctx->r[0] && person_shown(int32_t(memory.u32(x)), int32_t(memory.u32(y)), margin, pica::camera_zoom())) ctx->r[0] = 0;
    return true;
}

// --- The matches ---------------------------------------------------------------------------------------------------

// (column, row, width, height): 1 when that box touches the 4:3 picture. The game asks it before drawing a player of the
// pitch, and what goes with them. It calls it directly: the recompiler leaves these calls to us (CALLED_THROUGH_RUNTIME).
constexpr uint32_t kBoxQuestion = native::kModule + 0x17D304u;

constexpr uint16_t kBoxFirst = 0x1812; // ADDS R2, R2, R0: another edition may have something else there

bool on_box_question(Ctx *ctx, uint32_t, RecompFn) {
    if (!memory.readable(kBoxQuestion, 2) || memory.u16(kBoxQuestion) != kBoxFirst) return false;
    int margin = 0, scale = 1;
    pica::requested_enhancement(&margin, &scale);
    if (margin <= 0) return false;
    ctx->r[0] = box_shown(int32_t(ctx->r[0]), int32_t(ctx->r[1]), int32_t(ctx->r[2]), int32_t(ctx->r[3]), margin);
    return true;
}

// --- The bag -------------------------------------------------------------------------------------------------------

// The field's own touches: (its menu, {x, y, down, not valid}), called every frame of a town. While the stylus drags the
// bag it writes the bag's new place in the menu and in what the game saves, takes its button away and says it is no
// longer shown, for the next frame to make it again there.
constexpr uint32_t kFieldTouch = native::kModule + 0xFAAF8u;
constexpr uint32_t kDropButton = native::kModule + 0x18F124u; // (the touch screen's buttons, the button)
constexpr uint32_t kButtons = 0x08B1E2A0u;                    // a pointer to them
constexpr uint32_t kSavedPlace = 0x08B37AC0u + 0x8D8u;
constexpr uint32_t kIcon = 0xF6u; // in the menu: its button, the pad's button it gives, then
constexpr uint32_t kIconSprite = 6, kIconShown = 8, kIconDragged = 9, kIconX = 0xA, kIconY = 0xC;
constexpr uint32_t kIconButton = 0x18, kIconGives = 0x400;

constexpr int kNone = kBagLeft;
int wanted = kNone; // where the player left it beside the 4:3 picture, for as long as the game runs
bool was_down = false, held = false;
Stylus stylus;
uint32_t shown_menu = 0;   // the field's, once touched
bool always_drawn = false; // show_bag
int shown_frames = 0;      // since the field said so: its menu goes with it
constexpr int kGone = 8;    // pictures drawn without it: the field is no longer there, or stands behind a page
std::atomic<bool> jumped{false};

int s16(uint32_t at) { return int16_t(memory.u16(at)); }
void write16(uint32_t at, int v) { const uint16_t w = uint16_t(v); std::memcpy(mem::ptr(at), &w, 2); }

void move_bag(Ctx *ctx, uint32_t icon, int x) {
    write16(icon + kIconX, x);
    if (!memory.u8(icon + kIconShown)) return; // made at its place when it is shown again
    call_game(ctx, kDropButton, {memory.u32(kButtons), kIconButton});
    *mem::ptr(icon + kIconShown) = 0;
}

// Beside the 4:3 picture the game leaves out a part of a sprite, unless it is turned: the bag's get the smallest turn
// there is, of no effect on their picture.
void turn_bag(uint32_t icon, bool beside) {
    constexpr uint32_t kAngle = 0x14, kFullTurn = 0x3FFF;
    const Sprites sprites(memory);
    Sprites::Part part;
    for (int i = 1; sprites.part(memory.u16(icon + kIconSprite), i, part); i++) {
        const int angle = memory.u16(part.at + kAngle);
        if (beside ? !(angle & kFullTurn) : angle == 1) write16(part.at + kAngle, beside ? angle + 1 : 0);
    }
}

// Its picture then goes to the layer that draws those of every sprite, which leaves out what is all beside the 320 x 240
// too, unless a picture is marked as always drawn: the bag's is, there. Before each drawing.
void show_bag(Ctx *ctx) {
    constexpr uint32_t kLayerCount = 0x780, kLayerSprites = 0x784, kPictureSize = 0x10B8, kPictureFlags = 0xC, kAlways = 0x200;
    if (shown_menu && ++shown_frames > kGone) shown_menu = 0;
    const uint32_t layer = ctx->r[0], menu = shown_menu;
    if (!menu || !memory.readable(menu + kIcon, 0x10) || memory.u16(menu + kIcon) != kIconButton) return;
    const bool beside = bag_beside(s16(menu + kIcon + kIconX));
    if (!beside && !always_drawn) return;
    const uint32_t id = memory.u16(menu + kIcon + kIconSprite);
    if (!memory.readable(layer + kLayerCount, 8) || id >= memory.u32(layer + kLayerCount)) return;
    const uint32_t entry = memory.u32(layer + kLayerSprites) + 8 * id;
    const uint32_t pictures = memory.readable(entry, 8) ? memory.u32(entry + 4) : 0;
    if (!pictures || !memory.readable(pictures, 12)) return;
    const uint32_t first = memory.u32(pictures + 4), count = memory.u32(pictures + 8);
    for (uint32_t i = 0; first && i < std::min(count, 8u); i++) {
        const uint32_t flags = first + i * kPictureSize + kPictureFlags;
        if (!memory.readable(flags, 4)) return;
        const uint32_t now = memory.u32(flags);
        mem::write32(flags, beside ? now | kAlways : now & ~kAlways);
    }
    always_drawn = beside;
}
void no_sprite(std::vector<int> &) {}

bool on_touch(Ctx *ctx, uint32_t, RecompFn fn) {
    const uint32_t icon = ctx->r[0] + kIcon, point = ctx->r[1];
    if (!memory.readable(icon, 0x10) || !memory.readable(point, 8)) return false;
    if (memory.u16(icon) != kIconButton || memory.u16(icon + 2) != kIconGives) return false;
    if (jumped.exchange(false)) wanted = kNone, was_down = held = false, stylus = {};
    shown_menu = ctx->r[0], shown_frames = 0;
    int margin = 0, scale = 1;
    pica::requested_enhancement(&margin, &scale);

    const int before = s16(icon + kIconX);
    if (bag_beside(before)) {
        const int x = bag_clamp(before, margin); // widescreen off or narrower
        if (x != before) move_bag(ctx, icon, x);
        else if (!bag_beside(wanted)) wanted = before; // a quick save made with it there
    } else if (margin > 0 && bag_beside(wanted)) { // the place was loaded again
        if (before == bag_place(wanted)) move_bag(ctx, icon, bag_clamp(wanted, margin));
        else wanted = kNone;
    }

    const int x = s16(point), y = s16(point + 2);
    const bool down = memory.u16(point + 4) == 1 && !memory.u16(point + 6);
    const int column = stylus.column(x, down, margin > 0 ? frontend::game_touch_beside.load(std::memory_order_relaxed) : 0);
    if (down && !was_down) {
        const int left = s16(icon + kIconX), top = s16(icon + kIconY);
        held = memory.u8(icon + kIconShown) && column >= left && column < left + kBagSize && y >= top && y < top + kBagSize;
    }
    was_down = down;
    // Any other touch keeps the edge of the 4:3 picture: the walk reads it on 8 bits.
    const bool ours = margin > 0 && down && held;
    const int given = ours ? stylus_on_bag(column, margin) : x;
    write16(point, given);
    fn(ctx);
    write16(point, x);
    if (ours && memory.u8(icon + kIconDragged)) { // its own place for it is a 4:3 one
        wanted = bag_clamp(given - kBagHeld, margin);
        write16(icon + kIconX, wanted);
        write16(kSavedPlace, bag_place(wanted));
    }
    else if (margin <= 0 && memory.u8(icon + kIconDragged)) wanted = kNone; // placed without widescreen
    turn_bag(icon, bag_beside(s16(icon + kIconX)));
    return true;
}

} // namespace

void state_loaded() { jumped.store(true); }

void install() {
    kernel::add_call_hook({kFieldTouch}, on_touch);
    kernel::add_call_hook({kBoxQuestion}, on_box_question);
    hidden_sprites::add_source(no_sprite, show_bag);
    if (const uint32_t at = on_screen_question()) kernel::add_call_hook({at}, on_question);
    else LOG("widescreen: unknown edition; the people beside the 4:3 picture stay out");
}

} // namespace game::wide_field
