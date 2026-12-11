// The setup's cookers (engine docs/modding.md, step M4): rac1's level composer (level_compose.h) and plugin builder
// (mod_plugins.h) behind the engine's cooker interface (engine/src/rac/content/cook.h). The setup's entries
// (compose_level_mod, build_mod_plugin) and the game's checks (mods_level_build_check, mods_plugin_build_check) go through
// them: a cooker names its version, the stamp of what it reads, the files a usable build has, and cooks. What they make is
// what rac1's setup made before, byte for byte (the engine's arena_acceptance.py parity checks it).
#ifndef RAC1_SETUP_MOD_COOKERS_H
#define RAC1_SETUP_MOD_COOKERS_H

#if __has_include(<rac/content/cook.h>)
#include <rac/content/cook.h>
#else
#include "../../engine/src/rac/content/cook.h"
#endif

namespace rac1::setup {

// orig: (host) the level composer as a cooker: "level", version kLevelComposerVersion, its inputs mod.json and level/,
// its outputs data.wad and gameplay.bin; its cook is compose_level_build (the request's mod folder in mods/, its build
// in mods_level_build_dir)
rac::content::Cooker& level_cooker();
// orig: (host) the plugin builder as a cooker: "plugin", version RAC1_MOD_ABI (not checked: a plugin of an older ABI
// still loads), its inputs plugin/, its output the library; its cook is build_plugin_now
rac::content::Cooker& plugin_cooker();

}  // namespace rac1::setup

#endif
