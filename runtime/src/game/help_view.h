// The game's help ("System" of the field's menu, "Help") as one page of the window (docs/NATIVE-PAGES.md): the subjects of
// its two tabs, and the one chosen beside them, a picture of the game. The same page as in the DS games' engine;
// help_page.cpp has the game's side, help_rules.h what the buttons do.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>

#include "team_view.h"

namespace game {

constexpr int kHelpTabs = 2, kHelpSubjects = 15;

enum HelpArea : int {
    kHelpBack = 1, kHelpNext, kHelpBefore,
    kHelpWheelUp = 0x0B, kHelpWheelDown = 0x0C,
    kHelpTab = 0x10, kHelpSubject = 0x20,
};

struct HelpView {
    bool ready = false;
    float dark = 0;
    int tab = 0, subject = 0;                 // the one under the cursor
    int count = 0;                            // the subjects of the tab
    bool known[kHelpSubjects] = {};           // the story has explained it; the game shows "?" for the others
    const char* name[kHelpSubjects] = {};     // in English, to be translated
    int page = 0, pages = 0;                  // of the subject
    bool wheel = false;                       // this page is what each element beats: drawn, not shown
    uint32_t picture_id = 0;
    TeamPicture picture;                      // width x height, RGBA; none: not in this cartridge
    int width = 0, height = 0;
};

}  // namespace game
