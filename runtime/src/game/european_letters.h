// The letters of the game's European font, one byte each where Shift-JIS has the narrow katakana.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

namespace game {

// Level-5 European 1-byte accented letter table (0xA1..0xDF), matching EU_CHARSET_HIGH
// in the launcher (ie-recomp/src-tauri/src/saves.rs). Slot 0xB0 has no glyph (nullptr).
constexpr const char *kEuCharsetHigh[63] = {
    "\xC3\x99", "\xC3\x9A", "\xC3\x9B", "\xC3\x9C", "\xC2\xBF", "\xC3\x8D", "\xC3\x8F", "\xC3\x90", // A1..A8: Ù Ú Û Ü ¿ Í Ï Ð
    "\xC3\x91", "\xC3\x92", "\xC3\x93", "\xC3\x94", "\xC3\x95", "\xC3\x96", "\xC3\x98", nullptr,    // A9..B0: Ñ Ò Ó Ô Õ Ö Ø -
    "\xC3\xA0", "\xC3\xA1", "\xC3\xA2", "\xC3\xA3", "\xC3\xA4", "\xC5\x93", "\xC3\xA6", "\xC3\xA7", // B1..B8: à á â ã ä œ æ ç
    "\xC3\xA8", "\xC3\xA9", "\xC3\xAA", "\xC3\xAB", "\xC3\xAC", "\xC3\xAD", "\xC3\xAE", "\xC3\xAF", // B9..C0: è é ê ë ì í î ï
    "\xC3\xB0", "\xC3\xB1", "\xC3\xB2", "\xC3\xB3", "\xC3\xB4", "\xC3\xB5", "\xC3\xB6", "\xE2\x80\x9E", // C1..C8: ð ñ ò ó ô õ ö „
    "\xC3\xB9", "\xC3\xBA", "\xC3\xBB", "\xC3\xBC", "\xC3\xBD", "\xE2\x82\xAC", "\xC3\xBF", "\xC3\x80", // C9..D0: ù ú û ü ý € ÿ À
    "\xC3\x81", "\xC3\x82", "\xC3\x83", "\xC3\x84", "\xC5\x92", "\xC3\x86", "\xC3\x87", "\xC3\x88", // D1..D8: Á Â Ã Ä Œ Æ Ç È
    "\xC3\x89", "\xC3\x8A", "\xC3\x8B", "\xC3\x8C", "\xC3\x8E", "\xC3\x9D", "\xC2\xA1",             // D9..DF: É Ê Ë Ì Î Ý ¡
};

} // namespace game
