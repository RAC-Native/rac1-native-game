// The mods' plugins (docs/custom-levels.md, "Code"): a mod's plugin/ folder (a CMakeLists.txt including
// sdk/rac1_mod.cmake, and its sources) built on the player's machine, from the source, with CMake and the compilers the
// game was built with, into assets/generated/mods/<folder>/plugin/ (rac1_mod.so / .dll and plugin.json, the stamp of the
// sources). A plugin/prebuilt/<kPluginFile> with no CMakeLists.txt is copied there instead (optional, not recommended:
// the player cannot see what it is built from). `rac1-native --setup --mod-plugins` builds every one whose build is
// missing or old (also part of --level-mods, the setup's last step), `--mod-plugin <folder>` one, always.
// A mod's code is built only once the player allowed it: building it runs its CMakeLists.txt, and the plugin then runs with
// the player's rights. The setup asks (tools/setup.py); the allowed ones are kept, with the stamp of their sources, in
// assets/generated/mods/plugins-allowed.txt, so a mod whose code changed is asked about again. `--allow-plugin <folder>`
// allows one; `--mod-plugin <folder>`, typed by the player, allows it too; `--plugins-waiting` lists the ones not allowed.
#ifndef RAC1_SETUP_MOD_PLUGINS_H
#define RAC1_SETUP_MOD_PLUGINS_H

#include <string>
#include <vector>

namespace rac1::setup {

// orig: (host) mods/<folder>'s plugin built (`force`: even when current); false (said on stderr) when it cannot be
bool build_mod_plugin(const std::string& folder, bool force);

// orig: (host) the builder itself: mods/<folder>'s plugin built, always (the plugin cooker's cook, mod_cookers.h)
bool build_plugin_now(const std::string& folder);

// orig: (host) every mod's plugin in mods/ built whose build is missing or old (`force`: all); false when one failed. A plugin
// the player has not allowed is left unbuilt (said on stdout), not a failure
bool build_mod_plugins(bool force);

// orig: (host) whether the player allowed mods/<folder>'s plugin as its sources are now
bool plugin_allowed(const std::string& folder);
// orig: (host) the player allows mods/<folder>'s plugin as its sources are now; false when it has none or the list cannot be written
bool allow_plugin(const std::string& folder);
// orig: (host) the mods in mods/ with a plugin/ folder the player has not allowed (as their sources are now), sorted
std::vector<std::string> plugins_waiting();

}  // namespace rac1::setup

#endif
