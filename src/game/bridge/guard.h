// The bridge guard (RAC1_BRIDGE_GUARD, stage 5 of the native 1.0 track; docs/env-vars.md): a run-time watch over ranges of
// the emulated memory, to prove that nothing reads or writes a range whose object moved to native storage any more, and to
// measure what a static scan of the sources cannot see (addresses computed at run time, a record's address passed as a
// parameter, data reached through pointers).
//
// Off (the variable unset) it costs nothing: ee_memory's inline fast paths are the same code as without it, and the slow
// path tests one flag. On, ee_memory turns its inline fast paths off (the same way a journal does: one owner of that switch,
// ee_memory.cpp's fast_path_update) so that every access through ee_ram_ptr / ee_read / ee_write reaches ee_ram_ptr_slow,
// which hands the accesses to the guard. The guard tests them against its ranges and then:
//   census[:<file>]  counts each access to a range by (range, read / write / pointer, calling function), never stopping. The
//                    counts live in a file mapped into memory (default bridge_census.bin in the current directory), so they
//                    are complete however the process ends; tools/bridge/guard_report.py symbolizes and sums them.
//   trap             the first access by code outside a BridgeScope prints the address, the range, the kind and a backtrace,
//                    and aborts.
// The ranges: RAC1_BRIDGE_RANGES=<file> or built-in sets by name (coll, ld, zones, tables, spr, all; comma-separated;
// default all). A range is given at Veldin's address and translated onto each level's copy of the object (ovl_xlate_data,
// again whenever the translation changes), or absolute (the scratchpad, the base ELF's data), or derived from the tables'
// pointers (the paths' points, the volume records ...): guard.cpp's header comment has the file's syntax.
//
// The core is the engine's (rac/verify/guard.h, RAC_KNOB_GUARD_FULL 1); guard.cpp has RAC1's part: the sets, the derived tables, the
// memory accessors, the spr mode.
//
// Not seen (said in docs/env-vars.md): accesses through a host pointer taken once (V(), M(), ee_get_ram_base() + a, the
// scratchpad's direct users world_cull_hand.h and moby_draw_hand.cpp) count once where the pointer is taken, or not at all;
// plugins' inline reads of api->ram; the EE interpreter (the oracle's original), which reaches memory through its own
// pointer helper.
#ifndef RAC1_GAME_BRIDGE_GUARD_H
#define RAC1_GAME_BRIDGE_GUARD_H

#include <rac/verify/guard.h>

#include <cstdint>

namespace rac1 {

// orig: (host) see the engine's rac/verify/guard.h
using BridgeAccess = ::rac::verify::GuardAccess;

// orig: (host) RAC1_BRIDGE_GUARD read and the guard set up (once, from init_memory): true when it is on
bool bridge_guard_init();
// orig: (host) the guard is on
inline bool bridge_guard_on() { return ::rac::verify::guard_on(); }
// orig: (host) an access of `size` bytes (0: through a pointer) at the resolved address `addr` (RAM below the RAM's size, the
// mirrors folded; the scratchpad at 0x70000000), by the code that called ee_ram_ptr_slow from `caller` (its return address;
// `cfa`: ee_ram_ptr_slow's own call frame address, __builtin_dwarf_cfa(), for the walk past the memory accessors). Called by
// ee_ram_ptr_slow only, and only while the guard is on.
// ---- the drawing's taint (RAC1_BRIDGE_TAINT=1 with the guard: docs/multi-hero.md section 15) ----
// The question it answers: which code outside the drawing reads bytes the drawing wrote last (a path from what is drawn
// into the simulation, which keeps two machines drawing different views apart). Each byte in the guard's ranges carries a
// mark: a write while render_frame runs sets it, a write outside clears it; the guard then sees only the reads outside
// render_frame of marked bytes (reads, and pointers taken, of 16 bytes), so the census counts those and nothing else (and
// the trap stops at the first). Not seen: the drawing's writes through a host pointer (they mark nothing).
// orig: (host) RAC1_BRIDGE_TAINT read by bridge_guard_init: the guard's accesses go through bridge_taint_pass
extern bool g_bridge_taint;
// orig: (host) true while render_frame runs (render_frame_gate, overlay_entry.cpp; set only while the taint is on)
extern bool g_bridge_drawing;
// orig: (host) render_frame begins (true) / ends: g_bridge_drawing set, and the calling thread taken as the game's (the
// accesses of other threads, the modern renderer's workers reading the frame's EE memory, are drawing: not counted)
void bridge_taint_drawing(bool on);
// orig: (host) the taint's bookkeeping of one access; true: the guard sees it (a read outside the drawing of a marked byte)
bool bridge_taint_pass(uint32_t addr, uint32_t size, BridgeAccess kind);

inline void bridge_guard_access(uint32_t addr, uint32_t size, BridgeAccess kind, const void* caller, const void* cfa) {
    if (__builtin_expect(g_bridge_taint, false) && !bridge_taint_pass(addr, size, kind)) return;
    ::rac::verify::guard_access(addr, size, kind, caller, cfa);
}

// ---- the scratchpad's data flow (RAC1_BRIDGE_GUARD=spr: guard.cpp, tools/bridge/spr_census.py) ----
// The functions whose scratchpad use stage 5 moves to host memory, each marked by one SprScope at its entry: a scratchpad word
// they write is tagged with the call (the innermost scope instance), and a read of it outside that call is a flow out of it.
enum class SprScopeId : uint8_t {
    SegmentCollide = 1,
    SphereCollide = 2,
    CapsuleCollide = 3,
    MobysInSphere = 4,
    SphereMeshCollide = 5,
    WadDecompress = 6,
    ArmorLoad = 7,
    GameplayLoad = 8,
};
// orig: (host) the spr mode is on (set once, by init_memory, before the host's other threads start)
extern bool g_spr_scopes_on;
// orig: (host) a scope's call begins / ends on this thread (only while g_spr_scopes_on; cold: out of the callers' hot code)
[[gnu::cold]] void spr_scope_enter(SprScopeId id);
[[gnu::cold]] void spr_scope_leave();
// orig: (host) one call of a marked function: off, a test of one flag at the entry and at the exit, nothing else (the flag
// never changes once the host's threads run, so the exit tests it again rather than keeping a copy)
class SprScope {
public:
    explicit SprScope(SprScopeId id) {
        if (__builtin_expect(g_spr_scopes_on, false)) spr_scope_enter(id);
    }
    ~SprScope() {
        if (__builtin_expect(g_spr_scopes_on, false)) spr_scope_leave();
    }
    SprScope(const SprScope&) = delete;
    SprScope& operator=(const SprScope&) = delete;
};

// orig: (host) while one is alive on a thread, that thread's accesses to guarded ranges are not trapped and are counted
// apart (the census's lower-case kinds): the bridge's mirror writers, which keep the EE bytes of a migrated object for the
// readers left, run inside one. Nests.
using ::rac::verify::BridgeScope;

// orig: (host) an object's words lent to EE memory for now (a native object that hands out a field's EE address keeps that
// field in EE memory until it takes it back): `fn(addr, size)` answers whether every byte of an access at the resolved
// address `addr` (`size` 0: through a pointer, its first byte) lies in words the object reads and writes in EE memory at
// this moment. The trap lets such an access pass (it stops on a word the object owns while it owns it); the census counts
// every access as before. Up to four, each registered once (before the host's other threads start).
using BridgeLentFn = ::rac::verify::GuardLentFn;
// orig: (host) see BridgeLentFn
inline void bridge_guard_lent(BridgeLentFn fn) { ::rac::verify::guard_lent(fn); }

}  // namespace rac1

#endif
