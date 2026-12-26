// The saves: where they live and in which form. Two forms, chosen by RAC1_SAVE_FORMAT:
//   card (the default, or unset): the game's save files stay on the memory card's folder (RAC1_MEMCARD_DIR, else
//        <data dir>/memcard), save<N>.bin as the game writes it and the port's save<N>.pc beside it;
//   r1s: each slot is one file <saves dir>/save<N>.r1s (src/formats/save_r1s.h: the game's blocks in CARR and PLNT, the
//        port's items in SETT, LMOD, SESS, PLUG, QRNG), the saves' folder RAC1_SAVES_DIR, else <data dir>/saves.
//
// In the card form the game reads and writes its saves through its card machine and the virtual card (src/game/lib/libmc.h).
// In the r1s form the card machine does not run: the save system answers the menus' operations itself (menus_step below),
// holding each slot's files in memory as the card form's save<N>.bin and save<N>.pc would be, and the card folder is never
// written (its other files: the directory, icon.sys, static.ico, the game's settings file, stay as they are).
//
// At the card's insertion, per slot, in the r1s form:
//   - save<N>.r1s there: the slot is that file's save; a file that cannot be read: its .bak's save (a log line), else the
//     slot shows no save (a log line);
//   - save<N>.r1s missing, its .bak there (a write stopped between its two renames): the .bak's save, with a log line;
//     else a .tmp that reads whole (the CRCs of a complete file): that one, with a log line;
//   - none of them, and the card folder has the slot's save<N>.bin: imported when its blocks are what the game writes (the
//     two sizes, every block's length, end record and checksum, the record ids: each once in the game block, the same ids
//     and sizes in all 20 level blocks), with the items of its save<N>.pc; the card folder's files are left as they are.
//     A refused save is not imported: the slot shows the card folder's bytes (the game sees the damaged save it would see
//     in the card form), and nothing is written. One log line per slot imported or refused. A slot with a marker
//     (slot_marked: it held a save of this folder before) never imports a card folder's save again.
//
// Nothing in save_system.cpp reads or writes the game's memory: its functions work on bytes and files only (a unit test
// builds that file without the game); the two calls of the game's side are in save_system_card.cpp.
#ifndef RAC1_GAME_SAVE_SAVE_SYSTEM_H
#define RAC1_GAME_SAVE_SAVE_SYSTEM_H

#include <formats/save_r1s.h>

#include <array>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace rac1::save_system {

// Local UI only. Never feed an export error into the simulated card.
enum class LocalNotice { None, SaveFailed, RecoveryFailed, AutosaveOff };
LocalNotice take_local_notice();
void online_begin(bool host);
// Only the local session prompt can choose a physical destination. -1 declines.
bool choosing_slot();
// Fill the private Save widget from the local card captured before isolation.
void session_slot_summaries();
bool choose_slot(int slot);
int session_slot();
bool session_export(uint32_t image, uint32_t size);
void online_follow(bool following);
bool has_recovery(int slot);
bool recovery_begin(int slot);
bool recovery_end();
void online_end(bool continuing);
// First solo transition after a session. The usual incremental save
// needs a complete file belonging to this campaign in the chosen slot.
bool resume_baseline(int slot);

enum class Format : uint8_t {
    Card,  // save<N>.bin and save<N>.pc on the card folder
    R1s,   // <saves dir>/save<N>.r1s
};

// The form: RAC1_SAVE_FORMAT "r1s" -> R1s; unset, empty or "card" -> Card; any other value -> Card, with one line on
// stderr. Read once.
Format format();
// The saves' folder of the r1s form: $RAC1_SAVES_DIR, else <data dir>/saves (made at the first write)
std::filesystem::path saves_dir();

constexpr int kSlots = 5;  // the game's save slots (save0 .. save4)

// A slot's file: <saves>/save<N>.r1s
std::filesystem::path slot_path(const std::filesystem::path& saves, int slot);

// The disc's serial and region for the game directory's name ("BASCUS-97199RATCHET" -> "SCUS-97199", NTSC-U; the second
// letter is the region: A North America, E Europe, I Japan); false for a name of another shape
bool game_dir_disc(const std::string& game_dir, std::string& serial, uint8_t& region);

// Whether `path` (a card path "DIR/FILE", no leading '/') is a file the r1s form keeps in the slots' files: the game
// directory's save<N>.bin (`items` false) or save<N>.pc (`items` true), N below kSlots
bool card_file_slot(const std::string& game_dir, const std::string& path, int& slot, bool& items);

// A slot's two files as the card has them
struct SlotFiles {
    bool bin = false;  // save<N>.bin is there
    std::vector<uint8_t> bin_bytes;
    bool pc = false;  // save<N>.pc is there
    std::vector<uint8_t> pc_bytes;
    std::time_t time = 0;  // the time the card shows for them (the file's last write)
};
using Slots = std::array<SlotFiles, kSlots>;

