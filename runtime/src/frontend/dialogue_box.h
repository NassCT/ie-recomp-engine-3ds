// The story's dialogue box drawn by the port (game/dialogue_view.h, docs/DIALOGUE-BOX.md), in the colours of theme.h.
// Included by pause_menu.cpp only.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT

namespace frontend::pause_menu {
namespace {

using game::dialogue_view::Letter;
using game::dialogue_view::Picture;

// The game's picture four times larger with straight outlines: the EPX rule twice (a pixel's corner takes the colour
// of the two pixels it touches when they are the same). What is not drawn then takes the colour of its neighbours, so
// that a smooth enlargement has no dark edge.
Picture enlarged(const Picture &in) {
    const auto twice = [](const Picture &p) {
        Picture out{p.id, p.w * 2, p.h * 2, std::vector<uint8_t>(p.rgba.size() * 4)};
        const auto at = [&](int x, int y) {
            uint32_t v;
            std::memcpy(&v, &p.rgba[(size_t(std::clamp(y, 0, p.h - 1)) * size_t(p.w) + size_t(std::clamp(x, 0, p.w - 1))) * 4], 4);
            return v;
        };
        for (int y = 0; y < p.h; y++) {
            for (int x = 0; x < p.w; x++) {
                const uint32_t c = at(x, y), up = at(x, y - 1), down = at(x, y + 1), left = at(x - 1, y), right = at(x + 1, y);
                const bool flat = left == right || up == down;
                const uint32_t four[4] = {!flat && left == up ? up : c, !flat && up == right ? right : c,
                                          !flat && left == down ? left : c, !flat && down == right ? right : c};
                for (int k = 0; k < 4; k++)
                    std::memcpy(&out.rgba[(size_t(y * 2 + k / 2) * size_t(out.w) + size_t(x * 2 + k % 2)) * 4], &four[k], 4);
            }
        }
        return out;
    };
    Picture out = twice(twice(in));
    const std::vector<uint8_t> before = out.rgba;
    for (int y = 0; y < out.h; y++) {
        for (int x = 0; x < out.w; x++) {
            uint8_t *to = &out.rgba[(size_t(y) * size_t(out.w) + size_t(x)) * 4];
            if (to[3]) continue;
            int sum[3] = {}, n = 0;
            for (int dy = -1; dy <= 1; dy++) {
                for (int dx = -1; dx <= 1; dx++) {
                    if (x + dx < 0 || y + dy < 0 || x + dx >= out.w || y + dy >= out.h) continue;
                    const uint8_t *from = &before[(size_t(y + dy) * size_t(out.w) + size_t(x + dx)) * 4];
                    if (!from[3]) continue;
                    for (int c = 0; c < 3; c++) sum[c] += from[c];
                    n++;
                }
            }
            for (int c = 0; n && c < 3; c++) to[c] = uint8_t(sum[c] / n);
        }
    }
    return out;
}

std::map<uint64_t, SDL_Texture *> g_dialogue_faces; // by picture

void forget_dialogue_faces() {
    for (const auto &[id, texture] : g_dialogue_faces)
        if (texture) SDL_DestroyTexture(texture);
    g_dialogue_faces.clear();
}

SDL_Texture *dialogue_face(SDL_Renderer *renderer, const Picture &p) {
    if (p.w <= 0 || p.h <= 0) return nullptr;
    if (const auto it = g_dialogue_faces.find(p.id); it != g_dialogue_faces.end()) return it->second;
    if (g_dialogue_faces.size() >= 64) forget_dialogue_faces(); // before this frame's is asked for
    const Picture large = enlarged(p);
    SDL_Texture *t = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, large.w, large.h);
    if (!t) return nullptr;
    SDL_UpdateTexture(t, nullptr, large.rgba.data(), large.w * 4);
    SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(t, SDL_SCALEMODE_LINEAR);
    g_dialogue_faces[p.id] = t;
    return t;
}

// The width of a row, and its letters up to `shown` when there is a list to draw them in.
float dialogue_row(ImDrawList *dl, const std::vector<Letter> &row, float px, ImVec2 at, int shown) {
    ImFont *font = g_st.fonts.bold;
    float x = at.x;
    int k = 0;
    for (const Letter &l : row) {
        const char *text = l.text.c_str();
        if (dl && k++ < shown && l.text != " ") dl->AddText(font, px, ImVec2(x, at.y), rgba(l.rgb >> 16 & 255, l.rgb >> 8 & 255, l.rgb & 255), text);
        x += font->CalcTextSizeA(px, FLT_MAX, 0, text).x;
    }
    return x - at.x;
}

// The key of the box, with a bolt where the game has its arrow: dim while the letters come, it lights up and blinks in
// the game's own time once a button goes on.
void dialogue_badge(ImDrawList *dl, ImVec2 c, float side, bool lit, float beat) {
    constexpr float kBolt[][2] = {{10.4f, 1.5f}, {17.4f, 1.5f}, {13.6f, 9.4f}, {19.6f, 9.4f}, {7.6f, 22.5f}, {10.6f, 13.4f}, {5, 13.4f}};
    const float light = lit ? 0.25f + 0.75f * beat : 0, half = side / 2;
    const ImVec2 lo(c.x - half, c.y - half), hi(c.x + half, c.y + half);
    if (lit) {
        const float reach = U(5) * light;
        dl->AddRect(ImVec2(lo.x - reach, lo.y - reach), ImVec2(hi.x + reach, hi.y + reach), faded(kTheme.action_top, 0.5f * light),
                    U(kTheme.round_button) + reach, 0, U(2.5f));
    }
    const auto shade = [&](ImU32 on) { return lit ? mix(mix(kTheme.plate_bottom, on, 0.55f), on, light) : kTheme.plate_top; };
    dl->AddRectFilled(ImVec2(lo.x, lo.y + U(3)), ImVec2(hi.x, hi.y + U(3)), lit ? shade(kTheme.action_side) : kTheme.off, U(kTheme.round_button));
    theme_box(dl, lo, hi, kTheme.round_button, shade(kTheme.action_top), lit ? shade(kTheme.action_bottom) : kTheme.plate_bottom,
              lit ? 0 : kTheme.edge, 1);
    ImVec2 bolt[IM_ARRAYSIZE(kBolt)];
    const float k = side * 0.66f / 24;
    for (int i = 0; i < IM_ARRAYSIZE(kBolt); i++) bolt[i] = ImVec2(c.x + (kBolt[i][0] - 12) * k, c.y + (kBolt[i][1] - 12) * k);
    dl->AddConcavePolyFilled(bolt, IM_ARRAYSIZE(kBolt), lit ? kTheme.on_ink : kTheme.off_ink);
}

// A text on one line in the middle of `cy`, smaller when it is wider than `room`.
void line_in(ImDrawList *dl, ImFont *font, float css, float x, float cy, ImU32 col, const char *text, float room) {
    float px = text_px(font, css);
    ImVec2 size = font->CalcTextSizeA(px, FLT_MAX, 0, text);
    if (size.x > room && size.x > 0) px *= room / size.x, size.y *= room / size.x;
    dl->AddText(font, px, ImVec2(x, cy - size.y / 2), col, text);
}

void draw_dialogue(ImDrawList *dl, SDL_Renderer *renderer, const game::dialogue_view::View &view, const SDL_FRect &area,
                   std::vector<SDL_FRect> &answers) {
    const float X = area.x, Y = area.y, W = area.w, H = area.h;
    dl->PushClipRect(ImVec2(X, Y), ImVec2(X + W, Y + H));

    // The same proportions from 4:3 to 21:9: never wider than what is easily read.
    const float width = std::min(W - U(48), U(1040)), height = U(190);
    const ImVec2 lo(std::floor(X + (W - width) / 2), std::floor(Y + H - height - U(26))), hi(lo.x + width, lo.y + height);
    theme_panel(dl, lo, hi, kTheme.round_dialogue);

    float left = lo.x + U(34);
    if (SDL_Texture *face = dialogue_face(renderer, view.face)) { // taller than the box, standing on its edge
        const float fh = U(212), fw = fh * float(view.face.w) / float(view.face.h);
        const ImVec2 a(lo.x + U(20), hi.y - fh - U(1));
        // Behind the face, a block of the action's colour cut at a slant.
        const float end = a.x + fw + U(24), in = U(1), r = U(kTheme.round_dialogue);
        const int first = dl->VtxBuffer.Size;
        dl->PathArcTo(ImVec2(lo.x + r, lo.y + r), r - in, IM_PI, 1.5f * IM_PI, 8);
        dl->PathLineTo(ImVec2(end, lo.y + in));
        dl->PathLineTo(ImVec2(end - U(34), hi.y - in));
        dl->PathArcTo(ImVec2(lo.x + r, hi.y - r), r - in, 0.5f * IM_PI, IM_PI, 8);
        dl->PathFillConvex(kTheme.face_top);
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, first, dl->VtxBuffer.Size, lo, ImVec2(lo.x, hi.y), kTheme.face_top, kTheme.face_bottom);
        const float slid = (1 - view.face_in) * (a.x + fw - lo.x);
        dl->PushClipRect(ImVec2(lo.x + in, Y), ImVec2(X + W, Y + H), true);
        dl->AddImage(ImTextureRef(face), ImVec2(a.x - slid, a.y), ImVec2(a.x + fw - slid, a.y + fh));
        dl->PopClipRect();
        left = a.x + fw + U(34);
    }
    if (!view.name.empty()) {
        const float w = std::min(text_size(g_st.fonts.heavy, 21, view.name.c_str()).x + U(40), width * 0.5f);
        const ImVec2 a(left - U(6), lo.y - U(19)), b(a.x + w, lo.y + U(17));
        const ImVec2 tab[4] = {a, ImVec2(b.x + U(kTheme.tab_lean), a.y), ImVec2(b.x, b.y), ImVec2(a.x, b.y)};
        dl->AddConvexPolyFilled(tab, 4, kTheme.accent);
        line_in(dl, g_st.fonts.heavy, 21, a.x + U(18), (a.y + b.y) / 2, kTheme.on_ink, view.name.c_str(), w - U(36));
    }

