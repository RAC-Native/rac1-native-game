// See mods.h.
#include "mods.h"
#include <rac/mods/pack_choice.h>
#include "mods_borrow.h"

#include <io/asset_paths.h>
#include <platform/platform.h>

// The mods' files are looked up by the engine's content file system (engine/src/rac/content: the mounts in load order, the
// disc files' size rule, the conflicts' log lines; docs/modding.md of the engine, step M1). Reached by its place in the
// submodule, as platform.h is: rac1_runtime's flags stay what they were (rac::content linked as $<LINK_ONLY:...>).
#if __has_include(<rac/content/content_fs.h>)
#include <rac/content/content_fs.h>
#include <rac/content/cook.h>
#include <rac/mods/choices.h>
#else
#include "../../engine/src/rac/content/content_fs.h"
#include "../../engine/src/rac/content/cook.h"
#include "../../engine/src/rac/mods/choices.h"
#endif

#include <json.hpp>  // (nlohmann::json, bundled with TinyGLTF)

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <sstream>

namespace rac1 {

namespace {
std::vector<ModInfo> g_mods;  // found, in load order
bool g_started = false;
bool g_headless = false;
bool g_read_prefs = false;  // the preferences are the player's (a window, or RAC1_MODS_FILE)
std::mutex g_lock;          // (the disc's files: the game's thread and the audio thread)

// orig: (none) — enhancement: the preferences file: $RAC1_MODS_FILE, else <config>/mods.txt
std::filesystem::path prefs_path() {
    if (const char* f = std::getenv("RAC1_MODS_FILE")) return f;
    if (const std::filesystem::path d = platform::config_dir(); !d.empty()) return d / "mods.txt";
    return "mods.txt";
}

// orig: (none) — enhancement: the player's choices ("<folder> on|off|on-code" per line, '#' a comment; the engine's
// rac/mods/choices.h reads and writes the text: a mod with code is on only with on-code, one turned on before it had code asks again)
rac::mods::Choices prefs_read() {
    std::ifstream f(prefs_path(), std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return rac::mods::parse_choices(ss.str());
}

// orig: (none) — enhancement: the choices written (every mod found; the lines of mods not found kept)
void prefs_write() {
    rac::mods::Choices all = prefs_read();
    for (const ModInfo& m : g_mods)
        if (m.error.empty())  // (one whose mod.json cannot be read is off for now, not by the player's choice)
            all[m.folder] = !m.enabled ? rac::mods::Choice::kOff : m.code ? rac::mods::Choice::kOnCode : rac::mods::Choice::kOn;
    const std::string text = rac::mods::choices_text(
        all, "rac1-native: the mods on and off (main menu > Options > Mods); unlisted packs and code mods are off");
    const std::filesystem::path path = prefs_path();
    std::error_code ec;
    if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), ec);
    if (!platform::write_file_replace(path, text)) std::fprintf(stderr, "[mods] cannot write %s\n", path.string().c_str());
}

// orig: (none) — enhancement: a manifest's text field (absent or not a string: `def`), cut to `max` characters
std::string field(const nlohmann::json& j, const char* key, const std::string& def, size_t max) {
    const auto it = j.find(key);
    if (it == j.end() || !it->is_string()) return def;
    std::string s = it->get<std::string>();
    if (s.size() > max) s.resize(max);
    return s;
}

// orig: (none) — enhancement: the files under `dir` (recursively), by their path relative to it ('/' separators)
std::vector<std::pair<std::string, std::filesystem::path>> files_under(const std::filesystem::path& dir) {
    std::vector<std::pair<std::string, std::filesystem::path>> out;
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) return out;
    for (auto it = std::filesystem::recursive_directory_iterator(dir, std::filesystem::directory_options::skip_permission_denied, ec);
         !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
#if defined(__WIIU__)
        // (the path under `dir` by its prefix - the iterator's paths are `dir` / ...; the Wii U's std::filesystem::relative gives "" -,
        // relative() otherwise)
        const std::string full = it->path().generic_string(), base = dir.generic_string() + "/";
        out.emplace_back(full.compare(0, base.size(), base) == 0 ? full.substr(base.size()) : std::filesystem::relative(it->path(), dir, ec).generic_string(),
                         it->path());
#else
        out.emplace_back(std::filesystem::relative(it->path(), dir, ec).generic_string(), it->path());
#endif
    }
    std::sort(out.begin(), out.end());
    return out;
}

