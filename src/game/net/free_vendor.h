#pragma once
// src/game/net/free_vendor.h - free mode's Vendor in a room (docs/multiplayer-modes.md 15.4, F5b): what the Vendor sells
// to a player, read from that player's own inventory and bolts, and a purchase made as the original's purchase makes it
// (vendor_update.cpp purchase_buy), run in the buyer's context at a tick on every machine of the room. Only with
// -DRAC1_NET_LOBBY=ON.
#include <cstdint>
#include <string>
#include <vector>

namespace rac1::mp {

struct VendorRow {
    int32_t item = 0;     // the item's id
    bool ammo = false;    // true: its ammo (an owned weapon); false: the weapon itself
    int32_t price = 0;    // a weapon's price, or one round's
    int32_t have = 0;     // the ammo now
    int32_t most = 0;     // the most ammo
    uint32_t name = 0;    // the name's text id (the item text table)
    std::string label;    // the name in the game's language (its text, read at the list's making)
};
struct VendorList {
    int player = 0;
    bool pda = false;     // its PDA's: ammo only, at the PDA's prices
    int32_t bolts = 0;
    std::vector<VendorRow> rows;
};

// the list for player `player` now, at a frame boundary: read from its context, nothing written (this machine alone asks)
VendorList free_vendor_list(int player, bool pda = false);
// the purchase, as the original's: a weapon (its price, item_give equipped, the drone device's flag) or `count` rounds
// of its ammo (up to the most, paid by the rounds got); nothing when the bolts fall short. In player `player`'s context,
// at a tick on every machine of the room (net_play: kind kVendorAction)
void free_vendor_buy(int player, int32_t item, bool ammo, int32_t count, unsigned long long game_frame, bool pda = false);

// a room's action numbered with the progress events (F4d): this kind, id = player << 16 | item << 8 | pda << 1 | ammo, value = count
// (pda: only where SessionFix::kOwnVendor is agreed, the only way a PDA opens the page; 0.9.2 reads bit 0 alone)
constexpr uint16_t kVendorAction = 0x100;

}  // namespace rac1::mp
