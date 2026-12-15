// The saves' file `.r1s` (docs/formats/README.md, "The saves (`.r1s`)"), and the codecs of the game's own save file
// (`save<N>.bin`, the memory card's blocks) and of the port's `save<N>.pc` items, into and out of the same set of records.
//
// A save is a set of records: the game's state (the game block's records: u32 id, u32 size, the bytes), the 20 levels'
// state (each level block's records), and the port's own items (u16 id, u16 size, the bytes: the settings, the level
// mods', the sessions', the plugins', the quick rings'). The records are the bytes the game keeps in its memory, as they
// are (little-endian images); this file never interprets them, except the few words the summary shows.
//
// The `.r1s` file, little-endian throughout (every field written and read byte by byte: the same file on every host):
//   header, 80 bytes
//     +0x00  char[4]  magic "R1SV"
//     +0x04  u16      format version (kFormatVersion: 1)
//     +0x06  u16      flags (none defined in version 1: 0)
//     +0x08  char[16] the disc's serial the save was made with ("SCUS-97199"), ASCII, padded with zeros
//     +0x18  u8       the disc's region (level_cache::Region)
//     +0x19  u8[3]    zero
//     +0x1c  36 bytes the summary (Summary: what a save list shows without reading further)
//     +0x40  u32      the chunk count (at most kMaxChunks)
//     +0x44  u32      the file's size in bytes
//     +0x48  u32      zero
//     +0x4c  u32      CRC-32 of bytes 0x00..0x4b, then of the whole chunk table
//   chunk table, 20 bytes per chunk, from +0x50: u32 id (fourcc), u16 the chunk's version, u16 zero, u32 offset (a multiple
//   of 16), u32 size, u32 CRC-32 of the chunk's bytes; then the chunks in table order, each at a multiple of 16, zeros
//   between them; the file ends with the last chunk's last byte (the level cache's container, level_cache.h, with a
//   longer header).
//
// The chunks of version 1 (each chunk's version 1):
//   CARR  the game block's records, in the block's order: u32 id, u32 size, the bytes, then the block's own bytes up to
//         the next multiple of 4 (kept as the block had them: the game does not clear them)
//   PLNT  the 20 level blocks: for each, u32 the level (0..19, each once, in order), u32 the record count, the records as
//         in CARR
//   SETT  the settings' items (ids below 0x100) and any item whose id no other chunk takes
//   LMOD  the level mods' items (0x200)
//   PLUG  the plugins' items (0x300): u32 the plugin's folder name's length, the name, then the item as the others
//   SESS  the sessions' items (0x201)
//   QRNG  the quick rings' items (0x400)
//   Items (SETT, LMOD, PLUG after the name, SESS, QRNG): u32 id, u32 size, the bytes, zeros up to the next multiple of 4.
// CARR and PLNT are always there; the others only when they hold an item. A chunk this build does not know (or a known
// one of another version, CARR and PLNT excepted) is kept as it is and written again after the known ones.
//
// No exceptions: every call that can fail returns a Result (its status, and the reason in plain words).
#ifndef RAC1_FORMATS_SAVE_R1S_H
#define RAC1_FORMATS_SAVE_R1S_H

#include <formats/level_cache.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace rac1::save_r1s {

using level_cache::fourcc;
using level_cache::Region;

constexpr uint32_t kMagic = fourcc("R1SV");
constexpr uint16_t kFormatVersion = 1;
constexpr uint16_t kKnownFlags = 0;  // (version 1 defines none)
constexpr size_t kHeaderSize = 0x50;
constexpr size_t kSummaryOffset = 0x1c;
constexpr size_t kSummarySize = 36;
constexpr size_t kEntrySize = 20;
constexpr size_t kAlign = 16;
constexpr size_t kSerialSize = 16;
constexpr uint32_t kMaxChunks = 1024;
constexpr int kLevels = 20;  // the level blocks of a save

constexpr uint32_t kCareer = fourcc("CARR");
constexpr uint32_t kPlanets = fourcc("PLNT");
constexpr uint32_t kSettings = fourcc("SETT");
constexpr uint32_t kLevelMods = fourcc("LMOD");
constexpr uint32_t kPlugins = fourcc("PLUG");
constexpr uint32_t kSessions = fourcc("SESS");
constexpr uint32_t kQuickRings = fourcc("QRNG");
constexpr uint16_t kChunkVersion = 1;  // (every chunk above)

