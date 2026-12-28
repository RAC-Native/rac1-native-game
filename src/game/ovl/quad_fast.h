// The quad drawer's work on the Wii U (quad_draw.cpp) that other draws use too. The PC does not see this file's contents.
#ifndef RAC1_GAME_OVL_QUAD_FAST_H
#define RAC1_GAME_OVL_QUAD_FAST_H
#if defined(__WIIU__)

namespace rac1::stepfast {
// orig: (host) four points (x y z w each) through a matrix's rows by paired singles: ((m0 x + m1 y) + m2 z) + m3 w, each product rounded on its own
// (mat4_transform's sum, and vu0m::transform's), at `o` (`p` itself too). False: an operand had exponent 255, and what is at `o` is not the PS2's
bool points4(const float* m, const float* p, float* o);
}  // namespace rac1::stepfast

#endif  // __WIIU__
#endif
