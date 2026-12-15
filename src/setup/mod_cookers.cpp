// See mod_cookers.h.
#include "mod_cookers.h"

#include "level_compose.h"
#include "mod_plugins.h"

#include <runtime/kernel/mods.h>

#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include "../../sdk/rac1_mod.h"

namespace rac1::setup {

namespace fs = std::filesystem;

namespace {

// the request's mod folder, when it is a folder of mods/ and its build goes where the game reads it: the folder's name
bool request_folder(const rac::content::CookRequest& r, const fs::path& build, std::string& folder, rac::content::CookResult& out) {
    folder = r.mod_dir.filename().string();
    std::error_code ec;
    if (folder.empty() || !fs::equivalent(r.mod_dir.parent_path(), mods_dir(), ec)) {
        out.log = r.mod_dir.generic_string() + ": not a folder of " + mods_dir().generic_string();
        return false;
    }
    if (fs::absolute(r.build_dir, ec).lexically_normal() != fs::absolute(build, ec).lexically_normal()) {
        out.log = r.build_dir.generic_string() + ": the game reads this mod's build from " + build.generic_string();
        return false;
    }
    return true;
}

class LevelCooker final : public rac::content::Cooker {
public:
    const char* name() const override { return "level"; }
    std::int64_t version() const override { return kLevelComposerVersion; }
    std::uint64_t inputs(const fs::path& mod_dir) const override { return mods_level_inputs_stamp(mod_dir); }
    std::vector<std::string> outputs() const override { return {"data.wad", "gameplay.bin"}; }
    rac::content::CookResult cook(const rac::content::CookRequest& r) override {
        rac::content::CookResult out;
        std::string folder;
        if (!request_folder(r, mods_level_build_dir(r.mod_dir.filename().string()), folder, out)) {
            std::cerr << "[compose] " << out.log << "\n";
            return out;
        }
        out.ok = compose_level_build(folder);
        out.log = (r.build_dir / "compose.log").generic_string();
        return out;
    }
};

class PluginCooker final : public rac::content::Cooker {
public:
    const char* name() const override { return "plugin"; }
    std::int64_t version() const override { return RAC1_MOD_ABI; }
    std::uint64_t inputs(const fs::path& mod_dir) const override { return mods_plugin_inputs_stamp(mod_dir); }
    std::vector<std::string> outputs() const override { return {kPluginFile}; }
    rac::content::CookResult cook(const rac::content::CookRequest& r) override {
        rac::content::CookResult out;
        std::string folder;
        if (!request_folder(r, mods_level_build_dir(r.mod_dir.filename().string()) / "plugin", folder, out)) {
            std::cerr << "[plugin] " << out.log << "\n";
            return out;
        }
        out.ok = build_plugin_now(folder);
        out.log = (r.build_dir / "build.log").generic_string();
        return out;
    }
};

}  // namespace

rac::content::Cooker& level_cooker() {
    static LevelCooker c;
    return c;
}

rac::content::Cooker& plugin_cooker() {
    static PluginCooker c;
    return c;
}

}  // namespace rac1::setup