// What the card's insertion found, for the log and the tests
struct LoadReport {
    int from_r1s = 0;      // slots read from their .r1s
    int from_backup = 0;   // slots read from a .bak or a .tmp
    int imported = 0;      // slots imported from the card folder's save<N>.bin
    int refused = 0;       // slots whose card folder save was refused (not imported)
    int unreadable = 0;    // slots whose .r1s could not be read (the slot shows nothing)
};

// The game directory's slots as the virtual card shows them in the r1s form (`out`), from the .r1s files of `saves`;
// `card` holds the card folder's own files of that directory (the 0.x saves, imported as said above; `card_dir` names them
// in the log). One log line per slot imported, refused, taken from a .bak / .tmp or unreadable, on stdout.
LoadReport card_slots(const std::filesystem::path& saves, const std::string& game_dir, const std::filesystem::path& card_dir,
                      const Slots& card, Slots& out);

// A slot's files as the game left them on the virtual card, stored as <saves>/save<N>.r1s: the blocks from `files.bin_bytes`
// (kept as the game wrote them, the records' padding bytes too), the items from `files.pc_bytes` (none without a .pc), the
// summary from the records, the chunks this build does not know carried over from the file before. `files.bin` false: the
// slot's save deleted (its .r1s, .bak and .tmp removed). False, with a log line, when the bytes are not a save the game
// writes (the file before stays), or the slot's marker cannot be written (the marker is made first, the file before stays), or the
// file cannot be written (a marker made by this store is then taken away again).
bool slot_store(const std::filesystem::path& saves, const std::string& game_dir, int slot, const SlotFiles& files);

// A slot's marker: <saves>/save<N>.used, a one-line text file made the first time the slot holds a save of this folder
// (imported or stored). A slot with a marker never imports a card folder's save again, so a save deleted stays deleted.
// Deleting a slot (slot_store with `files.bin` false) keeps it.
std::filesystem::path slot_marker_path(const std::filesystem::path& saves, int slot);
bool slot_marked(const std::filesystem::path& saves, int slot);
// The marker made when missing (its text `why`), written to a .tmp and renamed (never over an existing file); a marker that is
// a regular file already needs no write; false when it cannot be written
bool slot_mark(const std::filesystem::path& saves, int slot, const std::string& why);

// What the save menus' slot list shows of a slot (the save block's slot record: level, bolts, challenge, time, clock, bad)
struct SlotSummary {
    int32_t level = -1;  // the current level; -1: no save
    uint32_t bolts = 0;
    uint32_t challenge = 0;
    uint32_t play_time = 0;  // frames
    std::array<uint8_t, 8> clock{};
    bool bad = false;  // the game block's checksum is wrong
};
// A slot's summary from its files: the one its .r1s header holds (save_r1s::summary_update of its records) when the blocks
// read; else the words the game itself takes (the first five records' data of the game block, as 0x24d118 reads them) with
// `bad` set when the block's checksum is wrong. No save (`files.bin` false): level -1.
SlotSummary slot_summary(const SlotFiles& files);

// ---- The port's items, by owner (save_system.cpp: bytes only) ----
//
// The port's own items travel with each save: the settings', the level mods', the sessions', the plugins' and the quick rings'
// (the chunks SETT, LMOD, SESS, PLUG, QRNG of a .r1s; the card form's save<N>.pc holds them all). Each owner puts its items
// into an ItemList under its chunk and reads back the items of its chunk; nothing outside an owner knows an item's layout.

// An item's chunk
enum class ItemChunk : uint8_t {
    Settings,   // ids below 0x100, and any id no other chunk takes
    LevelMods,  // 0x200
    Sessions,   // 0x201
    Plugins,    // 0x300
    QuickRings, // 0x400
};
constexpr int kItemChunks = 5;
// The chunk of item id `id` (the .r1s sorts them the same way)
ItemChunk item_chunk(uint16_t id);
// The chunk's name for the log ("SETT", "LMOD", "SESS", "PLUG", "QRNG")
const char* item_chunk_name(ItemChunk chunk);

// The items of one save, in the order put, each with its chunk
struct ItemList {
    struct Entry {
        ItemChunk chunk = ItemChunk::Settings;
        save_r1s::Item item;
    };
    std::vector<Entry> entries;

    // An item put. False, and nothing put, when `id` is not `chunk`'s or the item is over 0xffff bytes
    bool put(ItemChunk chunk, uint16_t id, std::span<const uint8_t> bytes);
    // The items of one chunk, in order
    std::vector<save_r1s::Item> chunk(ItemChunk chunk) const;
    // The items as a save<N>.pc's bytes: "R1PC", version 1, the count, then each item (u16 id, u16 size, the bytes), in the
    // order put
    std::vector<uint8_t> pc_bytes() const;
    // The items appended to `d` as save<N>.pc's items (no header); their count
    uint32_t append_items(std::vector<uint8_t>& d) const;
    // The items of a save<N>.pc's bytes, in the file's order (`out` replaced). False when the bytes are not such a file (under 8
    // bytes, or not "R1PC"); an item that runs past the end ends the list there, the items before it kept
    static bool from_pc(std::span<const uint8_t> bytes, ItemList& out);
};

