// euler_to_mat3_vu's rows on the Wii U (vecmath.cpp): the three rows of the angles' rotation by paired singles, without the table of the
// rows made before - each row bit for bit euler_vu's. The PC does not see this file's contents.
#ifndef RAC1_GAME_MATH_EULER_FAST_H
#define RAC1_GAME_MATH_EULER_FAST_H
#if defined(__WIIU__)
#include <cstdint>

namespace rac1::stepfast {
// orig: (host) the rows r0, r1, r2 (four floats each) of the angles x, y, z (their words) written at `rows`; false, nothing written: an
// angle past 4096 or no number, for the form before. `ang` may lie in `rows`
bool euler_rows(const uint32_t* ang, float* rows);
}  // namespace rac1::stepfast
#endif
#endif
