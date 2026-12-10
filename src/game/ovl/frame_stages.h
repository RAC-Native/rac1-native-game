// Testing hooks around four updates of a game frame: the moby updates (moby_updates), the hero's (hero_frame_update), the
// camera's (camera_update) and the HUD's (hud_update). Each function opens a FrameStageScope at its start, so the hook runs
// whoever calls it: the gameplay frame (game_frame.cpp), a cutscene's update (cutscene.cpp), the arrival (arrival.cpp), the
// Vendor (vendor_update.cpp), a session. Nothing of the original's: the hook is a null pointer unless a dev tool sets it
// (the hero footprint probe, src/_devtools/dev_hero_footprint.h; docs/multi-hero.md section 8), and a call with it null does
// nothing, so the game's memory is the same with these calls built in.
#ifndef RAC1_GAME_OVL_FRAME_STAGES_H
#define RAC1_GAME_OVL_FRAME_STAGES_H

#include <cstdint>

namespace rac1 {

// orig: (host) the stages the hook is called around
enum class FrameStage : uint8_t { Mobys = 0, Hero = 1, Camera = 2, Hud = 3 };
constexpr int kFrameStageCount = 4;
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
