#include "mods.h"

#include "audio/sad.h"
#include "dump.h"
#include "frontend/ie_config.h"
#include "frontend/json_value.h"
#include "frontend/session.h"
#include "level5.h"
#include "log.h"
#include "platform.h"
#include "resume_file.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <vector>

namespace fs = std::filesystem;

namespace mods {

fs::path game_folder(const std::string &game) { return platform::data_dir() / "mods" / game; }

namespace {
std::vector<fs::path> textures;
std::string current_game;
std::optional<std::string> g_enabled_override;
std::vector<ModInfo> g_in_use;

// Option and choice ids end up in an INI key and a folder name.
bool usable_id(const std::string &id) {
    return !id.empty() && id != "." && id != ".." && id.find_first_of("/\\=[]\n\r:*?\"<>|") == std::string::npos;
}

Text read_text(const frontend::json::JVal *node) {
    Text t;
    if (!node) return t;
    if (node->is_string()) t.by_language[""] = node->s;
    else if (node->is_object())
        for (const auto &[lang, v] : node->obj)
            if (v.is_string()) t.by_language[frontend::to_lower_ascii(lang)] = v.s;
    return t;
}

std::string option_key(const std::string &mod, const std::string &option) { return mod + " / " + option; }

uint64_t fnv1a(uint64_t h, const void *data, size_t n) {
    for (size_t i = 0; i < n; i++) h = (h ^ static_cast<const uint8_t *>(data)[i]) * 0x100000001b3ull;
    return h;
}

std::vector<uint8_t> file_bytes(const fs::path &path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// music/<stream>.wav: each WAV is encoded once to a SAD (audio/sad.h) for every stream of the game
// named <stream> (one per language folder), cached under cache/music/ and keyed on the WAV (path,
// size, time) and the stream's header, then swapped in like a romfs/ file. The game plays it itself.
void apply_music(Dump &dump, const std::vector<fs::path> &layers) {
    std::error_code ec;
    std::map<std::string, fs::path> wavs; // stream name (lower case) -> WAV, later layers winning
    for (const fs::path &layer : layers)
        for (auto &e : fs::directory_iterator(layer / "music", ec)) {
            if (!e.is_regular_file(ec)) continue;
            const std::string ext = frontend::to_lower_ascii(e.path().extension().string());
            if (ext != ".wav") {
                LOG("mods: %s isn't a music/<stream>.wav file; skipped", e.path().string().c_str());
                continue;
            }
            wavs[frontend::to_lower_ascii(e.path().stem().string())] = e.path();
        }
    if (wavs.empty()) return;
    std::map<std::string, std::vector<std::string>> streams; // stream name (lower case) -> its paths
    for (const std::string &path : dump.romfs_paths()) {
        const std::string lower = frontend::to_lower_ascii(path);
        if (lower.size() < 4 || lower.compare(lower.size() - 4, 4, ".sad") != 0) continue;
        const size_t slash = lower.rfind('/');
        streams[lower.substr(slash == std::string::npos ? 0 : slash + 1, lower.size() - 4 - (slash == std::string::npos ? 0 : slash + 1))]
            .push_back(path);
    }
    const fs::path cache = platform::data_dir() / "cache" / "music";
    for (const auto &[name, wav] : wavs) {
        auto found = streams.find(name);
        if (found == streams.end()) {
            LOG("mods: %s isn't a stream of the game (its streams are the .SAD files of data_iz/sound/)",
                wav.string().c_str());
            continue;
        }
        std::optional<audio::Pcm> pcm; // read once, when a SAD is to be made
        int replaced = 0;
        for (const std::string &path : found->second) {
            auto file = dump.romfs_file(path);
            std::vector<uint8_t> header(audio::kSadHeader);
            if (!file || file->size < header.size() ||
                dump.read_romfs(file->offset, header.data(), header.size()) != header.size() || !audio::is_procyon_sad(header)) {
                LOG("mods: %s isn't a SAD stream this can replace; left as it is", path.c_str());
                continue;
            }
            const std::string where = wav.string();
            const uint64_t size = uint64_t(fs::file_size(wav, ec));
            const auto when = fs::last_write_time(wav, ec).time_since_epoch().count();
            uint64_t key = fnv1a(0xcbf29ce484222325ull, "sad1", 4);
            key = fnv1a(key, where.data(), where.size());
            key = fnv1a(key, &size, sizeof size);
            key = fnv1a(key, &when, sizeof when);
            key = fnv1a(key, header.data(), header.size());
            char name16[24];
            std::snprintf(name16, sizeof name16, "%016llx.SAD", (unsigned long long)key);
            const fs::path made = cache / name16;
            if (!fs::is_regular_file(made, ec)) {
                if (!pcm) {
                    std::ifstream in(wav, std::ios::binary);
                    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                    std::string error;
                    pcm = audio::read_wav(bytes, error);
                    if (!pcm) {
                        LOG("mods: %s: %s; skipped", where.c_str(), error.c_str());
                        break;
                    }
                }
                std::vector<uint8_t> sad = audio::make_sad(header, *pcm);
                fs::create_directories(cache, ec);
                const fs::path part = made.string() + ".part";
                {
                    std::ofstream out(part, std::ios::binary | std::ios::trunc);
                    out.write(reinterpret_cast<const char *>(sad.data()), std::streamsize(sad.size()));
                    if (!out) {
                        LOG("mods: can't write %s; %s skipped", part.string().c_str(), where.c_str());
                        continue;
                    }
                }
                fs::rename(part, made, ec);
                if (ec) {
                    LOG("mods: can't write %s; %s skipped", made.string().c_str(), where.c_str());
                    continue;
                }
                LOG("mods: %s made into %s (%.1f s of sound)", where.c_str(), made.filename().string().c_str(),
                    double(pcm->samples.size() / size_t(pcm->channels)) / double(pcm->rate));
            }
            std::vector<level5::Piece> pieces(1);
            pieces[0].size = uint64_t(fs::file_size(made, ec));
            pieces[0].file = made.string();
            if (!ec && dump.replace_romfs_file(path, std::move(pieces))) replaced++;
        }
        if (replaced)
            LOG("mods: %s plays in place of %s (%d stream%s)", wav.string().c_str(), found->second.front().c_str(), replaced,
                replaced == 1 ? "" : "s");
    }
}

bool read_text_file(const fs::path &path, std::string &out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

bool is_safe_mod_id(const std::string &name) {
    return !name.empty() && name[0] != '.' && name.find('/') == std::string::npos &&
           name.find('\\') == std::string::npos && name.find("..") == std::string::npos;
}
} // namespace

void set_enabled_override(const std::string &list) { g_enabled_override = list; }
void clear_enabled_override() { g_enabled_override.reset(); }
const std::optional<std::string> &enabled_override() { return g_enabled_override; }

const std::vector<fs::path> &texture_folders() { return textures; }
const std::string &game() { return current_game; }
const std::vector<ModInfo> &in_use() { return g_in_use; }

const std::string &Text::get(const std::string &language) const {
    static const std::string none;
    // read_text keeps the file's codes in lower case ("pt-BR")
    for (const std::string &want : {frontend::to_lower_ascii(language), std::string("en"), std::string()})
        if (auto it = by_language.find(want); it != by_language.end() && !it->second.empty()) return it->second;
    for (const auto &[lang, text] : by_language)
        if (!text.empty()) return text;
    return none;
}

bool parse_options(const std::string &text, std::vector<Option> &out, std::string &error) {
    out.clear();
    frontend::json::JVal root;
    if (!frontend::json::parse_json(text, root) || !root.is_object()) {
        error = "not valid JSON";
        return false;
    }
    const frontend::json::JVal *list = root.find("settings");
    if (!list || !list->is_array()) {
        error = "no \"settings\" list";
        return false;
    }
    for (const frontend::json::JVal &node : list->arr) {
        Option o;
        if (const auto *id = node.find("id")) o.id = id->as_string();
        o.label = read_text(node.find("label"));
        o.hint = read_text(node.find("hint"));
        if (const auto *def = node.find("default")) o.fallback = def->as_string();
        if (const auto *choices = node.find("options"); choices && choices->is_array())
            for (const frontend::json::JVal &c : choices->arr) {
                Option::Choice choice;
                if (const auto *id = c.find("id")) choice.id = id->as_string();
                choice.label = read_text(c.find("label"));
                if (!usable_id(choice.id)) {
                    error = (o.id.empty() ? std::string("an option") : o.id) + ": a choice without a usable id";
                    return false;
                }
                if (choice.label.by_language.empty()) choice.label.by_language[""] = choice.id;
                o.choices.push_back(std::move(choice));
            }
        if (!usable_id(o.id) || o.choices.empty()) {
            error = "an option without a usable id or without choices";
            return false;
        }
        if (o.label.by_language.empty()) o.label.by_language[""] = o.id;
        bool listed = false;
        for (const Option::Choice &c : o.choices) listed |= c.id == o.fallback;
        if (!listed) o.fallback = o.choices.front().id; // a missing or unknown default: the first choice
        out.push_back(std::move(o));
    }
    return true;
}

ModInfo read_mod(const fs::path &folder) {
    ModInfo m;
    m.folder = folder;
    m.name = folder.filename().string();
    frontend::IniFile ini;
    if (ini.load(folder / "mod.ini")) {
        if (std::string v = ini.get("mod", "name"); !v.empty()) m.name = v;
        m.version = ini.get("mod", "version");
        m.description = ini.get("mod", "description");
    }
    std::string text;
    if (read_text_file(folder / kOptionsFile, text) && !parse_options(text, m.options, m.problem)) {
        m.options.clear();
        LOG("mods: %s: %s: %s (options ignored)", m.name.c_str(), kOptionsFile, m.problem.c_str());
    }
    return m;
}

std::string option_choice(const frontend::IniFile &ini, const std::string &mod, const Option &option) {
    const std::string stored = ini.get(kOptionsSection, option_key(mod, option.id));
    for (const Option::Choice &c : option.choices)
        if (c.id == stored) return stored;
    return option.fallback;
}

void set_option_choice(frontend::IniFile &ini, const std::string &mod, const std::string &option,
                       const std::string &choice) {
    ini.set(kOptionsSection, option_key(mod, option), choice);
}

std::vector<fs::path> chosen_option_folders(const ModInfo &mod, const frontend::IniFile &ini) {
    std::vector<fs::path> out;
    std::error_code ec;
    for (const Option &o : mod.options) {
        fs::path dir = mod.folder / "options" / o.id / option_choice(ini, mod.name, o);
        if (fs::is_directory(dir, ec)) out.push_back(std::move(dir));
    }
    return out;
}

Discovery discover(const fs::path &data_dir, const std::string &game, const fs::path &ini_path,
                   const std::optional<std::string> &override_list) {
    Discovery out;
    std::error_code ec;

    bool has_filter = false;
    std::vector<std::string> filter_names;
    frontend::IniFile ini;
    if (!ini_path.empty()) ini.load(ini_path);
    if (override_list.has_value()) {
        has_filter = true;
        filter_names = frontend::parse_binding_list(*override_list);
    } else if (!ini_path.empty()) {
        if (ini.has("mods", "enabled")) {
            has_filter = true;
            filter_names = frontend::parse_binding_list(ini.get("mods", "enabled"));
        }
    }

    if (has_filter) {
        std::set<std::string> seen;
        for (const std::string &name : filter_names) {
            if (!is_safe_mod_id(name)) continue;
            if (!seen.insert(name).second) continue;
            fs::path cand;
            if (!game.empty() && fs::is_directory(data_dir / "mods" / game / name, ec)) {
                cand = data_dir / "mods" / game / name;
            } else if (fs::is_directory(data_dir / "mods" / name, ec)) {
                cand = data_dir / "mods" / name;
            }
            if (!cand.empty()) {
                out.enabled_mods.push_back(std::move(cand));
            } else {
                LOG("mods: skipped %s (folder unavailable)", name.c_str());
            }
        }
    } else if (!game.empty()) {
        const fs::path folder = data_dir / "mods" / game;
        if (fs::is_directory(folder, ec)) {
            for (auto &e : fs::directory_iterator(folder, ec))
                if (e.is_directory(ec) && !fs::exists(e.path() / "disabled", ec))
                    out.enabled_mods.push_back(e.path());
            std::sort(out.enabled_mods.begin(), out.enabled_mods.end());
        }
    }

    for (const fs::path &mod : out.enabled_mods) {
        out.layers.push_back(mod);
        for (fs::path &dir : chosen_option_folders(read_mod(mod), ini)) out.layers.push_back(std::move(dir));
    }
    for (const fs::path &layer : out.layers) {
        if (fs::is_directory(layer / "textures", ec)) out.texture_folders.push_back(layer / "textures");
        if (fs::is_directory(layer / "hd" / "textures", ec)) out.texture_folders.push_back(layer / "hd" / "textures");
    }
    return out;
}

int fit_technique_stages(std::vector<uint8_t> &stats, const std::vector<uint8_t> &commands) {
    // docs/IE3-DATA.md: where a record of unitstat.dat holds each technique's number and its first stage, hidden
    constexpr size_t kRecord = 72, kCommand = 36, kGroup = 0x14;
    constexpr size_t kAt[4][3] = {{49, 40, 46}, {51, 52, 48}, {57, 44, 56}, {59, 60, 58}};
    const auto shown = [](uint8_t b) { b ^= 0xAD; return uint8_t(b >> 2 | b << 6); };
    if (commands.empty() || commands.size() % kCommand || stats.size() % kRecord) return 0;
    int mended = 0;
    for (size_t rec = 0; rec < stats.size(); rec += kRecord)
        for (const auto &[low, high, stage] : kAt) {
            const size_t id = shown(stats[rec + low]) | size_t(shown(stats[rec + high])) << 8;
            const uint8_t group = (id + 1) * kCommand <= commands.size() ? commands[id * kCommand + kGroup] : uint8_t(0);
            const uint8_t most = group == 0 ? 0 : group < 100 ? 5 : 3; // none; L2 to L5; V2 and V3
            if (shown(stats[rec + stage]) <= most) continue;
            stats[rec + stage] = uint8_t(uint8_t(most << 2 | most >> 6) ^ 0xAD);
            mended++;
        }
    return mended;
}

size_t table_row(const std::string &path) {
    static const std::map<std::string, size_t> kRows = { // docs/IE3-DATA.md
        {"unitbase.dat", 104}, {"unitstat.dat", 72}, {"command.dat", 36}, {"command.STR", 32}, {"team.pkb", 352}, {"item.dat", 44},
        {"shop.dat", 70},      {"games.dat", 48},    {"gamerule.dat", 72}, {"fmt.pkb", 1568},   {"usearch.dat", 44}};
    const size_t slash = path.rfind('/');
    constexpr std::string_view kLogic = "/data_iz/logic";
    if (slash == std::string::npos || slash < kLogic.size() || path.compare(slash - kLogic.size(), kLogic.size(), kLogic) != 0) return 0;
    const auto it = kRows.find(path.substr(slash + 1));
    return it == kRows.end() ? 0 : it->second;
}

bool add_rows(std::vector<uint8_t> &table, const std::vector<uint8_t> &game, const std::vector<uint8_t> &later, size_t row) {
    if (!row || game.empty() || table.size() != game.size() || later.size() != game.size()) return false;
    for (size_t at = 0; at < game.size(); at += row) {
        const auto from = std::ptrdiff_t(at), end = std::ptrdiff_t(std::min(at + row, game.size()));
        if (!std::equal(game.begin() + from, game.begin() + end, later.begin() + from))
            std::copy(later.begin() + from, later.begin() + end, table.begin() + from);
    }
    return true;
}

namespace {
std::string applied;
std::vector<fs::path> applied_layers;

// A table made from the mods' files, kept in the cache under the name of what it holds; empty when it cannot be written.
fs::path cached_table(const std::vector<uint8_t> &bytes) {
    std::error_code ec;
    char name[40];
    std::snprintf(name, sizeof name, "%016llx.dat", (unsigned long long)fnv1a(0xcbf29ce484222325ull, bytes.data(), bytes.size()));
    const fs::path made = platform::data_dir() / "cache" / "mods" / name;
    if (file_bytes(made) == bytes) return made;
    fs::create_directories(made.parent_path(), ec);
    std::ofstream out(made, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char *>(bytes.data()), std::streamsize(bytes.size()));
    if (out.flush()) return made;
    LOG("mods: can't write %s", made.string().c_str());
    return {};
}
}
const std::string &applied_print() {
    if (!applied.empty()) return applied;
    std::error_code ec;
    for (const fs::path &layer : applied_layers) {
        std::vector<std::string> files;
        for (auto it = fs::recursive_directory_iterator(layer, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
            std::error_code one;
            if (!it->is_regular_file(one)) continue;
            const std::u8string name = it->path().generic_u8string();
            const uint64_t size = it->file_size(one);
            const auto date = it->last_write_time(one).time_since_epoch().count();
            files.push_back(std::string(name.begin(), name.end()) + "|" + std::to_string(size) + "|" + std::to_string(static_cast<long long>(date)) + "\n");
        }
        std::sort(files.begin(), files.end());
        applied += "[" + std::to_string(files.size()) + "]\n";
        for (const std::string &f : files) applied += f;
    }
    return applied;
}

void apply(Dump &dump, const std::string &game, uint64_t program_id) {
    std::error_code ec;
    fs::create_directories(platform::data_dir() / "mods", ec); // so it's there to find

    std::optional<std::string> effective_override = g_enabled_override;
    if (!effective_override.has_value()) {
        if (const char *env = std::getenv("NTR_MODS")) effective_override = std::string(env);
    }
    const fs::path ini_path = frontend::resolve_ie3_config_path(program_id, platform::config_path(),
                                                                platform::data_dir(), platform::ie_recomp_mode());
    Discovery disc = discover(platform::data_dir(), game, ini_path, effective_override);
    {
        std::string names; // the session's start line ("mods: none" until now)
        for (const fs::path &m : disc.enabled_mods) names += (names.empty() ? "" : ", ") + m.filename().string();
        session::info("mods", names.empty() ? "none" : names);
    }
    g_in_use.clear();
    for (const fs::path &m : disc.enabled_mods) g_in_use.push_back(read_mod(m));
    // each mod's files, then those of its chosen options (options/<id>/<choice>/), which win over them
    std::vector<fs::path> enabled = std::move(disc.layers);
    for (const fs::path &layer : enabled)
        if (layer.parent_path().parent_path().filename() == "options")
            LOG("mods: option files from %s", layer.string().c_str());
    current_game = game;
    textures = std::move(disc.texture_folders);

    char id[17];
    std::snprintf(id, sizeof id, "%016llx", (unsigned long long)program_id);
    fs::path own = platform::data_dir() / "mods" / id; // this version's own folder
    applied_layers = enabled;
    applied_layers.push_back(own);
    applied.clear();
    if (resume_file::wanted()) applied_print(); // as they are now; a large mod takes time to list: else once asked for
    // in a romfs/ folder, a file that isn't in the game's RomFS names one inside an archive (how mods
    // for the 3DS loading plugin are laid out)
    auto inside_archives = [&](const fs::path &mod) {
        std::vector<std::pair<std::string, fs::path>> out;
        for (auto &e : fs::recursive_directory_iterator(mod / "romfs", ec)) {
            if (!e.is_regular_file(ec)) continue;
            std::string rel = fs::relative(e.path(), mod / "romfs", ec).generic_string();
            if (!dump.romfs_file(rel)) out.push_back({rel, e.path()});
        }
        return out;
    };
    std::vector<fs::path> with_romfs = enabled;
    with_romfs.push_back(own); // last, so it wins

    // include/, loose/ and those: files inside archives, later mods winning
    std::map<std::string, std::pair<std::string, uint64_t>> inner; // archive path -> (host file, size)
    std::map<std::string, std::string> from;                       // archive path -> mod, for conflicts
    std::map<std::string, std::vector<std::pair<std::string, fs::path>>> tables; // the game's tables: each mod's file
    auto take = [&](const std::string &path, const fs::path &file, const fs::path &mod) {
        if (table_row(path)) { // within a mod, the file of a chosen option takes the place of the mod's own
            const fs::path options = mod.parent_path().parent_path();
            const std::string whose = (options.filename() == "options" ? options.parent_path() : mod).filename().string();
            auto &files = tables[path];
            if (files.empty() || files.back().first != whose) files.push_back({whose, file});
            else files.back().second = file;
        }
        else if (auto prev = from.find(path); prev != from.end() && prev->second != mod.filename().string())
            LOG("mods: %s and %s both change %s; using %s", prev->second.c_str(), mod.filename().string().c_str(),
                path.c_str(), mod.filename().string().c_str());
        inner[path] = {file.string(), uint64_t(fs::file_size(file, ec))};
        from[path] = mod.filename().string();
    };
    bool any_inner = false;
    for (const fs::path &mod : enabled)
        any_inner |= fs::is_directory(mod / "include", ec) || fs::is_directory(mod / "loose", ec);
    for (const fs::path &mod : with_romfs) any_inner |= !inside_archives(mod).empty();
    if (any_inner) {
        // the game's archives, and every path in them
        struct Archive {
            std::string path;
            Dump::RomfsFile file;
            level5::Arc0 arc;
        };
        std::vector<Archive> archives;
        for (const std::string &path : dump.romfs_paths()) {
            if (path.size() < 3 || path.compare(path.size() - 3, 3, ".fa") != 0) continue;
            auto file = dump.romfs_file(path);
            if (!file) continue;
            auto read = [&](uint64_t off, void *out, uint64_t n) {
                return off + n <= file->size && dump.read_romfs(file->offset + off, out, n) == n;
            };
            if (auto arc = level5::read_archive(read, file->size)) archives.push_back({path, *file, std::move(*arc)});
            else LOG("mods: %s isn't an archive IE Recomp can read", path.c_str());
        }
        std::map<std::string, std::vector<std::string>> by_name; // file name -> paths with it (each once)
        for (const Archive &a : archives)
            for (auto &[p, f] : a.arc.files) {
                auto &v = by_name[p.substr(p.rfind('/') + 1)];
                if (std::find(v.begin(), v.end(), p) == v.end()) v.push_back(p);
            }

        for (const fs::path &mod : enabled) {
            fs::path inc = mod / "include";
            for (auto &e : fs::recursive_directory_iterator(inc, ec))
                if (e.is_regular_file(ec)) take(fs::relative(e.path(), inc, ec).generic_string(), e.path(), mod);
            // loose/: game files without their full path; matched to the one archive path ending with
            // theirs (dropping leading folders the mod added, like its own name), or skipped
            fs::path loose = mod / "loose";
            for (auto &e : fs::recursive_directory_iterator(loose, ec)) {
                if (!e.is_regular_file(ec)) continue;
                std::string rel = fs::relative(e.path(), loose, ec).generic_string();
                auto named = by_name.find(e.path().filename().string());
                std::vector<std::string> match;
                for (std::string tail = rel; named != by_name.end() && match.empty();) {
                    for (const std::string &p : named->second)
                        if (p == tail || (p.size() > tail.size() && p.compare(p.size() - tail.size(), tail.size(), tail) == 0 &&
                                          p[p.size() - tail.size() - 1] == '/'))
                            match.push_back(p);
                    size_t slash = tail.find('/');
                    if (slash == std::string::npos) break;
                    tail = tail.substr(slash + 1);
                }
                if (match.size() == 1) take(match[0], e.path(), mod);
                else
                    LOG("mods: %s (from %s) %s", rel.c_str(), mod.filename().string().c_str(),
                        match.empty() ? "isn't in the game's archives" : "matches several files in them; skipped");
            }
        }

        for (const fs::path &mod : with_romfs)
            for (auto &[path, file] : inside_archives(mod)) take(path, file, mod);

        // a file as the cartridge has it
        auto game_file = [&](const std::string &path) {
            std::vector<uint8_t> bytes;
            for (const Archive &a : archives) {
                auto it = a.arc.files.find(path);
                if (!bytes.empty() || it == a.arc.files.end()) continue;
                bytes.resize(size_t(it->second.size));
                if (dump.read_romfs(a.file.offset + it->second.offset, bytes.data(), bytes.size()) != bytes.size()) bytes.clear();
            }
            return bytes;
        };

        // a table that several mods change (a randomizer and the editor): the rows of each, the later mod's where both
        // change the same one
        for (auto &[path, files] : tables) {
            if (files.size() < 2) continue;
            const std::vector<uint8_t> game = game_file(path);
            std::vector<uint8_t> table = file_bytes(files.front().second);
            bool whole = true;
            for (size_t i = 1; i < files.size() && whole; i++) whole = add_rows(table, game, file_bytes(files[i].second), table_row(path));
            const fs::path made = whole ? cached_table(table) : fs::path();
            if (made.empty()) {
                LOG("mods: %zu mods change %s and can't be put together; using %s", files.size(), path.c_str(), from[path].c_str());
                continue;
            }
            inner[path] = {made.string(), uint64_t(table.size())};
            LOG("mods: %s: the changes of %zu mods put together", path.c_str(), files.size());
        }

        // a mod's players whose techniques start at a stage they do not have (fit_technique_stages): a mended copy
        for (auto &[path, src] : inner) {
            constexpr std::string_view kStats = "/logic/unitstat.dat";
            if (path.size() < kStats.size() || path.compare(path.size() - kStats.size(), kStats.size(), kStats) != 0) continue;
            const std::string beside = path.substr(0, path.rfind('/') + 1) + "command.dat";
            std::vector<uint8_t> commands;
            if (auto it = inner.find(beside); it != inner.end()) commands = file_bytes(it->second.first);
            if (commands.empty()) commands = game_file(beside);
            std::vector<uint8_t> stats = file_bytes(src.first);
            const int mended = fit_technique_stages(stats, commands);
            if (!mended) continue;
            const fs::path made = cached_table(stats);
            if (made.empty()) continue;
            LOG("mods: %s: %d techniques put back to a stage they have", path.c_str(), mended);
            src.first = made.string();
        }

        // every archive holding one of those files gets them (the language archives share paths)
        std::map<std::string, bool> found;
        for (const Archive &a : archives) {
            std::map<std::string, std::pair<std::string, uint64_t>> mine;
            for (auto &[p, src] : inner)
                if (a.arc.files.count(p)) mine[p] = src, found[p] = true;
            if (mine.empty()) continue;
            std::vector<level5::Piece> pieces = level5::patch(a.arc, mine);
            if (pieces.empty()) {
                LOG("mods: %s can't take the %zu file%s meant for it; left as it is", a.path.c_str(), mine.size(),
                    mine.size() == 1 ? "" : "s");
                continue;
            }
            dump.replace_romfs_file(a.path, std::move(pieces));
            LOG("mods: %zu file%s replaced in %s", mine.size(), mine.size() == 1 ? "" : "s", a.path.c_str());
        }
        for (auto &[p, src] : inner)
            if (!found.count(p)) LOG("mods: %s (from %s) isn't in any of the game's archives", p.c_str(), from[p].c_str());
    }

    // romfs/: whole files, in order, so later mods win
    for (const fs::path &mod : enabled)
        if (fs::is_directory(mod / "romfs", ec)) {
            int n = dump.apply_romfs_mod(mod / "romfs");
            LOG("mods: %s: %d RomFS file%s replaced", mod.filename().string().c_str(), n, n == 1 ? "" : "s");
        }

    // music/: the mods' WAVs in place of the game's streams, after the romfs/ files (later mods win)
    apply_music(dump, enabled);

    // one version's own romfs/ (a translation for that release), last
    if (fs::is_directory(own / "romfs", ec)) {
        int n = dump.apply_romfs_mod(own / "romfs");
        LOG("mods: %d RomFS file%s replaced from %s", n, n == 1 ? "" : "s", (own / "romfs").string().c_str());
    }
    for (const char *code : {"code.bin", "code.ips", "exefs"})
        if (fs::exists(own / code, ec))
            LOG("mods: %s changes the game's code, which is recompiled ahead of time; it isn't applied",
                (own / code).string().c_str());
    if (!g_in_use.empty()) LOG("mods: %zu mod%s on", g_in_use.size(), g_in_use.size() == 1 ? "" : "s");
}

} // namespace mods
