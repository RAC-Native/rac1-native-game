// The open engine's session runtime (docs/open-engine.md, stage 5; DESIGN sections 2 and 8): a level mod of format 3 is a
// **session**. The game loads its level once, at the arrival, and never again until the player leaves (the ship, a save of
// another level loaded): a death does not run the game's restart (level_setup(0, 1): the gameplay file read again, every
// moby of the level rebuilt, the plugins' level started again) but a **soft reset**: Ratchet back at the session's current
// checkpoint with his health, the camera, the HUD and the music as at a start, the level's placed objects reset by the
// session's policy (default: those killed since the arrival come back as placed, unless the game's own records keep them
// killed for good), and nothing else touched: the weapons, the ammo, the bolts, the session's imports, the plugins' state and
// their spawned objects (the plugin's respawn callback decides about those). Checkpoints are level.txt's `checkpoint` lines,
// the plugin's (SDK ABI 9) and the game's own checkpoint saves; a save made in a session carries an item of the session in
// save<N>.pc (its level, the checkpoint, the placed objects gone, the plugins' session bytes): loading it brings the player
// back into the session at that checkpoint. Formats 1 and 2 are untouched: nothing here runs unless a format 3 level is
// current (g_session_rt, every hook's one test).
#ifndef RAC1_GAME_ENHANCE_SESSION_RUNTIME_H
#define RAC1_GAME_ENHANCE_SESSION_RUNTIME_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace rac1 {

namespace save_system {
struct ItemList;
}

// (a format 3 level mod's session is current: the hooks' one test on every other level)
extern bool g_session_rt;

// The respawn policies of the level's placed objects (level.txt `respawn reset|keep`, the SDK's respawn_policy)
constexpr int32_t SESSION_RESPAWN_RESET = 0;  // those killed since the arrival come back as placed (not the game's killed for good)
constexpr int32_t SESSION_RESPAWN_KEEP = 1;   // they stay as they are

// orig: (host) a level's header read (level_slots.cpp): the session of the slot's build (its session.txt: a format 3 level
// mod) on, or off ("": a game level, or a level mod of format 1 / 2)
void session_rt_level(const std::string& build_dir, const std::string& level_id);
// orig: (host) the level's gameplay loaded (gameplay_load's end, after a level mod's spawn pools): in a session, the arrival:
// the hero's and the placed objects' records and pvars kept for the soft resets, the checkpoint the session's start (or a
// loaded save's)
void session_rt_loaded();
// orig: (host) the hero died in a session (overlay_entry.cpp, in place of level_setup(0, 1)): the soft reset
void session_respawn();
// orig: (host) moby_spawn made `moby` in a session (g_spawn_watch): `by` is the moby whose update spawned it, or the hero's moby while his
// frame runs (SessionHeroFrame), 0 none. What the hero spawns, and what his spawns spawn (his equipment, the weapons' hands, their
// agents, mines, drones, decoys, projectiles) is remembered: the soft reset takes it out, as a level's start (the moby array cleared) does
void session_rt_moby_spawned(uint32_t moby, uint32_t by);
// orig: (host) the hero's frame begins / ends (hero_frame_update): in a session, the mobys spawned meanwhile are the hero's (the value
// `begin` returns, the moby that was updating, goes back to `end`)
uint32_t session_rt_hero_frame_begin();
void session_rt_hero_frame_end(uint32_t was);
struct SessionHeroFrame {
    uint32_t was = 0;
    bool on = false;
    SessionHeroFrame() {
        if (g_session_rt) was = session_rt_hero_frame_begin(), on = true;
    }
    ~SessionHeroFrame() {
        if (on) session_rt_hero_frame_end(was);
    }
    SessionHeroFrame(const SessionHeroFrame&) = delete;
    SessionHeroFrame& operator=(const SessionHeroFrame&) = delete;
};
// orig: (host) once a game frame (session_frame): a loaded save's checkpoint taken once the arrival is over; the testing
// deaths (RAC1_SESSION_DIE)
void session_rt_frame(uint64_t frame);
// orig: (host) testing, once a game frame (session_frame): RAC1_SESSION_SAVE_AT / RAC1_SESSION_LOAD_AT=<frame>:<slot>, a save
// and a load of the card's slot as the pause menu's pages make them
void session_rt_test_frame(uint64_t frame);
// orig: (host) the game's checkpoint save (0x284e50: an imported class's own checkpoint) at `pos` turned `yaw`: the
// session's checkpoint
void session_checkpoint_game(const float pos[3], float yaw);

