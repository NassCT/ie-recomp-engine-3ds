// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "picture_lines.h"

#include "letters.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace picture_lines {
namespace {

constexpr const char *kOrdersFrench[] = {
    "Éviter l'adversaire !", "S'emparer du ballon !", "Choix d'action", "Choisir un tir !", "Tir adverse ! Que faire ?",
    "Bouton B : annuler la passe.", "PT insuffisants !", "Toucher l'endroit où envoyer le ballon !",
    "Toucher l'endroit où envoyer le ballon !", "Technique interdite contre le gardien !", "Définir la puissance du tir !",
    "Choisir la zone où tirer !", "Choisir la zone à protéger !", "Vous pouvez déplacer vos joueurs !",
    "Bloquer le tir adverse !", "Choisissez une tactique spéciale !", "Enchaînez vos tirs !", "Tactique spéciale imminente !",
    "PTE insuffisants", nullptr};
constexpr const char *kAnswersFrench[] = {"Oui", "Non", nullptr};

const std::unordered_map<uint64_t, Sheet> kSheets = {
    {0xdf4655b09484250aull, {16, 4, 13, true, kOrdersFrench}},
    {0xc0fefe0127294ddcull, {16, 2, 14, false, kAnswersFrench}},
};

int brightness(const uint8_t *p) { return p[0] + p[1] + p[2]; }

} // namespace

const Sheet *find(uint64_t hash) {
    const auto it = kSheets.find(hash);
    return it == kSheets.end() ? nullptr : &it->second;
}

void write(const Sheet &sheet, const uint8_t *rgba, uint8_t *large, int width, int height, int scale) {
    const auto pixel = [&](int x, int y) { return rgba + 4 * (size_t(y) * size_t(width) + size_t(x)); };
    const int w = width * scale;
    for (int n = 0; sheet.lines[n] && (n + 1) * sheet.pitch <= height; n++) {
        const int from = n * sheet.pitch;
        // the ink is the light half of its colours, what is around it the dark one
        int dark = 3 * 255, light = 0;
        const uint8_t *around = nullptr;
        for (int y = from; y < from + sheet.pitch; y++)
            for (int x = 0; x < width; x++) {
                const uint8_t *p = pixel(x, y);
                if (!p[3]) continue;
                if (const int b = brightness(p); b <= dark) dark = b, around = p;
                light = std::max(light, brightness(p));
            }
        if (light <= dark) continue; // an empty line
        const auto inked = [&](int x, int y) { const uint8_t *p = pixel(x, y); return p[3] && 2 * brightness(p) > dark + light; };
        int start = width, end = 0;
        std::vector<int> rows(size_t(sheet.pitch));
        for (int y = 0; y < sheet.pitch; y++)
            for (int x = 0; x < width; x++)
                if (inked(x, from + y)) rows[size_t(y)]++, start = std::min(start, x), end = std::max(end, x + 1);
        // a line of the sheet can stand a pixel lower: its foot is the last row with a lot of ink
        int foot = sheet.foot;
        if (sheet.outlined && foot < sheet.pitch && 2 * rows[size_t(foot)] > rows[size_t(foot) - 1]) foot++;
        const int top = foot - (sheet.foot - sheet.top);
        // the ink's colour, row by row, for its shading
        std::vector<const uint8_t *> inks(size_t(sheet.pitch));
        for (int y = 0; y < sheet.pitch; y++) {
            int most = 0;
            for (int x = start; x < end; x++) {
                if (!inked(x, from + y)) continue;
                int same = 0;
                for (int k = x; k < end; k++) same += inked(k, from + y) && !std::memcmp(pixel(k, from + y), pixel(x, from + y), 4);
                if (same > most) most = same, inks[size_t(y)] = pixel(x, from + y);
            }
        }
        for (int y = top - 1; y >= 0; y--) inks[size_t(y)] = inks[size_t(y) + 1];
        for (int y = foot; y < sheet.pitch; y++) inks[size_t(y)] = inks[size_t(y) - 1];

        const int h = sheet.pitch * scale;
        const float capital = float((sheet.foot - sheet.top) * scale), middle = float((start + end) * scale) / 2;
        const float natural = letters::word_width(sheet.lines[n], capital), wide = std::min(natural, float((end - start) * scale));
        std::vector<uint8_t> cover(size_t(w) * size_t(h));
        if (sheet.outlined) letters::draw_word(sheet.lines[n], capital, middle - wide / 2, middle + wide / 2, float(foot * scale), cover, w, h);
        else letters::draw_spaced(sheet.lines[n], capital, float(start * scale), float(end * scale), float(foot * scale), cover, w, h);

        const auto covered = [&](int x, int y) { return x < 0 || y < 0 || x >= w || y >= h ? 0 : int(cover[size_t(y) * size_t(w) + size_t(x)]); };
        // how far the outline goes: a little more than the game's pixel, round
        const float reach = 1.25f * float(scale);
        std::vector<std::pair<int, int>> ring;
        const int r = int(std::ceil(reach));
        for (int y = -r; y <= r; y++)
            for (int x = -r; x <= r; x++)
                if (float(x * x + y * y) <= reach * reach) ring.emplace_back(x, y);
        for (int y = 0; y < h; y++) {
            // between the middles of two of the game's rows
            const float at = std::clamp((float(y) + 0.5f) / float(scale) - 0.5f, 0.0f, float(sheet.pitch - 1));
            const int row = std::min(int(at), sheet.pitch - 2);
            const uint8_t *above = inks[size_t(row)], *below = inks[size_t(row) + 1];
            if (!above || !below) above = below = around;
            for (int x = 0; x < w; x++) {
                uint8_t *p = large + 4 * (size_t(from * scale + y) * size_t(w) + size_t(x));
                const int in = covered(x, y);
                int back = 0;
                if (!sheet.outlined) back = covered(x - scale, y - scale);
                else if (in == 255) back = 255;
                else for (const auto &[dx, dy] : ring) if ((back = std::max(back, covered(x + dx, y + dy))) == 255) break;
                for (int c = 0; c < 3; c++) {
                    const float ink = float(above[c]) + (float(below[c]) - float(above[c])) * (at - float(row));
                    p[c] = uint8_t(std::lround((float(around[c]) * float(255 - in) + ink * float(in)) / 255.0f));
                }
                p[3] = uint8_t(std::max(in, back));
            }
        }
    }
}

} // namespace picture_lines
