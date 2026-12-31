// A capsule machine in the looks of themes.h (game/capsule_view.h): the machine on the left with its capsules, its handle
// and its hatch, the coins beside it, then who or what was in the capsule. Included by pause_menu.cpp only, after
// themed_train.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

constexpr ImU32 kCoinFaces[kCapsuleCoins][2] = {{rgba(226, 48, 44), rgba(150, 18, 24)}, {rgba(66, 112, 230), rgba(26, 52, 150)}, {rgba(255, 200, 52), rgba(186, 118, 0)}}; // red, blue, gold

void sheet_disc(const Sheet &b, float cx, float cy, float r, ImU32 col) { b.dl->AddCircleFilled(b.at(cx, cy), r * b.s, col, 48); }

void sheet_coin(const Sheet &b, int coin, float cx, float cy, float r, float light = 1) {
    const ImU32 *const face = kCoinFaces[coin];
    sheet_disc(b, cx, cy, r, faded(rgba(236, 226, 190), light)), sheet_disc(b, cx, cy, r * 0.9f, faded(face[1], light)), sheet_disc(b, cx, cy, r * 0.78f, faded(face[0], light));
    b.mark("star", cx, cy, r * 1.15f, faded(rgba(255, 246, 214), light), face[1]);
}

// A capsule: two halves, the upper one of its colour, turned by `turn`. `open`: how far they are apart.
void sheet_capsule(const Sheet &b, float cx, float cy, float r, float turn, ImU32 col, float open = 0) {
    const float dx = std::sin(turn) * open, dy = -std::cos(turn) * open;
    const auto half = [&](float side, ImU32 fill) {
        const auto arc = [&] { b.dl->PathArcTo(b.at(cx + dx * side, cy + dy * side), r * b.s, turn + (side > 0 ? IM_PI : 0), turn + (side > 0 ? 2 * IM_PI : IM_PI), 24); };
        arc(), b.dl->PathFillConvex(fill);
        if (open) arc(), b.dl->PathStroke(rgba(20, 30, 54, 0.7f), ImDrawFlags_Closed, 2 * b.s);
    };
    half(1, col), half(-1, rgba(240, 244, 250));
    if (!open) b.dl->AddCircle(b.at(cx, cy), r * b.s, rgba(20, 30, 54, 0.7f), 40, 2 * b.s);
    if (!open) b.dl->AddLine(b.at(cx - std::cos(turn) * r, cy - std::sin(turn) * r), b.at(cx + std::cos(turn) * r, cy + std::sin(turn) * r), rgba(20, 30, 54, 0.55f), 2 * b.s);
    b.dl->AddCircleFilled(b.at(cx - r * 0.34f + dx, cy - r * 0.4f + dy), r * 0.17f * b.s, rgba(255, 255, 255, 0.6f), 16);
}

