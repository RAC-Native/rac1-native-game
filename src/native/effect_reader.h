#pragma once
// src/native/effect_reader.h: RAC1's particles as the engine's effects (engine: rac/facade/scene.h EffectQuad): what the game's
// particle pass (src/game/ovl/particles_draw.cpp) chose to draw, far to near, from its pool's records; and their textures.
#include <rac/facade/scene.h>

#include <cstdint>
#include <vector>

namespace rac1::native_world {

struct Particles {
    std::vector<rac::scene::EffectQuad> quads;
    uint32_t unknown = 0;  // whose blend is none of the two known: the pass is the game's to draw
};
// orig: (host) the pass's particles noted from now on
void particles_install();
// orig: (host) the last pass's: the game's own, or (`widened`) the one for a wider view (mrp_lod.h, the effects' shadow)
const Particles& particles(bool widened);

constexpr uint32_t kParticleSide = 32;  // (all of them: 32 x 32, 256 colours)
// orig: (host) a number for the level's particle textures, another when they are others; 0: none
uint64_t particle_textures_sum();
// orig: (host) R G B A, 255 = 1, one texture after another. False: not as they should be
bool read_particle_textures(std::vector<uint32_t>& px, uint32_t& count);

}  // namespace rac1::native_world
