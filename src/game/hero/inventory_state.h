#ifndef RAC1_GAME_HERO_INVENTORY_STATE_H
#define RAC1_GAME_HERO_INVENTORY_STATE_H
// The inventory's storage (inventory.h is its view): RAC1_INVENTORY=native keeps it in a host copy, ee (the default) in EE
// memory at its four pieces (0x13d428 .. 0x13d50c, 0x13dd70 .. 0x13df33, 0x13e520 .. 0x13e547, 0x141ea0 .. 0x141ebf). In
// native the EE bytes are only an image of the copy:
//   - written whole by inventory_state_flush() where something reads or copies EE memory: the RAM hash (RAC1_RAMHASH), the
//     debug menu's state snapshot, a plugin's callback (its inline reads of api->ram), the save code before it reads the
//     save's items (save_block_write, the save registry's reads), the oracle after each compared port run;
//   - read whole into the copy by inventory_state_import() where EE memory was written from outside: the main executable's
//     image loaded (the start, a return to the title), a state snapshot loaded, the oracle before each port run;
//   - read in part by inventory_state_ee_written() after a write the game's code does not make through the view: the
//     save's read of an item (save_block_read, the save registry's writes), the SDK's raw writes api->sw / sh / sb / swf
//     (InventoryEeWrite).
// Every one of these runs inside a BridgeScope (the guard counts it apart). In ee each is a no-op.
// RAC1_INVENTORY_CHECK=1 (with native): at each flush and at the end the image is compared with what the last flush (or
// import, or pull) left in it: a byte changed in between was written by something that bypassed the view and was not
// pulled ("[inventory] differs" lines, the first 20 printed, all counted); the report at the end gives the count.
#include <game/bridge/guard.h>

#include <cstdint>
#include <optional>

namespace rac1 {

// orig: (host) RAC1_INVENTORY=native
bool inventory_state_native();
// orig: (host) the host copy written to its EE image (native only)
void inventory_state_flush();
// orig: (host) the host copy taken from its EE image (native only)
void inventory_state_import();
// orig: (host) `n` bytes at EE `a` were written from outside the view: the part inside the inventory taken into the host
// copy (native only)
void inventory_state_ee_written(uint32_t a, uint32_t n);
// orig: (host) `n` bytes at EE `a` overlap the inventory's pieces
bool inventory_state_overlaps(uint32_t a, uint32_t n);
// orig: (host) a write the view does not make (a plugin's raw store, the save's read of an item): inside the inventory
// (native only) it runs inside a BridgeScope, and its bytes are taken into the host copy when it ends; elsewhere, and in
// ee, nothing
class InventoryEeWrite {
public:
    InventoryEeWrite(uint32_t a, uint32_t n) : a_(a), n_(n) {
        if (inventory_state_native() && inventory_state_overlaps(a, n)) scope_.emplace();
    }
    ~InventoryEeWrite() {
        if (scope_) inventory_state_ee_written(a_, n_);
    }
    InventoryEeWrite(const InventoryEeWrite&) = delete;
    InventoryEeWrite& operator=(const InventoryEeWrite&) = delete;

private:
    uint32_t a_, n_;
    std::optional<BridgeScope> scope_;
};

// orig: (host) a read the view does not make (the save code's copy of an item): inside the inventory (native only) its EE
// image is made current first (a flush) and the read runs inside a BridgeScope; elsewhere, and in ee, nothing
class InventoryEeRead {
public:
    InventoryEeRead(uint32_t a, uint32_t n) {
        if (inventory_state_native() && inventory_state_overlaps(a, n)) {
            scope_.emplace();
            inventory_state_flush();
        }
    }
    InventoryEeRead(const InventoryEeRead&) = delete;
    InventoryEeRead& operator=(const InventoryEeRead&) = delete;

private:
    std::optional<BridgeScope> scope_;
};

// orig: (host) the oracle's original side: while one is alive the view reads and writes EE memory in both modes (the
// interpreter runs the original's code on EE memory; a host hook it calls must see the same bytes)
class InventoryEeOnly {
public:
    InventoryEeOnly();
    ~InventoryEeOnly();
    InventoryEeOnly(const InventoryEeOnly&) = delete;
    InventoryEeOnly& operator=(const InventoryEeOnly&) = delete;

private:
    bool was_;
};

// orig: (host) the game's end: the "[inventory]" summary (native only): flushes, imports, pulls, accesses outside the
// pieces, the check's differences
void inventory_state_report();

}  // namespace rac1

#endif  // RAC1_GAME_HERO_INVENTORY_STATE_H
