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
//     music/<stream>.wav        a WAV in place of the game's SAD streams of that name (audio/sad.h)
//   mods/<mod>/                 launcher mod layout when selected via [mods] enabled / NTR_MODS / --mods
//   mods/<program id>/romfs/    whole RomFS files for one version, applied last
// Later mods win where two change the same file.
//
// A mod may also have options, as on the DS engine (docs/MODS.md, "Mod options"): a settings.json
// beside its mod.ini lists them, the pause menu's Mods page shows them, and the player's choices go
// to the game's settings file under [mod_settings], "<mod name> / <option id> = <choice id>". On the
// 3DS engine a choice picks files: options/<option id>/<choice id>/ in the mod has the same layout
// as the mod (include/, romfs/, loose/, textures/, hd/textures/) and is applied right after the
// mod's own files, so it wins over them.
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

class Dump;

namespace frontend {
struct IniFile;
}

namespace mods {

struct Discovery {
    std::vector<std::filesystem::path> enabled_mods;
    std::vector<std::filesystem::path> layers; // each enabled mod, then its chosen options' folders
    std::vector<std::filesystem::path> texture_folders;
};

// the folder of a game's installed mods
std::filesystem::path game_folder(const std::string &game);

// Optional CLI override (--mods <comma-separated list>): overrides NTR_MODS and [mods] enabled.
void set_enabled_override(const std::string &list);
void clear_enabled_override();
const std::optional<std::string> &enabled_override();

// Discovers enabled mod folders, the folders of their chosen options (from [mod_settings] in
// ini_path) and the texture folders of both (textures/ and hd/textures/).
// Precedence: override_list (if engaged) > [mods] enabled in ini_path (if present) >
// legacy data_dir/mods/<game>/ scan (every subfolder without a "disabled" file, sorted).
Discovery discover(const std::filesystem::path &data_dir, const std::string &game,
                   const std::filesystem::path &ini_path = {},
                   const std::optional<std::string> &override_list = std::nullopt);

void apply(Dump &dump, const std::string &game, uint64_t program_id);

// What apply() put over the game: the folders in order, and their files' names, sizes and dates. Two starts
// with the same text play the same game.
// Listed by apply() when the resume is wanted (resume_file.h), else the first time it is asked for.
const std::string &applied_print();

// the enabled mods' texture folders (textures/ and hd/textures/), in the order mods apply (set by apply),
// and the game's id
const std::vector<std::filesystem::path> &texture_folders();
const std::string &game();

// --- mod options (settings.json) ---

// A label or hint: one text for every language, or one per language code ("en", "fr", "de", "it",
// "es", "ja").
struct Text {
    std::map<std::string, std::string> by_language; // "" : the text for every language
    // the text in `language`, else English, else the one for every language, else any
    const std::string &get(const std::string &language) const;
};

struct Option {
    struct Choice {
        std::string id;
        Text label;
    };
    std::string id;
    Text label, hint;
    std::vector<Choice> choices;
    std::string fallback; // "default" in the JSON (the first choice when missing or unknown)
};

// One mod as the Mods page shows it.
struct ModInfo {
    std::filesystem::path folder;
    std::string name; // [mod] name in mod.ini (the folder's name without one): the key prefix in [mod_settings]
    std::string version, description;
    std::vector<Option> options;
    std::string problem; // why settings.json was ignored ("" : fine or absent)
};

constexpr const char *kOptionsFile = "settings.json";
constexpr const char *kOptionsSection = "mod_settings";

// Parses a settings.json. False, with the reason, when it can't be used.
bool parse_options(const std::string &text, std::vector<Option> &out, std::string &error);
// Reads a mod folder's mod.ini ([mod] name, version, description) and settings.json.
ModInfo read_mod(const std::filesystem::path &folder);
// The player's choice for an option (the stored one if it is a choice of the option, else the
// option's default), and storing a new one.
std::string option_choice(const frontend::IniFile &ini, const std::string &mod, const Option &option);
void set_option_choice(frontend::IniFile &ini, const std::string &mod, const std::string &option,
                       const std::string &choice);
// The folders of a mod's chosen options that exist (options/<option id>/<choice id>/), in the
// order of settings.json.
std::vector<std::filesystem::path> chosen_option_folders(const ModInfo &mod, const frontend::IniFile &ini);
// The mods in use (set by apply), with their options.
const std::vector<ModInfo> &in_use();

// Puts back to a stage it has every technique that a mod's `unitstat.dat` starts at V2, V3, L2... while the technique
// (`command.dat`) does not evolve that far: the game stops on one (the launcher's randomizer made some until
// December 2026). How many were.
int fit_technique_stages(std::vector<uint8_t> &stats, const std::vector<uint8_t> &commands);

// The size of a row in one of the game's tables that two mods can share (players, techniques, teams, items...), by its
// path in the archives; 0: not one of them, and the later mod's file is the one used.
size_t table_row(const std::string &path);
// Puts the rows that `later` changes (from the cartridge's `game`) over `table`, what the mods before it made. False when
// they are not the same size: nothing is done.
bool add_rows(std::vector<uint8_t> &table, const std::vector<uint8_t> &game, const std::vector<uint8_t> &later, size_t row);

} // namespace mods
