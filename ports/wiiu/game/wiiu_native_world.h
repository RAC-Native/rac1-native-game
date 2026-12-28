// The engine's world on the Wii U (RAC1_NATIVE_WORLD=draw, NATIVE_WORLD.md): the level's ties, shrubs and terrain drawn by rac-engine's
// world renderer on its GX2 device (rac/gx2/gpu_gx2_device.h) in place of the port's mrp_world_gx2_draw; the sky, the mobys and the rest
// as before. Its shaders: shaders/world_*.gsh beside the game's (rac-engine tools/gx2/gx2_shaders.py, built by CMakeLists.txt)
#pragma once

#include <runtime/gs/gs_emu.h>

struct GX2ColorBuffer;
struct GX2DepthBuffer;

namespace rac1 {

// orig: (host) the frame's world drawn by the engine into the 3D's buffers (`tv`: the TV's context; else the GamePad's), with the sky
// mrp_world_gx2_draw_sky kept: false when it is not (RAC1_NATIVE_WORLD unset, the level not read or refused): the port's to draw, as before
bool wiiu_native_world_draw(const GX2ColorBuffer* cb, GX2DepthBuffer* db, const gs::Viewport& vp, bool tv);

}  // namespace rac1
