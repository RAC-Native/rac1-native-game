// src/game/net/free_vendor.cpp - free mode's Vendor in a room: free_vendor.h, docs/multiplayer-modes.md 15.4.
#include <game/net/free_vendor.h>

#include <cstdio>

#include <game/hero/hero.h>
#include <game/hero/inventory.h>
#include <game/net/players.h>
#include <game/ovl/ovl.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <game/ovl/player_parts.h>

namespace rac1::mp {

namespace {
constexpr uint32_t kForSale = 0x0015edd0;   // the Vendor's list of the planet: 12 bytes, 0xff ends; bit 0x40 owned
constexpr uint32_t kBolts = 0x0015ed98;
constexpr int32_t kDroneDevice = 0x18;
uint32_t rec(int32_t item) { return OV(0x001c40b0) + static_cast<uint32_t>(item) * 0x18; }  // price +0 / +4, round +8, most +0xe
uint32_t name_of(int32_t item) { return lwu(OV(0x00179ac0) + static_cast<uint32_t>(item) * 0x4c); }  // (the name on the Vendor's monitor: panel_monitor, vendor_draw.cpp)
std::string label_of(uint32_t text) {  // (the game's text record, sub_00203ad8: a C string in EE memory)
    std::string s;
    const uint32_t a = sub_00203ad8(static_cast<int32_t>(text));
    for (uint32_t i = 0; a != 0 && i < 64; ++i) {
        const char c = static_cast<char>(lbu(a + i));
        if (c == 0) break;
        s += c;
    }
    return s;
}
int32_t weapon_price(int32_t item, bool second) { return lw(rec(item) + (second ? 4u : 0u)); }
int32_t round_price(int32_t item, bool pda) { return lhu(rec(item) + (pda ? 0xau : 8u)); }
int32_t most_ammo(int32_t item) { return lhu(rec(item) + 0xe); }
}  // namespace

// as item_list_build (ovl_26_2a.cpp) builds the Vendor's list, with the prices
VendorList free_vendor_list(int player, bool pda) {
    VendorList v;
    v.player = player;
    v.pda = pda;
    v.bolts = static_cast<int32_t>(players_word(player, kBolts));
    const auto owned = [&](int32_t id) {
        const uint32_t a = inventory_view().owned[id].ee_addr();
        return (players_word(player, a & ~3u) >> (a & 3u) * 8 & 0xffu) != 0;
    };
    const auto row = [&](int32_t id, bool ammo) {
        VendorRow r;
        r.item = id;
        r.ammo = ammo;
        r.name = name_of(id);
        r.label = label_of(r.name);
        r.price = ammo ? round_price(id, pda) : weapon_price(id, owned(0x23));
        r.have = static_cast<int32_t>(players_word(player, inventory_view().ammo[id].ee_addr()));
        r.most = most_ammo(id);
        v.rows.push_back(r);
    };
    const auto listed = [&](int32_t id) {
        for (const VendorRow& r : v.rows)
            if (r.item == id) return true;
        return false;
    };
    for (uint32_t i = 0; i < 12; ++i) {
        const uint32_t b = lbu(kForSale + i);
        if (b == 0xff) break;
        const int32_t id = static_cast<int32_t>(b & 0x3f);
        const bool ammo = (b & 0x40) != 0;
        if (ammo ? lhu(rec(id) + 8) == 0 : pda) continue;  // (owned, no rounds sold; a PDA sells no weapon)
        row(id, ammo);
    }
    for (int32_t i = 0; i < 0x25; ++i)
        if (owned(i) && lhu(rec(i) + 8) != 0 && !listed(i)) row(i, true);
    return v;
}

void free_vendor_buy(int player, int32_t item, bool ammo, int32_t count, unsigned long long game_frame, bool pda) {
    player_parts_need(kPartAmmoCounts);
    if (item < 0 || item >= 0x25) return;
    const char* what = "nothing (bolts short, or full)";
    players_run_as(player, [&] {
        const int32_t bolts = lw(kBolts);
        if (ammo) {
            const int32_t most = most_ammo(item);
            if (inventory_view().owned[item] == 0 || count <= 0 || !(inventory_view().ammo[item] < most)) return;
            const int32_t rp = round_price(item, pda);
            if (bolts < rp * count) return;
            if (most < inventory_view().ammo[item]) inventory_view().ammo[item] = static_cast<uint32_t>(most);
            const int32_t got = count - ammo_add(static_cast<uint32_t>(item), count);
            inventory_view().ammo_bought[item] = static_cast<uint32_t>(inventory_view().ammo_bought[item] + got);
            sw(kBolts, static_cast<uint32_t>(bolts - rp * got));
            what = "ammo";
            return;
        }
        const int32_t price = weapon_price(item, inventory_view().owned[0x23] != 0);
        if (inventory_view().owned[item] != 0 || bolts < price) return;
        item_give(item, 1);
        if (item == kDroneDevice) hero_view().byte_1ff5 = 1;
        sw(kBolts, static_cast<uint32_t>(bolts - price));
        what = "the weapon";
    });
    std::fprintf(stderr, "[free] game frame %llu: player %d's Vendor purchase: item %d, %s x%d: %s\n", game_frame, player, item,
                 ammo ? "ammo" : "weapon", count, what);
}

}  // namespace rac1::mp
