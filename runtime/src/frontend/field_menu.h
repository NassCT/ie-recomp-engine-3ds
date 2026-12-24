// The field's menu over the game's picture, and the button that opens it (game/field_menu.h), in the look of theme.h.
// The same as in the DS games' engine. Included by pause_menu.cpp only, after page_kit.h.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

const char *menu_icon(MenuItem item) {
    switch (item) {
        case MenuItem::Friends: return "player";
        case MenuItem::Inventory: case MenuItem::Items: return "bottle";
        case MenuItem::Formation: case MenuItem::Match: return "pitch";
        case MenuItem::Info: case MenuItem::Records: return "star";
        case MenuItem::System: return "gear";
        case MenuItem::Save: return "save";
        case MenuItem::Equipment: return "boot";
        case MenuItem::Techniques: case MenuItem::TechniqueBinder: return "technique";
        case MenuItem::Battle: return "fist";
        case MenuItem::Connect: case MenuItem::ConnectInfo: return "globe";
        case MenuItem::Blog: return "blog";
        case MenuItem::Organise: return "swap";
        case MenuItem::Binder: return "book";
        case MenuItem::Status: return "info";
        case MenuItem::Kits: return "shirt";
        case MenuItem::Standings: return "trophy";
        case MenuItem::Help: return "help";
        case MenuItem::Settings: return "sliders";
    }
    return "";
}

// What a line leads to, in small below its name.
std::string menu_under(const MenuLine &line) {
    std::string out;
    for (const MenuLine &l : line.lines)
        if (l.available) out += (out.empty() ? "" : ", ") + l.label;
    return out;
}

// The lines of the main list, each a plate with its picture.
void menu_main(ImDrawList *dl, const FieldMenuView &v, ImVec2 lo, ImVec2 hi) {
    const int n = int(v.lines.size());
    const float gap = U(10), h = std::min(U(82), (hi.y - lo.y - gap * float(n - 1)) / float(std::max(n, 1)));
    const int chosen = v.cursor.empty() ? -1 : v.cursor[0];
    for (int i = 0; i < n; i++) {
        const MenuLine &line = v.lines[size_t(i)];
        const ImVec2 a(lo.x, lo.y + (h + gap) * float(i)), b(hi.x, a.y + h);
        const bool hover = kit_zone(a, b, menu_area({i})), here = i == chosen;
        const bool on = here && v.cursor.size() == 1; // else its list has the cursor
        theme_plate(dl, a, b, on ? Plate::Chosen : !line.available ? Plate::Off : hover ? Plate::Hover : Plate::Normal);
        if (here && !on) outline_slanted(dl, a, b, kTheme.lean, kTheme.on, U(3), -1, U(kTheme.round_line));
        const float band = h * 1.05f, middle = (a.y + b.y) / 2;
        dl->AddRectFilled(a, ImVec2(a.x + band, b.y), on ? kTheme.on_band : kTheme.band, U(kTheme.round_line), ImDrawFlags_RoundCornersLeft);
        draw_icon(dl, menu_icon(line.item), ImVec2(a.x + band / 2, middle), h * 0.48f, line.available ? kTheme.title : kTheme.off_ink, kTheme.on_band, 0);
        const std::string under = menu_under(line);
        const float x = a.x + band + U(20), room = b.x - U(18) - x;
        const ImU32 ink = on ? kTheme.on_ink : here ? kTheme.accent : line.available ? kTheme.title : kTheme.off_ink;
        kit_text(dl, g_st.fonts.heavy, 24, x, under.empty() ? middle : middle - h * 0.16f, ink, line.label.c_str(), room);
        if (!under.empty()) kit_text(dl, g_st.fonts.text, 17, x, middle + h * 0.22f, on ? kTheme.on_soft : kTheme.soft, under.c_str(), room);
    }
}

