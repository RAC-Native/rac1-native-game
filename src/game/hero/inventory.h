#ifndef RAC1_GAME_HERO_INVENTORY_H
#define RAC1_GAME_HERO_INVENTORY_H
// The hero's weapons and items (`Inventory`): the ammo, the owned and "given" flags, the three per-item counters of the
// ammo, the gold weapons and the quick-select ring, by item id. In the original they are four pieces of the main
// executable's data, at the same address on every level (the save's items 9, 10, 11, 1000 .. 1002, 30 and 13).
// `inventory_view()` reads and writes them by name.
//
// The view holds no address in its interface: an item's value is reached by the item's id (`inventory_view().ammo[id]`),
// a ring entry by its index. Where the bytes live is known only to the implementation below:
//   ee      (the default) EE memory at the original's address; every read and write is the original's, through the same EE
//           accessor (a byte through lbu / sb, a word through lw / lwu / sw, a block through mem_copy);
//   native  RAC1_INVENTORY=native: a host copy of the four pieces (inventory_state.cpp); the EE bytes are written from it
//           only by inventory_state_flush() where something looks at EE memory, and read into it by
//           inventory_state_import() / inventory_state_ee_written() where something writes them from outside
//           (inventory_state.h lists the places).
//   inventory_view().owned[id]              the field's value, read now (operator T); .as<U>() reads the same bytes as U
//   inventory_view().owned[id] = v          the field written (v converted as the EE store converts it)
//   inventory_view().ammo.copy_out(dst, n)  the first n bytes of an array copied to EE `dst` (mem_copy in ee);
//   inventory_view().ammo.copy_in(src, n)   and back from EE `src`
//   inventory_view().ammo[id].ee_addr()     the field's EE address, the token a HUD counter keeps;
//   InventoryView::at<T>(ee)                the value back from such a token (an address outside the four pieces reaches EE
//                                           memory in both modes)
// An index past an array's end reaches the bytes after it, as in the original: inside the same piece the host copy holds
// them (the ammo's 38th word is the first four owned flags), outside the pieces EE memory (counted in native).
// A field object is not copied: `auto x = inventory_view().ammo[i]` does not compile (a copy would read later); read into
// a value of the field's type instead.
//
// Names: from the comments of ammo_pickup.cpp, quick_select.cpp, pause_menu_items.cpp, overlay_init.cpp's item_give, the
// vendor's files and ovl_23.cpp's ammo take.
#include <game/ovl/ovl_common.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

