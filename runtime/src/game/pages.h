// The port's own pages in the place of the game's screens (docs/NATIVE-PAGES.md), as the window sees them: which one is
// open and what it shows.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include "binder_view.h"
#include "blog_view.h"
#include "bonus_view.h"
#include "capsule_view.h"
#include "cup_view.h"
#include "equipment_view.h"
#include "field_menu_view.h"
#include "formation_view.h"
#include "help_view.h"
#include "index_view.h"
#include "friendly_view.h"
#include "name_view.h"
#include "items_view.h"
#include "join_view.h"
#include "lineup_view.h"
#include "map_view.h"
#include "records_view.h"
#include "relations_view.h"
#include "save_view.h"
#include "shirts_view.h"
#include "shop_view.h"
#include "team_view.h"
#include "techniques_view.h"
#include "tournament_view.h"
#include "train_view.h"
#include "transfer_view.h"

namespace game::pages {

enum class Kind { None, Team, Items, Equipment, Formation, Techniques, Save, Shop, Binder, Index, Blog, Records, Help, Shirts, Relations, Tournament, Cup, Train, Capsule, Transfer, Lineup, Join, Friendly, Name, Map, Bonus, Menu };

struct View {
    Kind kind = Kind::None;
    TeamView team;
    ItemsView items;
    EquipView equipment;
    FormationView formation;
    TechView techniques;
    SaveView save;
    ShopView shop;
    BinderView binder;
    IndexView index;
    BlogView blog;
    RecordsView records;
    HelpView help;
    ShirtsView shirts;
    RelationsView relations;
    TournamentView tournament;
    CupView cup;
    TrainView train;
    CapsuleView capsule;
    TransferView transfer;
    LineupView lineup;
    JoinView join;
    FriendlyView friendly;
    NameView name;
    MapView map;
    BonusView bonus;
    FieldMenuView menu;
    bool behind = false; // the game says something in front of it: the mouse and the keys are not the page's
    bool over_a_menu() const { return kind == Kind::Capsule || kind == Kind::Cup || kind == Kind::Transfer || kind == Kind::Lineup || kind == Kind::Join || kind == Kind::Map || kind == Kind::Bonus || kind == Kind::Menu; } // which still looks at the stylus
    bool talks() const { return kind == Kind::Transfer && transfer.step == TransferStep::Said; } // a click anywhere goes on, for the game
    bool typing() const { return (kind == Kind::Name && name.ready) || (kind == Kind::Team && team.mode == TeamMode::Typing) || (kind == Kind::Index && index.mode == IndexMode::Typing); }
};

// Before the game starts, when its cartridge is the one the addresses belong to.
void install();

// Whether they take the place of the game's screens.
// `look`: the menus' theme (native_page.h), for the pages drawn in it. `touch`: the window shows the touch screen.
void set_on(bool value, int look, bool touch);
// Another state of the game was loaded.
void state_loaded();

// From the window's thread. False: none is open.
bool shown(View &out);
// The mouse on one of the areas of the page in `view`, or a letter typed.
void press(const View &view, int area);
// The light of the button that takes the place of the field's bag; 0: there is none.
float menu_button();
// The game has faded its two screens to black.
bool dark();
// Once: the line of the settings was chosen in the field's menu; the pause menu has them (game_settings.h).
bool settings_asked();

} // namespace game::pages
