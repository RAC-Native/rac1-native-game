#include <game/net/room_menu_zones.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include <game/hero/hero.h>
#include <game/level/level_registry.h>
#include <game/net/players.h>
#include <game/ovl/ovl.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/level/host_layout.h>

namespace rac1::mp {

namespace {
struct Zone {
    uint32_t at, size;
};

// What the pause menu with its pages, the map, the Vendor's screens and the save slots' page write outside the chain's buffers: NTSC-U Veldin's
// addresses. First our pages' and the game's fixed data, the same on every level.
constexpr Zone kFixed[] = {
    {0x000f0000, 0x200},   // the options (advanced.cpp), read by the world
    {0x000f2000, 0x40},    // the picture's (graphics.cpp)
    {0x0012f4a0, 0x2e0},   // the library's (its random numbers among them), a scratch word of the menu's
    {0x00133280, 0x400}, {0x00134280, 0x400}, {0x00135280, 0x400}, {0x00136280, 0x400}, {0x00137280, 0x500},  // the sound commands on their way
    {0x0013c940, 0x360},   // pad 1
    {0x0013d290, 0xf8},    // the memory card's machine: the page of a player's own save slots fills it
    {0x0013e500, 0xde0},   // the sounds' slots and emitters
    {0x001418e0, 0x20},    // the quick select's uses
    {0x001516d0, 0x90}, {0x001518e0, 0x20},  // the streams, the disc's reads
    {0x0015ebc0, 0x340},   // the player's: what is owned, the bolts, the options
};
// The level's data (the game's own, 0x15ef00..0x1ea9a0: elsewhere on each level, OV).
constexpr Zone kLevel[] = {
    {0x0015f3f8, 0x80}, {0x0015f560, 0xc0}, {0x0015f660, 0x10}, {0x0015f720, 0x20}, {0x0015f960, 0x20}, {0x0015fa60, 0x60}, {0x0015ffbc, 0x60}, {0x00160170, 0x120},
    {0x001603f8, 0x10}, {0x001607e0, 0x20}, {0x00160bf0, 0x10}, {0x00160f60, 0x20}, {0x00161180, 0x60}, {0x00161e00, 0x40},
    {0x00165e80, 0x130}, {0x00166bf0, 0x410},
    {0x0016c838, 0x10}, {0x0016ca40, 0x520}, {0x0016d180, 0x2d0}, {0x0016d520, 0x40},
    {0x00173e00, 0x30}, {0x00173e50, 0x10},
    {0x00179430, 0x10}, {0x0017c480, 0x600} /* the poses of what the menus' hero holds */, {0x0017dc40, 0x760} /* the HUD's elements */, {0x0017e4d8, 0x20},
    {0x00160008, 0x10}, {0x00180240, 0x40}, {0x00184200, 0x20}, {0x00184300, 0x1a0}, {0x001849c0, 0x22b0} /* the goals and the map's markers, every planet's */, {0x00186d10, 0x20},
    {0x0018ecc0, 0x2000}, {0x00196cc0, 0x140},  // (the poses kept while one animation turns into another: the first 4 of 16, room_zones_begin)
    {0x00196e00, 0x500}, {0x00197300, 0x380}, {0x0019a280, 0x380}, {0x0019a980, 0xe00},  // (the mobys' classes: item_class_load's three tables)
    {0x00199e80, 0x400}, {0x0019a600, 0x380},  // (the pass's textures: each one's place in the video memory, the groups drawn)
    {0x001aba00, 0x10}, {0x001ac200, 0x10}, {0x001b2400, 0x3660} /* the menus' pages */, {0x001b6120, 0x500} /* the galactic map */, {0x001b6930, 0x80},
    {0x001b9cf0, 0x500}, {0x001ba3b0, 0x20}, {0x001c12a0, 0x40}, {0x001c2800, 0x370}, {0x001c4050, 0x10}, {0x001ca4c0, 0x2a0} /* the Vendor's screens */,
    {0x001cad10, 0x10},
};
constexpr uint32_t kStack = 0x01ffe800, kStackEnd = 0x01fff000;  // the EE stack's part under a game step's calls
constexpr uint32_t kSpr = 0x70000000, kSprSize = 0x4000;
// Blocks that only our menu pages use, their texts and their entries, made again as a page is shown: they need not change places.
constexpr Zone kPagesOnly[] = {
    {0x000d9000, 0x6000}, {0x000f0200, 0x1e00}, {0x000f2040, 0x7fc0}, {0x000fa200, 0x3e00},
};

// The menu's own two chain buffers with what menu_page_start puts behind them (its texts' pages, the picture kept), as long as a level's, and its own
// two of item_class_load's: memory above the game's that nothing else has on this machine.
#if defined(__WIIU__)
constexpr uint32_t kOwn = 0x03c00000;
#else
constexpr uint32_t kOwn = host_layout::STAGING;  // (testing: no level is read while a menu is up)
#endif
constexpr uint32_t kChain = 0x160000, kItem = 0x18000, kMobys = 2 * kChain + 2 * kItem, kOwnSize = kMobys + 4 * 0x180;

struct State {
    std::vector<Zone> list;       // where they are on this level, 32 bytes at a time, in order
    std::vector<uint32_t> aside;  // the bytes not in place, zone by zone, the scratchpad's last
    uint32_t loads = 0;           // the level loads when it was made
    std::vector<uint8_t> world, world_spr;  // testing: the whole memory before the visit
} z;

bool testing() {
    static const bool on = std::getenv("RAC1_ROOM_MENU_CHECK") != nullptr && std::atoi(std::getenv("RAC1_ROOM_MENU_CHECK")) != 0;
    return on;
}

// the zones' places on this level and for this player: sorted, whole 32 byte lines, the ones that touch or nearly made one
void list_make(int player) {
    std::vector<Zone> l(std::begin(kFixed), std::end(kFixed));
    if (ovl_has_extents()) {
        // (from the level's side, a word at a time: a zone may lie in two blocks that the level moved apart)
        for (uint32_t a = 0x0015ef00; a < 0x001eaa00; a += 4) {
            const uint32_t v = ovl_data_to_veldin(a);
            if (v == 0) continue;
            for (const Zone& k : kLevel) {
                if (v < k.at || v >= k.at + k.size) continue;
                if (!l.empty() && l.back().at + l.back().size == a) l.back().size += 4;
                else l.push_back({a, 4});
                break;
            }
        }
    } else {
        for (const Zone& k : kLevel) l.push_back({ovl_xlate_data(k.at), k.size});
    }
    // The HUD's heap, elsewhere on each level: of its data's header the blocks that are loaded and their places in the IOP, the tables of its palettes
    // and pictures (where in the GS memory each was put: hud_tex_upload_set), and the menus' own 40 mobys with what is theirs.
    const uint32_t head = lwu(OV(0x0017e4d8) + 0x18), palettes = head + lwu(head + 0xc);
    uint32_t pictures = 0;
    for (uint32_t set = 0; set < 8; ++set) pictures = std::max(pictures, lwu(head + 0x34 + set * 4));
    l.push_back({head + 0x60, 0x40});
    l.push_back({palettes, head + lwu(head + 0x10) + pictures * 8 - palettes});
    l.push_back({lwu(OV(0x0015fa70)), 40 * 0x100});
    l.push_back({lwu(OV(0x0015fa7c)), 40 * 0x80});
    l.push_back({kStack, kStackEnd - kStack});
    // the hero's class: a byte of it the menu keeps for itself, and where its page hooks the sequences it reads (hero_anim_update, hero_anim_extra_load)
    const auto class_at = [](uint32_t cls) { return lwu(OV(0x00197300) + lbu(OV(0x00197bc0) + cls) * 4); };
    if (const uint32_t c = class_at(0); c != 0) {
        l.push_back({c, 0x20});
        l.push_back({c + 0x48 + lbu(c + 0xc) * 4, 0x80});
    }
    for (uint32_t i = 0; i < 20; ++i) {
        const uint32_t e = OV(0x001b9ad8) + i * 8;
        if (const uint32_t c = class_at(lwu(e)); c != 0) l.push_back({c + 0x48 + lwu(e + 4) * 4, 4});
    }
    // the class of the head above the Vendor: its screens hook the sequences they read (vendor_seqs_unpack)
    if (const uint32_t c = class_at(0xc); c != 0) l.push_back({c + 0x48, 0x40});
    players_context_zones(player, [&](uint32_t at, uint32_t size) { l.push_back({at, size}); });
    for (Zone& k : l) {
        const uint32_t end = (k.at + k.size + 31) & ~31u;
        k.at &= ~31u;
        k.size = end - k.at;
    }
    std::sort(l.begin(), l.end(), [](const Zone& a, const Zone& b) { return a.at < b.at; });
    z.list.clear();
    for (const Zone& k : l) {
        if (!z.list.empty() && k.at <= z.list.back().at + z.list.back().size + 32)
            z.list.back().size = std::max(z.list.back().at + z.list.back().size, k.at + k.size) - z.list.back().at;
        else z.list.push_back(k);
    }
}

void words_swap(uint32_t* a, uint32_t* b, size_t n) {
    for (size_t i = 0; i < n; i += 8) {
        const uint32_t a0 = a[i], a1 = a[i + 1], a2 = a[i + 2], a3 = a[i + 3], a4 = a[i + 4], a5 = a[i + 5], a6 = a[i + 6], a7 = a[i + 7];
        a[i] = b[i], a[i + 1] = b[i + 1], a[i + 2] = b[i + 2], a[i + 3] = b[i + 3];
        a[i + 4] = b[i + 4], a[i + 5] = b[i + 5], a[i + 6] = b[i + 6], a[i + 7] = b[i + 7];
        b[i] = a0, b[i + 1] = a1, b[i + 2] = a2, b[i + 3] = a3, b[i + 4] = a4, b[i + 5] = a5, b[i + 6] = a6, b[i + 7] = a7;
    }
}
void exchange() {
    size_t at = 0;
    for (const Zone& k : z.list) {
        words_swap(static_cast<uint32_t*>(ee_ram_ptr_range(k.at, k.size, true)), z.aside.data() + at, k.size / 4);
        at += k.size / 4;
    }
    words_swap(static_cast<uint32_t*>(ee_ram_ptr_range(kSpr, kSprSize, true)), z.aside.data() + at, kSprSize / 4);
}

// The menu's own buffers of item classes: the world goes on loading into its two. The classes there now are unpacked again into the menu's.
void items_take() {
    const uint32_t world = lwu(OV(0x00173e10));
    const auto last = static_cast<int32_t>(lwu(OV(0x00160010)) != 0);
    uint32_t cls[2] = {0, 0};
    bool has[2] = {false, false};
    for (int32_t k = 0; k < lw(OV(0x00160008)); ++k) {
        const uint32_t c = lwu(OV(0x001afbc0) + static_cast<uint32_t>(k) * 4);
        const uint32_t at = lwu(OV(0x00197300) + lbu(OV(0x00197bc0) + c) * 4) - world;
        if (at == 0 || at == kItem) cls[at / kItem] = c, has[at / kItem] = true;
    }
    sw(OV(0x00173e10), kOwn + 2 * kChain);
    sw(OV(0x0016000c), 0xffffffffu);
    for (const int32_t b : {last ^ 1, last})
        if (has[b]) item_class_load(cls[b], b);
}

void check_before() {
    const uint8_t* const ram = ee_get_ram_base();
    z.world.assign(ram, ram + host_layout::EE_END);
    const auto* const spr = static_cast<const uint8_t*>(ee_ram_ptr_read(kSpr));
    z.world_spr.assign(spr, spr + kSprSize);
}
std::map<uint32_t, int> g_missed;  // (a word's address -> the visits that left it changed)
void check_after() {
    if (z.world.empty()) return;
    const uint8_t* const ram = ee_get_ram_base();
    const auto passed = [](uint32_t a) {
        if (room_zones_own(a)) return true;
        for (const Zone& k : kPagesOnly)
            if (a >= k.at && a < k.at + k.size) return true;
        return false;
    };
    for (uint32_t page = 0; page < host_layout::EE_END; page += 4096) {
        if (std::memcmp(ram + page, z.world.data() + page, 4096) == 0) continue;
        for (uint32_t a = page; a < page + 4096; a += 4)
            if (std::memcmp(ram + a, z.world.data() + a, 4) != 0 && !passed(a)) ++g_missed[a];
    }
    const uint8_t* const spr = static_cast<const uint8_t*>(ee_ram_ptr_read(kSpr));
    for (uint32_t a = 0; a < kSprSize; a += 4)
        if (std::memcmp(spr + a, z.world_spr.data() + a, 4) != 0) ++g_missed[kSpr + a];
    z.world.clear();
}
// (a menu closed: what its visits left changed, a run of words a line)
void check_say() {
    const uint32_t hud = lwu(OV(0x00173e0c));
    size_t runs = 0;
    for (auto i = g_missed.begin(); i != g_missed.end();) {
        const uint32_t a = i->first;
        uint32_t last = a;
        int most = 0;
        for (; i != g_missed.end() && i->first - last <= 32; ++i) last = i->first, most = std::max(most, i->second);
        const uint32_t v = a < kSpr ? ovl_data_to_veldin(a) : 0;
        std::printf("[menu-zones] left changed: %08x..%08x %u bytes, %d visits (Veldin's %08x%s)\n", a, last + 4, last + 4 - a, most, v,
                    a >= hud && a < hud + 0x100000 ? (", the HUD's heap +0x" + [](uint32_t o) { char t[16]; std::snprintf(t, sizeof t, "%x", o); return std::string(t); }(a - hud)).c_str() : "");
        ++runs;
    }
    std::printf("[menu-zones] a menu closed: %zu places left changed\n", runs);
    std::fflush(stdout);
    g_missed.clear();
}
}  // namespace

bool room_zones() {
#if defined(__WIIU__)
    return true;
#else
    static const bool on = std::getenv("RAC1_ROOM_MENU_ZONES") != nullptr && std::atoi(std::getenv("RAC1_ROOM_MENU_ZONES")) != 0;
    return on;
#endif
}
bool room_zones_own(uint32_t at) { return at - kOwn < kOwnSize; }

bool room_zones_take(int player) {
    if (!ee_is_valid_addr(kOwn, kOwnSize)) return false;
    if (testing()) check_before();
    list_make(player);
    z.loads = lvd::registry_loads();
    size_t n = kSprSize / 4;
    for (const Zone& k : z.list) n += k.size / 4;
    z.aside.resize(n);
    size_t at = 0;
    for (const Zone& k : z.list) {
        std::memcpy(z.aside.data() + at, ee_ram_ptr_range(k.at, k.size, false), k.size);
        at += k.size / 4;
    }
    std::memcpy(z.aside.data() + at, ee_ram_ptr_range(kSpr, kSprSize, false), kSprSize);
    static bool said = false;
    if (!said || testing()) std::printf("[menu-zones] %zu places, %zu bytes kept twice\n", z.list.size(), n * 4);
    said = true;
    // the menu's own chain, from its first byte
    sw(OV(0x00173e04), kOwn);
    sw(OV(0x00173e08), kOwn + kChain);
    if (lwu(OV(0x001611cc)) > kChain) sw(OV(0x001611cc), kChain);
    sub_002a07f8();
    g_moby_grid_apart = true;  // (the menus' mobys stay out of the world's grid: nothing in a menu looks for one near)
    items_take();
    return true;
}
// What the menu starts without: something in its hero's hand (the menus close that slot themselves before they load a class into the item buffers, and
// would retire the world's moby), and the world's poses kept for an animation (its hero and what it holds take the first places).
void room_zones_begin(bool vendor) {
    mem_fill32(OV(0x00196cc0), 0, 0x40);
    if (vendor) {  // (its screens make their own Vendor's moby: in a table of four, theirs, where the pause menu puts its own in place)
        mem_fill32(kOwn + kMobys, 0, 4 * 0x180);
        sb(kOwn + kMobys + 0x20, 0xff);
        sw(OV(0x0015ffdc), kOwn + kMobys);
        sw(OV(0x0015ffe0), kOwn + kMobys + 3 * 0x100);
        sw(OV(0x0015ffe8), kOwn + kMobys + 4 * 0x100);
    }
    hero_view().slots[0].state = 0;
    hero_view().slots[0].item = 0;
    hero_view().slots[0].moby = 0;
    hero_view().slots[0].moby_2 = 0;
}
bool room_zones_swap() {
    if (z.aside.empty() || z.loads != lvd::registry_loads()) return false;
    const bool out = !z.world.empty();
    if (testing() && !out) check_before();
    exchange();
    g_moby_grid_apart = !g_moby_grid_apart;
    if (out) check_after();
    return true;
}
void room_zones_drop() {
    g_moby_grid_apart = false;
    if (testing() && !z.list.empty()) check_say();
    z.list.clear();
    z.aside.clear();
    z.aside.shrink_to_fit();
    z.world.clear();
}

}  // namespace rac1::mp
