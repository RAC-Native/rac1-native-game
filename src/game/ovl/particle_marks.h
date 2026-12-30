// particle_marks.h: the particles' mark "drawn last time" (+1, bit 0x20) while a room's drawing runs on the Wii U (src/game/net/players.cpp: isolate_save).
// The simulation reads that byte, so what a drawing does to the marks is not to be seen: they were all kept before it and put back after it, a line of
// memory a particle, twice a step. Instead the drawing leaves alone the marks of the records before `end`, and whoever takes or frees one of those
// meanwhile says so first.
#pragma once
#include <cstdint>
#include <vector>

namespace rac1 {
struct ParticleMarks {
    uint32_t end = 0;             // (the EE address past the last record there was before the drawing; 0: no such drawing)
    std::vector<uint32_t> taken;  // (the records taken or freed since, in order: their addresses, bit 0 the mark each had)
    void about(uint32_t p, uint32_t flags) {
        if (p < end) taken.push_back(p | ((flags >> 5) & 1u));
    }
};
extern ParticleMarks g_particle_marks;  // (ovl_26_2a.cpp)
}  // namespace rac1