// The list a line opens, under its name; `path` leads to it, `chosen` is its line once it is open. Returns its bottom.
float menu_list(ImDrawList *dl, const MenuLine &of, std::vector<int> path, int chosen, bool last, ImVec2 lo, float right) {
    const float row = U(46), head = U(48);
    const ImVec2 hi(right, lo.y + head + row * float(of.lines.size()) + U(10));
    theme_panel(dl, lo, hi);
    kit_zone(lo, hi, -1);
    kit_text(dl, g_st.fonts.label, 19, lo.x + U(22), lo.y + head / 2 + U(2), kTheme.accent, of.label.c_str(), right - lo.x - U(44));
    path.push_back(0);
    for (int i = 0; i < int(of.lines.size()); i++) {
        const MenuLine &line = of.lines[size_t(i)];
        const ImVec2 a(lo.x + U(10), lo.y + head + row * float(i)), b(right - U(10), a.y + row - U(4));
        path.back() = i;
        const bool hover = kit_zone(a, b, menu_area(path)), here = i == chosen, on = here && last;
        theme_plate(dl, a, b, on ? Plate::Chosen : !line.available ? Plate::Off : hover ? Plate::Hover : Plate::Normal, kTheme.round_button);
        // The line on the way to a deeper list keeps its edge only.
        if (here && !on) outline_slanted(dl, a, b, kTheme.lean, kTheme.on, U(2), -1, U(kTheme.round_button));
        const float x = a.x + U(48), middle = (a.y + b.y) / 2;
        const ImU32 ink = on ? kTheme.on_ink : line.available ? kTheme.title : kTheme.off_ink;
        draw_icon(dl, menu_icon(line.item), ImVec2(a.x + U(26), middle), U(22), ink, on ? kTheme.on : kTheme.plate_bottom, 0);
        kit_text(dl, g_st.fonts.heavy, 19, x, middle, ink, line.label.c_str(), b.x - x - U(16));
    }
    return hi.y;
}

// What is drawn since `from`, as light as the game's picture under it.
void menu_fade(ImDrawList *dl, int from, float light) {
    if (light >= 1) return;
    for (int i = from; i < dl->VtxBuffer.Size; i++) dl->VtxBuffer[i].col = faded(dl->VtxBuffer[i].col, light);
}

// Over the whole window, the game's picture darker behind it. The list of the chosen line shows before it is open, and
// a click beside the lines goes back.
int draw_field_menu(SDL_Renderer *renderer, const FieldMenuView &v, const PageMouse &mouse, float W, float H) {
    KitFrame f(W, H, mouse, false);
    ImDrawList *const dl = f.dl;
    const int from = dl->VtxBuffer.Size;
    g_u = f.fit; // it fills the window: the size chosen for the menus would not fit
    if (g_high_contrast) dl->AddRectFilled(ImVec2(0, 0), ImVec2(W, H), IM_COL32_BLACK);
    else theme_veil(dl, ImVec2(W, H));
    kit_zone(ImVec2(0, 0), ImVec2(W, H), menu_area({}));

    const float width = std::min(W, U(1360)), left = std::floor((W - width) / 2 + width * 0.035f), right = std::ceil((W + width) / 2 - width * 0.035f);
    const float top = U(104), bottom = H - U(62), split = left + (right - left) * 0.54f, column = split + U(34);
    kit_text(dl, g_st.fonts.heavy, 40, left, U(58), kTheme.title, v.title.c_str(), split - left);
    menu_main(dl, v, ImVec2(left, top), ImVec2(split, bottom));

    // Beside it: the lists of the lines chosen, then what is left of the height for the team.
    float y = top;
    std::vector<int> path;
    const std::vector<MenuLine> *lines = &v.lines;
    for (size_t level = 0; level < v.cursor.size(); level++) {
        const int chosen = v.cursor[level], next = level + 1 < v.cursor.size() ? v.cursor[level + 1] : -1;
        if (chosen < 0 || chosen >= int(lines->size()) || (*lines)[size_t(chosen)].lines.empty() || !(*lines)[size_t(chosen)].available) break;
        const MenuLine &of = (*lines)[size_t(chosen)];
        path.push_back(chosen);
        y = menu_list(dl, of, path, next, level + 2 == v.cursor.size(), ImVec2(column, y), right) + U(14);
        lines = &of.lines;
    }
    const float inner = right - column - U(44);
    if (v.team.shown) { // in the place of the two others
        const float high = std::min(U(150), bottom + U(8) - y), k = high / U(150), side = high * 0.78f, x = column + U(20) + side + U(20), room = right - U(22) - x;
        theme_panel(dl, ImVec2(column, y), ImVec2(right, y + high));
        if (!v.team.emblem.picture) // not chosen yet
            dl->AddRectFilled(ImVec2(column + U(20), y + (high - side) / 2), ImVec2(column + U(20) + side, y + (high + side) / 2), kTheme.band, U(kTheme.round_button));
        page_emblem(dl, renderer, v.team.emblem, ImVec2(column + U(20) + side / 2, y + high / 2), side);
        kit_text(dl, g_st.fonts.heavy, 26 * k, x, y + high * 0.21f, kTheme.title, v.team.name.c_str(), room);
        kit_text(dl, g_st.fonts.text, std::max(20 * k, 17.0f), x, y + high * 0.45f, kTheme.ink, v.team.title.c_str(), room);
        const char *const names[2] = {ui::L("Level"), ui::L("Wins")};
        const int values[2] = {v.team.level, v.team.wins};
        for (int i = 0; i < 2; i++) {
            const float at = x + room / 2 * float(i);
            const float w = kit_text(dl, g_st.fonts.label, std::max(18 * k, 15.0f), at, y + high * 0.77f, kTheme.accent, names[i], room * 0.3f) + U(10);
            kit_text(dl, g_st.fonts.heavy, 28 * k, at + w, y + high * 0.76f, kTheme.title, std::to_string(values[i]).c_str(), room / 2 - w - U(8));
        }
        y = bottom;
    }
    if (!v.objective.empty() && y + U(80) <= bottom) {
        theme_panel(dl, ImVec2(column, y), ImVec2(right, y + U(80)));
        kit_text(dl, g_st.fonts.label, 17, column + U(22), y + U(24), kTheme.accent, ui::L("Objective"), inner);
        kit_text(dl, g_st.fonts.text, 21, column + U(22), y + U(54), kTheme.ink, v.objective.c_str(), inner);
        y += U(94);
    }
    if (y + U(80) <= bottom) {
        theme_panel(dl, ImVec2(column, y), ImVec2(right, y + U(80)));
        const uint32_t points[2] = {v.prestige, v.friendship};
        for (int i = 0; i < 2; i++) {
            const float x = column + U(22) + inner * 0.5f * float(i);
            kit_text(dl, g_st.fonts.label, 17, x, y + U(24), kTheme.accent, v.points[i].c_str(), inner * 0.5f - U(10));
            kit_text(dl, g_st.fonts.heavy, 26, x, y + U(54), kTheme.ink, std::to_string(points[i]).c_str(), inner * 0.5f - U(10));
        }
    }
    f.right = right;
    f.action(C_B, ui::L("Back"), menu_area({}), true);
    if (!v.team.shown) f.action(C_A, ui::L("Open"), menu_area(v.cursor), true);
    menu_fade(dl, from, v.light);
    return f.end(0);
}

