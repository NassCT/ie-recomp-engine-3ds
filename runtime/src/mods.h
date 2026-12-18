#pragma once
// Mods, applied to the RomFS when a game starts (the dump itself is never changed). In the data
// folder:
//   mods/<game>/<mod>/          installed mods for a game ("ie3"), in name order; a mod is off while
//                               it has a file named "disabled". Each may have:
//     include/<path>            files inside the game's .fa archives ("data/res/...")
//     romfs/<path>              whole RomFS files (LayeredFS-style, as translations ship)
//     loose/<path>              game files without their full path (some mods ship "t131d20/x.cfg.bin"):
//                               each matched to the one archive path ending with it
//     textures/<hash>*.png      HD textures: a dumped texture (F10 while playing writes them to
//                               dump/textures/<game>/) redrawn at any size, under its dumped name
//     hd/textures/<hash>*.png   HD textures in the IE Recomp launcher's mod layout
//   mods/<mod>/                 launcher mod layout when selected via [mods] enabled / NTR_MODS / --mods
//   mods/<program id>/romfs/    whole RomFS files for one version, applied last
// Later mods win where two change the same file.
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

class Dump;

namespace mods {

struct Discovery {
    std::vector<std::filesystem::path> enabled_mods;
    std::vector<std::filesystem::path> texture_folders;
};

// the folder of a game's installed mods
std::filesystem::path game_folder(const std::string &game);

// Optional CLI override (--mods <comma-separated list>): overrides NTR_MODS and [mods] enabled.
void set_enabled_override(const std::string &list);
void clear_enabled_override();
const std::optional<std::string> &enabled_override();

// Discovers enabled mod folders and their texture folders (textures/ and hd/textures/).
// Precedence: override_list (if engaged) > [mods] enabled in ini_path (if present) >
// legacy data_dir/mods/<game>/ scan (every subfolder without a "disabled" file, sorted).
Discovery discover(const std::filesystem::path &data_dir, const std::string &game,
                   const std::filesystem::path &ini_path = {},
                   const std::optional<std::string> &override_list = std::nullopt);

void apply(Dump &dump, const std::string &game, uint64_t program_id);

// the enabled mods' texture folders (textures/ and hd/textures/), in the order mods apply (set by apply),
// and the game's id
const std::vector<std::filesystem::path> &texture_folders();
const std::string &game();

} // namespace mods
