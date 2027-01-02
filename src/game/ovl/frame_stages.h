// Testing hooks around four updates of a game frame: the moby updates (moby_updates), the hero's (hero_frame_update), the
// camera's (camera_update) and the HUD's (hud_update), and around each drawing of a frame (render_frame, whoever calls it:
// render_frame_gate in play, the scenes', the arrival's, the screens', the Vendor's). Each function opens a FrameStageScope at its start, so the hook runs
// whoever calls it: the gameplay frame (game_frame.cpp), a cutscene's update (cutscene.cpp), the arrival (arrival.cpp), the
// Vendor (vendor_update.cpp), a session. Nothing of the original's: the hook is a null pointer unless a dev tool sets it
// (the hero footprint probe, src/_devtools/dev_hero_footprint.h; docs/multi-hero.md section 8), and a call with it null does
// nothing, so the game's memory is the same with these calls built in.
#ifndef RAC1_GAME_OVL_FRAME_STAGES_H
#define RAC1_GAME_OVL_FRAME_STAGES_H

#include <cstdint>

namespace rac1 {

// orig: (host) the stages the hook is called around
enum class FrameStage : uint8_t { Mobys = 0, Hero = 1, Camera = 2, Hud = 3, Render = 4 };
constexpr int kFrameStageCount = 5;
// orig: (host) called before (`after` false) and after (true) each stage that runs; on the game frames' thread
using FrameStageHook = void (*)(FrameStage stage, bool after);
// orig: (host) the hook (game_frame.cpp); null: none
extern FrameStageHook g_frame_stage_hook;
// orig: (host) the hook called, if set
[[gnu::always_inline]] inline void frame_stage(FrameStage stage, bool after) {
    if (__builtin_expect(g_frame_stage_hook != nullptr, false)) g_frame_stage_hook(stage, after);
}
// orig: (host) the gameplay frame's extra heroes (docs/multi-hero.md M1): called once in gameplay_frame after the camera's
// update, to run the other players' heroes and cameras (src/_devtools/dev_multi_hero.h); null unless a dev tool sets it
using ExtraHeroesHook = void (*)();
extern ExtraHeroesHook g_extra_heroes_hook;
// orig: (host) the extra heroes' hook called, if set
[[gnu::always_inline]] inline void frame_extra_heroes() {
    if (__builtin_expect(g_extra_heroes_hook != nullptr, false)) g_extra_heroes_hook();
}
// orig: (host) called in the main loop's pass after the last frame's packets are kicked to the display (overlay_frame,
// packet_call_display) and before this frame's update: the drawing of the last frame is consumed (docs/multi-hero.md M2:
// a second view's drawing is undone here); null unless a dev tool sets it
using AfterDisplayHook = void (*)();
extern AfterDisplayHook g_after_display_hook;
[[gnu::always_inline]] inline void frame_after_display() {
    if (__builtin_expect(g_after_display_hook != nullptr, false)) g_after_display_hook();
}
// orig: (host) called by the host's main loop around its own reading of the frame's EE memory for the picture (prepare
// and draw, orig_main.cpp; `in` true before, false after): a machine that shows another player's view puts that view's
// words in place for it, as around render_frame (docs/multi-hero.md section 18); null unless a dev tool sets it
using ViewSwapHook = void (*)(bool in);
extern ViewSwapHook g_view_swap_hook;
[[gnu::always_inline]] inline void frame_view_swap(bool in) {
    if (__builtin_expect(g_view_swap_hook != nullptr, false)) g_view_swap_hook(in);
}
// orig: (host) called by the host's main loop around each of its pictures (the pipelined frame's draw, and the prepare and
// draw of this frame; `begin` true before, false after): whatever the picture changed of the simulation's state put back
// (testing, drop-in: the collision's query counter, multi-hero-n.md 14.12); null unless a dev tool sets it
using PictureHook = void (*)(bool begin, int which);
extern PictureHook g_picture_hook;
[[gnu::always_inline]] inline void frame_picture(bool begin, int which) {
    if (__builtin_expect(g_picture_hook != nullptr, false)) g_picture_hook(begin, which);
}
// orig: (host) called by sound_frame at its start (`begin` true) and end (false): its occlusion lines are collision
// queries (sound_line_blocked_v, sound_listener_point), run for the sound slots playing, which is the machine's own
// playback state; over the network whatever they change of the collision's state is put back (multi-hero-n.md 14.17);
// null unless a dev tool sets it
using SoundQueriesHook = void (*)(bool begin);
extern SoundQueriesHook g_sound_queries_hook;
struct SoundQueriesScope {
    SoundQueriesScope() {
        if (__builtin_expect(g_sound_queries_hook != nullptr, false)) g_sound_queries_hook(true);
    }
    ~SoundQueriesScope() {
        if (__builtin_expect(g_sound_queries_hook != nullptr, false)) g_sound_queries_hook(false);
    }
    SoundQueriesScope(const SoundQueriesScope&) = delete;
    SoundQueriesScope& operator=(const SoundQueriesScope&) = delete;
};
// orig: (host) the moby updates' per-moby hook (docs/multi-hero.md 36): called in moby_update_visible before each visible
// moby's class update with its record, and once after the pass with 0 (the two heroes' nearest player: the moby updated
// with the context of the player nearest to it in place); null unless a dev tool sets it
using MobyUpdateHook = void (*)(uint32_t moby);
extern MobyUpdateHook g_moby_update_hook;
// orig: (host) the hero lost (hero_lost) with several heroes (docs/multiplayer-modes.md 13.5): 0 the original's (counted,
// the screen faded, the respawn flag), 1 counted and flagged but no fade (another player lives: the screen stays theirs
// too; the players' code fades it if every player ends down), 2 only the flag (the hero already down: held as it lay, its
// state's lost test firing again each frame must not count or fade again); null: always 0
using HeroLostHook = int (*)();
extern HeroLostHook g_hero_lost_hook;
// orig: (host) the finale's credits about to start (veldin_finale_boss.cpp, step 9, before credits_start_tr): free mode's
// end of the game for everyone (docs/multiplayer-modes.md 7b, F8); null unless the network's play sets it
// orig: (host) a scene's frame (cutscene_update, after the scene's hero): free mode's scenes in the world
// (docs/multiplayer-modes.md 7, F7): the other players' heroes and cameras go on; null unless the players' code sets it
// orig: (host) this frame's drawing shows a player at play in another player's scene (F7, docs/multiplayer-modes.md
// 15.10): render_frame draws the HUD as in play, and no scene bars nor subtitles (the bars' counter still kept as the
// original's, the simulation's). False unless the players' code sets it around a drawing
extern bool g_draw_as_play;
// orig: (host) this frame's drawing shows a player whose own hero is not in the sequence that put the bars up (a gold bolt's,
// a lift's: a moby of the world held another player's hero, in play): no bars drawn, the counter kept. False unless the
// players' code sets it around a drawing
extern bool g_bars_not_mine;
using SceneHeroesHook = void (*)();
extern SceneHeroesHook g_scene_heroes_hook;
// (the scene's frame updated the mobys before the hook: a held hero on a moving platform goes with it, players.cpp)
extern bool g_scene_mobys_moved;
// the hero's move done and its collisions about to be resolved (hero_collide_resolve): the players' code keeps the players'
// bodies apart there, so that the walls and the floor are resolved after it. Null with one player
inline void (*g_player_bodies_hook)() = nullptr;
// Called around the existing visible-object pass, never a second world pass.
// A second conversation cannot overwrite the active script's continuation.
inline bool (*g_scene_world_hook)(bool begin) = nullptr;
inline bool g_scene_busy = false;
// A shared object updates once. Run just its contact response in each
// matching hero context. Return false to keep the single-player path.
enum class PlayerContact { Wall, ClankPad };
using ContactResponse = void (*)(uint32_t object, uint32_t scratch);
inline bool (*g_player_contacts)(PlayerContact kind, uint32_t object, uint32_t scratch, ContactResponse respond) = nullptr;
// orig: (host) a movie's frame (game mode 1, overlay_movie_pass, before the movie player's frame): free mode's movies in the
// world (docs/multiplayer-modes.md 15.17, F7 part 5): the movie is its player's, the other players' heroes and cameras go on;
// null unless the players' code sets it. Defined in overlay_entry.cpp
using MovieHeroesHook = void (*)();
extern MovieHeroesHook g_movie_heroes_hook;
// orig: (host) movie_play's movie about to start game mode 1 (movie_start): true takes it instead (free mode's rooms: the movie
// is shown, the game goes on, docs/multiplayer-modes.md 15.19); `n` the level's movie. Null unless the players' code sets it
using MoviePlayHook = bool (*)(uint32_t sector, uint32_t size, uint32_t track, int32_t n);
extern MoviePlayHook g_movie_play_hook;
// orig: (host) a moby the visible pass leaves out (no animation step, no update, no transform) while it is set: the object
// whose movie is shown in a room waits for the movie's end, as game mode 1 holds it (15.19). 0 alone
extern uint32_t g_moby_held;
// orig: (host) asked at a scene's frame where its Start would be taken (cutscene_update): true ends it, as that Start does
// (docs/multiplayer-menus.md 12: who joins a game sees no scene of his own on the way); null unless the network's play sets it
using SceneSkipHook = bool (*)();
extern SceneSkipHook g_scene_skip_hook;
using FinaleCreditsHook = void (*)();
extern FinaleCreditsHook g_finale_credits_hook;
// orig: (host) the end menu's choice row (end_menu.cpp, 0x27fed8; docs/multiplayer-modes.md 15.8, F8 part 2): `pressed`
// the pad's pressed word as the original reads it (0x13cae4); returns the word the row acts on: a machine waiting for
// another player's answer gets 0 (its buttons do nothing) and, once the answer is there, that answer's button (0x20
// Challenge Mode, 0x40 Timewarp), or kEndMenuClose to leave the menu without acting. Null: the pad's word, unchanged
constexpr uint32_t kEndMenuClose = 0x80000000u;
using EndChoiceHook = uint32_t (*)(uint32_t pressed);
extern EndChoiceHook g_end_choice_hook;
// orig: (host) the end menu's answer acted on (1 Challenge Mode: the new game made; 2 Timewarp: the save read), just
// before the original acts on it; null unless the network's play sets it
using EndChosenHook = void (*)(int choice);
extern EndChosenHook g_end_chosen_hook;
[[gnu::always_inline]] inline void frame_moby_update(uint32_t moby) {
    if (__builtin_expect(g_moby_update_hook != nullptr, false)) g_moby_update_hook(moby);
}
// orig: (host) a level's load clears the spawned mobys' pvars (n2 x 0x80 at *(0x15ffe8)) as it clears their records: the
// original leaves them as the memory was (the last level's bytes, a drawing's buffers there), which differ between
// machines that drew different views; set by the network's play (docs/multi-hero.md 48), false otherwise
extern bool g_level_load_clear_spawn_pvars;
// orig: (host) the host draws each frame at once, inside its prepare's view swap (no pipelined frame drawn after the next
// update from live memory): set by a dev tool whose drawing's bytes are in EE memory only between the swaps (the network's
// two heroes keeping the drawing apart, docs/multi-hero.md 24); false unless a dev tool sets it
extern bool g_frame_draw_at_once;
// orig: (host) local split screen (docs/multi-hero-n.md 12, S1): `g_split_views` views a frame (0 or 1: one, the
// original's). After the host drew view 1 (the frame's own drawing), for each view v of 2..g_split_views it calls the hook
// with (v, true) - the game draws view v (render_frame under that player's cameras, isolated from the simulation) and
// puts that view's words in place for the picture; false: no such view now (the host leaves its part dark) - then
// prepares and draws it, then calls (v, false). After the last view it calls (0, false): every view of the frame done.
// The host composes the views in the window. Set by a dev tool; else none
using SplitViewHook = bool (*)(int view, bool begin);
extern SplitViewHook g_split_view_hook;
extern int g_split_views;
// orig: (host) the split's layout (docs/multiplayer-menus.md 6, G3): 0 side by side (two views: left and right, the default for
// wide screens), 1 top and bottom (two views), 2 a 2x2 grid (three or four views always)
extern int g_split_layout;
// orig: (host) called before the HUD's drawing and after it (hud_draw): the multiplayer code puts the shown player's HUD in
// place for it. None otherwise
extern void (*g_hud_draw_hook)(bool begin);
// (host: inside hud_draw; over the network each machine draws its own player's HUD, so what the drawing starts is that
// machine's alone: sound_start keeps such a start out of the game's sound state, SessionFix::kHudSound, hud.cpp)
extern int g_hud_drawing;
// A fighter HUD also advances missile targeting. Run with the pilot on all
// peers and retain the generated primitives only in that player's view.
extern bool (*g_ship_draw_hook)(uint32_t ship, bool begin);
extern float (*g_vehicle_fade_hook)();
// A teleporter keeps the same actor until the destination finishes opening.
// While installed, the actor update also owns the ring's visibility effect.
inline bool (*g_transfer_actor)(uint32_t from, uint32_t to) = nullptr;
// orig: (host) called at the end of the frame's 2D pass, inside its texture block (render_frame), and of the pause menu's: the
// multiplayer code's messages over the game. None otherwise
extern void (*g_frame_overlay_hook)();
// orig: (host) the pause menu's choices that leave the running game (New Game, Load, a movie or scene replayed, Quit): false
// refuses one (local split screen: player 1's only). None otherwise
extern bool (*g_menu_leave_hook)();
// orig: (host) called as a level is left (level_exit_start), before anything of it is torn down: a player's context put in place
// for his scene, movie or Vendor goes back to him while the level it belongs to is still there. None otherwise
extern void (*g_level_leave_hook)();
// orig: (host) more places the moby updates count as the camera's (docs/multi-hero.md M2): a moby within its draw distance
// of the camera 0x166dc0 or of any of these is updated (moby_visible_queue). Set by a dev tool (the other heroes' cameras);
// with none (the default) the test is the original's.
constexpr int kExtraViewCentresMax = 3;
extern int g_extra_view_centres;
extern float g_extra_view_centre[kExtraViewCentresMax][3];
// orig: (host) the hook called before a stage and after it (at the scope's end: every return of the function)
class FrameStageScope {
public:
    [[gnu::always_inline]] explicit FrameStageScope(FrameStage stage) : stage_(stage) { frame_stage(stage, false); }
    [[gnu::always_inline]] ~FrameStageScope() { frame_stage(stage_, true); }
    FrameStageScope(const FrameStageScope&) = delete;
    FrameStageScope& operator=(const FrameStageScope&) = delete;

private:
    FrameStage stage_;
};

}  // namespace rac1

#endif  // RAC1_GAME_OVL_FRAME_STAGES_H