// The machine itself.
void sheet_machine(const Sheet &b, const CapsuleView &v, float x, float y, float w, float h) {
    constexpr ImU32 kColours[5] = {rgba(232, 62, 58), rgba(58, 120, 232), rgba(250, 190, 44), rgba(70, 184, 96), rgba(66, 196, 220)};
    b.card(x, y, w, h, 10);
    const float round = b.orange ? 0 : 10, gx = x + 24, gy = y + 24, gw = w - 48, gh = 246;
    const bool turning = v.step == CapsuleStep::Turning, held = v.step == CapsuleStep::Inserted;
    const ImU32 metal = b.orange ? kEmberFace : b.look.cell, dark = b.orange ? kEmberDeep : b.look.track;

    // The capsules behind the glass, shaken while the handle turns.
    b.box(gx, gy, gw, gh, b.orange ? rgba(20, 8, 8) : b.theme == MenuTheme::VictoryLight ? rgba(196, 220, 244) : rgba(6, 18, 52), round);
    b.dl->PushClipRect(b.at(gx, gy), b.at(gx + gw, gy + gh), true);
    constexpr float r = 37;
    int n = 0;
    for (int row = 0; row < 3; row++)
        for (int i = 0; i < 6 + row % 2; i++, n++) {
            const float shake = turning ? std::sin(float(v.frames) * 0.55f + float(n) * 1.7f) * 5 : 0;
            sheet_capsule(b, gx + gw / 2 + (float(i) - float(5 + row % 2) / 2) * (gw / 6.0f), gy + gh - r + 4 - float(row) * 60 + shake, r, float(n * 37 % 19) / 3 + shake * 0.05f, kColours[(n * 3 + row) % 5]);
        }
    b.dl->PopClipRect();
    b.frame(gx, gy, gw, gh, 4, b.orange ? kEmberLine : b.look.line, round);

    // The handle, under the slot of the coin: a third of a turn a time, as long as the game's takes.
    const float kx = x + w * 0.62f, ky = y + 416, kr = 68;
    const bool can = v.free && ((held && !v.empty) || (v.step == CapsuleStep::Choose && v.coins[v.coin])), hover = can && b.zone(kx - kr - 12, ky - kr - 52, 2 * kr + 24, 2 * kr + 64, kCapsuleOk);
    b.box(kx - 44, ky - kr - 48, 88, 40, metal, b.orange ? 0 : 8), b.box(kx - 27, ky - kr - 32, 54, 8, b.orange ? kDsBlack : rgba(8, 12, 26), 3);
    if ((held && !v.empty) || turning) {
        const float in = held ? std::max(0.0f, 1 - float(v.frames) / 12) : 0;
        b.dl->PushClipRect(b.at(kx - 40, ky - kr - 104), b.at(kx + 40, ky - kr - 27), true);
        sheet_coin(b, v.coin, kx, ky - kr - 36 - 34 * in + (turning ? 26.0f : 0), 24);
        b.dl->PopClipRect();
    }
    sheet_disc(b, kx, ky, kr + 7, b.look.gold), sheet_disc(b, kx, ky, kr, hover ? b.look.card_lit : metal);
    const float angle = turning ? std::min(float(v.frames) / 40, 1.0f) * 2 * IM_PI : 0, cs = std::cos(angle), sn = std::sin(angle);
    const auto turned = [&](float px, float py) { return b.at(kx + px * cs - py * sn, ky + px * sn + py * cs); };
    const ImVec2 bar[] = {turned(-kr * 0.86f, -13), turned(kr * 0.86f, -13), turned(kr * 0.86f, 13), turned(-kr * 0.86f, 13)};
    b.dl->AddConvexPolyFilled(bar, 4, held || turning ? b.look.gold : b.orange ? kEmberSoft : b.look.soft);

    // The hatch, and the capsule that fell in it.
    const float hx = x + 24, hw = 150, hy = y + 366, hh = h - 366 - 24;
    b.box(hx, hy, hw, hh, dark, round), b.frame(hx, hy, hw, hh, 4, b.orange ? kEmberLine : b.look.line, round);
    if (v.step < CapsuleStep::Fallen) return;
    const bool opened = v.step > CapsuleStep::Fallen;
    const float fall = opened ? 1 : std::min(float(v.frames) / 14, 1.0f), cy = hy + hh / 2 - 60 * (1 - fall * fall), open = opened ? 15 : 0;
    if (!opened && v.free) b.zone(hx, hy, hw, hh, kCapsuleOk);
    b.dl->PushClipRect(b.at(hx + 4, hy + 4), b.at(hx + hw - 4, hy + hh - 4), true);
    sheet_capsule(b, hx + hw / 2, cy, opened ? 34 : 42, 0.35f, kCoinFaces[v.coin][0], open);
    b.dl->PopClipRect();
}

// Who was in it, and the game's question.
void sheet_won(const Sheet &b, SDL_Renderer *renderer, const CapsuleView &v, float x, float y, float w, float h) {
    constexpr float head = 104, step = 37;
    const ImU32 ink = b.orange ? IM_COL32_WHITE : b.look.title, quiet = b.orange ? kEmberSoft : b.look.soft;
    b.card(x, y, w, h, 10);
    const float after = sheet_head(b, renderer, v.who, x, y, w, head) + 18;
    b.say(after, y + head * 0.72f, 20, IM_COL32_WHITE, v.full_name.c_str(), x + w - 18 - after);
    const float in = x + 24, each = (w - 48 - 32) / 2;
    for (int i = 0; i < kCapsuleStats + 2; i++) {
        const int column = i < 5 ? 0 : 1, row = column ? i - 5 : i;
        const float sx = in + float(column) * (each + 32), cy = y + head + 30 + step * float(row);
        const int value = i < kCapsuleStats ? v.stats[i] : i == kCapsuleStats ? v.fp : v.tp, most = i < kCapsuleStats ? 99 : 255;
        b.say(sx, cy, 20, quiet, train_stat(i), 124, 0, Say::Bold);
        sheet_part(b, sx + 134, cy - 4, each - 134 - 56, 8, float(value) / float(most));
        b.say(sx + each - 48, cy, 22, ink, std::to_string(value).c_str(), 48, 1, Say::Bold);
    }
    const float words = y + head + 30 + step * 5 - 8;
    sheet_band(b, in - 6, words, w - 36, 68);
    b.lines(in + 10, words + 34, 20, 25, ink, on_one_line(v.about), w - 68, 2);
    b.lines(in, words + 104, 23, 28, ink, v.words, w - 48, 2, 0.5f, Say::Bold);
    if (v.asks) b.answers(x + w / 2, y + h - 66, v.yes, {.yes = kCapsuleYes, .no = kCapsuleNo});
}

