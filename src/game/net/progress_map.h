#pragma once
// src/game/net/progress_map.h - free mode's progress on rac1 (docs/multiplayer-modes.md 12, F3): which of the game's bytes
// are the campaign's progress (the kinds), a change of them seen after a game frame as an event, and an event from another
// machine applied as the game's own code would. Openly invented (ADR 0003); only with -DRAC1_NET_LOBBY=ON.
//
// The kinds (12.1), every one merged by OR (a byte once set stays set), by the addresses the game's code writes:
//   0 gold bolts       0x14bec0[level * 4 + k]   id level * 4 + k
//   1 planets visited  0x13dd40[level]           id level (applied through level_mark_visited: the visit order, the map)
//   2 gadgets, items   the inventory's owned[item], the Gadgets and Items pages' ids (applied through item_give)
//   3 goodies          0x13d388[i], i = 0 Zoomerator, 1 Raritanium, 2 CodeBot (the nanotech is the player's: its health)
//   4 skill points     0x13d408[0..29]
//   5 cheats unlocked  0x15edc0[0..11]
// The player's own (bolts, weapons, ammo, gold weapons, the nanotech) are not here. The story and level flags (12.1's kind
// 6) wait for F3a's probe.
#include <cstdint>
#include <vector>

#include <rac/net/progress.h>

namespace rac1::mp {

std::vector<rac::net::Merge> progress_kinds();
// a new play: no byte seen yet (the first frame records every byte already set: this machine's campaign joins the
// session's, the union; docs/multiplayer-modes.md 12.2 F3e)
void progress_map_reset();
// F3e (Daino, 2026-12-11: the host's campaign replaces a joining guest's): set on a guest at a free start. Its first look,
// once Progress has the session's state, writes every watched byte to the session's value (its own bits the session has
// not are cleared) and records nothing it had; the session's host records its own as before. RAC1_PROGRESS_JOIN=union:
// the first form (every machine's first look records what it has: the union of the campaigns)
void progress_map_set_replace(bool replace);
// before a game frame, in play (not on the title, not while a level loads): the events polled applied, then each byte
// that grew since the last look recorded, then the testing poke (RAC1_PROGRESS_POKE=frame:kind:id:value: the byte set as
// the game would set it, so that the next look records it)
void progress_map_frame(rac::net::Progress& progress, unsigned long long game_frame, bool apply = true);
// an event applied now, as the game's own code would set the byte (and the byte's last look taken after it, so it is not
// recorded back): F4d, a room's event at its tick on every machine of the room. `why` names it in the log
void progress_map_apply(uint16_t kind, uint32_t id, uint64_t value, unsigned long long game_frame, const char* why);
// counters for the status and the log
struct ProgressMapStats {
    uint64_t recorded = 0, applied = 0;
    uint64_t reapplied = 0;  // bytes that lost the campaign's bits (a save loaded) given them back
};
ProgressMapStats progress_map_stats();

}  // namespace rac1::mp
