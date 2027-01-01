#pragma once
// src/game/enhance/session_fix.h - a fix to the game's behaviour made after a release whose players a session must still
// play with (docs/multiplayer-versions.md). Two machines of one session compute every frame alike: a build that changes
// what a frame computes plays only with its own kind, unless the change can be off. So each such fix asks here, at the
// place it changes, and keeps the old behaviour when the answer is no:
//
//     if (session_fix(SessionFix::kCrateSettle)) { ...the fix... } else { ...the released behaviour... }
//
// The answer: yes outside a session over the network (offline play, single player, a local split screen); in a session,
// yes only once no release this build still plays with lacks the fix: while cmake/sim_compat.txt names this build's base
// (RAC1_SIM_BASE) as the fix's `since`, the session runs the released behaviour on every machine, so a 0.9.0 player and a
// later one compute the same frames. A release that drops the old players (a new base) turns the fix on everywhere.
// Every machine of a session gives the same answer: it depends only on being in a session and on the base, which the
// handshake already made the same. A fix whose behaviour the save or the state sent to a joining machine depends on needs
// the same answer when the state is taken: it is (the guest is in the session by then).
// Registering a fix: one line in kSessionFixes below, with the base of the release it must stay compatible with.
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace rac1 {

enum class SessionFix : uint8_t {
    kCrateSettle,  // (Codex, 24/12: the nanotech crates the level start no longer drops; both crate_settle_start and the
                   // shared crate code's death-count table, read through RAC1's description, must ask)
    kHudSound,     // (24/12: a sound the HUD's drawing starts, the low air's beep of hud_o2_draw, kept out of the game's sound
                   // state over the network: each machine draws its own player's HUD, so the beep started on one machine only
                   // and parted the sessions' sound and then their mobys; docs/multi-hero-n.md 14.27)
    kZonesLocal,   // (24/12: the visible zones 0x173d00 left out of the extra players' parts of the session's hash: the frame's
                   // drawing writes them from the camera it draws, this machine's own player's, and no update reads them; a
                   // player away from the others, a rejoin on the next planet, parted the hash, and the host gave its state
                   // again: four-player Co-op, 0.9.0 too)
    kModState,     // (25/12: a level mod's running state outside the game's memory, its plugins' and the open engine's, given to a
                   // machine that joins or is repaired, and a part of the session's hash: src/game/enhance/mod_state.h)
    kDuel,         // (25/12: not a fix, a duel (src/game/net/duel.h): offered only in a play whose machines all know it, and ended
                   // at the tick one that does not joins. Without a duel the frames and the state sent are the released ones)
    kArrivalStart, // (26/12, Daino: a machine that comes into a game under way has its hero at the planet's start with full health,
                   // not a copy of player 1's place and health; one that was on that planet already keeps its own place:
                   // players.cpp arrive())
    kOwnVendor,    // (26/12, Daino: a Vendor the world would open for everybody, from a PDA or a late Triangle, is its player's own
                   // page instead, and the world goes on: players.cpp vendor_own())
    kPlayerBodies, // (26/12, Daino: the players' Ratchets do not walk through each other: players.cpp player_bodies())
    kHeldThing,    // (30/12: a glove lets go of a bomb, a mine or an agent that is not its own any more, instead of writing a
                   // throw's speed into the moby that took its slot: held_thing.h. It made every machine of a session fall)
    kRegionRanges, // (30/12: on another region's disc, PAL, which item class is loaded and in which buffer was one for all the
                   // players, and the Suck Cannon's cone: a weapon drawn from the buffer that the other player's next weapon was
                   // loaded into made the game fall: players.cpp translate(), players_region_ranges())
    kDrawnMarks,   // (1/1/2027: the mark "drawn last time" of a particle the drawing itself made, a banner's spark on Batalia, taken
                   // away after it like the others': it was left on the machines whose view showed the spark, and parted the
                   // session's hash for as long as the spark lived: players.cpp isolate_restore())
    kCount
};
struct SessionFixInfo {
    const char* id;     // for the log and the docs
    const char* since;  // the base (a release's sim id) whose players the fix must keep playing with
};
inline constexpr SessionFixInfo kSessionFixes[] = {
    {"crate-settle", "89ff9d9b263e3795"},  // 0.9.0
    {"hud-sound", "89ff9d9b263e3795"},     // 0.9.0
    {"zones-local", "89ff9d9b263e3795"},   // 0.9.0
    {"mod-state", "89ff9d9b263e3795"},     // 0.9.0
    {"duel", "89ff9d9b263e3795"},          // 0.9.0
    {"arrival-start", "89ff9d9b263e3795"},  // 0.9.0
    {"own-vendor", "89ff9d9b263e3795"},     // 0.9.0
    {"player-bodies", "89ff9d9b263e3795"},  // 0.9.0
    {"held-thing", "89ff9d9b263e3795"},     // 0.9.0
    {"region-ranges", "89ff9d9b263e3795"},  // 0.9.0
    {"drawn-marks", "89ff9d9b263e3795"},    // 0.9.0
};
static_assert(sizeof kSessionFixes / sizeof kSessionFixes[0] == static_cast<int>(SessionFix::kCount));

// set by the play over the network as a session's play starts and stops (net_play.cpp); false in a build without it
extern bool g_net_session;
// RAC1_SIM_BASE of this build (src/game/net/net_lobby.cpp; "" in a build without the play over the network)
extern const char* g_sim_base;

// (testing: RAC1_SESSION_FIXES=on, every fix on in a session too, whatever the base: two machines of this build only)
inline bool session_fixes_forced() {
    static const bool on = [] { const char* e = std::getenv("RAC1_SESSION_FIXES"); return e != nullptr && std::strcmp(e, "on") == 0; }();
    return on;
}
// the fixes the session's machines agreed (bit i: kSessionFixes[i]): every machine of a Co-op play has it, so it is on there
// whatever the base (net_play.cpp, the session's rules: each guest offers its fixes, the host gives the play the ones every
// member has, at the start and at each join's tick; a member without one, 0.9.0, turns it off from its join on). 0 outside
extern uint32_t g_session_fixes;
inline constexpr uint32_t kSessionFixesAll = (1u << static_cast<int>(SessionFix::kCount)) - 1u;
inline bool session_fix_in(SessionFix f, uint32_t agreed) {  // (with `agreed` as the fixes agreed: a join's, before its tick begins)
    if (!g_net_session || session_fixes_forced()) return true;
    if ((agreed >> static_cast<int>(f) & 1u) != 0) return true;
    const SessionFixInfo& i = kSessionFixes[static_cast<int>(f)];
    return g_sim_base == nullptr || std::strcmp(g_sim_base, i.since) != 0;
}
inline bool session_fix(SessionFix f) { return session_fix_in(f, g_session_fixes); }

}  // namespace rac1
