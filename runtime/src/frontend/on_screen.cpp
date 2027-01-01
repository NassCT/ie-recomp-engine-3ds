// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "on_screen.h"

#include <SDL3/SDL.h>

#if defined(_WIN32)
#include <windows.h>

#include <cstdint>
#include <vector>
#endif

namespace frontend {

const char *middle_on_screen(SDL_Window *window) {
    const char *seen = "unreadable";
#if defined(_WIN32)
    const HWND hwnd = static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
    RECT area{};
    POINT corner{0, 0};
    if (!hwnd || !IsWindowVisible(hwnd) || IsIconic(hwnd) || GetForegroundWindow() != hwnd) return seen; // another one may cover it
    if (!GetClientRect(hwnd, &area) || area.right < 16 || area.bottom < 16 || !ClientToScreen(hwnd, &corner)) return seen;
    const int w = area.right, h = 8;
    const HDC screen = GetDC(nullptr);
    const HDC memory = screen ? CreateCompatibleDC(screen) : nullptr;
    const HBITMAP band = memory ? CreateCompatibleBitmap(screen, w, h) : nullptr;
    if (band) {
        const HGDIOBJ was = SelectObject(memory, band);
        const bool copied = BitBlt(memory, 0, 0, w, h, screen, corner.x, corner.y + area.bottom / 2 - h / 2, SRCCOPY) != 0;
        SelectObject(memory, was);
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof info.bmiHeader;
        info.bmiHeader.biWidth = w;
        info.bmiHeader.biHeight = -h;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        std::vector<uint32_t> pixels(size_t(w) * h);
        if (copied && GetDIBits(memory, band, 0, UINT(h), pixels.data(), &info, DIB_RGB_COLORS) == h) {
            seen = "black";
            for (const uint32_t p : pixels)
                if (p & 0xFFFFFF) {
                    seen = "drawn";
                    break;
                }
        }
        DeleteObject(band);
    }
    if (memory) DeleteDC(memory);
    if (screen) ReleaseDC(nullptr, screen);
#else
    (void)window;
#endif
    return seen;
}

} // namespace frontend
