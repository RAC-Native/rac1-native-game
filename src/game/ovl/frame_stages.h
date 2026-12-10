// Testing hooks around four stages of the gameplay frame (gameplay_frame, 0x297f78, game_frame.cpp): the moby updates, the
// hero's update, the camera's and the HUD's. Nothing of the original's: the hook is a null pointer unless a dev tool sets it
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

}  // namespace rac1

#endif  // RAC1_GAME_OVL_FRAME_STAGES_H