// The bytes of the item that keeps a split screen's players' own options (advanced.cpp; docs/multi-hero-n.md 20.7): u8 version
// (1), u8 the number of players, then each: u8 his number (2..), u8 the number of rows, then each row: u16 its id, u8 its value.
// What the reader does not know (a row, a player) is kept and written back; a later version's item is kept whole, unread, until
// a value is set here
struct PlayersItem {
    static constexpr uint8_t VERSION = 1;
    struct Player {
        uint8_t number = 0;
        std::vector<std::pair<uint16_t, uint8_t>> rows;
    };
    std::vector<Player> players;
    std::vector<uint8_t> later;  // (a later version's bytes)

    const Player* find(int number) const;
    // Player `number`'s row `id` set (a later version's bytes dropped)
    void set(int number, uint16_t id, uint8_t value);
    // The item's bytes; none when there is nothing to keep
    std::vector<uint8_t> bytes() const;
    // The item read (what was held dropped); one cut short keeps the players before the cut
    void read(std::span<const uint8_t> d);
};

// The owner of a chunk's items: the code that makes them from the game's state and puts them back
struct ItemOwner {
    const char* name = "";  // for the log
    int order = 0;          // the position among the owners: items are written, reset and read in this order
    // The owner's items put into `out`
    void (*write)(ItemList& out) = nullptr;
    // A save's items are about to be read (`items`: its slot has some): the owner's state from the save before dropped
    void (*reset)(bool items) = nullptr;
    // One item read (its id, its `size` bytes at `p`, never null): true when it is the owner's (the first owner in order that
    // answers true has it)
    bool (*read)(uint32_t id, const uint8_t* p, uint32_t size) = nullptr;
    // The save's items are all read (`items`: it had some; false: the slot had none, an older save)
    void (*loaded)(bool items) = nullptr;
};
// An owner added to the list (kept in `order`, equal orders in the order added)
void item_owner_add(const ItemOwner& owner);
// The number of owners added
int item_owner_count();

// Every owner's items, in order. With no owner added, one line on stdout (and an empty list)
ItemList items_make();
// What items_apply found
enum class Applied : uint8_t {
    None,     // no items for the slot (`pc` null): an older save
    Invalid,  // bytes that are not a save<N>.pc
    Ok,       // the items read
};
// A save's items read: each owner's `reset`, then each item of `pc` to the owners' `read` in the file's order, then each
// owner's `loaded` (an older save, `pc` null: `reset` and `loaded` with `items` false; bytes that are not a save<N>.pc:
// `reset` with `items` false, nothing more). With no owner added, one line on stdout
Applied items_apply(const std::vector<uint8_t>* pc);
// The game's four owners added in their fixed order (the settings, the level mods' with the sessions', the plugins', the quick
// rings'), once: the game's start calls it before any save or load; a second call does nothing (save_system_card.cpp)
void item_owners_init();

// ---- The game's side (save_system_card.cpp: on the game's thread) ----

// The port's items of slot `slot` (a save<N>.pc's bytes: ItemList::pc_bytes) kept with the slot's save. Card form: written as
// the virtual card's save<N>.pc of the game's directory (false when the card has no such directory). r1s form: kept with the
// slot's save and stored with it into its .r1s (with the blocks, in one file write, when a save is being written; else at
// once); false when the slot has no save.
bool items_write(int slot, const std::vector<uint8_t>& bytes);
// The same for a list of items (its pc_bytes)
bool items_write(int slot, const ItemList& items);
// The port's items of slot `slot` as kept with its save; false when the slot has none
bool items_read(int slot, std::vector<uint8_t>& out);
// The same as a list; false when the slot has none or its bytes are not a save<N>.pc
bool items_read(int slot, ItemList& out);
// The items of one chunk of slot `slot`'s save; false when the slot has none
bool items_read(int slot, ItemChunk chunk, std::vector<save_r1s::Item>& out);

// The r1s form answers the game's save menus itself: the card machine (0x24b690, memory_card_ops.cpp) does not run and the
// virtual card is not used for the saves. menus_step stands in for each of the machine's calls: it answers as a present,
// formatted card with room (with no card inserted: as no card), with the card form's frames, the save block's words
// (0x13d290) the menus and the game read, and the operations' effects on the game's memory: the slots' summaries from the
// .r1s headers, a save read from its .r1s into the game, a save written into its .r1s (one file write with its items).
bool menus_on();  // the r1s form
// The r1s form, at the card's insertion (libmc's mc_card_insert): the game directory's slots read from the saves folder,
// the card folder `card_dir`'s saves of an older version imported (card_slots); one summary line
void menus_insert(const std::string& card_dir);
// One call of the card machine answered (the r1s form)
void menus_step();

}  // namespace rac1::save_system

#endif
