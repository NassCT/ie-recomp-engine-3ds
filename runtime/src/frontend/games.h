#pragma once
// The games the IE Recomp 3DS engine recognizes (Inazuma Eleven 3 on Nintendo 3DS). Each
// recompiled game is its own executable or module (see CMakeLists.txt); a game can be played when
// the executable or module for one of its dumps is built.
#include <cstdint>
#include <cstring>
#include <string>

namespace frontend {

struct GameInfo {
    const char *id;       // short name: its title-screen image is titles/<id>.png in the data folder
    const char *title;    // as shown in the launcher
    const char *subtitle; // its versions; empty if just the one
    const char *note = ""; // a warning shown with it (empty: none)
};

inline constexpr GameInfo GAMES[] = {
    // Level-5's 3DS port of Inazuma Eleven 3, released in Europe
    {"ie3", "Inazuma Eleven 3", "Bomb Blast / Lightning Bolt / Team Ogre Attacks!"},
    // Experimental: recognized, prepared and started, not checked in play yet
    {"iego", "Inazuma Eleven GO", "Light / Shadow", "Experimental"},
};
inline constexpr int GAME_COUNT = int(sizeof GAMES / sizeof GAMES[0]);

// the region a dump was released for: what the console it runs on says about itself (see cfg)
enum class Region : uint8_t { JPN, USA, EUR, KOR };

// a dump the engine recognizes, by the program id in its header. Each region's release is its own
// code (laid out differently), so it has its own executable; versions released together in one
// region share one.
struct KnownDump {
    uint64_t program_id;
    const char *game;    // GameInfo::id
    const char *version; // empty if the game has just the one
    const char *binary;  // the executable with its recompiled code
    Region region = Region::EUR;
};

inline constexpr KnownDump KNOWN_DUMPS[] = {
    // Inazuma Eleven 3 (Europe): English/French/German cartridges (CTR-P-AXBP, AXSP, AXGP) and
    // English/Spanish/Italian cartridges (CTR-P-AXBZ, AXSZ, AXGZ).
    {0x00040000000F7B00, "ie3", "Bomb Blast", "ie3_eur", Region::EUR},
    {0x00040000000F7C00, "ie3", "Bomb Blast", "ie3_eur", Region::EUR},
    {0x00040000000F7D00, "ie3", "Lightning Bolt", "ie3_eur", Region::EUR},
    {0x00040000000F7E00, "ie3", "Lightning Bolt", "ie3_eur", Region::EUR},
    {0x00040000000F7F00, "ie3", "Team Ogre Attacks!", "ie3_eur", Region::EUR},
    {0x00040000000F8000, "ie3", "Team Ogre Attacks!", "ie3_eur", Region::EUR},
    // Inazuma Eleven GO (Europe): English/French/German/Italian/Spanish (CTR-P-AE4P, AEDP)
    {0x0004000000112F00, "iego", "Light", "iego_eur", Region::EUR},
    {0x0004000000113000, "iego", "Shadow", "iego_eur", Region::EUR},
};

inline const char *region_name(Region r) {
    switch (r) {
    case Region::JPN: return "Japan";
    case Region::EUR: return "Europe";
    case Region::KOR: return "Korea";
    default: return "USA";
    }
}

// whether its labels name its region: for a game released in more than one, every region but the USA
inline bool region_noted(const KnownDump &d) {
    for (const KnownDump &o : KNOWN_DUMPS)
        if (std::strcmp(o.game, d.game) == 0 && o.region != d.region) return d.region != Region::USA;
    return false;
}

// "Team Ogre Attacks!", "Team Ogre Attacks! (Europe)", "Europe" (a game with one version), or ""
inline std::string version_label(const KnownDump &d) {
    std::string v = d.version;
    if (!region_noted(d)) return v;
    return v.empty() ? region_name(d.region) : v + " (" + region_name(d.region) + ")";
}

inline const KnownDump *find_dump(uint64_t program_id) {
    for (const KnownDump &d : KNOWN_DUMPS)
        if (d.program_id == program_id) return &d;
    return nullptr;
}

inline const GameInfo *find_game(const char *id) {
    for (const GameInfo &g : GAMES)
        if (std::strcmp(g.id, id) == 0) return &g;
    return nullptr;
}

// File stem used by the IE Recomp launcher (ie3ogre.ini, ie3ogre-esit.ini, ie3bomb.ini,
// ie3bomb-esit.ini, ie3spark.ini, ie3spark-esit.ini, saves/<stem>/).
// Inazuma Eleven GO: iegolight, iegoshadow. Returns nullptr for other dumps.
inline const char *ie_stem(uint64_t program_id) {
    switch (program_id) {
    case 0x00040000000F7F00ull: return "ie3ogre";
    case 0x00040000000F8000ull: return "ie3ogre-esit";
    case 0x00040000000F7B00ull: return "ie3bomb";
    case 0x00040000000F7C00ull: return "ie3bomb-esit";
    case 0x00040000000F7D00ull: return "ie3spark";
    case 0x00040000000F7E00ull: return "ie3spark-esit";
    case 0x0004000000112F00ull: return "iegolight";
    case 0x0004000000113000ull: return "iegoshadow";
    default: return nullptr;
    }
}

// Canonical Recomp Achievements tile slug shared across regional cartridge variants
// (e.g. AXGP and AXGZ both report "ie3ogre" -> "ie-recomp--ie3ogre").
// Returns nullptr for unrecognized dumps.
inline const char *ie_recomp_tile_slug(uint64_t program_id) {
    switch (program_id) {
    case 0x00040000000F7F00ull: // AXGP (Team Ogre Attacks! EN/FR/DE)
    case 0x00040000000F8000ull: // AXGZ (Team Ogre Attacks! EN/ES/IT)
        return "ie3ogre";
    case 0x00040000000F7B00ull: // AXBP (Bomb Blast EN/FR/DE)
    case 0x00040000000F7C00ull: // AXBZ (Bomb Blast EN/ES/IT)
        return "ie3bomb";
    case 0x00040000000F7D00ull: // AXSP (Lightning Bolt EN/FR/DE)
    case 0x00040000000F7E00ull: // AXSZ (Lightning Bolt EN/ES/IT)
        return "ie3spark";
    default:
        return nullptr;
    }
}

// Window title for a recognized dump.
inline std::string window_title(const KnownDump *d) {
    if (!d) return "Inazuma Eleven 3";
    const GameInfo *g = find_game(d->game);
    std::string base = g ? g->title : d->game;
    if (d->version && *d->version) return base + " - " + d->version;
    return base;
}

} // namespace frontend