// The ids of the port's items in save<N>.pc (the settings' are below 0x100)
constexpr uint16_t kItemLevelMod = 0x200;
constexpr uint16_t kItemSession = 0x201;
constexpr uint16_t kItemPlugin = 0x300;
constexpr uint16_t kItemQuickRings = 0x400;

// The game block's record ids the summary reads (each a little-endian word but the clock)
constexpr uint32_t kRecordLevel = 0;      // the current level
constexpr uint32_t kRecordBolts = 1;      // the bolts
constexpr uint32_t kRecordChallenge = 2;  // the challenge mode (the times the game was finished and started again)
constexpr uint32_t kRecordPlayTime = 3;   // the time played, in frames
constexpr uint32_t kRecordClock = 4;      // the clock when saved (8 bytes as the game keeps them)

// One record of a game block or a level block
struct Record {
    uint32_t id = 0;
    std::vector<uint8_t> bytes;
    std::array<uint8_t, 3> pad{};  // the block's bytes after `bytes` up to a multiple of 4 (the first (4 - size % 4) % 4)
};

// One item of save<N>.pc (u16 id, at most 0xffff bytes)
struct Item {
    uint16_t id = 0;
    std::vector<uint8_t> bytes;
};

// A chunk this build does not read, kept for the next write
struct Extra {
    uint32_t id = 0;
    uint16_t version = 0;
    std::vector<uint8_t> bytes;
};

// The header's summary, 36 bytes:
//   +0x00 i32 the level (-1: none), +0x04 u32 the bolts, +0x08 u32 the time played (frames), +0x0c u32 the challenge mode,
//   +0x10 8 bytes the clock, +0x18 u32 the level mod's id hash (0: none), +0x1c u32 flags (Summary::kLevelMod,
//   Summary::kImported), +0x20 u32 zero
struct Summary {
    static constexpr uint32_t kLevelMod = 1u;  // made on a level mod's level
    static constexpr uint32_t kImported = 2u;  // imported from an older save (the importer sets it)
    int32_t level = -1;
    uint32_t bolts = 0;
    uint32_t play_time = 0;
    uint32_t challenge = 0;
    std::array<uint8_t, 8> clock{};
    uint32_t level_mod = 0;
    uint32_t flags = 0;
};

// A save: everything a `.r1s` holds
struct Save {
    std::string serial;  // the disc's serial (at most kSerialSize characters)
    Region region = Region::Unknown;
    Summary summary;
    std::vector<Record> career;                         // CARR
    std::array<std::vector<Record>, kLevels> planets;  // PLNT
    std::vector<Item> settings;                         // SETT
    std::vector<Item> level_mods;                       // LMOD
    std::vector<Item> plugins;                          // PLUG
    std::vector<Item> sessions;                         // SESS
    std::vector<Item> quick_rings;                      // QRNG
    std::vector<Extra> extra;                           // the chunks kept as they are
};

enum class Status : uint8_t {
    Ok,
    Missing,       // there is no file
    Unreadable,    // it cannot be opened or read
    Truncated,     // shorter than its header (or its table, a block, an item) says
    BadMagic,      // not a file of this kind
    OldVersion,    // an older format version
    NewerVersion,  // a newer format version (made by a newer build)
    UnknownFlags,  // a flag this build does not know
    BadTable,      // the header or the chunk table is inconsistent (order, alignment, duplicates, reserved bytes, size)
    ChunkPastEnd,  // a chunk runs past the file's end
    HeaderCrc,     // the header and table's CRC does not match
    ChunkCrc,      // a chunk's bytes do not match its CRC
    NoChunk,       // a chunk every save has is not there
    ChunkVersion,  // a chunk every save has is of another version
    BadChunk,      // a chunk's contents are inconsistent
    BadBlock,      // save<N>.bin: a block's sizes or records are not what the game writes; save<N>.pc: bytes after its items
    BadChecksum,   // save<N>.bin: a block's checksum is not right (the game refuses such a save)
    BadArgument,   // the caller's: something that cannot be written (sizes, a serial too long ...)
    WriteFailed,   // the file could not be written
};
// The status's name ("Truncated" ...)
const char* status_name(Status s);

