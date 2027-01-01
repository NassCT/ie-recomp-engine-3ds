#pragma once
// Whether the window's picture reaches the screen: what the program drew may be right and the window still black.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
struct SDL_Window;

namespace frontend {

// Looks at the middle of the window as the screen has it: "drawn" or "black"; "unreadable" where there is no such way
// (only Windows has one here) or the window is not shown. Only this word leaves: no picture is kept.
const char *middle_on_screen(SDL_Window *window);

} // namespace frontend
