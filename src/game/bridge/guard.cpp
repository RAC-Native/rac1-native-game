// The bridge guard (guard.h; docs/env-vars.md, RAC1_BRIDGE_GUARD / RAC1_BRIDGE_RANGES).
//
// A ranges file (RAC1_BRIDGE_RANGES=<file>; the built-in sets below are written the same way), one range per line, `#` starts
// a comment, addresses in hex:
//   name lo hi        Veldin's addresses [lo, hi): translated onto the current level's copy of the object (ovl_xlate_data,
//                     the same translation as OV()), again whenever the translation changes
//   name! lo hi       an absolute address range (the scratchpad 0x70000000.., the base ELF's data): never translated
//   name@ table       the contents a level-data table points to, found in EE memory: `paths` (each path's points), `volumes`
//                     (the 0x90-byte records and the three lists of 0x80-byte records), `rails` (the 0x20-byte rail records),
//                     `cameras` (the 0x20-byte camera placements), `zones` (the zone grid with its masks, the octant box),
//                     `emitters` (the level's 0x90-byte sound emitter records, through the count 0x13f2e0 and the pointer
//                     0x13f2e4) - again when the table's words are written, when the translation changes, and every 2^20
//                     accesses
// A name given on several lines is one range of several pieces. Ranges must not overlap: where they do, the earlier piece
// keeps the overlapping bytes (a warning says so).
//
// The ranges' parsing, the census, its file and the trap are the engine's (rac/verify/guard.{h,cpp}).
#include <game/ovl/mobys_state.h>
#include <game/bridge/guard.h>

#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <platform/platform.h>
#if defined(__WIIU__)
#include <platform/per_thread.h>
#endif
#include <runtime/kernel/ee_memory.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <string>
#include <mutex>
#include <thread>
#include <unordered_set>
#include <vector>
#if defined(__linux__)
#include <execinfo.h>
#endif

// orig: (host) the census's reference point: its address in the run and in the binary's symbol table give the callers' addresses
extern "C" [[gnu::noinline, gnu::used]] void rac1_bridge_guard_anchor() { __asm__ volatile(""); }

