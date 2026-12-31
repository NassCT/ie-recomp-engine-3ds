// The entry of a name in the looks of themes.h (game/name_view.h): a box a letter, then the letters to choose from.
// Included by pause_menu.cpp only, after themed_friendly.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

int themed_name_page(const NameView &v, const PageMouse &mouse) {
    using game::name::KeyKind;
    Sheet b(mouse);
    const bool password = v.use == NameUse::Password, keyboard = active_ui_family() == UiFamily::Keyboard && !g_st.last_was_gamepad; // else the cursor shows
    const bool writes = keyboard && !touch_alone();
    b.ground(v.use == NameUse::Player ? ui::L("Your name") : v.use == NameUse::Team ? ui::L("Team name") : password ? ui::L("Password") : ui::L("Search a name"), "shirt");
    if (!v.ready) return b.end(v.dark);
    if (writes) sheet_aside(b, ui::L("Type it on your keyboard."), 560);

    constexpr float cx = 640, x = 160, w = 960, top = 104, tall = 76, step = 72, gap = 8;
    const bool free = v.word == NameWord::None;
    const float from = cx - (step * float(v.most) - gap) / 2, round = b.orange ? 0 : 8;
    const int length = int(v.letters.size());
    for (int i = 0; i < v.most; i++) {
        const float bx = from + step * float(i), bw = step - gap;
        const bool here = i == length;
        b.box(bx, top, bw, tall, b.orange ? kEmberDeep : b.look.border, round);
        b.frame(bx, top, bw, tall, here ? 4 : 2, here ? b.look.chosen_edge : b.orange ? kEmberLine : b.look.line, round);
        if (i < length) b.say(bx + 4, top + tall / 2, 42, b.orange ? IM_COL32_WHITE : b.look.title, v.letters[size_t(i)].c_str(), bw - 8, 0.5f, Say::Bold);
    }

    constexpr float under = 208, high = 76, pad = 18, h = high * float(game::name::kRows) - gap + 2 * pad, each = (w - 2 * pad + gap) / float(game::name::kColumns);
    b.card(x, under, w, h, 12);
    for (size_t i = 0; i < v.keys.size(); i++) {
        const game::name::Key &k = v.keys[i];
        const float kx = x + pad + each * k.x, ky = under + pad + high * float(k.row), kw = each * k.width - gap, kh = high - gap;
        const bool chosen = !keyboard && int(i) == v.cursor, hover = free && !chosen && b.zone(kx, ky, kw, kh, kNameKey + int(i)); // who types needs no cursor
        const bool set = k.kind == KeyKind::Capitals && (v.capitals || v.one_capital);
        b.box(kx, ky, kw, kh, chosen ? b.look.chosen : hover ? b.look.card_lit : b.orange ? kDsRow : b.look.cell, round);
        if (chosen || set) b.frame(kx, ky, kw, kh, chosen ? 4 : 3, chosen ? b.look.chosen_edge : b.look.accent, round);
        const char *label = v.labels[i].c_str();
        switch (k.kind) {
            case KeyKind::Letter: break;
            case KeyKind::Capitals: label = v.capitals ? "A B C" : "A b c"; break;
            case KeyKind::Accents: label = v.accents ? "a b c" : "é à ç"; break;
            case KeyKind::Space: label = ui::L("Space"); break;
            case KeyKind::Erase: label = ui::L("Erase"); break;
            case KeyKind::Ok: label = ui::L("Confirm"); break;
        }
        b.say(kx + 6, ky + kh / 2, k.kind == KeyKind::Letter ? 32.0f : 22.0f, chosen ? b.look.on_ink : b.orange ? IM_COL32_WHITE : b.look.ink, label, kw - 12, 0.5f, Say::Bold);
    }

    if (free) { // where the keyboard writes, its own keys and not the player's for the console's buttons
        if (v.can_leave) b.action(C_B, ui::L("Leave"), kNameBack, true, writes ? SDL_SCANCODE_ESCAPE : 0);
        b.action(C_START, ui::L("Confirm"), kNameOk, v.can_confirm, writes ? SDL_SCANCODE_RETURN : 0);
        b.action(C_X, ui::L("Erase"), kNameErase, length > 0, writes ? SDL_SCANCODE_BACKSPACE : 0);
        if (!writes && !v.accents) b.action(C_Y, ui::L("Capitals"), kNameCapitals);
        if (!keyboard && v.cursor >= 0) b.action(C_A, ui::L("Type"), kNameKey + v.cursor);
        return b.end(v.dark);
    }
    b.question(v.word == NameWord::Right ? ui::L("Correct! Try the new section!") : v.word == NameWord::Wrong ? ui::L("Wrong password.") : ui::L("The game does not accept this name."), cx, true, {.ok = kNameSaid});
    return b.end(v.dark);
}

} // namespace
} // namespace frontend::pause_menu