// The SDK (ABI 9)
// orig: (host) level.txt's checkpoint `name` the current one: false when the session has none of that name
bool session_checkpoint_set(const std::string& name);
// orig: (host) a checkpoint at `pos` turned `yaw` (named `name`) the current one: false outside a session
bool session_checkpoint_at(const float pos[3], float yaw, const std::string& name);
// orig: (host) the current checkpoint's name ("" outside a session), its place and yaw
std::string session_checkpoint(float pos[3], float* yaw);
// orig: (host) the placed objects' policy at a respawn (SESSION_RESPAWN_*); -1 asks it. Returns the policy now (-1: no session)
int32_t session_respawn_policy(int32_t policy);
// orig: (host) the session's respawns so far (0 outside a session)
uint32_t session_respawns();

// save<N>.pc's item of the session (advanced.cpp's file, level_slots.cpp's items)
// orig: (host) the session's item appended to `d` (a save made in a session; a loaded one not yet entered carried over):
// its count
uint32_t session_rt_pc_items(std::vector<uint8_t>& d);
// orig: (host) the same item put into a save's item list under the sessions' chunk (save_system.h); level_slots_pc_items's owner
// calls it between its own two groups
void session_rt_items_put(save_system::ItemList& out);
// orig: (host) save<N>.pc's item `id` read: true when it is the session's
bool session_rt_pc_item(uint32_t id, const uint8_t* p, uint32_t size);
// orig: (host) a .pc about to be read: the session item of the save before forgotten
void session_rt_pc_reset();
// orig: (host) a loaded save's checkpoint not taken yet (Ratchet placed there once the arrival is over): the SDK's game_save
// waits for it
bool session_rt_placing();

// The sections' side (sections.h, stage 6): the session's checkpoints and hero, main's placed objects
// orig: (host) a checkpoint of a section (sections.txt's) added to the session's: checkpoint_set finds it by its name
void session_rt_checkpoint_add(const std::string& name, int section, const float pos[3], float yaw);
// orig: (host) the current checkpoint made `name` in `section` at `pos` turned `yaw` (a portal's entry: where a death there
// brings Ratchet back)
void session_rt_checkpoint_enter(const std::string& name, int section, const float pos[3], float yaw);
// orig: (host) the current checkpoint's section (0 main)
int session_rt_checkpoint_section();
// orig: (host) Ratchet put at `pos` turned `yaw` (the game's hero_place: his state 0, the camera cut behind him)
void session_rt_hero_put(const float pos[3], float yaw);
// orig: (host) main left for another section (by its policy, sections.h's SECTION_*): its placed objects in play removed
// (out of play, as the game takes a moby out), frozen (not updated nor drawn, out of the collision grid) or kept running: their
// count (in play then)
size_t session_rt_main_leave(int32_t policy);
// orig: (host) main entered again: the placed objects its leaving removed back as the arrival placed them (not the ones the
// game keeps killed for good), or unfrozen: their count in play
size_t session_rt_main_enter(int32_t policy);
// orig: (host) a level.txt object's slot `slot` of its class's profile (`level`'s class `cls`) set to `value` (a path line's
// name for a path or area slot, a number or none): false when it has no such slot
bool session_bind(uint32_t m, int level, uint32_t cls, const std::string& slot, const std::string& value);

}  // namespace rac1

#endif
