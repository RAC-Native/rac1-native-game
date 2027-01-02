#pragma once
#include <formats/moby_mrp.h>
#include <formats/world_mrp.h>

namespace rac1::native_world {
// On the host, before the next game step. Only the snapshot may be used at draw time.
bool prepare(const mrpw::World& world, const std::vector<mrp::Texture> (&textures)[3], int level);
bool draw(int x, int y, int w, int h, const float view_proj[16], uint32_t fog_colour);
void unload();
void shutdown();
}  // namespace rac1::native_world