namespace rac1 {

constexpr int32_t kInventoryItems = 37;  // the item ids 0 .. 0x24

// The four pieces as the host copy holds them: each piece's members at the same distances as in EE memory.
struct Inventory {
    // EE 0x13d428 .. 0x13d50c
    int32_t ammo[kInventoryItems];         // +0x000 EE 0x13d428 the ammo of each item
    uint8_t pad_094[0x4];                  // +0x094 EE 0x13d4bc
    uint8_t owned[kInventoryItems];        // +0x098 EE 0x13d4c0 the item is owned (0x23: the vendor's second prices)
    uint8_t pad_0bd[0x3];                  // +0x0bd EE 0x13d4e5
    uint8_t given[kInventoryItems];        // +0x0c0 EE 0x13d4e8 the item was given once (item_give sets it with owned)
    uint8_t pad_0e5[0x3];                  // +0x0e5 (not part of the piece)
    // EE 0x13dd70 .. 0x13df33
    int32_t ammo_bought[kInventoryItems];  // +0x0e8 EE 0x13dd70 the ammo bought from the vendor, of each item
    uint8_t pad_17c[0x4];                  // +0x17c EE 0x13de04
    int32_t ammo_gained[kInventoryItems];  // +0x180 EE 0x13de08 the ammo picked up (ammo pickups and crates), of each item
    uint8_t pad_214[0x4];                  // +0x214 EE 0x13de9c
    int32_t ammo_spent[kInventoryItems];   // +0x218 EE 0x13dea0 the ammo taken by the item's use, of each item
    // EE 0x13e520 .. 0x13e547
    uint8_t gold[0x28];                    // +0x2ac EE 0x13e520 the item's gold version is owned
    // EE 0x141ea0 .. 0x141ebf
    uint32_t ring[8];                      // +0x2d4 EE 0x141ea0 the quick-select ring's eight items (0 none)
};
static_assert(sizeof(Inventory) == 0x2f4);
static_assert(offsetof(Inventory, ammo) == 0x000);
static_assert(offsetof(Inventory, owned) == 0x098);
static_assert(offsetof(Inventory, given) == 0x0c0);
static_assert(offsetof(Inventory, ammo_bought) == 0x0e8);
static_assert(offsetof(Inventory, ammo_gained) == 0x180);
static_assert(offsetof(Inventory, ammo_spent) == 0x218);
static_assert(offsetof(Inventory, gold) == 0x2ac);
static_assert(offsetof(Inventory, ring) == 0x2d4);

// The view's implementation.
namespace inventory_detail {
constexpr uint32_t kSize = sizeof(Inventory);
// One piece: its EE address, its place in the host copy, its size
struct Piece {
    uint32_t ee, off, size;
};
inline constexpr Piece kPieces[4] = {
    {0x0013d428u, offsetof(Inventory, ammo), 0xe5},
    {0x0013dd70u, offsetof(Inventory, ammo_bought), 0x1c4},
    {0x0013e520u, offsetof(Inventory, gold), 0x28},
    {0x00141ea0u, offsetof(Inventory, ring), 0x20},
};
// Each member's EE address
inline constexpr uint32_t kEeAmmo = 0x0013d428u, kEeOwned = 0x0013d4c0u, kEeGiven = 0x0013d4e8u, kEeAmmoBought = 0x0013dd70u,
                          kEeAmmoGained = 0x0013de08u, kEeAmmoSpent = 0x0013dea0u, kEeGold = 0x0013e520u, kEeRing = 0x00141ea0u;
static_assert(kEeOwned - kEeAmmo == offsetof(Inventory, owned) - offsetof(Inventory, ammo));
static_assert(kEeGiven - kEeAmmo == offsetof(Inventory, given) - offsetof(Inventory, ammo));
static_assert(kEeAmmoGained - kEeAmmoBought == offsetof(Inventory, ammo_gained) - offsetof(Inventory, ammo_bought));
static_assert(kEeAmmoSpent - kEeAmmoBought == offsetof(Inventory, ammo_spent) - offsetof(Inventory, ammo_bought));
static_assert(kEeGiven + kInventoryItems == kPieces[0].ee + kPieces[0].size);
static_assert(kEeAmmoSpent + kInventoryItems * 4 == kPieces[1].ee + kPieces[1].size);
static_assert(kPieces[1].off + kPieces[1].size == offsetof(Inventory, gold));
static_assert(kPieces[3].off + kPieces[3].size == kSize);

// RAC1_INVENTORY=native
extern bool g_native;
// the host copy (native)
struct alignas(16) Image {
    uint8_t bytes[kSize];
};
extern Image g_image;
// an access the host copy does not hold (an address outside the four pieces): EE memory, counted
[[gnu::cold]] void fallback(uint32_t ee);
// The host copy's bytes for `n` bytes at EE `a` (native, inside a piece), else null (ee, or outside: EE memory; counted
// unless kAny, an address that may lie anywhere)
template <bool kAny = false>
[[gnu::always_inline]] inline uint8_t* native_at(uint32_t a, uint32_t n) {
    if (__builtin_expect(!g_native, true)) return nullptr;
    for (const Piece& p : kPieces)
        if (n <= p.size && a - p.ee <= p.size - n) return g_image.bytes + p.off + (a - p.ee);
    if (!kAny) fallback(a);
    return nullptr;
}
template <typename T>
using Stored = std::conditional_t<sizeof(T) <= 4, uint32_t, uint64_t>;
// A read of the field at EE `a` as T, through the EE accessor the original uses for T (ee) or from the host copy.
template <typename T, bool kAny = false>
[[gnu::always_inline]] inline T load(uint32_t a) {
    if (const uint8_t* p = native_at<kAny>(a, sizeof(T))) {
        T v;
        std::memcpy(&v, p, sizeof(T));
        return v;
    }
    if constexpr (std::is_same_v<T, int32_t>) return lw(a);
    else if constexpr (std::is_same_v<T, uint32_t>) return lwu(a);
    else if constexpr (std::is_same_v<T, uint8_t>) return lbu(a);
    else static_assert(sizeof(T) == 0, "no EE load for this type");
}
// A write of the field at EE `a` (T its type): sw / sb by its size, the value given as those take it (native: the same
// bytes into the host copy).
template <typename T, bool kAny = false>
[[gnu::always_inline]] inline void store(uint32_t a, Stored<T> v) {
    if (uint8_t* p = native_at<kAny>(a, sizeof(T))) {
        const T t = static_cast<T>(v);
        std::memcpy(p, &t, sizeof(T));
        return;
    }
    if constexpr (sizeof(T) == 4) sw(a, v);
    else if constexpr (sizeof(T) == 1) sb(a, v);
    else static_assert(sizeof(T) == 0, "no EE store for this type");
}
// `n` bytes from the inventory at EE `a` to EE `dst` (mem_copy in ee)
[[gnu::always_inline]] inline void copy_out(uint32_t dst, uint32_t a, uint32_t n) {
    if (const uint8_t* p = native_at(a, n)) {
        for (uint32_t i = 0; i < n; ++i) sb(dst + i, p[i]);
        return;
    }
    mem_copy(dst, a, static_cast<int32_t>(n));
}
// `n` bytes from EE `src` into the inventory at EE `a` (mem_copy in ee)
[[gnu::always_inline]] inline void copy_in(uint32_t a, uint32_t src, uint32_t n) {
    if (uint8_t* p = native_at(a, n)) {
        for (uint32_t i = 0; i < n; ++i) p[i] = lbu(src + i);
        return;
    }
    mem_copy(a, src, static_cast<int32_t>(n));
}
}  // namespace inventory_detail

// A field of type T (kAny: reached by an EE address that may lie outside the inventory).
template <typename T, bool kAny = false>
class InvScalar {
public:
    using Stored = inventory_detail::Stored<T>;
    [[gnu::always_inline]] constexpr explicit InvScalar(uint32_t ee) : ee_(ee) {}
    InvScalar(const InvScalar&) = delete;
    InvScalar(InvScalar&&) = delete;
    // the value, read now
    [[gnu::always_inline]] operator T() const { return inventory_detail::load<T, kAny>(ee_); }
    // the same bytes read as U (the original's other load of the field)
    template <typename U>
    [[gnu::always_inline]] U as() const {
        static_assert(sizeof(U) == sizeof(T));
        return inventory_detail::load<U, kAny>(ee_);
    }
    // the field written
    [[gnu::always_inline]] const InvScalar& operator=(Stored v) const {
        inventory_detail::store<T, kAny>(ee_, v);
        return *this;
    }
    // another field's value written into this one (read first, then written)
    [[gnu::always_inline]] const InvScalar& operator=(const InvScalar& o) const { return *this = static_cast<Stored>(static_cast<T>(o)); }
    // the field's EE address: the token a HUD counter keeps (it reads the value back through InventoryView::at); not a
    // place to read (in native the EE bytes are stale between flushes)
    [[gnu::always_inline]] uint32_t ee_addr() const { return ee_; }

private:
    uint32_t ee_;
};

// An array of fields of type T, one per item id (or ring index); [i] is element i (no bounds check, as the original's).
template <typename T>
class InvArray {
public:
    [[gnu::always_inline]] constexpr explicit InvArray(uint32_t ee) : ee_(ee) {}
    InvArray(const InvArray&) = delete;
    InvArray(InvArray&&) = delete;
    [[gnu::always_inline]] InvScalar<T> operator[](uint32_t i) const { return InvScalar<T>(ee_ + i * sizeof(T)); }
    [[gnu::always_inline]] InvScalar<T> operator[](int32_t i) const { return InvScalar<T>(ee_ + static_cast<uint32_t>(i) * sizeof(T)); }
    // the first `n` bytes of the array copied to EE `dst` (mem_copy in ee)
    [[gnu::always_inline]] void copy_out(uint32_t dst, uint32_t n) const { inventory_detail::copy_out(dst, ee_, n); }
    // `n` bytes at EE `src` copied over the array's first `n` (mem_copy in ee)
    [[gnu::always_inline]] void copy_in(uint32_t src, uint32_t n) const { inventory_detail::copy_in(ee_, src, n); }

private:
    uint32_t ee_;
};

// The inventory's fields by name.
struct InventoryView {
    static constexpr InvArray<int32_t> ammo{inventory_detail::kEeAmmo};
    static constexpr InvArray<uint8_t> owned{inventory_detail::kEeOwned};
    static constexpr InvArray<uint8_t> given{inventory_detail::kEeGiven};
    static constexpr InvArray<int32_t> ammo_bought{inventory_detail::kEeAmmoBought};
    static constexpr InvArray<int32_t> ammo_gained{inventory_detail::kEeAmmoGained};
    static constexpr InvArray<int32_t> ammo_spent{inventory_detail::kEeAmmoSpent};
    static constexpr InvArray<uint8_t> gold{inventory_detail::kEeGold};
    static constexpr InvArray<uint32_t> ring{inventory_detail::kEeRing};
    // the field of type T whose EE address is `ee` (a counter handed on by its address, which may lie anywhere): the host
    // copy's in native when the address lies in the inventory, else EE memory (not counted)
    template <typename T>
    [[gnu::always_inline]] static InvScalar<T, true> at(uint32_t ee) {
        return InvScalar<T, true>(ee);
    }
};
[[gnu::always_inline]] inline InventoryView inventory_view() { return InventoryView{}; }

// The item table's run-time word: +0x20 of each 0x4c-byte item record in the level's overlay (its address follows the
// overlay's translation, OV()). The hero's slot update writes it; nobody names what it holds. The table is level data
// loaded with each level, so the word stays in EE memory in both modes: the accessor is the original's lwu / sw.
class ItemTableWord {
public:
    [[gnu::always_inline]] explicit ItemTableWord(uint32_t ee) : ee_(ee) {}
    ItemTableWord(const ItemTableWord&) = delete;
    ItemTableWord(ItemTableWord&&) = delete;
    [[gnu::always_inline]] operator uint32_t() const { return lwu(ee_); }
    [[gnu::always_inline]] const ItemTableWord& operator=(uint32_t v) const {
        sw(ee_, v);
        return *this;
    }

private:
    uint32_t ee_;
};
// item `id`'s run-time word (+0x20 of its record)
[[gnu::always_inline]] inline ItemTableWord item_table_word_20(uint32_t id) { return ItemTableWord(OV(0x00179ac0) + id * 0x4c + 0x20); }

}  // namespace rac1

#endif  // RAC1_GAME_HERO_INVENTORY_H