int themed_capsule_page(SDL_Renderer *renderer, const CapsuleView &v, const PageMouse &mouse) {
    Sheet b(mouse);
    b.ground(v.name.empty() ? ui::L("Capsule machine") : v.name.c_str(), "star");
    if (!v.ready) return b.end(v.dark);
    constexpr float y = 96, h = 528, left = 500, x = 572, w = 672;
    const ImU32 ink = b.orange ? IM_COL32_WHITE : b.look.title;
    sheet_machine(b, v, 44, y, left, h);

    if (v.step == CapsuleStep::Player) {
        sheet_won(b, renderer, v, x, y, w, h);
        if (v.asks) b.action(C_A, ui::L("OK"), kCapsuleOk, v.free);
        return b.end(v.dark);
    }
    if (v.step == CapsuleStep::Item) {
        b.card(x, y, w, h, 10);
        const float cx = x + w / 2, cy = y + 190;
        sheet_disc(b, cx, cy, 104, b.orange ? kEmberDeep : b.look.tile), b.dl->AddCircle(b.at(cx, cy), 104 * b.s, b.look.gold, 64, 4 * b.s);
        b.mark(page_item_icon(v.item_kind), cx, cy, 104, b.orange ? IM_COL32_WHITE : b.look.accent, b.orange ? kEmberDeep : b.look.tile);
        b.lines(x + 40, y + 370, 28, 36, ink, v.words, w - 80, 3, 0.5f, Say::Bold);
        b.action(C_A, ui::L("OK"), kCapsuleOk, v.free);
        return b.end(v.dark);
    }

    // The coins, then what the machine or the game says.
    const bool choosing = v.step == CapsuleStep::Choose;
    constexpr float step = 106, high = 92;
    sheet_list(b, x, y, w - 4, step * kCapsuleCoins - 14);
    for (int i = 0; i < kCapsuleCoins; i++) {
        const float ry = y + step * float(i), cy = ry + high / 2 - (b.orange ? 2 : 0);
        const bool on = i == v.coin, some = v.coins[i] > 0, hover = choosing && v.free && b.zone(x, ry, w - 4, high, kCapsuleCoin + i);
        b.row(x, ry, w - 4, high, on, some || on, hover);
        const float light = some || on ? 1 : 0.45f;
        sheet_coin(b, i, x + 70, cy, 33, light);
        const ImU32 words = on || b.orange ? faded(IM_COL32_WHITE, light) : b.row_ink(false, some);
        b.say(x + 124, cy, 28, words, v.coin_name[i].c_str(), w - 270, 0, Say::Bold);
        b.say(x + w - 130, cy, 32, words, ("x " + std::to_string(v.coins[i])).c_str(), 96, 1, Say::Bold);
    }
    const float wy = y + step * kCapsuleCoins + 6, wh = y + h - wy;
    b.card(x, wy, w, wh, 10);
    std::string words = v.words;
    if (choosing) words = v.coins[v.coin] ? ui::L("Insert a coin, then turn the handle.\nOne coin gives one capsule.") : ui::L("You have none of these coins.");
    else if (v.step == CapsuleStep::Inserted) words = v.empty ? ui::L("The machine has nothing left for this coin.") : ui::L("The coin is in. Turn the handle!");
    else if (words.empty()) words = ui::L("The capsule is coming...");
    b.lines(x + 36, wy + wh / 2, 26, 34, ink, words, w - 72, 3, 0.5f, Say::Bold);

    if (choosing) b.action(C_B, ui::L("Leave"), kCapsuleBack, v.free), b.action(C_A, ui::L("Insert the coin"), kCapsuleOk, v.free && v.coins[v.coin] > 0);
    else if (v.step == CapsuleStep::Inserted) b.action(C_B, ui::L("Take the coin back"), kCapsuleBack, v.free), b.action(C_A, ui::L("Turn the handle"), kCapsuleOk, v.free && !v.empty);
    else if (v.step == CapsuleStep::Fallen) b.action(C_A, ui::L("Open the capsule"), kCapsuleOk, v.free);
    return b.end(v.dark);
}

} // namespace
} // namespace frontend::pause_menu
