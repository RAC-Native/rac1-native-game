#pragma once
// src/native/effect_reader.h: RAC1's effects as the engine's (engine: rac/facade/scene.h EffectQuad): what the game's particle pass
// (src/game/ovl/particles_draw.cpp) chose to draw, far to near, from its pool's records; its quads (quad_draw.cpp: glows, beams, decals)
// and sparkles (sparkles_draw.cpp) as it asks for them; and their textures.
#include <rac/facade/scene.h>

#include <cstdint>
#include <vector>

namespace rac1::native_world {

struct Effects {
    std::vector<rac::scene::EffectQuad> particles;
    std::vector<rac::scene::EffectQuad> quads;  // the quads and the sparkles, as they came
    std::vector<uint8_t> strange;               // of each of them: 1 when the engine has no such drawing
    uint32_t unknown = 0;                       // of the particles
};
// orig: (host) the passes noted from now on
void effects_install();
// orig: (host) a frame's effects begin: the quads of the one before forgotten
void noted_begin();
// orig: (host) how many quads the pass running now has asked for
uint32_t noted();
// orig: (host) the last passes': the game's own, or (`widened`) those for a wider view (mrp_lod.h, the effects' shadow)
const Effects& effects(bool widened);

// EffectQuad::texture: a particle's number, or kQuadTextures + 8 x the number in the game's table of effect textures + how it is read
constexpr int32_t kQuadTextures = 128;
enum : int32_t { kTexRepeatU = 1, kTexRepeatV = 2, kTexNearest = 4 };

constexpr uint32_t kParticleSide = 32;  // (all of them: 32 x 32, 256 colours)
// orig: (host) a number for the level's textures of both kinds, another when they are others; 0: none
uint64_t effect_textures_sum();
// orig: (host) R G B A, 255 = 1, one texture after another. False: not as they should be
bool read_particle_textures(std::vector<uint32_t>& px, uint32_t& count);
struct EffectTexels {
    uint32_t w = 0, h = 0;  // 0: not as it should be
    std::vector<uint32_t> px;
};
std::vector<EffectTexels> read_quad_textures();

// A texture the game writes again every frame, part of the way from one of its animation to the next (Aridia's sea, Gaspar's lava)
struct TurningTexture {
    uint64_t key = 0;     // another when the two are others; 0: none
    uint32_t count = 0;   // texels of each
    float turned = 0;     // how far it is
    bool bare = false;    // drawn without an alpha
    bool rows = false;    // its palette in plain order, not the GS's
    uint32_t from = 0, to = 0, palette = 0;  // the game's addresses
};
// orig: (host) the one of this frame that gave these texels (alpha 0x80 = 1)
TurningTexture turning_texture(const std::vector<uint32_t>& texels);
// orig: (host) its two, one after the other, 255 = 1. False: not what gave `texels`
bool read_turning_texture(const TurningTexture& t, const std::vector<uint32_t>& texels, std::vector<uint32_t>& px);

}  // namespace rac1::native_world
