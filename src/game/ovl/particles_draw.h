// The particles' draw (hand-written EE code with VU0 macro ops): the live particles are culled
// against the view, bucket-sorted far to near by their view depth on the scratchpad, then
// written as VIF packets for the VU1 particle program into the frame's packet buffer
// (0x1611c0), 0x800-byte chunks at a time through the scratchpad (toSPR / fromSPR DMA).
#ifndef RAC1_GAME_OVL_PARTICLES_DRAW_H
#define RAC1_GAME_OVL_PARTICLES_DRAW_H

#include <cstdint>

namespace rac1 {

// orig: 0x00267c98
void particles_draw();
#if defined(__WIIU__)
// (host) the cull of this frame's particles begun on the other cores, the view set (particles_draw.cpp, RAC1_WIIU_CULL_ASIDE); the draw takes it. Before
// the frame's drawing is over: particles_cull_end, whether it was taken or not
void particles_cull_ahead();
void particles_cull_end();
// a particle was given or taken back (alloc_particle, free_particle)
extern uint32_t g_particle_turns;
#endif

#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
// orig: (host) the observer of the pass's list, once it is made and before its packets: `count` halfwords at `list`, the records drawn,
// far to near (the engine draws them from the pool, src/native/effect_reader.h). Optional; the game code does not depend on it
extern void (*g_particles_observer)(uint32_t list, uint32_t count);

#endif
}  // namespace rac1

#endif
