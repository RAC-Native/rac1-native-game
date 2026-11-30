// The saves: where they live and in which form. Two forms, chosen by RAC1_SAVE_FORMAT:
//   card (the default, or unset): the game's save files stay on the memory card's folder (RAC1_MEMCARD_DIR, else
//        <data dir>/memcard), save<N>.bin as the game writes it and the port's save<N>.pc beside it;
//   r1s: each slot is one file <saves dir>/save<N>.r1s (src/formats/save_r1s.h: the game's blocks in CARR and PLNT, the
//        port's items in SETT, LMOD, SESS, PLUG, QRNG), the saves' folder RAC1_SAVES_DIR, else <data dir>/saves.
//
// The game still reads and writes its saves through its card code and the virtual card (src/game/lib/libmc.h): in the r1s
// form the virtual card shows the game directory's save<N>.bin and save<N>.pc made from the .r1s files, and what the game
// writes there goes into them instead of the card folder. The card folder's other files (the directory, icon.sys,
// static.ico, the game's settings file named as the directory, the other directories) stay on the card folder as before.
//
// At the card's insertion, per slot, in the r1s form:
//   - save<N>.r1s there: the slot is that file's save;
//   - save<N>.r1s missing, its .bak there (a write stopped between its two renames): the .bak's save, with a log line;
//     else a .tmp that reads whole (the CRCs of a complete file): that one, with a log line;
//   - none of them, and the card folder has the slot's save<N>.bin: imported when its blocks are what the game writes (the
//     two sizes, every block's length, end record and checksum, the record ids: each once in the game block, the same ids
//     and sizes in all 20 level blocks), with the items of its save<N>.pc; the card folder's files are left as they are.
//     A refused save is not imported: the virtual card shows the card folder's bytes (the game sees the damaged save it
//     would see in the card form), and nothing is written. One log line per slot imported or refused.
//
// Nothing in save_system.cpp reads or writes the game's memory: its functions work on bytes and files only (a unit test
// builds that file without the game); the two calls of the game's side are in save_system_card.cpp.
#ifndef RAC1_GAME_SAVE_SAVE_SYSTEM_H
#define RAC1_GAME_SAVE_SAVE_SYSTEM_H

#include <array>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <string>
#include <vector>

namespace rac1::save_system {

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
// writes (the file before stays) or the file cannot be written.
bool slot_store(const std::filesystem::path& saves, const std::string& game_dir, int slot, const SlotFiles& files);

// ---- The game's side (save_system_card.cpp: through the virtual card, on the game's thread) ----

// The port's items of slot `slot` (a save<N>.pc's bytes: advanced.cpp's save_file_make) kept with the slot's save: written
// as the virtual card's save<N>.pc of the game's directory; in the r1s form stored at once into the slot's .r1s. False
// when the card has no such directory (no card, or the game's directory not made yet).
bool items_write(int slot, const std::vector<uint8_t>& bytes);
// The port's items of slot `slot` as kept with its save; false when the slot has none
bool items_read(int slot, std::vector<uint8_t>& out);

}  // namespace rac1::save_system

#endif
