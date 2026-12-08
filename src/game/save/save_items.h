// The save's items: the records the game's save blocks hold, and where each one's bytes are. The game describes them with
// two lists of rows (16 bytes: the data's address, its size, its id, a read flag; ended by address 0): the game's state
// (one copy) and each level's (20 copies, level n's at the address + n * the size). The save code (save_block_write,
// save_block_read, save_list_size) walks those lists; this registry answers the same questions by id, so that the saves'
// file (src/formats/save_r1s.h) is written and read through it whatever holds the state.
//
// The lists come from the running disc: the level cache's tables chunk (SAVG, SAVL: docs/formats/README.md, "The tables
// chunk") when the overlay in the game's memory is a level's whose cache file has them and places them where the
// translation does, else the lists in the game's memory at their translated address (a level mod's build, no cache file,
// RAC1_LEVEL_CACHE=0, RAC1_CACHE_TABLES=0). Every item's bytes are in the game's memory; the inventory's items (9, 10,
// 11, 13, 30, 1000 .. 1002) with RAC1_INVENTORY=native as the image of its host copy: read() and block() make that image
// current first, write() takes the bytes back into the copy (src/game/hero/inventory_state.h).
//
// Every call reads or writes the game's memory: call them on the game's thread, between the game's own steps.
#ifndef RAC1_GAME_SAVE_SAVE_ITEMS_H
#define RAC1_GAME_SAVE_SAVE_ITEMS_H

#include <formats/save_r1s.h>

#include <cstdint>
#include <span>
#include <vector>

namespace rac1::save_items {

// The two lists
enum class List : uint8_t {
    Game,   // the game's state: one copy (its level argument is 0)
    Level,  // each level's state: kLevels copies (its level argument is 0 .. kLevels - 1)
};
constexpr int kLevels = save_r1s::kLevels;

// Where the lists were read
enum class Source : uint8_t {
    Cache,   // the level cache's tables chunk
    Memory,  // the game's memory
};

// One item
struct Item {
    List list = List::Game;
    uint32_t id = 0;
    uint32_t size = 0;
    uint32_t addr = 0;   // the address of its bytes in the game's memory (the level list: level 0's; level n's + n * size)
    uint32_t entry = 0;  // the address of its row in the game's memory (the row save_block_write reads)
};

// The items of `list` in the list's order; `from` (when given) says where the list was read
std::vector<Item> items(List list, Source* from = nullptr);
// Item `id` of `list`: false when the list has none
bool find(List list, uint32_t id, Item& out);

// The bytes the game's save writes for item `id` of `list` at `level`: those at its address, or, while a level mod's level
// is played on its base level's place, the base level's own records the level mods' code keeps (level_slots.h,
// level_slots_save_record: asked to write them into a scratch area of the game's stack, which is cleared again). False when
// there is no such item or level.
bool read(List list, uint32_t id, int level, std::vector<uint8_t>& out);
// `bytes` put where the game's save read puts item `id` of `list` at `level` (its address): the smaller of the two sizes
// copied, as save_block_read does. False (nothing written) when there is no such item or level. A whole save's read also
// tells the level mods' code first, once per level block (level_slots_block_read, as save_block_read does): that is the
// caller's.
bool write(List list, uint32_t id, int level, std::span<const uint8_t> bytes);
// The records of the block the game's save writes for `list` at `level` (ids and bytes, in the list's order; no padding)
std::vector<save_r1s::Record> block(List list, int level);

}  // namespace rac1::save_items

#endif