// orig: (none) — enhancement: the mods on, mounted in the engine's content file system (once, at the first lookup: the mods
// on are known by then, mods_start has run): disc/ under the size rule, a use said as "disc file <path> from <mod>"
rac::content::ContentFs& content() {
    static rac::content::ContentFs* fs = nullptr;
    if (fs != nullptr) return *fs;
    fs = new rac::content::ContentFs();
    fs->set_log([](rac::content::LogLevel lv, const std::string& line) {
        std::fprintf(lv == rac::content::LogLevel::kWarn ? stderr : stdout, "%s\n", line.c_str());
    });
    fs->set_policy("disc", rac::content::Policy::kSameSize, "disc file");
    for (const ModInfo& m : g_mods)
        if (m.active && m.texture_pack.empty()) fs->add_mount({m.folder, m.dir, m.priority});
    return *fs;
}
}  // namespace

// orig: (none) — enhancement (mods.h)
bool mods_manifest_read(ModInfo& m) {
    std::ifstream f(m.dir / "mod.json", std::ios::binary);
    if (!f) {
        m.error = "no mod.json";
        return false;
    }
    std::stringstream ss;
    ss << f.rdbuf();
    const nlohmann::json j = nlohmann::json::parse(ss.str(), nullptr, false);
    if (j.is_discarded() || !j.is_object()) {
        m.error = "mod.json is not a JSON object";
        return false;
    }
    m.name = field(j, "name", m.folder, 40);
    m.author = field(j, "author", "", 40);
    m.version = field(j, "version", "", 16);
    m.description = field(j, "description", "", 200);
    const auto p = j.find("priority");
    if (p != j.end() && p->is_number_integer()) m.priority = static_cast<int>(std::clamp<int64_t>(p->get<int64_t>(), -1000000, 1000000));
    if (j.contains("borrows") && !mods_borrow_manifest(ss.str(), m)) return false;
    // a level mod (docs/mods.md, "Level mods")
    if (field(j, "kind", "", 16) == "level") {
        m.level = true;
        const auto l = j.find("level");
        if (l == j.end() || !l->is_object()) {
            m.error = "a level mod's mod.json has no \"level\" object";
            return false;
        }
        m.level_id = field(*l, "id", "", 40);
        bool id_ok = !m.level_id.empty();
        for (char c : m.level_id) id_ok = id_ok && (std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' || c == '.');
        if (!id_ok) {
            m.error = "level.id is missing or not letters, digits, '-', '_', '.'";
            return false;
        }
        const auto fmt = l->find("format");
        m.level_format = fmt != l->end() && fmt->is_number_integer() ? static_cast<int>(std::clamp<int64_t>(fmt->get<int64_t>(), 0, 1000)) : 0;
        if (m.level_format < 1 || m.level_format > kLevelFormat) {
            m.error = "level.format " + std::to_string(m.level_format) + " (this game reads format " + std::to_string(kLevelFormat) + "): needs a newer game";
            return false;
        }
        const auto base = l->find("base");
        m.level_base = base != l->end() && base->is_number_integer() ? static_cast<int>(std::clamp<int64_t>(base->get<int64_t>(), -1, 1000)) : 0;
        if (m.level_format == 1 && m.level_base != 0) {  // (format 1: Veldin's code only, the one level the ship's list never shows)
            m.error = "level.base " + std::to_string(m.level_base) + ": format 1 runs on level 0 (Veldin) only (format 2 for another base level)";
            return false;
        }
        if (!mods_level_base_allowed(m.level_base)) {
            std::string list;
            for (int b : kLevelBases) list += (list.empty() ? "" : ", ") + std::to_string(b);
            m.error = "level.base " + std::to_string(m.level_base) + ": not a base level this game runs a level on (" + list + ")";
            return false;
        }
    }
    return true;
}

// orig: (none) — enhancement (mods.h)
bool mods_level_base_allowed(int base) {
    for (int b : kLevelBases)
        if (b == base) return true;
    static const bool any = std::getenv("RAC1_LEVEL_BASE_ANY") != nullptr;  // (testing: any of the game's levels, untested ones too)
    return any && base >= 0 && base <= 18;
}

// orig: (none) — enhancement: a level mod's build's choices (build.json: its music, its sky's level) into `m`
static void level_build_choices(ModInfo& m) {
    std::ifstream f(mods_level_build_dir(m.folder) / "build.json", std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    const nlohmann::json j = nlohmann::json::parse(ss.str(), nullptr, false);
    if (j.is_discarded() || !j.is_object()) return;
    if (const auto sk = j.find("sky"); sk != j.end() && sk->is_number_integer()) m.level_sky = static_cast<int>(std::clamp<int64_t>(sk->get<int64_t>(), -1, 18));
    if (const auto ob = j.find("objects"); ob != j.end() && ob->is_number_integer()) m.level_objects = static_cast<int>(std::clamp<int64_t>(ob->get<int64_t>(), 0, 4096));
    if (const auto po = j.find("pools"); po != j.end() && po->is_array())
        for (const auto& e : *po) {
            if (!e.is_object()) continue;
            ModInfo::LevelPool lp;
            const auto c = e.find("class"), u = e.find("uids"), z = e.find("pvars");
            if (c == e.end() || !c->is_number_integer() || u == e.end() || !u->is_array()) continue;
            lp.cls = static_cast<int>(std::clamp<int64_t>(c->get<int64_t>(), 0, 0x7ff));
            if (z != e.end() && z->is_number_integer()) lp.pvar_size = static_cast<int>(std::clamp<int64_t>(z->get<int64_t>(), 0, 0x10000));
            for (const auto& x : *u)
                if (x.is_number_integer()) lp.uids.push_back(static_cast<int>(std::clamp<int64_t>(x.get<int64_t>(), 0, 0x7fff)));
            m.level_pools.push_back(std::move(lp));
        }
    if (const auto mt = j.find("music_tracks"); mt != j.end() && mt->is_array())
        for (const auto& e : *mt) {
            if (!e.is_object()) continue;
            const auto nm = e.find("name"), fs = e.find("files");
            if (nm == e.end() || !nm->is_string() || fs == e.end() || !fs->is_array()) continue;
            ModInfo::LevelTrack t;
            t.name = nm->get<std::string>();
            for (const auto& f : *fs)
                if (f.is_string()) t.files.push_back((mods_level_build_dir(m.folder) / f.get<std::string>()).string());
            if (!t.files.empty() && t.files.size() <= 2) m.level_tracks.push_back(std::move(t));
        }
    const auto mu = j.find("music");
    if (mu == j.end()) return;
    if (mu->is_number_integer()) m.level_music = static_cast<int>(std::clamp<int64_t>(mu->get<int64_t>(), -2, 18));
    if (mu->is_string() && mu->get<std::string>() == "none") m.level_music = kLevelMusicNone;
    if (mu->is_array()) {
        for (const auto& e : *mu)
            if (e.is_string()) m.level_music_files.push_back((mods_level_build_dir(m.folder) / e.get<std::string>()).string());
        if (!m.level_music_files.empty()) m.level_music = kLevelMusicOwn;
    }
}

// orig: (none) — enhancement (mods.h)
std::filesystem::path mods_dir() {
    if (const char* d = std::getenv("RAC1_MODS_DIR"); d != nullptr && *d != 0) return d;
    return "mods";
}

// orig: (none) — enhancement (mods.h)
void mods_start(bool headless) {
    std::scoped_lock lock(g_lock);
    if (g_started) return;
    g_started = true;
    g_headless = headless;
    const char* env = std::getenv("RAC1_MODS");
    if (env != nullptr && std::strcmp(env, "0") == 0) {
        std::printf("[mods] RAC1_MODS=0: every mod off\n");
        return;
    }
    if (headless && (env == nullptr || std::strcmp(env, "1") != 0)) return;  // (a test run: vanilla)
    g_read_prefs = !headless || std::getenv("RAC1_MODS_FILE") != nullptr;
    const std::filesystem::path root = mods_dir();
    std::error_code ec;
    const rac::mods::Choices prefs = g_read_prefs ? prefs_read() : rac::mods::Choices{};
    for (const auto& e : std::filesystem::directory_iterator(root, ec)) {
        if (!rac::packs::discover(e.path(), {}).empty()) {
            for (auto& pack : rac::packs::discover(e.path(), "rac1")) {
                ModInfo row;
                row.name = std::move(pack.name);
                row.folder = std::move(pack.id);
                row.texture_pack = std::move(pack.source);
                auto choice = prefs.find(row.folder);
                row.active = row.enabled = choice != prefs.end() && choice->second == rac::mods::Choice::kOn;
                g_mods.push_back(std::move(row));
            }
            continue;
        }
        if (!e.is_directory(ec)) continue;
        ModInfo m;
        m.folder = e.path().filename().string();
        if (m.folder.empty() || m.folder[0] == '.' || m.folder[0] == '_') continue;  // (hidden, or ours: _dump)
        m.dir = e.path();
        if (!mods_manifest_read(m)) {
            std::fprintf(stderr, "[mods] %s: %s, not loaded\n", m.folder.c_str(), m.error.c_str());
            m.name = m.folder;
            m.enabled = false;
        } else {
            // (a mod with code: off when first found, the player turns it on and confirms it in Options > Mods)
            m.code = std::filesystem::is_directory(m.dir / "plugin", ec);
            const auto it = prefs.find(m.folder);
            // (a test run without preferences: every mod on; a mod with code: on only with its code confirmed)
            m.enabled = rac::mods::choice_on(it == prefs.end() ? nullptr : &it->second, m.code, g_read_prefs);
        }
        m.active = m.enabled && m.error.empty();
        m.disc_files = files_under(m.dir / "disc").size();
        m.textures = 0;
        for (const auto& [rel, path] : files_under(m.dir / "textures")) {
            std::string ext = path.extension().string();
            for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (ext == ".png") ++m.textures;
        }
        g_mods.push_back(std::move(m));
    }
    rac::mods::add_pack_choice(g_mods, prefs, "rac1");
    std::sort(g_mods.begin(), g_mods.end(), [](const ModInfo& a, const ModInfo& b) {
        if (a.priority != b.priority) return a.priority > b.priority;
        return a.folder < b.folder;
    });
    std::vector<rac::packs::Pack> packs;
    for (const auto& m : g_mods)
        if (m.active && !m.texture_pack.empty()) packs.push_back({m.folder, m.name, m.texture_pack});
    rac::packs::start(packs);
    // what they borrow from the player's other games: before the rest, which is only for the mods that stay on
    if (std::any_of(g_mods.begin(), g_mods.end(), [](const ModInfo& m) { return m.active && m.borrows; })) {
        const std::filesystem::path data = platform::data_dir();
        mods_borrow(g_mods, data.empty() ? data : data / "borrowed");
    }
    // the level mods: on only with their build (the setup's), each on a host level slot of its own
    int next_slot = kFirstLevelSlot;
    std::map<std::string, std::string> ids;  // level.id -> the folder that has it
    for (ModInfo& m : g_mods) {
        if (!m.level || !m.active) continue;
        m.level_wait = mods_level_build_check(m);
        if (m.level_wait.empty() && ids.count(m.level_id) != 0) m.level_wait = "its level.id is " + ids[m.level_id] + "'s too";
        // (each on a slot of its own, a row of its own on the ship's list; the disc layer has kLevelSlots windows)
        if (m.level_wait.empty() && next_slot >= kFirstLevelSlot + kLevelSlots)
            m.level_wait = "too many level mods on (" + std::to_string(kLevelSlots) + " at most)";
        if (!m.level_wait.empty()) {
            m.active = false;
            continue;
        }
        ids[m.level_id] = m.folder;
        m.level_slot = next_slot++;
        level_build_choices(m);
    }
    // the code of the mods on: loaded only from a current build; a headless run loads none unless RAC1_MOD_CODE=1
    const char* code_env = std::getenv("RAC1_MOD_CODE");
    const bool code_allowed = !headless || (code_env != nullptr && std::strcmp(code_env, "1") == 0);
    for (ModInfo& m : g_mods) {
        if (!m.code || !m.active) continue;
        if (!code_allowed) {
            std::printf("[mods] %s: its code not loaded (a headless run: RAC1_MOD_CODE=1 loads it)\n", m.folder.c_str());
            continue;
        }
        m.code_wait = mods_plugin_build_check(m);
        if (!m.code_wait.empty()) {  // (a mod whose code cannot run is not on: its other parts would expect it)
            m.active = false;
            m.level_slot = -1;
            continue;
        }
        m.code_on = true;
        m.plugin = mods_level_build_dir(m.folder) / "plugin" / kPluginFile;
    }
    for (const ModInfo& m : g_mods)
        std::printf("[mods] %s: \"%s\" %s by %s, priority %d, %zu disc files, %zu textures%s: %s\n", m.folder.c_str(), m.name.c_str(),
                    m.version.empty() ? "-" : m.version.c_str(), m.author.empty() ? "-" : m.author.c_str(), m.priority, m.disc_files, m.textures,
                    m.code ? ", contains code" : "",
                    m.active ? "on" : (m.error.empty() ? (m.level_wait.empty() && m.code_wait.empty() && m.borrow_wait.empty() ? "off" : "not loaded") : "not loaded"));
    for (const ModInfo& m : g_mods)
        if (!m.code_wait.empty()) std::fprintf(stderr, "[mods] %s: its code is not loaded: %s\n", m.folder.c_str(), m.code_wait.c_str());
    for (const ModInfo& m : g_mods) {
        if (!m.level) continue;
        if (m.level_slot >= 0)
            std::printf("[mods] %s: the level \"%s\" on host slot %d (it runs on level %d's code)\n", m.folder.c_str(), m.level_id.c_str(), m.level_slot,
                        m.level_base);
        else if (!m.level_wait.empty())
            std::fprintf(stderr, "[mods] %s: the level \"%s\" is not on: %s\n", m.folder.c_str(), m.level_id.c_str(), m.level_wait.c_str());
    }
}

// orig: (none) — enhancement (mods.h)
bool mods_on() {
    for (const ModInfo& m : g_mods)
        if (m.active) return true;
    return false;
}

// orig: (none) — enhancement (mods.h)
const std::vector<ModInfo>& mods_list() { return g_mods; }

// orig: (none) — enhancement (mods.h)
std::vector<const ModInfo*> mods_active() {
    std::vector<const ModInfo*> out;
    for (const ModInfo& m : g_mods)
        if (m.active && m.texture_pack.empty()) out.push_back(&m);
    return out;
}

// orig: (none) — enhancement (mods.h)
void mods_set_enabled(size_t i, bool on) {
    if (i >= g_mods.size() || !g_mods[i].error.empty()) return;
    g_mods[i].enabled = on;
    std::printf("[mods] %s: %s at the next start\n", g_mods[i].folder.c_str(), on ? "on" : "off");
    if (g_read_prefs) prefs_write();
}

// orig: (none) — enhancement (mods.h)
bool mods_restart_pending() {
    for (const ModInfo& m : g_mods)
        if (m.error.empty() && m.level_wait.empty() && m.code_wait.empty() && m.borrow_wait.empty() && m.enabled != m.active) return true;
    return false;
}

// orig: (none) — enhancement (mods.h)
std::filesystem::path mods_disc_file(const std::string& rel, uint64_t size) {
    std::scoped_lock lock(g_lock);
    if (!mods_on()) return {};
    const rac::content::Resolved r = content().resolve("disc", rel, size);
    return r.from != nullptr ? r.path : std::filesystem::path();
}

// orig: (none) — enhancement (mods.h)
std::vector<std::pair<std::string, std::filesystem::path>> mods_files(const char* sub) {
    std::vector<std::pair<std::string, std::filesystem::path>> out;
    if (!mods_on()) return out;  // (no mod on: nothing mounted, and the mounts are made only once the mods on are known)
    for (auto& [rel, r] : content().list(sub)) out.emplace_back(rel, r.path);
    return out;
}

// orig: (none) — enhancement (mods.h)
std::vector<BorrowedTexture> mods_borrowed_textures() {
    std::vector<BorrowedTexture> out;
    if (std::none_of(g_mods.begin(), g_mods.end(), [](const ModInfo& m) { return m.active && !m.borrowed.empty(); })) return out;
    std::set<uint64_t> taken;
    for (const ModInfo& m : g_mods) {
        if (!m.active || !m.texture_pack.empty()) continue;
        for (const auto& [rel, path] : files_under(m.dir / "textures")) {
            const std::string stem = path.stem().string();
            if (stem.size() == 16 && stem.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos) taken.insert(std::strtoull(stem.c_str(), nullptr, 16));
        }
        for (const BorrowedTexture& b : m.borrowed)
            if (taken.insert(b.hash).second) out.push_back(b);
    }
    return out;
}

// orig: (none) — enhancement (mods.h)
std::filesystem::path mods_level_build_dir(const std::string& folder) { return std::filesystem::path(io::asset_path("generated/mods")) / folder; }

// orig: (none) — enhancement (mods.h)
// orig: (none) — enhancement (mods.h): the stamps and the checks are the engine's cooker interface's (rac/content/cook.h,
// engine docs/modding.md step M4: rac1's stamps and words, bit for bit); the records' JSON stays read here
uint64_t mods_level_inputs_stamp(const std::filesystem::path& mod_dir) { return rac::content::inputs_stamp(mod_dir, {"level"}, {"mod.json"}); }

// orig: (none) — enhancement (mods.h)
uint64_t mods_plugin_inputs_stamp(const std::filesystem::path& mod_dir) { return rac::content::inputs_stamp(mod_dir, {"plugin"}, {}); }

namespace {
// a build's record (build.json, plugin.json) as the engine's check reads it: none, damaged, or its version and its stamp
std::optional<rac::content::BuildRecord> build_record(const std::filesystem::path& file, const char* version_key) {
    std::ifstream f(file, std::ios::binary);
    if (!f) return std::nullopt;
    std::stringstream ss;
    ss << f.rdbuf();
    const nlohmann::json j = nlohmann::json::parse(ss.str(), nullptr, false);
    rac::content::BuildRecord r;
    if (j.is_discarded() || !j.is_object()) {
        r.damaged = true;
        return r;
    }
    if (version_key != nullptr) {
        const auto v = j.find(version_key);
        if (v != j.end() && v->is_number_integer()) r.version = v->get<int64_t>();
    }
    r.inputs = field(j, "inputs", "", 32);
    return r;
}
}  // namespace

// orig: (none) — enhancement (mods.h)
std::string mods_level_build_check(const ModInfo& m) {
    const std::filesystem::path dir = mods_level_build_dir(m.folder);
    return rac::content::build_check(dir, build_record(dir / "build.json", "composer"), kLevelComposerVersion,
                                     mods_level_inputs_stamp(m.dir), {"data.wad", "gameplay.bin"});
}

// orig: (none) — enhancement (mods.h)
std::string mods_plugin_build_check(const ModInfo& m) {
    const std::filesystem::path dir = mods_level_build_dir(m.folder) / "plugin";
    rac::content::BuildWords w;
    w.record = "plugin.json";
    w.versioned = false;
    w.none = "needs setup (its code is not built: run the setup)";
    w.damaged = "needs setup (its plugin.json is damaged)";
    w.changed = "needs setup (its code changed since it was built)";
    w.missing = "needs setup (no {file} built)";
#if defined(__WIIU__)  // (the Wii U: no library - the plugin is built into the game, mod_code.cpp lib_open finds it or says not)
    return rac::content::build_check(dir, build_record(dir / "plugin.json", nullptr), 0, mods_plugin_inputs_stamp(m.dir), {}, w);
#else
    return rac::content::build_check(dir, build_record(dir / "plugin.json", nullptr), 0, mods_plugin_inputs_stamp(m.dir), {kPluginFile}, w);
#endif
}

// orig: (none) — enhancement (mods.h)
void mods_code_failed(const ModInfo* m, const std::string& why) {
    for (ModInfo& x : g_mods)
        if (&x == m) x.code_error = why;
}

// orig: (none) — enhancement (mods.h)
std::vector<const ModInfo*> mods_code() {
    std::vector<const ModInfo*> out;
    for (const ModInfo& m : g_mods)
        if (m.active && m.code_on) out.push_back(&m);
    return out;
}

// orig: (none) — enhancement (mods.h)
std::vector<const ModInfo*> mods_levels() {
    std::vector<const ModInfo*> out;
    for (const ModInfo& m : g_mods)
        if (m.active && m.level && m.level_slot >= 0) out.push_back(&m);
    return out;
}

// orig: (none) — enhancement (mods.h)
const ModInfo* mods_level_at_slot(int slot) {
    for (const ModInfo& m : g_mods)
        if (m.active && m.level && m.level_slot == slot) return &m;
    return nullptr;
}

// orig: (none) — enhancement (mods.h)
const ModInfo* mods_level_by_id(const std::string& id) {
    for (const ModInfo& m : g_mods)
        if (m.active && m.level && m.level_slot >= 0 && m.level_id == id) return &m;
    return nullptr;
}

}  // namespace rac1
