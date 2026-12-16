#pragma once
// The few things that differ per OS.
#include <cstdint>
#include <filesystem>

namespace platform {
// per-user folder for saves and settings (created on first use):
// overridden by --data-dir / NTR_DATA_DIR when launched from IE Recomp,
// otherwise Linux $XDG_DATA_HOME/yw2-recomp or ~/.local/share/yw2-recomp,
// macOS ~/Library/Application Support/yw2-recomp, Windows %APPDATA%\yw2-recomp
std::filesystem::path data_dir();
// screenshots folder: --shots-dir / NTR_SHOTS_DIR, otherwise data_dir()/captures
std::filesystem::path shots_dir();
// explicit settings file (--config / NTR_CONFIG); empty when using the default
std::filesystem::path config_path();
// explicit folder holding compiled game modules (--module-dir / IE3_MODULE_DIR); empty by default
std::filesystem::path module_dir();
// true when launched under the IE Recomp launcher's layout (--data-dir, --config, NTR_DATA_DIR, NTR_CONFIG)
bool ie_recomp_mode();
// explicit CLI overrides (empty if not passed on the command line)
std::filesystem::path data_dir_override();
std::filesystem::path shots_dir_override();
// overrides called from main() before any path is queried
void set_data_dir(const std::filesystem::path &dir);
void set_shots_dir(const std::filesystem::path &dir);
void set_config_path(const std::filesystem::path &path);
void set_module_dir(const std::filesystem::path &dir);
// a game's own data (its save, secure values) in the data folder: saves/<stem> in IE Recomp mode,
// games/<program id> otherwise
std::filesystem::path game_dir(uint64_t program_id);
// where the games' own state lives (saves under games/, extdata, the SD card, StreetPass): the data
// folder, or YW2_STATE_DIR (a title capture's throwaway folder, so it never touches real saves)
std::filesystem::path state_dir();
// which of the Clockwork processes running at once this is (0 for the first): a lock held for the
// process's life. Two windows on one PC playing together are told apart by it
int instance_slot();
// this console's unique id (config blocks 0x00090000-2, and what identities derive from), in the
// format a 3DS uses: a 16-bit random number at bit 48 and the 35-bit local friend code seed below.
// Made once and kept in the data folder; another window running at the same time gets its own
// (games ignore a player whose console is their own)
uint64_t console_id();
} // namespace platform