    // The rows of the game, as large as they fit beside the badge and its button: the size does not depend on the
    // letters shown so far.
    const float room = hi.x - U(96) - left, rows_h = height - U(48);
    float px = text_px(g_st.fonts.bold, 38);
    for (const auto &row : view.rows)
        if (const float w = dialogue_row(nullptr, row, px, {}, 0); w > room) px *= room / w;
    const float n = float(std::max<size_t>(view.rows.size(), 1)), step = std::min(px * 1.12f, rows_h / n);
    float y = lo.y + U(28) + std::max(0.0f, (rows_h - step * std::max(n, 3.0f)) / 2);
    int before = 0;
    for (const auto &row : view.rows) {
        dialogue_row(dl, row, px, ImVec2(left, std::floor(y)), view.shown - before);
        before += int(row.size());
        y += step;
    }

    // The badge, and above it the button that goes on once everything is read.
    const ControlKey key = control_key(C_A);
    const ImVec2 badge(hi.x - U(45), hi.y - U(43));
    dialogue_badge(dl, badge, U(50), view.waiting, view.beat);
    if (view.waiting && key) draw_control_key(dl, badge.x - key.width / 2, lo.y + U(96), key);

    if (!view.answers.empty()) { // a plate for each answer, the chosen one a little wider
        const float item = U(58), gap = U(8), count = float(view.answers.size());
        float w = U(300);
        for (const auto &a : view.answers) w = std::max(w, text_size(g_st.fonts.heavy, 22, a.text.c_str()).x + U(96));
        w = std::min(w, width);
        const ImVec2 a(hi.x - w, lo.y - (item + gap) * count + gap - U(26));
        for (int i = 0; i < int(view.answers.size()); i++) {
            const bool chosen = i == view.chosen;
            const ImVec2 p(a.x - (chosen ? U(26) : 0), a.y + (item + gap) * float(i)), q(hi.x, p.y + item);
            theme_plate(dl, p, q, chosen ? Plate::Chosen : Plate::Normal);
            float x = p.x + U(20);
            if (chosen && key) {
                draw_control_key(dl, x, (p.y + q.y) / 2, key);
                x += key.width + U(14);
            }
            line_in(dl, g_st.fonts.heavy, 22, x, (p.y + q.y) / 2, chosen ? kTheme.on_ink : kTheme.title, view.answers[size_t(i)].text.c_str(),
                    q.x - x - U(14));
            answers.push_back({p.x, p.y, q.x - p.x, q.y - p.y});
        }
    }
    dl->PopClipRect();
}

} // namespace

void render_dialogue(SDL_Window *window, SDL_Renderer *renderer, const game::dialogue_view::View &view, const SDL_FRect &area,
                     std::vector<SDL_FRect> &answers) {
    if (!g_st.initialized || area.w <= 0 || area.h <= 0) return;
    int win_w = 1280, win_h = 720;
    SDL_GetWindowSize(window, &win_w, &win_h);
    sync_accessibility();
    const float saved = g_u;
    g_u = std::min(area.h / 720, area.w / 960) * std::clamp(g_ui_scale, 0.85f, 1.25f);

    ImGui_ImplSDLRenderer3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    draw_dialogue(ImGui::GetBackgroundDrawList(), renderer, view, area, answers);
    ImGui::Render();
    ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
    g_u = saved;
}

} // namespace frontend::pause_menu
