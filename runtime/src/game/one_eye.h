// The console's top screen has a picture for each eye, and the game draws both of everything, whatever the 3D slider
// says. Nothing of this port shows the right one: the game is made to leave it out, which is nearly half of its drawing.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

namespace game::one_eye {

// once the game is loaded, before it starts
void install(); // IE3
void install_go(); // IE GO

} // namespace game::one_eye