// On the right edge of `area`, whose end cuts it. Returns the part seen.
SDL_FRect draw_menu_button(ImDrawList *dl, const SDL_FRect &area, float light) {
    const int from = dl->VtxBuffer.Size;
    const float before = g_u;
    g_u *= 0.85f; // the key, as on the pages
    const ControlKey k = control_key(C_X);
    g_u = before;
    const float text = text_size(g_st.fonts.heavy, 20, ui::L("Menu")).x, keys = k ? k.width + U(12) : 0;
    const float right = area.x + area.w;
    const ImVec2 lo(right - text - keys - U(68), area.y + U(18)), hi(right + U(20), lo.y + U(48));
    const float cy = (lo.y + hi.y) / 2;
    dl->PushClipRect(ImVec2(area.x, area.y), ImVec2(right, area.y + area.h), true);
    theme_plate(dl, lo, hi, Plate::Normal);
    draw_icon(dl, "player", ImVec2(lo.x + U(28), cy), U(24), kTheme.title, kTheme.on_band, 0);
    kit_text(dl, g_st.fonts.heavy, 20, lo.x + U(50), cy, kTheme.title, ui::L("Menu"), text + 1);
    if (k) {
        g_u *= 0.85f;
        draw_control_key(dl, lo.x + U(50 / 0.85f) + text + U(12 / 0.85f), cy, k);
        g_u = before;
    }
    dl->PopClipRect();
    menu_fade(dl, from, light);
    return {lo.x, lo.y, right - lo.x, hi.y - lo.y};
}

} // namespace

SDL_FRect render_menu_button(SDL_Renderer *renderer, const SDL_FRect &area, float light) {
    if (!g_st.initialized || area.w <= 0 || area.h <= 0) return {};
    sync_accessibility();
    const float saved = g_u;
    g_u = std::max(std::min(area.h / 720, area.w / 960), std::min(0.65f, area.w / 480)) * std::clamp(g_ui_scale, 0.85f, 1.25f);
    ImGui_ImplSDLRenderer3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    const SDL_FRect at = draw_menu_button(ImGui::GetBackgroundDrawList(), area, light);
    ImGui::Render();
    ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
    g_u = saved;
    return at;
}

} // namespace frontend::pause_menu
