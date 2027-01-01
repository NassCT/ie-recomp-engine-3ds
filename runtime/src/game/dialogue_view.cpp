// Offsets: found by reading the window's code in the game's module, then checked on the game's own picture. The window
// is the one of the DS games, with its fields a little further.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "dialogue_view.h"

#include <algorithm>
#include <array>
#include <cstring>

#include "european_letters.h"
#include "sprites.h"

namespace game::dialogue_view {
namespace {

using button_play::Memory;

constexpr uint32_t kFlags = kWindow + 0x08u, kShown = 1, kOpening = 0x50, kChoosing = 0x100;
constexpr uint32_t kYesNo = kWindow + 0x24u; // the texture of the answers "Yes" and "No"
constexpr uint32_t kMainSprite = kWindow + 0x2Eu, kBoxSprite = kWindow + 0x30u, kNameTexture = kWindow + 0x32u;
constexpr uint32_t kRubySprite = kWindow + 0x34F8u, kTextSprite = kWindow + 0x34FCu, kTextTexture = kWindow + 0x3500u;
constexpr uint32_t kStep = kWindow + 0x370Du; // of the printer
constexpr uint8_t kWriting = 3, kWritten = 4;
constexpr uint32_t kPageLetters = kWindow + 0x3712u, kShownLetters = kWindow + 0x3714u;
constexpr uint32_t kAnswersTexture = kWindow + 0x6724u, kAnswerCount = kWindow + 0x6728u, kAnswerChosen = kWindow + 0x6729u;
constexpr uint32_t kWindowEnd = 0x6730u;

// The parts of the main sprite.
constexpr int kPartName = 1, kPartArrow = 3, kPartFaces = 6, kPartFacesEnd = 14, kPartAnswers = 14;

int half(const Memory &m, uint32_t at) { return int16_t(m.u16(at)); }

bool open(const Memory &m) {
    return m.readable(kEvents, 4) && m.u32(kEvents) == kEventsClass && m.readable(kWindow, kWindowEnd) && (m.u32(kFlags) & kShown);
}

// --- The letters --------------------------------------------------------------------------------------------------

// The 3DS version writes a text as a list of letters where the DS's picture of it would be, 32 bytes each.
constexpr uint32_t kLetterMark = 0x48535447u; // "GTSH"
struct Glyph {
    int y = 0;
    Letter letter;
};

// The letter as Unicode has it. The game takes its bytes as Shift-JIS: a European letter comes out as a narrow katakana,
// the German sharp s as {, and some punctuation in its wide form.
std::string plain(const std::string &letter) {
    if (letter == "{") return "\xC3\x9F";
    if (letter.size() != 3 || (uint8_t(letter[0]) != 0xEF && uint8_t(letter[0]) != 0xE3)) return letter;
    const uint32_t c = uint32_t(uint8_t(letter[0]) & 15) << 12 | uint32_t(uint8_t(letter[1]) & 63) << 6 | (uint8_t(letter[2]) & 63);
    if (c >= 0xFF61 && c <= 0xFF9F && kEuCharsetHigh[c - 0xFF61]) return kEuCharsetHigh[c - 0xFF61];
    if (c >= 0xFF01 && c <= 0xFF5E) return std::string(1, char(c - 0xFEE0));
    return c == 0x3000 ? " " : letter;
}

std::vector<Glyph> read_letters(const Memory &m, const Sprites &s, uint32_t letters, int texture, int limit) {
    std::vector<Glyph> out;
    Sprites::Texture t;
    if (!letters || !s.texture(texture, t) || !m.readable(letters + t.place, 32u * uint32_t(limit))) return out;
    for (int i = 0; i < limit; i++) {
        const uint32_t at = letters + t.place + 32u * uint32_t(i);
        if (m.u32(at) != kLetterMark) break;
        Glyph g;
        g.y = int16_t(m.u16(at + 6));
        for (uint32_t k = 0; k < 4 && m.u8(at + 0x10 + k); k++) g.letter.text += char(m.u8(at + 0x10 + k));
        if (g.letter.text.empty()) break;
        g.letter.text = plain(g.letter.text);
        g.letter.rgb = uint32_t(m.u8(at + 0x14)) << 16 | uint32_t(m.u8(at + 0x15)) << 8 | m.u8(at + 0x16);
        out.push_back(std::move(g));
    }
    return out;
}

// --- The face -----------------------------------------------------------------------------------------------------

constexpr int kFormat16Colours = 3;
constexpr uint32_t kPaletteKind = 3, kPaletteSize = 0x20;

// A texture's file: how many pieces, then for each its place and size: the pixels, the colours.
bool piece(const Memory &m, const Sprites::Texture &t, uint32_t number, uint32_t size, uint32_t &at) {
    if (!t.file || !m.readable(t.file, 0x20) || m.u32(t.file) <= number || number > 2) return false;
    const uint32_t from = m.u32(t.file + 4 + 8 * number), has = m.u32(t.file + 8 + 8 * number);
    if (from < 0x14 || has < size || from > 0x100000) return false;
    at = t.file + from;
    return m.readable(at, size);
}

// A picture of 16 colours, the first one transparent, put over what `out` holds.
bool put(const Memory &m, const Sprites &s, const Sprites::Part &p, Picture &out) {
    Sprites::Texture t, colours;
    uint32_t pixels = 0, palette = 0;
    if (!s.texture(p.picture, t) || t.format != kFormat16Colours || p.u || p.v || p.w != t.w || p.h != t.h) return false;
    const uint32_t size = uint32_t(t.w * t.h / 2);
    if (t.w > 128 || t.h > 128 || !piece(m, t, 0, size, pixels)) return false;
    if (p.palette == p.picture) {
        if (!piece(m, t, 1, kPaletteSize, palette)) return false;
    } else {
        if (!s.texture(p.palette, colours) || (colours.kind >> 16 & 0xFF) != kPaletteKind || colours.size < kPaletteSize) return false;
        palette = colours.file;
        if (!palette || !m.readable(palette, kPaletteSize)) return false;
    }
    std::array<std::array<uint8_t, 4>, 16> rgba{};
    const auto wide = [](uint32_t v) { return uint8_t(v << 3 | v >> 2); };
    for (uint32_t i = 1; i < 16; i++) {
        const uint32_t c = m.u16(palette + 2 * i);
        rgba[i] = {wide(c & 31), wide(c >> 5 & 31), wide(c >> 10 & 31), 255};
    }
    if (out.rgba.empty()) out.w = t.w, out.h = t.h, out.rgba.resize(size_t(t.w) * size_t(t.h) * 4);
    if (out.w != t.w || out.h != t.h) return false;
    for (uint32_t i = 0; i < size; i++) {
        const uint8_t two = m.u8(pixels + i);
        if (two & 15) std::memcpy(&out.rgba[i * 8], rgba[two & 15].data(), 4);
        if (two >> 4) std::memcpy(&out.rgba[i * 8 + 4], rgba[two >> 4].data(), 4);
    }
    return true;
}

// Who speaks: of two faces, the brightest, the game dims the other one. A face is a picture and what is put over it
// (its eyes, its mouth), or a body and a head, at the same place: the farthest first. False when one of its pieces could not be read.
bool read_face(const Memory &m, const Sprites &s, int sprite, Picture &out, float &in) {
    constexpr int kFace = 4; // parts
    constexpr float kScreen = 256;
    int first = 0, best = -1;
    for (int from = kPartFaces; from < kPartFacesEnd; from += kFace) {
        for (int i = from; i < from + kFace; i++) {
            Sprites::Part p;
            if (s.part(sprite, i, p) && p.visible && p.picture && p.light() > best) best = p.light(), first = from;
        }
    }
    if (!first) return true;
    std::array<Sprites::Part, kFace> parts;
    int count = 0;
    for (int i = first; i < first + kFace; i++)
        if (Sprites::Part p; s.part(sprite, i, p) && p.visible && p.picture) parts[size_t(count++)] = p;
    std::stable_sort(parts.begin(), parts.begin() + count, [](const auto &a, const auto &b) { return a.depth < b.depth; });
    for (int i = 0; i < count; i++) {
        const Sprites::Part &p = parts[size_t(i)];
        if (!put(m, s, p, out)) return false;
        in = std::clamp(std::min(p.x + float(p.w), kScreen - p.x) / float(p.w), 0.0f, 1.0f);
    }
    uint64_t hash = 0xCBF29CE484222325ull;
    for (size_t i = 0; i + 4 <= out.rgba.size(); i += 4) {
        uint32_t v;
        std::memcpy(&v, &out.rgba[i], 4);
        hash = (hash ^ v) * 0x100000001B3ull;
    }
    out.id = hash ? hash : 1;
    return true;
}

// --- The answers --------------------------------------------------------------------------------------------------

// The answers are only a picture in the game, and there are seven in all: what is written on each, by the content of
// the texture's file (the DS picture, the same in every language).
struct Answers {
    uint64_t picture;
    std::array<const char *, 5> english, french, german, italian, spanish;
};
constexpr Answers kAnswers[] = {
    {0, {"Yes", "No"}, {"Oui", "Non"}, {"Ja", "Nein"}, {"Sì", "No"}, {"Sí", "No"}}, // known by its number
    {0x9b5d16a33aa75d09ull, {"Map", "Bus", "Back"}, {"Carte", "Caravane", "Retour"}, {"Karte", "Bus", "Zurück"},
     {"Mappa", "Bus", "Indietro"}, {"Mapa", "Autobús", "Atrás"}},
    {0x2e3e3a9feb3dae7full, {"Story", "Connect 1", "Connect 2", "Connect 3", "Cancel"}, {"Solo", "Multi 1", "Multi 2", "Multi 3", "Quitter"},
     {"Story", "Drahtlos 1", "Drahtlos 2", "Drahtlos 3", "Zurück"}, {"Storia", "Wireless 1", "Wireless 2", "Wireless 3", "Annulla"},
     {"Historia", "Conexión 1", "Conexión 2", "Conexión 3", "Cancelar"}},
    {0xf871bc6f4997164aull, {"Match", "Results", "Back"}, {"Match", "Résultats", "Retour"}, {"Spiel", "Ergebnis", "Zurück"},
     {"Partita", "Risultati", "Indietro"}, {"Partido", "Resultados", "Atrás"}},
    {0x5b6c4ebfcbeb1bdeull, {"Scout", "Recruit", "Cancel"}, {"Recrutement", "Transfert", "Quitter"}, {"Anwerben", "Abwerben", "Beenden"},
     {"Osserva", "Recluta", "Annulla"}, {"Ojear", "Fichar", "Cancelar"}},
    {0xfd844e55c25b20bbull, {"Mark", "Jude"}, {"Mark", "Jude"}, {"Mark", "Sharp"}, {"Mark", "Jude"}, {"Mark", "Jude"}},
    {0x2f78fd0d97a7529aull, {"Buy", "Sell", "Cancel"}, {"Acheter", "Vendre", "Quitter"}, {"Kaufen", "Verkaufen", "Zurück"},
     {"Compra", "Vendi", "Annulla"}, {"Comprar", "Vender", "Cancelar"}},
};

uint64_t content(const Memory &m, const Sprites::Texture &t) { // hash_bytes (video/internal.h) of its file
    if (!t.file || t.size < 0x20 || t.size > 0x20000 || !m.readable(t.file, t.size)) return 0;
    uint64_t h = 0xcbf29ce484222325ull;
    uint32_t i = 0;
    for (; i + 8 <= t.size; i += 8) {
        h = (h ^ (uint64_t(m.u32(t.file + i + 4)) << 32 | m.u32(t.file + i))) * 0x100000001b3ull;
        h ^= h >> 29;
    }
    for (; i < t.size; i++) h = (h ^ m.u8(t.file + i)) * 0x100000001b3ull;
    return h;
}

bool read_answers(const Memory &m, const Sprites &s, int sprite, int language, View &out) {
    const int count = int8_t(m.u8(kAnswerCount));
    const uint32_t number = m.u32(kAnswersTexture);
    const Answers *found = nullptr;
    if (number == m.u32(kYesNo)) {
        found = &kAnswers[0];
    } else if (Sprites::Texture t; s.texture(int(number), t)) {
        const uint64_t picture = content(m, t);
        for (const Answers &a : kAnswers)
            if (picture && a.picture == picture) found = &a;
    }
    Sprites::Part part;
    if (!found || count < 1 || count > 5 || !s.part(sprite, kPartAnswers, part)) return false;
    const auto &words = language == kFrench ? found->french : language == kGerman ? found->german : language == kItalian ? found->italian
                      : language == kSpanish ? found->spanish : found->english;
    for (int i = 0; i < count; i++) {
        if (!words[size_t(i)]) return false;
        // one under the other, their place is that of the last one's corner; in DS pixels, 256 x 192
        const float x = part.x - float(part.w) / 2, y = part.y - float(part.h) + (float(i) + 0.5f) * float(part.h) / float(count);
        out.answers.push_back({words[size_t(i)], std::clamp(int(x * 1.25f), 0, 319), std::clamp(int(y * 1.25f), 0, 239)});
    }
    out.chosen = std::clamp<int>(int8_t(m.u8(kAnswerChosen)), 0, count - 1);
    return true;
}

} // namespace

Talk talk(const Memory &m) {
    if (!open(m)) return Talk::None;
    return m.u32(kFlags) & kChoosing ? Talk::Choosing : Talk::Talking;
}

Box look(const Memory &m, uint32_t letters, int language, View &out) {
    out = {};
    if (!open(m)) return Box::Closed;
    const Sprites s(m);
    const int main = half(m, kMainSprite);
    Sprites::Part part;
    if (!s.visible(half(m, kBoxSprite))) return Box::Away;
    if (!s.visible(main)) return Box::Unknown; // the box without what it says: not for long

    if (s.part(main, kPartName, part) && part.visible)
        for (const Glyph &g : read_letters(m, s, letters, half(m, kNameTexture), 16)) out.name += g.letter.text;

    // While the box opens, and between two pages, the letters are still those of before.
    const uint8_t step = m.u8(kStep);
    if (step == kWriting || step == kWritten) {
        const int total = std::clamp(half(m, kPageLetters), 0, 256);
        const std::vector<Glyph> page = read_letters(m, s, letters, half(m, kTextTexture), total);
        if (int(page.size()) != total) return Box::Unknown;
        for (const Glyph &g : page) {
            if (out.rows.empty() || g.y != page[size_t(&g - page.data()) - 1].y) out.rows.emplace_back();
            out.rows.back().push_back(g.letter);
        }
        out.shown = std::clamp(half(m, kShownLetters), 0, total);
        if (step == kWritten && s.part(main, kPartArrow, part) && part.visible) {
            out.waiting = true; // its colour goes from 31 to 16 and back
            out.beat = std::clamp((float(part.light()) / float(3 * std::max(part.alpha, 1)) - 16.0f) / 15.0f, 0.0f, 1.0f);
        }
    }
    if (!read_face(m, s, main, out.face, out.face_in)) return Box::Unknown;
    // The face comes a little after the box: the name waits for it, it is beside it.
    if ((m.u32(kFlags) & kOpening) && out.face.rgba.empty()) out.name.clear();
    if (m.u32(kFlags) & kChoosing) {
        out.waiting = false;
        if (!read_answers(m, s, main, language, out)) return Box::Unknown;
    }
    return Box::Read;
}

void sprites(const Memory &m, std::vector<int> &out) {
    if (!open(m)) return;
    for (const uint32_t at : {kMainSprite, kBoxSprite, kRubySprite, kTextSprite})
        if (const int id = half(m, at); id > 0) out.push_back(id);
}

} // namespace game::dialogue_view