namespace rac1 {

namespace {

namespace rv = ::rac::verify;

// ---- the built-in sets (Veldin's addresses; stage 5's plan, section 1, and its scan's table) ----
const char* const kSetColl =
    "coll_block 0x173e40 0x173e90\n"     // the collision block / hit record: +0 tree, +8 joint cache, +0x10 query counter,
                                         // +0x14 contact ring index, +0x18 hit moby, +0x1c flags, +0x20 point, +0x30 pushed
                                         // out, +0x40 normal
    "coll_tri 0x173e90 0x173ec0\n"       // the hit triangle / segment records (VU0 leftovers)
    "coll_hitlist 0x177f00 0x178000\n"   // the moby hit list (0-terminated)
    "coll_contacts 0x178100 0x179100\n"  // the 64-entry contact ring (64 bytes each)
    "coll_meshlist 0x15f618 0x15f61c\n"  // the hero mesh chunk list pointer (gp-0x75e8)
    "moby_grid 0x19b7e0 0x19f7e0\n";     // the 64 x 64 moby grid
const char* const kSetLd =
    "paths 0x1b04b0 0x1b0770\n"          // the path table (176 words)
    "paths 0x160104 0x16010c\n"          // its count and data pointer
    "paths_data@ paths\n"
    "volumes 0x1600e4 0x160104\n"        // the volumes' pointers and counts
    "volumes_data@ volumes\n"
    "cameras_ld 0x15ef50 0x15ef58\n"     // the camera placements' pointer, count
    "cameras_data@ cameras\n"
    "cam_volumes 0x15ef80 0x15ef84\n"    // the camera volume grid pointer
    "rails 0x15f70c 0x15f714\n"          // the grind rails' pointer, count
    "rails_data@ rails\n"
    "groups 0x1ab840 0x1aba00\n"         // the moby groups (112 words)
    "groups 0x15fff4 0x15fff8\n";        // their count
const char* const kSetZones =
    "zones 0x15f600 0x15f614\n"          // the zone grid pointer, the octant box pointer, the modes, the last list
    "zones_masks 0x173d00 0x173e00\n"    // the visible zones and the neighbours' union
    "zones_data@ zones\n";
const char* const kSetTables =
    "tab_items 0x179ac0 0x17a680\n"      // the item table (0x4c per item)
    "tab_save 0x1845c0 0x184a00\n"       // the save descriptors (game, levels)
    "tab_particles 0x1609a0 0x1609b0\n"  // the particle template quadword
    "tab_talkers 0x1c44b8 0x1c44c0\n"    // the talker ranges
    "tab_classes 0x197300 0x197ec0\n"    // the class registration tables
    "tab_classes 0x1ea300 0x1ea880\n"    // the class rows
    "tab_camtypes 0x1ea880 0x1eaa00\n"   // the camera types
    "tab_text 0x15f660 0x15f664\n";      // the text table pointer
const char* const kSetSpr =  // the scratchpad, in the areas the collision and the posing use (the plan's section 1.1)
    "spr_0000! 0x70000000 0x70001000\n"  // chunk list A
    "spr_1000! 0x70001000 0x70001fe0\n"  // chunk list B
    "spr_1fe0! 0x70001fe0 0x70002000\n"
    "spr_2000! 0x70002000 0x70003000\n"  // vertices
    "spr_3000! 0x70003000 0x70003200\n"  // the segment's crossings (x)
    "spr_3200! 0x70003200 0x70003400\n"  // (y)
    "spr_3400! 0x70003400 0x70003600\n"  // (z)
    "spr_3600! 0x70003600 0x70003700\n"
    "spr_3700! 0x70003700 0x70003800\n"  // (two saved registers' halves at 0x70003700..0x7000371c)
    "spr_3800! 0x70003800 0x70003c00\n"  // the merged crossings; moby_joints
    "spr_3c00! 0x70003c00 0x70003ffc\n"
    "spr_3ffc! 0x70003ffc 0x70004000\n";

// ---- the built-in sets of the hero, the cameras, the sound, the inventory and the saves (Veldin's addresses: the base ELF's
// objects stay where they are on every level, the overlay's are translated) ----
const char* const kSetSave =
    "card 0x13d1d0 0x13d388\n"           // the memory card's machine: the save names, the card's block 0x13d290 (+0..+0xf8)
    "card 0x15eeb0 0x15eeb8\n"           // the menus' card state
    "save_bufs 0x14eed0 0x1516d0\n"      // a save's two blocks as read and written: the game's (0x1800), the level's (0x1000)
    "save_lists 0x1845c0 0x184980\n"     // the save item lists: the game's 0x1845c0 (47 rows and an end), the levels' 0x1848c0
                                         // (11 rows and an end)
    "game_words 0x15ed84 0x15ed88\n"     // the saved game-wide words in the gp area: the level, the bolts, ...
    "game_words 0x15ed8c 0x15eda4\n"
    "game_words 0x15edb0 0x15edbc\n"
    "game_words 0x15edc0 0x15edcc\n"
    "game_words 0x15edd0 0x15edf4\n"
    "game_words 0x15ee1c 0x15ee1e\n"
    "game_words 0x15ee20 0x15ee34\n"
    "game_words 0x15ee40 0x15ee41\n"
    "game_words 0x15ee98 0x15eeb0\n"
    "game_misc 0x13d388 0x13d428\n"      // the other saved game state: the map, the talkers' places, the stats, the skill
    "game_misc 0x13d510 0x13d560\n"      // points and dialogues, the help log
    "game_misc 0x13d5b0 0x13dd58\n"
    "game_misc 0x141660 0x14167c\n"
    "game_misc 0x141720 0x141e9e\n"
    "levels 0x13dd58 0x13dd6c\n"         // the per-level saved arrays (20 entries each)
    "levels 0x13df38 0x13e028\n"
    "levels 0x141680 0x141720\n"
    "levels 0x141ec0 0x14e990\n";
const char* const kSetItems =
    "weapons 0x13d428 0x13d50d\n"        // the ammo 0x13d428, the items owned 0x13d4c0 and 0x13d4e8
    "weapons 0x13dd70 0x13df34\n"        // the per-item arrays
    "weapons 0x13e520 0x13e548\n"        // the gold weapons
    "weapons 0x141ea0 0x141ec0\n"        // the quick-select ring
    "items_tab 0x179ac0 0x17a680\n";     // the item table (0x4c per item; +0x20 written at run time)
const char* const kSetSound =
    "sound_state 0x13e550 0x13e5c0\n"    // the listener's last four positions 0x13e550, the reverb and group volumes
    "sound_slots 0x13e5c0 0x13f2e0\n"    // the 30 sound slots (0x70 each: +0 the driver's handle, +4 the state, +8 the
                                         // definition, +0x18 the moby followed, +0x20 the position)
    "sound_emitters 0x13f2e0 0x13f2e8\n" // the level's sound emitters: their count, their pointer
    "sound_rest 0x13f2e8 0x13f350\n";    // the words between the emitters' pointer and the hero block
const char* const kSetPlayer =  // the hero block 0x13f350 (+0 .. +0x2310) without the five words that hold moby pointers
    "hero 0x13f350 0x13fcb4\n"
    "hero 0x13fcb8 0x13fce4\n"
    "hero 0x13fce8 0x140940\n"
    "hero 0x140944 0x140970\n"
    "hero 0x140974 0x1413d0\n"
    "hero 0x1413d4 0x141660\n";
const char* const kSetPlayerLinks =  // the hero block's moby pointers: +0x964 and +0x994 the mobys of his riding states,
                                     // +0x15f0 the ship, +0x1620 a second moby, +0x2080 his moby
    "hero_links 0x13fcb4 0x13fcb8\n"
    "hero_links 0x13fce4 0x13fce8\n"
    "hero_links 0x140940 0x140944\n"
    "hero_links 0x140970 0x140974\n"
    "hero_links 0x1413d0 0x1413d4\n";
const char* const kSetView =
    "cam_matrices 0x166c80 0x166dc0\n"   // the view matrices 0x166c80, 0x166cc0, 0x166d80 (the drawing passes read them)
    "cam_view 0x166dc0 0x166e00\n";      // the view: the position 0x166dc0, the angles 0x166dd0, the shake 0x166de0..
const char* const kSetCamera =
    "cam_globals 0x166e00 0x167150\n"    // the active and previous camera 0x166e00 / 0x166e04, the work values after them
    "cameras 0x167150 0x168f50\n"        // the 48 cameras (0xa0 each)
    "cam_work 0x168f50 0x169610\n"       // a pointer 0x168fc0, the active camera's work block 0x169110 and its copy 0x169390
    "cam_snapshot 0x169610 0x169890\n"   // the per-frame copy of the active camera's work block (sub_001eb128)
    "cam_live 0x169890 0x1698c0\n"       // the cameras' live flags (the first 12)
    "cam_live_rest 0x1698c0 0x169950\n"; // the cameras' live flags past the first 12 (the game keeps 48)
const char* const kSetEmitters =
    "emitter_records@ emitters\n";      // the level's sound emitter records
// (stage 7's census, the native track: the moby array, 0x100 bytes a moby, from the first moby 0x15ffd8 to the last
// 0x15ffe0 as the level set them up; its pointers' words themselves are moby_ptrs)
const char* const kSetMobys =
    "moby_ptrs 0x15ffd8 0x15ffe4\n"      // the first moby, the first free one, the last
    "mobys@ mobys\n";
// (stage 7b: the words of the mobys' records the native storage may own, on every moby: moby_fields.h)
const char* const kSetMobyNative = "moby_native@ moby_native\n";

std::string builtin_set(const std::string& name) {
    if (name == "coll") return kSetColl;
    if (name == "ld") return kSetLd;
    if (name == "zones") return kSetZones;
    if (name == "tables") return kSetTables;
    if (name == "spr") return kSetSpr;
    if (name == "all") return std::string(kSetColl) + kSetLd + kSetZones + kSetTables + kSetSpr;
    if (name == "save") return kSetSave;
    if (name == "items") return kSetItems;
    if (name == "sound") return kSetSound;
    if (name == "player") return kSetPlayer;
    if (name == "player_links") return kSetPlayerLinks;
    if (name == "view") return kSetView;
    if (name == "camera") return kSetCamera;
    if (name == "emitters") return kSetEmitters;
    if (name == "mobys") return kSetMobys;
    if (name == "moby_native") return kSetMobyNative;
    if (name == "stage6") return std::string(kSetSave) + kSetItems + kSetSound + kSetPlayer + kSetPlayerLinks + kSetView + kSetCamera;
    return {};
}

enum class Derive { None, Paths, Volumes, Rails, Cameras, Zones, Emitters, Mobys, MobyNative };

Derive derive_kind(const std::string& table) {
    static const std::pair<const char*, Derive> kinds[] = {{"paths", Derive::Paths}, {"volumes", Derive::Volumes}, {"rails", Derive::Rails},
                                                           {"cameras", Derive::Cameras}, {"zones", Derive::Zones},
                                                           {"emitters", Derive::Emitters}, {"mobys", Derive::Mobys},
                                                           {"moby_native", Derive::MobyNative}};
    for (const auto& [k, d] : kinds)
        if (table == k) return d;
    return Derive::None;
}
bool derived(const std::string& table) { return derive_kind(table) != Derive::None; }

// a word of EE memory (the guard's own reads: not seen by it), 0 outside the RAM
uint32_t ee_word(uint32_t a) { return a != 0 && ee_is_valid_addr(a, 4) && a < ee_ram_size() ? ee_read<uint32_t>(a) : 0u; }
uint16_t ee_half(uint32_t a) { return a != 0 && ee_is_valid_addr(a, 2) && a < ee_ram_size() ? ee_read<uint16_t>(a) : 0u; }

// a piece of `n` records of `size` bytes at the pointer in the word `ptr` (the count in the word `count`), when it is sane
void add_records(std::vector<rv::GuardRange>& out, uint32_t ptr, uint32_t count, uint32_t size) {
    const uint32_t p = ee_word(ptr), n = ee_word(count);
    if (p == 0 || n == 0 || n > 0x1000u || p >= ee_game_ram_end() || n * size > ee_game_ram_end() - p) return;  // (a table not set up: none)
    out.push_back({p, p + n * size});
}

// the derived pieces of a table now, and the words they were read from
void derive(const std::string& table_name, std::vector<rv::GuardRange>& out, std::vector<rv::GuardRange>& sources) {
    auto src = [&](uint32_t lo, uint32_t hi) {
        const uint32_t l = ovl_xlate_data(lo);
        sources.push_back({l, l + (hi - lo)});
    };
    switch (derive_kind(table_name)) {
    case Derive::Paths: {  // each path: its count, 12 bytes, then 16-byte points
        // (the level's paths only, below the count: the words past it keep the last levels' pointers; the paths the mods add
        // from the table's end are not followed)
        src(0x160104, 0x16010c);
        src(0x1b04b0, 0x1b0770);
        const uint32_t table = ovl_xlate_data(0x1b04b0);
        const uint32_t count = std::min<uint32_t>(ee_word(ovl_xlate_data(0x160104)), 176);
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t p = ee_word(table + i * 4);
            if (p == 0 || p >= ee_game_ram_end()) continue;
            const uint32_t n = ee_word(p);
            if (n > 0x1000u || 0x10 + n * 0x10 > ee_game_ram_end() - p) continue;
            out.push_back({p, p + 0x10 + n * 0x10});
        }
        break;
    }
    case Derive::Volumes:
        src(0x1600e4, 0x160104);
        add_records(out, ovl_xlate_data(0x1600e4), ovl_xlate_data(0x1600e8), 0x90);
        add_records(out, ovl_xlate_data(0x1600ec), ovl_xlate_data(0x1600f0), 0x80);
        add_records(out, ovl_xlate_data(0x1600f4), ovl_xlate_data(0x1600f8), 0x80);
        add_records(out, ovl_xlate_data(0x1600fc), ovl_xlate_data(0x160100), 0x80);
        break;
    case Derive::Rails:
        src(0x15f70c, 0x15f714);
        add_records(out, ovl_xlate_data(0x15f70c), ovl_xlate_data(0x15f710), 0x20);
        break;
    case Derive::Cameras:
        src(0x15ef50, 0x15ef58);
        add_records(out, ovl_xlate_data(0x15ef50), ovl_xlate_data(0x15ef54), 0x20);
        break;
    case Derive::Emitters:  // the count 0x13f2e0, the pointer 0x13f2e4 (written again by each level's load; pointer 0: none)
        src(0x13f2e0, 0x13f2e8);
        add_records(out, ovl_xlate_data(0x13f2e4), ovl_xlate_data(0x13f2e0), 0x90);
        break;
    case Derive::MobyNative:
    case Derive::Mobys: {  // the moby array: the first 0x15ffd8 to the last 0x15ffe0, both included (0x100 bytes each)
        src(0x15ffd8, 0x15ffe4);
        const uint32_t first = ee_word(ovl_xlate_data(0x15ffd8)), last = ee_word(ovl_xlate_data(0x15ffe0));
        if (first == 0 || last < first || last - first >= (4u << 20) || last + 0x100u > ee_game_ram_end()) break;
        if (derive_kind(table_name) == Derive::Mobys) {
            out.push_back({first, last + 0x100u});
            break;
        }
        for (uint32_t m = first; m <= last; m += 0x100u)
            for (const uint32_t w : kMobyNativeWords) out.push_back({m + w, m + w + 4});
        break;
    }
    case Derive::Zones: {
        src(0x15f600, 0x15f608);
        // the grid (overlay_entry.cpp zone_grid_cell): +0 the masks' offset, +4 the first z, +6 the z count, +8 the z rows'
        // offsets / 4; a row: its first index, its count, then the next level's offsets / 4 (0: none); a cell 0xffff: none,
        // else its 0x80-byte mask's index
        const uint32_t g = ee_word(ovl_xlate_data(0x15f600));
        const uint32_t ram = ee_game_ram_end();
        if (g != 0 && g < ram - 8) {
            // (bounded: while a level loads the pointer may still name the last level's memory; a grid that does not look like
            // one - rows outside the RAM, more than 2^20 cells - gives its header only)
            uint32_t end = g + 8 + 2u * ee_half(g + 6);
            int32_t last = -1;
            uint32_t cells = 0;
            bool sane = ee_half(g + 6) <= 1024;
            const uint32_t nz = sane ? ee_half(g + 6) : 0;
            for (uint32_t z = 0; z < nz && sane; ++z) {
                const uint32_t zr = ee_half(g + 8 + z * 2);
                if (zr == 0) continue;
                const uint32_t yr = g + zr * 4, ny = ee_half(yr + 2);
                cells += ny;
                sane = yr < ram - 4 - ny * 2 && ny <= 1024 && cells <= (1u << 20);
                if (sane) end = std::max(end, yr + 4 + ny * 2);
                for (uint32_t y = 0; y < ny && sane; ++y) {
                    const uint32_t yo = ee_half(yr + 4 + y * 2);
                    if (yo == 0) continue;
                    const uint32_t xr = g + yo * 4, nx = ee_half(xr + 2);
                    cells += nx;
                    sane = xr < ram - 4 - nx * 2 && nx <= 1024 && cells <= (1u << 20);
                    if (sane) end = std::max(end, xr + 4 + nx * 2);
                    for (uint32_t x = 0; x < nx && sane; ++x) {
                        const uint32_t e = ee_half(xr + 4 + x * 2);
                        if (e != 0xffff) last = std::max(last, static_cast<int32_t>(e));
                    }
                }
            }
            const uint32_t masks = g + ee_word(g);
            if (sane && last >= 0 && masks > g && masks < ram && static_cast<uint32_t>(last + 1) * 0x80 <= ram - masks)
                end = std::max(end, masks + static_cast<uint32_t>(last + 1) * 0x80);
            if (sane && end > g && end <= ram) out.push_back({g, (end + 3) & ~3u});
        }
        const uint32_t box = ee_word(ovl_xlate_data(0x15f604));  // its corner, then 8 masks (one per octant)
        if (box != 0 && box < ee_game_ram_end() - 0x410) out.push_back({box, box + 0x410});
        break;
    }
    case Derive::None:
        break;
    }
}

// a mangled name of one of the memory accessors (the compiler's clones, `.isra.0` / `.cold` ..., included): ee_read<T> /
// ee_write<T> for any T (types local to a function too), ee_ram_ptr / _read / _write, ovl_common.h's, ee_regs.h's and vu0m's
// accessors, the bulk copies (mem_copy ...). (The scratchpad's DMA, eer::hw_sw / spr_dma_to ..., keeps its own name: the copy
// is its work)
bool accessor_name(const char* n) {
    if (std::strncmp(n, "_ZN4rac1", 8) != 0) return false;
    if (std::strstr(n, "7ee_readI") != nullptr || std::strstr(n, "8ee_writeI") != nullptr) return true;
    static const char* const kNames[] = {
        "_ZN4rac110ee_ram_ptrE", "_ZN4rac115ee_ram_ptr_readE", "_ZN4rac116ee_ram_ptr_writeE", "_ZN4rac13lbuE", "_ZN4rac12lhE",
        "_ZN4rac13lhuE", "_ZN4rac12lwE", "_ZN4rac13lwuE", "_ZN4rac12ldE", "_ZN4rac14lwc1E", "_ZN4rac12sbE", "_ZN4rac12shE",
        "_ZN4rac12swE", "_ZN4rac12sdE", "_ZN4rac14swc1E", "_ZN4rac11VE", "_ZN4rac11ME", "_ZN4rac15lq_sqE", "_ZN4rac18mem_copyE",
        "_ZN4rac111mem_copy128E", "_ZN4rac110mem_fill32E", "_ZN4rac112mem_clear128E", "_ZN4rac19mem_or128E", "_ZN4rac13eer3lw_E",
        "_ZN4rac13eer4lbu_E", "_ZN4rac13eer4lhu_E", "_ZN4rac13eer3ld_E", "_ZN4rac13eer3sw_E", "_ZN4rac13eer3sh_E", "_ZN4rac13eer3sb_E",
        "_ZN4rac13eer3sd_E", "_ZN4rac13eer2lqE", "_ZN4rac13eer2sqE", "_ZN4rac13eer5lqc2_E", "_ZN4rac13eer5sqc2_E", "_ZN4rac13eer4ldl_E",
        "_ZN4rac13eer4ldr_E", "_ZN4rac13eer3sdlE", "_ZN4rac13eer3sdrE", "_ZN4rac14vu0m4lqc2E", "_ZN4rac14vu0m4sqc2E"};
    for (const char* k : kNames)
        if (std::strncmp(n, k, std::strlen(k)) == 0) return true;
    // the files' own small load / store helpers (an anonymous namespace's: sq3, l3 ... of ovl_1e_1f.cpp and its neighbours)
    if (const char* a = std::strstr(n, "12_GLOBAL__N_1"); a != nullptr) {
        a += 14;
        if (*a == 'L') ++a;  // (internal linkage)
        char* end = nullptr;
        const long len = std::strtol(a, &end, 10);
        static const char* const kLocal[] = {"sq3", "sq3w", "sq4", "sq4f", "l3", "cl3", "ldv", "lq4", "lwf", "rd32", "u16x3", "load_vf", "store_vf"};
        if (end != a && len > 0 && len < 16 && end[len] == 'E')
            for (const char* k : kLocal)
                if (static_cast<long>(std::strlen(k)) == len && std::strncmp(end, k, static_cast<size_t>(len)) == 0) return true;
    }
    return false;
}

// the accessors' out-of-line copies (the compiler's choice per call site; one copy each in the program)
void collect_accessors(void (*add_one)(const void*)) {
    auto add = [add_one](auto fn) { add_one(reinterpret_cast<const void*>(fn)); };
#define RAC1_GUARD_RW(T)                                                                              \
    add(static_cast<T (*)(uint32_t)>(&ee_read<T>));                                                   \
    add(static_cast<void (*)(uint32_t, const T&)>(&ee_write<T>));
    RAC1_GUARD_RW(uint8_t)
    RAC1_GUARD_RW(int8_t)
    RAC1_GUARD_RW(uint16_t)
    RAC1_GUARD_RW(int16_t)
    RAC1_GUARD_RW(uint32_t)
    RAC1_GUARD_RW(int32_t)
    RAC1_GUARD_RW(uint64_t)
    RAC1_GUARD_RW(int64_t)
    RAC1_GUARD_RW(float)
    RAC1_GUARD_RW(double)
    RAC1_GUARD_RW(Vec4)
#undef RAC1_GUARD_RW
    add(&ee_ram_ptr);
    add(&ee_ram_ptr_read);
    add(&ee_ram_ptr_write);
    add(&lbu);
    add(&lh);
    add(&lhu);
    add(&lw);
    add(&lwu);
    add(&ld);
    add(&lwc1);
    add(&sb);
    add(&sh);
    add(&sw);
    add(&sd);
    add(&swc1);
    add(&V);
    add(&M);
    add(&lq_sq);
}

// ---- the scratchpad's data flow (RAC1_BRIDGE_GUARD=spr) ----
// Every scratchpad word carries the last write's tag: the innermost SprScope instance it was made in (0: none), that scope's
// kind, the writing function and the game frame (the base ELF's frame counter 0x15eea4). A read of a word whose writer
// instance is not on the reader's scope stack (or that no scope wrote) is a flow out of the writer's call: counted as
// (writer function, reader function, writer scope kind, reader's innermost scope kind, word, flags). A read whose value
// changed since the word's last seen value with no write seen in between was written by code the guard cannot see (the
// scratchpad's direct users): counted as such, and the word's writer becomes "unseen".
uint64_t mix(uint64_t k) {
    k ^= k >> 33;
    k *= 0xff51afd7ed558ccdull;
    k ^= k >> 33;
    k *= 0xc4ceb9fe1a85ec53ull;
    k ^= k >> 33;
    return k;
}

constexpr uint32_t kSlots = 1u << 19;  // the flows: (writer, reader, word, flags) slots of 4 words
uint8_t* g_census = nullptr;  // the flow file: its header, then the slots
uint64_t* g_slots = nullptr;
const char* const kSprScopeNames[] = {"(none)", "segment_collide_v", "sphere_collide_v", "capsule_collide_v", "mobys_in_sphere_v",
                                       "sphere_mesh_collide", "wad_decompress", "armor_load", "gameplay_load"};
constexpr int kSprScopeKinds = static_cast<int>(sizeof kSprScopeNames / sizeof kSprScopeNames[0]);
constexpr int kMaxScopeDepth = 8;
constexpr uint32_t kSprWords = 0x4000 / 4;
constexpr uint64_t kWriterUnseen = 1;    // (a writer function value no real function has: the anchor's offset is never 1)
constexpr uint64_t kWriterRestored = 2;  // (RAC1_BRIDGE_SPR_RESTORE put the word back after its writer's call)
constexpr uint8_t kFlowPointer = 1, kFlowNextFrame = 2, kFlowLaterFrame = 4, kFlowUnseenWrite = 8, kFlowWrite = 16;  // (16: a write record)

struct SprTag {
    uint32_t serial = 0;  // the innermost scope instance of the last write (0: none)
    uint8_t scope = 0;    // its kind
    bool written = false;
    bool seen_valid = false;
    uint32_t frame = 0;
    uint32_t seen = 0;   // the word's value at its last seen read (an unseen write changes it)
    uint64_t fn = 0;     // the writing function (the anchor's offset)
};
SprTag g_spr_tags[kSprWords];
std::atomic<uint32_t> g_spr_serial{0};
uint32_t g_spr_restore_mask = 0;  // RAC1_BRIDGE_SPR_RESTORE: the scope kinds whose writes are put back when their call returns

struct SprFrame {
    uint32_t serial;
    uint8_t scope;
    std::vector<std::pair<uint16_t, uint32_t>>* undo;  // (restore mode) the words this instance wrote first, their values before
};
struct SprStack {
    SprFrame f[kMaxScopeDepth];
    std::vector<uint16_t> written[kMaxScopeDepth];  // per open scope: the words its call wrote (their values are taken when it
                                                    // returns: a later read of a different value was written by unseen code)
    int depth = 0;
    int lost = 0;  // (deeper than kMaxScopeDepth: not tracked)
};
#if defined(__WIIU__)  // (no thread_local on the Wii U: src/platform/per_thread.h)
platform::PerThread<SprStack, 8> t_spr_per_thread;
#define t_spr (t_spr_per_thread.get())
#else
thread_local SprStack t_spr;
#endif

uint32_t spr_word(uint32_t w) {
    uint32_t v;
    std::memcpy(&v, ee_get_scratchpad_base() + w * 4, 4);
    return v;
}
uint32_t game_frame() {
    const uint8_t* ram = ee_get_ram_base();
    uint32_t v = 0;
    if (ram != nullptr) std::memcpy(&v, ram + 0x0015eea4u, 4);
    return v;
}
bool on_stack_kind(int scope) {
    for (int i = 0; i < t_spr.depth; ++i)
        if (t_spr.f[i].scope == scope) return true;
    return false;
}
bool on_stack(uint32_t serial) {
    for (int i = 0; i < t_spr.depth; ++i)
        if (t_spr.f[i].serial == serial) return true;
    return false;
}

void flow_add(uint64_t writer_fn, uint64_t reader_fn, uint8_t writer_scope, uint8_t reader_scope, uint32_t word, uint8_t flags) {
    const uint64_t meta = static_cast<uint64_t>(word) | (static_cast<uint64_t>(flags) << 16) | (static_cast<uint64_t>(writer_scope) << 24) |
                          (static_cast<uint64_t>(reader_scope) << 32) | (1ull << 63);  // (bit 63: never an empty slot)
    const uint64_t h = mix(writer_fn * 0x9e3779b97f4a7c15ull ^ reader_fn ^ (meta * 0xc2b2ae3d27d4eb4full));
    for (uint32_t i = static_cast<uint32_t>(h) & (kSlots - 1), n = 0; n < 64; ++n, i = (i + 1) & (kSlots - 1)) {
        uint64_t* slot = g_slots + 4 * i;
        uint64_t m = __atomic_load_n(slot + 2, __ATOMIC_ACQUIRE);
        if (m == 0) {
            // (claimed by its meta word, then filled: a reader of the file sees whole slots once the run is over)
            uint64_t zero = 0;
            if (__atomic_compare_exchange_n(slot + 2, &zero, ~0ull, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
                slot[0] = writer_fn;
                slot[1] = reader_fn;
                __atomic_store_n(slot + 2, meta, __ATOMIC_RELEASE);
                __atomic_fetch_add(slot + 3, 1, __ATOMIC_RELAXED);
                return;
            }
            m = zero;
        }
        while (m == ~0ull) m = __atomic_load_n(slot + 2, __ATOMIC_ACQUIRE);  // (another thread filling it)
        if (m == meta && slot[0] == writer_fn && slot[1] == reader_fn) {
            __atomic_fetch_add(slot + 3, 1, __ATOMIC_RELAXED);
            return;
        }
    }
    __atomic_fetch_add(reinterpret_cast<uint64_t*>(g_census + 0x28), 1, __ATOMIC_RELAXED);
}

// (RAC1_BRIDGE_SPR_WATCH=<offset hex>[,<count>]: the first accesses of that word printed with a backtrace: who writes / reads it)
void spr_watch(uint32_t w, const char* what, uint64_t fn, uint8_t scope) {
    static const char* e = std::getenv("RAC1_BRIDGE_SPR_WATCH");
    static const uint32_t word = e != nullptr ? static_cast<uint32_t>(std::strtoul(e, nullptr, 16)) / 4 : ~0u;
    static std::atomic<int> left{e != nullptr && std::strchr(e, ',') != nullptr ? std::atoi(std::strchr(e, ',') + 1) : 6};
    static const char* which = e != nullptr && std::strchr(e, ':') != nullptr ? std::strchr(e, ':') + 1 : "";  // (",n:w" writes, ",n:f" flows)
    if (w != word || (*which == 'w' && what[0] != 'w') || (*which == 'f' && what[0] == 'w') || (*which == 'c' && (scope < 1 || scope > 5)) ||
        left.fetch_sub(1) <= 0)
        return;  // (",n:c": the accesses inside a collision routine's call)
    std::fprintf(stderr, "[bridge-guard] watch +0x%04x: %s by anchor%+lld in scope %s (frame %u; the word's call %u, this thread's innermost %u; value %08x)\n",
                 w * 4, what, static_cast<long long>(fn & (1ull << 47) ? static_cast<int64_t>(fn) - (1ll << 48) : static_cast<int64_t>(fn)),
                 scope < kSprScopeKinds ? kSprScopeNames[scope] : "?", game_frame(), g_spr_tags[w].serial,
                 t_spr.depth > 0 ? t_spr.f[t_spr.depth - 1].serial : 0u, spr_word(w));
    std::fflush(stderr);
    platform::print_backtrace(12);
}

void spr_access(uint32_t addr, uint32_t size, BridgeAccess kind, const void* caller, const void* cfa) {
    const uint32_t off = addr - 0x70000000u;
    if (off >= 0x4000u) return;
    // (the words reached: a write's own size; a host pointer's vector, 16 bytes; a read's - ee_read gives the slow path no
    // size - the word it starts in: a quadword read counts for its first word only)
    const uint32_t bytes = kind == BridgeAccess::Write ? std::max<uint32_t>(size, 1) : kind == BridgeAccess::Pointer ? 16u : 1u;
    const uint32_t first = off / 4, last = std::min<uint32_t>((off + bytes - 1) / 4, kSprWords - 1);
    const uint64_t fn = rv::guard_caller(caller, cfa);
    const uint32_t frame = game_frame();
    const SprFrame* inner = t_spr.depth > 0 ? &t_spr.f[t_spr.depth - 1] : nullptr;
    for (uint32_t w = first; w <= last; ++w) {
        SprTag& tg = g_spr_tags[w];
        if (kind == BridgeAccess::Write) {
            if (inner != nullptr && tg.serial != inner->serial) {
                if (inner->undo != nullptr) inner->undo->push_back({static_cast<uint16_t>(w), spr_word(w)});
                t_spr.written[t_spr.depth - 1].push_back(static_cast<uint16_t>(w));
            }
            tg.serial = inner != nullptr ? inner->serial : 0;
            tg.scope = inner != nullptr ? inner->scope : 0;
            tg.fn = fn;
            tg.frame = frame;
            tg.written = true;
            tg.seen_valid = false;
            spr_watch(w, "write", fn, tg.scope);
            // (the writes too, by scope and function: which words a marked call's own code writes - the oracle's ignore list)
            if (inner != nullptr) flow_add(fn, 0, tg.scope, 0, w, kFlowWrite);
            continue;
        }
        // a read (or a pointer taken: counted as a read, flagged)
        const uint32_t value = spr_word(w);
        uint8_t flags = kind == BridgeAccess::Pointer ? kFlowPointer : 0;
        if (tg.seen_valid && tg.seen != value) {  // (written since by code the guard does not see)
            flags |= kFlowUnseenWrite;
            tg.serial = 0;
            tg.scope = 0;
            tg.fn = kWriterUnseen;
            tg.frame = frame;
            tg.written = true;
        }
        tg.seen = value;
        tg.seen_valid = true;
        if (!tg.written) continue;
        if (tg.serial != 0 && on_stack(tg.serial)) {  // (inside the writer's own call: not a flow)
            spr_watch(w, "read inside the writer's call", fn, inner != nullptr ? inner->scope : 0);
            continue;
        }
        const uint32_t df = frame - tg.frame;
        if (df == 1) flags |= kFlowNextFrame;
        if (df > 1) flags |= kFlowLaterFrame;
        flow_add(tg.fn, fn, tg.scope, inner != nullptr ? inner->scope : 0, w, flags);
        spr_watch(w, "a flow's read", fn, inner != nullptr ? inner->scope : 0);
    }
}

bool spr_wants(uint32_t addr) { return addr - 0x70000000u < 0x4000u; }

// RAC1_BRIDGE_GUARD=spr[:<file>]: the scratchpad's flows (no ranges: the whole scratchpad), with RAC1_BRIDGE_SPR_RESTORE
void spr_started(uint8_t* file, uint64_t* slots, const char* path) {
    g_census = file;
    g_slots = slots;
    if (const char* r = std::getenv("RAC1_BRIDGE_SPR_RESTORE"); r != nullptr && *r != 0) {
        std::stringstream s(r);
        std::string name;
        while (std::getline(s, name, ',')) {
            if (name == "coll") g_spr_restore_mask |= 0x3eu;  // (the five collision routines)
            else if (name == "load") g_spr_restore_mask |= 0x1c0u;  // (wad_decompress, armor_load, gameplay_load)
            else if (name == "all") g_spr_restore_mask |= 0x1feu;
            else
                for (int i = 1; i < kSprScopeKinds; ++i)
                    if (name == kSprScopeNames[i]) g_spr_restore_mask |= 1u << i;
        }
    }
    std::memcpy(file + 0x1c, &g_spr_restore_mask, 4);
    g_spr_scopes_on = true;
    std::fprintf(stderr, "[bridge-guard] spr: the scratchpad's flows in %s%s: the inline memory accessors are off (slow)\n", path,
                 g_spr_restore_mask != 0 ? " (RESTORE: the scopes' scratchpad writes are put back when they return - the game's state changes)" : "");
}

const rv::GuardMode kSprMode{
    .name = "spr",
    .default_file = "bridge_spr.bin",
    .file_kind = "flow",
    .magic = "R1BGSPR1",
    .version = 2,
    .slots = kSlots,
    .slot_words = 4,
    .names = kSprScopeNames,
    .name_count = kSprScopeKinds,
    .started = &spr_started,
    .wants = &spr_wants,
    .access = &spr_access,
};

uint32_t ovl_generation() { return g_ovl_gen; }

}  // namespace

bool g_spr_scopes_on = false;

// orig: (host) see guard.h
void spr_scope_enter(SprScopeId id) {
    const int k = static_cast<int>(id);
    if (t_spr.depth >= kMaxScopeDepth) {
        ++t_spr.lost;
        return;
    }
    SprFrame& f = t_spr.f[t_spr.depth];
    f.serial = g_spr_serial.fetch_add(1, std::memory_order_relaxed) + 1;
    f.scope = static_cast<uint8_t>(k);
    f.undo = (g_spr_restore_mask >> k & 1u) != 0 && !on_stack_kind(k) ? new std::vector<std::pair<uint16_t, uint32_t>> : nullptr;
    t_spr.written[t_spr.depth].clear();
    ++t_spr.depth;
    if (g_census != nullptr && k < 16) __atomic_fetch_add(reinterpret_cast<uint64_t*>(g_census + 0x380 + 8 * k), 1, __ATOMIC_RELAXED);
}

// orig: (host) see guard.h
void spr_scope_leave() {
    if (t_spr.lost > 0) {
        --t_spr.lost;
        return;
    }
    if (t_spr.depth == 0) return;
    SprFrame& f = t_spr.f[--t_spr.depth];
    if (f.undo != nullptr) {  // (restore mode: the words this call wrote, and still holds, put back as they were before it)
        for (const auto& [w, old] : *f.undo) {
            SprTag& tg = g_spr_tags[w];
            if (tg.serial != f.serial) continue;
            std::memcpy(ee_get_scratchpad_base() + w * 4u, &old, 4);
            tg.serial = 0;
            tg.scope = 0;
            tg.fn = kWriterRestored;
            tg.seen = old;
            tg.seen_valid = true;
        }
        delete f.undo;
        f.undo = nullptr;
    }
    // the values this call left (a read that finds another value later: unseen code wrote it in between)
    for (const uint16_t w : t_spr.written[t_spr.depth]) {
        SprTag& tg = g_spr_tags[w];
        if (tg.serial != f.serial) continue;
        tg.seen = spr_word(w);
        tg.seen_valid = true;
    }
}

// orig: (host) see guard.h
// RAC1_BRIDGE_TAINT=2: each marked word's first read outside the drawing printed, with its callers (taint_log below)
static bool g_taint_log = false;

bool bridge_guard_init() {
    rv::GuardGame game{};
    game.default_ranges = "all";
    game.set_names = "coll, ld, zones, tables, spr, all, save, items, sound, player, player_links, view, camera, emitters, stage6";
    game.set = &builtin_set;
    game.address = &ovl_xlate_data;
    game.generation = &ovl_generation;
    game.accessor = &accessor_name;
    game.anchor_name = "rac1_bridge_guard_anchor";
    game.anchor = reinterpret_cast<const void*>(&rac1_bridge_guard_anchor);
    rv::GuardExtra extra{};
    extra.level = &ovl_reloc_level;
    extra.derived = &derived;
    extra.derive = &derive;
    extra.accessors = &collect_accessors;
    extra.mode = &kSprMode;
    const bool on = rv::guard_init(game, extra);
    if (const char* t = std::getenv("RAC1_BRIDGE_TAINT"); on && t != nullptr && std::atoi(t) != 0) {
        g_bridge_taint = true;
        g_taint_log = std::atoi(t) == 2;
        std::fprintf(stderr, "[bridge] taint: only reads outside render_frame of bytes it wrote last are seen\n");
    }
    return on;
}

// ---- the drawing's taint (guard.h) ----
bool g_bridge_taint = false;
bool g_bridge_drawing = false;

namespace {
std::unordered_set<uint32_t> g_taint_logged;
std::mutex g_taint_log_m;
std::atomic<std::thread::id> g_taint_thread{};  // the game frames' thread (the one render_frame_gate runs on)
constexpr size_t kTaintLogMax = 3000;
// a "[taint]" line: the word, and the call stack as offsets from rac1_bridge_guard_anchor (symbolized by adding them to the
// anchor's address from nm and giving those to addr2line -f -C -i -e <binary>)
void taint_log(uint32_t addr) {
    {
        std::scoped_lock lock(g_taint_log_m);
        if (g_taint_logged.size() >= kTaintLogMax || !g_taint_logged.insert(addr >> 2).second) return;
    }
    char line[256];
    int at = std::snprintf(line, sizeof line, "[taint] read 0x%08x:", addr);
#if defined(__linux__)
    void* frames[12];
    const int n = backtrace(frames, 12);
    const auto anchor = reinterpret_cast<intptr_t>(&rac1_bridge_guard_anchor);
    for (int i = 2; i < n && at < static_cast<int>(sizeof line) - 24; ++i)
        at += std::snprintf(line + at, sizeof line - at, " %+lld", static_cast<long long>(reinterpret_cast<intptr_t>(frames[i]) - anchor));
#endif
    at += std::snprintf(line + at, sizeof line - at, "\n");
    std::fwrite(line, 1, static_cast<size_t>(at), stderr);  // (one write a line: other threads' lines are not cut into it)
}
std::vector<uint64_t> g_taint_ram;          // one bit per byte of RAM (grown with it)
uint64_t g_taint_spr[0x4000 / 64] = {};     // the scratchpad's
// the marks of [addr, addr + n): set (`set` 1), cleared (0), or tested (-1: true if any is set)
bool taint_bits(uint32_t addr, uint32_t n, int set) {
    uint64_t* bits;
    uint32_t off;
    if (addr - 0x70000000u < 0x4000u) {
        bits = g_taint_spr;
        off = addr - 0x70000000u;
        n = std::min<uint32_t>(n, 0x4000u - off);
    } else {
        const uint32_t ram = ee_ram_size();
        if (addr >= ram) return false;
        if (g_taint_ram.size() * 64 < ram) g_taint_ram.resize((ram + 63) / 64, 0);
        bits = g_taint_ram.data();
        off = addr;
        n = std::min<uint32_t>(n, ram - off);
    }
    for (uint32_t i = off; i < off + n; ++i) {
        const uint64_t m = 1ull << (i & 63);
        if (set < 0) {
            if (bits[i >> 6] & m) return true;
        } else if (set) {
            bits[i >> 6] |= m;
        } else {
            bits[i >> 6] &= ~m;
        }
    }
    return false;
}
}  // namespace

void bridge_taint_drawing(bool on) {
    g_taint_thread.store(std::this_thread::get_id(), std::memory_order_relaxed);
    g_bridge_drawing = on;
}

bool bridge_taint_pass(uint32_t addr, uint32_t size, BridgeAccess kind) {
    if (std::this_thread::get_id() != g_taint_thread.load(std::memory_order_relaxed)) return false;  // (another thread: drawing)
    const uint32_t n = size == 0 ? 16u : size;  // (a pointer taken: its first 16 bytes)
    if (g_bridge_drawing) {
        if (kind == BridgeAccess::Write) taint_bits(addr, n, 1);
        return false;
    }
    if (kind == BridgeAccess::Write) {
        taint_bits(addr, n, 0);
        return false;
    }
    const bool marked = taint_bits(addr, n, -1);
    if (marked && g_taint_log) taint_log(addr);
    return marked;
}

}  // namespace rac1
