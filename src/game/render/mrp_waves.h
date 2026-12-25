// Options > Graphics > Reactive Water (enhancement; docs/materials.md#reactive-water): Surface Detail's water takes the waves of what
// moves in it. Ratchet wading, a crate falling in, a shot crossing the surface, an explosion over it push the water, and the rings
// spread, cross and die; what lies under is seen bent through them, and less of it at a flat angle. Water Reflections stays as it
// is: its picture moves with the waves, as with the water's own ripples.
//
// The waves are the engine's (rac/water/waves.h: a square of heights around the view, one step a game tick), their GLSL too
// (rac/look/water_glsl.h). This is what the game gives them: the frame's drawn mobys, its point lights (an explosion makes one), the
// seas' triangles. Host code: it reads the drawing's copy of the frame and writes nothing the game reads - online, each player's
// ripples are their own. Off (the default) nothing is read, kept or made.
#ifndef RAC1_GAME_RENDER_MRP_WAVES_H
#define RAC1_GAME_RENDER_MRP_WAVES_H

#include <cstddef>
#include <cstdint>
#include <vector>

// (the engine's Vulkan names, rac::vk, runtime/vk/vk_context.h: declared there, shown in rac1::vk)
namespace rac::vk {
struct GpuImage;
}

namespace rac1 {
namespace vk {
using namespace ::rac::vk;
}

// orig: (host) 0 Off (the default), 1 On (RAC1_REACTIVE_WATER; Options > Graphics > Reactive Water; the debug menu's Enhancements
// tab). Acts with Surface Detail on, on a level with water
extern int g_reactive_water;
// orig: (host) how much the waves show by themselves, in percent: the light on their crests, the foam where they are steep, the
// steeper slope near Ratchet (RAC1_REACTIVE_WATER_STRENGTH, 0..300; the debug menu, for the run). 0: only by what the water mirrors and
// bends, which on a dark sea is next to nothing
extern int g_reactive_water_strength;

// orig: (host) before the frame's 3D is drawn, its mobys prepared (mrp_moby_prepare): the waves moved on to game frame `game_frame`
// (each drawn once: a split screen's other views, a paused game draw them as they are), their texture sent. Outside a render pass
void mrp_waves_frame(uint64_t game_frame);
// orig: (host) the materials' uniforms (uMat2[250], [249]; mrp_materials_glsl.inc RAC1_WAVES_FS): all 0 with the option off
void mrp_waves_uniforms(float box[4], float look[4]);
// orig: (host) Vulkan: the heights for the lighting's set (binding 10; nullptr: none yet)
const vk::GpuImage* mrp_waves_vk();

// orig: (host) build_vu7 (mrp_fx.cpp): whether it is to give the seas' triangles, and those of a batch, three points of x, y, z each as
// it draws them, of the moby class `o_class`: how high the water stands, for the next frame's waves. Any thread
bool mrp_waves_wants_water();
void mrp_waves_note_water(uint32_t o_class, const float* xyz, size_t triangles);

// orig: (host) mrp_moby_renderer.cpp: the mobys the frame draws in the world, each with its class's bounding sphere where it is
struct MobySphere {
    uint32_t moby = 0;
    int16_t class_id = 0;
    float centre[3] = {}, radius = 0.0f;
};
void mrp_moby_drawn_spheres(std::vector<MobySphere>& out);

// orig: (host) a new level (mrp_fx_clear_caches): flat water, nothing known
void mrp_waves_level_reset();
// orig: (host) the debug menu's numbers: what moves in the water now, the seas' triangles near, the CPU's time a tick (ms, the last)
void mrp_waves_stats(int* bodies, int* triangles, float* cpu_ms);

}  // namespace rac1

#endif  // RAC1_GAME_RENDER_MRP_WAVES_H