struct Result {
    Status status = Status::Ok;
    std::string why;  // empty when Ok; else the file's name and the reason in plain words
    explicit operator bool() const { return status == Status::Ok; }
};

// ---- The summary ----

// The summary's fields from the records (the level, the bolts, the challenge mode, the time played, the clock; the level
// mod's id hash and the kLevelMod flag from the level mods' item marked as made on its level); the kImported flag kept
void summary_update(Save& save);
// The hash of a level mod's id in the summary: CRC-32 of its characters (0 stays 0: no level mod)
uint32_t level_mod_hash(const std::string& level_id);
// A level mods' item's level id and whether the save was made on that level (false when the item has another layout)
bool level_mod_item(const Item& item, std::string& level_id, bool& made_on_it);
// A plugin's item's folder name ("" when the item has another layout)
std::string plugin_name(const Item& item);

// ---- The game's save<N>.bin ----
//
// u32 the game block's size, u32 a level block's size, then the game block and the 20 level blocks. A block: u32 its
// length from +8, u32 its checksum (block_checksum of those bytes), the records (u32 id, u32 size, the bytes, up to a
// multiple of 4), then the record (-1, 0). Every level block has the same size.

// The game's block checksum: a 16-bit CRC (polynomial 0x1f45, the register starting at 0xedb88320, each byte shifted in
// from bit 8, the low 16 bits kept); 0 for more than 0x1800 bytes, as the game computes it
uint32_t block_checksum(std::span<const uint8_t> bytes);
// The size of a block of these records (its 8-byte header, the records, the end record): the game's list size
uint32_t block_size(std::span<const Record> records);

// The save's blocks from `bytes` into `out.career` and `out.planets` (the rest of `out` untouched). Refused (BadBlock,
// BadChecksum, Truncated) when the bytes are not what the game writes: the header's two sizes, each block's length and
// end record, a checksum of 0 or a wrong one. `exact`: the bytes end with the last block (a save file); else bytes after it
// are allowed (the disc's default save in its sectors). `name` for the messages.
Result decode_bin(std::span<const uint8_t> bytes, Save& out, const std::string& name, bool exact = true);
// The save's blocks as the game writes them (the records' padding bytes as kept). BadArgument when a record is over 4 GB
// or the level blocks are not all of one size.
Result encode_bin(const Save& save, std::vector<uint8_t>& out);

// ---- The port's save<N>.pc ----
//
// "R1PC", u16 version 1, u16 the item count, then the items: u16 id, u16 size, the bytes.

// The items of `bytes` into their lists of `out` (the rest untouched; the lists cleared first), in their order. Refused
// when it is not version 1 of that file, an item runs past the end, or bytes follow the last item.
Result decode_pc(std::span<const uint8_t> bytes, Save& out, const std::string& name);
// The items as a save<N>.pc (the settings first, then the level mods', the sessions', the plugins', the quick rings').
// BadArgument for more than 0xffff items.
Result encode_pc(const Save& save, std::vector<uint8_t>& out);
// Whether the save has any of the port's items (a save without them needs no save<N>.pc)
bool has_items(const Save& save);
// Every item of the save, in encode_pc's order
std::vector<Item> all_items(const Save& save);

// ---- The `.r1s` file ----

// The file's bytes. BadArgument for a serial longer than kSerialSize, an extra chunk whose id is a known one or twice.
Result build(const Save& save, std::vector<uint8_t>& out);
// `bytes` read into `out` (replaced whole). Every check of the header, the table, each chunk's CRC and contents.
Result parse(std::span<const uint8_t> bytes, Save& out, const std::string& name = "(memory)");
// The file written: into <path>.tmp, then the file there before renamed to <path>.bak (the .bak before it removed), then
// <path>.tmp renamed to <path> (no rename ever goes over an existing file). A failure leaves the old file in place.
Result write_file(const std::filesystem::path& path, const Save& save);
// The file read whole and parsed
Result read_file(const std::filesystem::path& path, Save& out);

}  // namespace rac1::save_r1s

#endif
