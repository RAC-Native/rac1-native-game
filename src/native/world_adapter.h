#pragma once
// src/native/world_adapter.h: RAC1's level as the engine's native world renderer takes it (engine: rac/facade/scene.h,
// rac/scene/world_renderer.h, docs/native-engine.md), beside the renderer the game has. Off unless asked.
//
// RAC1_NATIVE_WORLD=check with RAC1_NATIVE_WORLD_AT=f1,f2,..: at those game frames the level's terrain, ties and shrubs are drawn
// twice into pictures of their own, by the game's world renderer (without the sky) and by the engine's, from the same camera:
// native_world_<f>_game.ppm, native_world_<f>_engine.ppm and a line with how far apart they are. Nothing is drawn into the game's
// frame and nothing of the game's state is written. Vulkan only.
#include <formats/moby_mrp.h>
#include <formats/world_mrp.h>

#include <cstdint>
#include <functional>
#include <vector>

namespace rac1::native_world {

extern uint64_t g_frame;  // the game frame the host is capturing (src/host/orig_main.cpp)

// orig: (host) whether this game frame is one to check
bool wanted();
// orig: (host) the level and the frame's tables read from the game's memory; on the host's thread while the game's state is frozen
void capture(const mrpw::World& world, const std::vector<mrp::Texture> (&textures)[3], int level);
// orig: (host) a capture waits for its check
bool captured();
// orig: (host) inside the frame's drawing: `game_draw` draws the game's world into the target in force, a picture of `w` x `h`;
// `view_proj`: its world to clip (column by column); `fog_colour`: FOGCOL
void check(int w, int h, const float view_proj[16], uint32_t fog_colour, const std::function<void()>& game_draw);

}  // namespace rac1::native_world
