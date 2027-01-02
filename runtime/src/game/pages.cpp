// The port's own pages, as the window sees them (pages.h).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "binder_page.h"
#include "blog_page.h"
#include "bonus_page.h"
#include "capsule_page.h"
#include "cup_page.h"
#include "pages.h"

#include "equipment_page.h"
#include "field_menu.h"
#include "game_settings.h"
#include "formation_page.h"
#include "help_page.h"
#include "index_page.h"
#include "friendly_page.h"
#include "name_page.h"
#include "items_page.h"
#include "join_page.h"
#include "lineup_page.h"
#include "map_page.h"
#include "native_page.h"
#include "records_page.h"
#include "relations_page.h"
#include "save_page.h"
#include "shirts_page.h"
#include "shop_page.h"
#include "team_page.h"
#include "techniques_page.h"
#include "tournament_page.h"
#include "train_page.h"
#include "transfer_page.h"

namespace game::pages {

void install() {
    team_page::install();
    items_page::install();
    equipment_page::install();
    formation_page::install();
    techniques_page::install();
    save_page::install();
    shop_page::install();
    binder_page::install();
    index_page::install();
    blog_page::install();
    records_page::install();
    help_page::install();
    shirts_page::install();
    relations_page::install();
    tournament_page::install();
    train_page::install();
    capsule_page::install();
    cup_page::install();
    transfer_page::install();
    lineup_page::install();
    join_page::install();
    friendly_page::install();
    name_page::install();
    map_page::install();
    bonus_page::install();
    field_menu::install();
    game_settings::install();
}

void set_on(bool value, int look, bool touch) {
    native::set_on(value, look);
    field_menu::set_on(touch);
}
void state_loaded() { field_menu::state_loaded(), game_settings::state_loaded(); } // the pages see it by themselves
bool settings_asked() { return field_menu::settings_asked(); }
bool dark() { return field_menu::dark(); }
float menu_button() { return field_menu::bag(); }

bool shown(View &out) {
    out.kind = team_page::shown(out.team)             ? Kind::Team
               : items_page::shown(out.items)         ? Kind::Items
               : equipment_page::shown(out.equipment) ? Kind::Equipment
               : formation_page::shown(out.formation) ? Kind::Formation
               : techniques_page::shown(out.techniques) ? Kind::Techniques
               : save_page::shown(out.save)           ? Kind::Save
               : shop_page::shown(out.shop)           ? Kind::Shop
               : binder_page::shown(out.binder)        ? Kind::Binder
               : index_page::shown(out.index)          ? Kind::Index
               : blog_page::shown(out.blog)            ? Kind::Blog
               : records_page::shown(out.records)      ? Kind::Records
               : help_page::shown(out.help)            ? Kind::Help
               : shirts_page::shown(out.shirts)        ? Kind::Shirts
               : relations_page::shown(out.relations)  ? Kind::Relations
               : tournament_page::shown(out.tournament) ? Kind::Tournament
               : train_page::shown(out.train)          ? Kind::Train
               : capsule_page::shown(out.capsule)      ? Kind::Capsule
               : cup_page::shown(out.cup)              ? Kind::Cup
               : transfer_page::shown(out.transfer)    ? Kind::Transfer
               : lineup_page::shown(out.lineup)        ? Kind::Lineup
               : join_page::shown(out.join)            ? Kind::Join
               : friendly_page::shown(out.friendly)    ? Kind::Friendly
               : name_page::shown(out.name)            ? Kind::Name
               : map_page::shown(out.map)              ? Kind::Map
               : bonus_page::shown(out.bonus)          ? Kind::Bonus
               : field_menu::shown(out.menu)          ? Kind::Menu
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
        case Kind::Techniques: return techniques_page::press(area);
        case Kind::Save: return save_page::press(area);
        case Kind::Shop: return shop_page::press(area);
        case Kind::Binder: return binder_page::press(area);
        case Kind::Index: return index_page::press(area);
        case Kind::Blog: return blog_page::press(area);
        case Kind::Records: return records_page::press(area);
        case Kind::Help: return help_page::press(area);
        case Kind::Shirts: return shirts_page::press(area);
        case Kind::Relations: return relations_page::press(area);
        case Kind::Tournament: return tournament_page::press(area);
        case Kind::Train: return train_page::press(area);
        case Kind::Capsule: return capsule_page::press(area);
        case Kind::Cup: return cup_page::press(area);
        case Kind::Transfer: return transfer_page::press(area);
        case Kind::Lineup: return lineup_page::press(area);
        case Kind::Join: return join_page::press(area);
        case Kind::Friendly: return friendly_page::press(area);
        case Kind::Name: return name_page::press(area);
        case Kind::Map: return map_page::press(area);
        case Kind::Bonus: return bonus_page::press(area);
        case Kind::Menu: return field_menu::press(area);
        case Kind::None: return;
    }
}

} // namespace game::pages
