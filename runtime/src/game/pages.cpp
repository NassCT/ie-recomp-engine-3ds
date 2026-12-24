// The port's own pages, as the window sees them (pages.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "pages.h"

#include <cstdlib>
#include <cstring>

#include "equipment_page.h"
#include "formation_page.h"
#include "items_page.h"
#include "native_page.h"
#include "team_page.h"

namespace game::pages {

void install() {
    if (const char *asked = std::getenv("NTR_NATIVE_SCREENS"); asked && !std::strcmp(asked, "0")) return;
    team_page::install();
    items_page::install();
    equipment_page::install();
    formation_page::install();
}

void set_on(bool value) { native::set_on(value); }
void state_loaded() { native::state_loaded(); }

bool shown(View &out) {
    out.kind = team_page::shown(out.team)             ? Kind::Team
               : items_page::shown(out.items)         ? Kind::Items
               : equipment_page::shown(out.equipment) ? Kind::Equipment
               : formation_page::shown(out.formation) ? Kind::Formation
                                                      : Kind::None;
    out.behind = out.kind == Kind::Items && items_page::behind();
    return out.kind != Kind::None;
}

void press(const View &view, int area) {
    switch (view.kind) {
        case Kind::Team: return team_page::press(area);
        case Kind::Items: return items_page::press(area);
        case Kind::Equipment: return equipment_page::press(area);
        case Kind::Formation: return formation_page::press(area);
        case Kind::None: return;
    }
}

} // namespace game::pages
