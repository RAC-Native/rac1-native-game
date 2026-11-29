// The overlay's static tables read from the level cache (docs/formats/README.md, "The level cache", "The tables chunk")
// instead of the game's memory: the talkers' ranges (TALK, Veldin's 0x1c44b8), the classes' rows (CLSR, 0x1ea300), the
// camera types (CAMT, 0x1ea880) and the handlers' rows (HNDL, 0x1ea980). The game never writes these tables after the
// overlay load, so the cache file's bytes are the words the game's memory holds.
//
// When a level's overlay is loaded and the translation set on it (the host's overlay load, the oracle's level setup:
// overlay_loaded), its cache file is read (never made here: the level's start makes a missing or stale one) and its tables
// held as host arrays, with lookups by key taken once. Each accessor answers for the tables of the overlay in the game's
// memory, through the translation OV() uses (the loaded level's: ld_enter / ld_leave, a world section and a session's
// imported classes do not change it); it answers false when it cannot (the translation changed since the load, no file, a
// level mod's build, RAC1_LEVEL_CACHE=0, an index outside the table, RAC1_CACHE_TABLES=0), and the reader then reads the
// game's memory as before. Each such read is counted by table, reader and reason.
//
// RAC1_CACHE_TABLES=1 (the default) the accessors answer from the cache; 0: they never do (the game's memory, as before).
// RAC1_CACHE_TABLES_CHECK=1: each answer the cache gives is compared with the words the game's memory gives (the readers'
// memory reads), a line per difference (the first 50, then counted). The report (the answers, the reads of the game's
// memory by table, reader and reason, the differences) is printed at the game's end when RAC1_CACHE_TABLES is set or the
// check mode is on; a run with neither prints nothing of this.
#ifndef RAC1_GAME_OVL_CACHED_TABLES_H
#define RAC1_GAME_OVL_CACHED_TABLES_H

#include <formats/overlay_tables.h>

#include <cstdint>
#include <string>
#include <vector>

namespace rac1::tables {

// The readers of the tables (for the counts and the report)
enum class Reader : uint8_t {
    TalkersSave,       // level_change.cpp talkers_save (TALK)
    LevelSlotSet,      // level_setup.cpp level_slot_set (TALK)
    TalkerIndex,       // talk.cpp talker_index (TALK)
    ClassUpdateFnSet,  // level_setup.cpp class_update_fn_set (CLSR)
    TypeFn,            // camera.cpp type_fn (CAMT)
    CameraTypeRow,     // camera.cpp camera_type_row (CAMT)
    CameraTypesTake,   // hero_modes.cpp camera_types_take (CAMT)
    HandlerSet,        // level_setup.cpp sub_0028df58 (HNDL)
    Count,
};

// Why a reader read the game's memory instead of the cache
enum class Why : uint8_t {
    Off,          // RAC1_CACHE_TABLES=0
    CacheOff,     // RAC1_LEVEL_CACHE=0
    NoOverlay,    // no level's overlay loaded with the translation now (the boot module, the translation changed since)
    LevelMod,     // a level mod's build in the level's place (its own files)
    NoFile,       // the level's cache file missing, stale or unreadable at the overlay load
    NoTable,      // the file holds no such table
    Outside,      // an index outside the table (the original's read past it)
    SessionCopy,  // the camera types of a session's copy in its heap (hero_modes.cpp), not the overlay's table
    Count,
};

// orig: (host) the overlay of `level` is in the game's memory and the translation is set on it: its cache file read and
// its tables held (RAC1_CACHE_TABLES=0: nothing done)
void overlay_loaded(int level);
// orig: (host) `tables` (a cache file's, or a test's) held as level `level`'s for the translation now; false when one of
// them is not where the translation places it (none held then)
bool hold(int level, const std::vector<overlay_tables::Table>& tables);
// orig: (host) nothing held (every accessor answers false: NoOverlay)
void drop();

// orig: (host) the switch (RAC1_CACHE_TABLES, or set_mode: tests) and the check mode (RAC1_CACHE_TABLES_CHECK, or set_check)
bool mode();
void set_mode(bool on);
bool check_on();
void set_check(bool on);

// TALK: word `i` of the talkers' ranges (the first talker slot of level `i`, i 0 .. 0x13)
bool talker_first(uint32_t i, int32_t& out, Reader who);

// CLSR: the row of class `cls` (the first row with its id, else the end row, id -1): its index, function and +0x2c word
struct ClassRow {
    uint32_t k = 0, fn = 0, word = 0;
};
bool class_row(int32_t cls, ClassRow& out);

// CAMT: the row index of camera type `type` (the first row with its id, else the end row, id -1)
bool camera_type_index(int32_t type, int32_t& out, Reader who);
// CAMT: the word at byte `off` of the camera types table (false outside it)
bool camera_type_word(int32_t off, uint32_t& out, Reader who);

// HNDL: the row of the record at `record` (its s16 id at +0, read from the game's memory when the first row's id is not
// -1): the first row with its id, else the end row (id -1); its index and function
struct HandlerRow {
    uint32_t k = 0, fn = 0;
};
bool handler_row(uint32_t record, HandlerRow& out);

// orig: (host) a reader's read of the game's memory that no accessor stands for (Why::SessionCopy): counted
void note_memory_read(Reader who, Why why);
// orig: (host) the check mode's comparison of one answer: `what` names it (the reader and its argument); the cache's value
// and the game memory's. False (and a line, the first 50) when they differ
bool compare(Reader who, const char* what, uint32_t arg, uint32_t cache, uint32_t memory);

// The counts since the start (or stats_reset)
struct Stats {
    uint64_t answers = 0;   // answers from the cache
    uint64_t memory = 0;    // reads of the game's memory instead (every reason, Off included)
    uint64_t compared = 0;  // the check mode's comparisons
    uint64_t differing = 0;
};
Stats stats();
uint64_t memory_reads(Reader who, Why why);
void stats_reset();
// orig: (host) the report (see above: printed only when asked for)
void report();

}  // namespace rac1::tables

#endif
